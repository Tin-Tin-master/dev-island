"""Explicit local notes for Island and owner-private Telegram commands."""
from contextlib import closing
from dataclasses import dataclass
import os
from pathlib import Path
import re
import sqlite3
import stat
import unicodedata


_MAX_NOTES = 128
_TOTAL_LIMIT = 1024
_NOTE_LENGTH = 1024
_QUERY_LENGTH = 160
_PAGE_SIZE = 5
_ID_LIMIT = 2**63 - 1
_PREFIX = re.compile(
    r"(?P<save>save (?:a )?note|запиши заметку|сохрани заметку)|"
    r"(?P<search>find notes|search notes|найди заметки|поиск заметок)|"
    r"(?P<list>my notes|list notes|мои заметки|покажи заметки)|"
    r"(?P<show>show note|покажи заметку)|"
    r"(?P<forget>forget note|delete note|удали заметку)|"
    r"(?P<clear>clear all notes|удали все заметки)",
    re.IGNORECASE)
_WORD_NUMBERS = {word: i for words in (
    "zero one two three four five six seven eight nine ten",
    "ноль один два три четыре пять шесть семь восемь девять десять",
) for i, word in enumerate(words.split())}


@dataclass(frozen=True)
class NoteIntent:
    action: str
    value: str
    russian: bool


def note_intent(text):
    """Claim only explicit notebook commands; leave the note body in its original case."""
    if not isinstance(text, str):
        return None
    text = text.strip()
    match = _PREFIX.match(text)
    if not match:
        return None
    rest = text[match.end():]
    if rest and not (rest[0].isspace() or rest[0] in ':,.!?'):
        return None
    rest = rest.strip()
    if rest.startswith((':', ',')):
        rest = rest[1:].strip()
    return NoteIntent(match.lastgroup, rest, not match[0].isascii())


def _positive_id(value):
    value = value.rstrip('.!').strip().casefold().removeprefix('#')
    if value in _WORD_NUMBERS:
        return _WORD_NUMBERS[value]
    if not re.fullmatch(r'[1-9][0-9]{0,18}', value):
        return 0
    number = int(value)
    return number if number <= _ID_LIMIT else 0


def _safe_text(value, limit):
    return (0 < len(value) <= limit and
            all(c in '\t\n\r' or unicodedata.category(c) not in ('Cc', 'Cs') for c in value))


def _database(directory, create):
    directory = Path(directory)
    info = directory.lstat()
    if (not directory.is_absolute() or not stat.S_ISDIR(info.st_mode)
            or info.st_uid != os.getuid() or info.st_mode & 0o077):
        raise OSError("Invalid private notes directory")
    path = directory / "notes.sqlite3"
    if create:
        try:
            fd = os.open(path, os.O_CREAT | os.O_EXCL | os.O_WRONLY | os.O_NOFOLLOW, 0o600)
        except FileExistsError:
            pass
        else:
            os.close(fd)
    for candidate in (path, *(path.with_name(path.name + suffix) for suffix in ('-journal', '-wal', '-shm'))):
        try:
            info = candidate.lstat()
        except FileNotFoundError:
            if candidate == path:
                return None
            continue
        if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid()
                or info.st_nlink != 1 or info.st_mode & 0o077):
            raise OSError("Invalid private notes file")
    return path


def _search(db, owner, query):
    """Index this owner's small collection in RAM only, including on read-only opens."""
    words = query.casefold().split()
    rows = db.execute("SELECT id,body FROM notes WHERE owner=? ORDER BY id DESC", (owner,)).fetchall()
    if not rows:
        return []
    if all(word.isalnum() for word in words):
        try:
            db.execute("CREATE VIRTUAL TABLE temp.note_hits USING fts5(words, tokenize='unicode61 remove_diacritics 0')")
        except sqlite3.OperationalError as error:
            if 'no such module: fts5' not in str(error):
                raise
        else:
            db.executemany("INSERT INTO note_hits(rowid,words) VALUES(?,?)",
                           ((identifier, body.casefold()) for identifier, body in rows))
            match = " AND ".join('"' + word + '"' for word in words)
            ids = db.execute("SELECT rowid FROM note_hits WHERE note_hits MATCH ? "
                             "ORDER BY bm25(note_hits),rowid DESC LIMIT ?", (match, _PAGE_SIZE)).fetchall()
            bodies = dict(rows)
            return [(identifier, bodies[identifier]) for identifier, in ids]
        # Portable token match for runtimes whose SQLite omits FTS5.
        wanted = set(words)
        return [(i, body) for i, body in rows
                if wanted.issubset(re.findall(r'[^\W_]+', body.casefold()))][:_PAGE_SIZE]
    # Operators and tech names such as C++ and 100% are literal text.
    return [(i, body) for i, body in rows if query.casefold() in body.casefold()][:_PAGE_SIZE]


def _preview(rows):
    lines = []
    for identifier, body in rows:
        single = " ".join(body.split())
        lines.append(f"#{identifier} {single[:157] + '…' if len(single) > 160 else single}")
    return "\n".join(lines)


def notes_reply(intent, *, directory, access_mode, source, owner_id=0):
    """Run a bounded request inside the worker's private, locked state directory."""
    action, value, ru = intent.action, intent.value, intent.russian
    if (type(owner_id) is not int or not 0 <= owner_id <= _ID_LIMIT
            or source not in ('text', 'microphone', 'telegram', 'telegram_voice')
            or (source.startswith('telegram') and not owner_id)):
        return "Заметки недоступны для этого отправителя." if ru else "Notes are unavailable for this sender."
    write = action in ('save', 'forget', 'clear')
    if write and access_mode != 'danger-full-access':
        return ("Чтобы изменить заметки, выбери Full computer access." if ru else
                "Changing notes requires Full computer access.")
    if action == 'clear':
        if source not in ('text', 'telegram') or value.rstrip('.!'):
            return ("Для удаления всех заметок напиши: Удали все заметки" if ru else
                    "To erase all notes, type: Clear all notes")
    elif action == 'save':
        if not _safe_text(value, _NOTE_LENGTH) or value in ('.', '!', '?'):
            return ("Укажи текст заметки, до 1024 символов." if ru else
                    "Give the note text, up to 1024 characters.")
    elif action == 'search':
        value = value.rstrip('?!').strip() if source in ('microphone', 'telegram_voice') else value
        if source in ('microphone', 'telegram_voice'):
            value = value.removesuffix('.').strip()
        if not _safe_text(value, _QUERY_LENGTH) or len(value.split()) > 16:
            return ("Укажи поисковую фразу, до 16 слов и 160 символов." if ru else
                    "Give a search phrase of up to 16 words and 160 characters.")
    elif action in ('show', 'forget'):
        identifier = _positive_id(value)
        if not identifier:
            return "Укажи номер заметки, например #1." if ru else "Give the note number, such as #1."
    elif action == 'list':
        page = value.rstrip('.!?').strip().casefold()
        if page:
            number = re.fullmatch(r"(?:page|страница|страницу)\s+([1-9][0-9]?)", page)
            if not number:
                return "Например: Мои заметки страница 2." if ru else "For example, type: My notes page 2."
        page = int(number[1]) if page else 1
    else:
        raise ValueError("Unknown note command")

    missing = "Заметок не нашлось." if ru else "No matching notes."
    if action in ('show', 'forget'):
        missing = (f"Не нашёл заметку #{identifier}." if ru else f"Note #{identifier} was not found.")
    try:
        path = _database(directory, create=action == 'save')
        if path is None:
            return missing
        mode = "rw" if write else "ro"
        with closing(sqlite3.connect(path.as_uri() + "?mode=" + mode, uri=True, timeout=0.08)) as db, db:
            db.execute("PRAGMA trusted_schema=OFF")
            if write:
                db.execute("PRAGMA secure_delete=ON")
                db.execute("BEGIN IMMEDIATE")
            else:
                db.execute("PRAGMA temp_store=MEMORY")
                db.execute("BEGIN")
            if action == 'save':
                db.execute("CREATE TABLE IF NOT EXISTS notes (id INTEGER PRIMARY KEY AUTOINCREMENT,"
                           "owner INTEGER NOT NULL,body TEXT NOT NULL,UNIQUE(owner,body))")
                existing = db.execute("SELECT id FROM notes WHERE owner=? AND body=?", (owner_id, value)).fetchone()
                if existing:
                    return f"Уже сохранено как заметка #{existing[0]}." if ru else f"Already saved as note #{existing[0]}."
                if (db.execute("SELECT count(*) FROM notes WHERE owner=?", (owner_id,)).fetchone()[0] >= _MAX_NOTES
                        or db.execute("SELECT count(*) FROM notes").fetchone()[0] >= _TOTAL_LIMIT):
                    return "Лимит заметок достигнут. Удали ненужную заметку." if ru else "Notebook full. Delete a note to make room."
                cursor = db.execute("INSERT INTO notes(owner,body) VALUES(?,?)", (owner_id, value))
                return f"Сохранил заметку #{cursor.lastrowid}." if ru else f"Saved note #{cursor.lastrowid}."
            if not db.execute("SELECT 1 FROM sqlite_master WHERE type='table' AND name='notes'").fetchone():
                return missing
            if action == 'clear':
                count = db.execute("DELETE FROM notes WHERE owner=?", (owner_id,)).rowcount
                return f"Удалено заметок: {count}." if ru else f"Notes deleted: {count}."
            if action == 'forget':
                count = db.execute("DELETE FROM notes WHERE owner=? AND id=?", (owner_id, identifier)).rowcount
                if count:
                    return f"Удалил заметку #{identifier}." if ru else f"Deleted note #{identifier}."
                return missing
            if action == 'show':
                row = db.execute("SELECT body FROM notes WHERE owner=? AND id=?", (owner_id, identifier)).fetchone()
                return f"#{identifier} {row[0]}" if row else missing
            if action == 'search':
                return _preview(_search(db, owner_id, value)) or missing
            rows = db.execute("SELECT id,body FROM notes WHERE owner=? ORDER BY id DESC LIMIT ? OFFSET ?",
                              (owner_id, _PAGE_SIZE + 1, (page - 1) * _PAGE_SIZE)).fetchall()
            answer = _preview(rows[:_PAGE_SIZE])
            if len(rows) > _PAGE_SIZE:
                answer += (f"\nМои заметки страница {page + 1}" if ru else f"\nMy notes page {page + 1}")
            return answer or missing
    except (OSError, sqlite3.Error):
        return ("Не удалось открыть заметки. Проверь личный каталог Jarvis и попробуй ещё раз." if ru else
                "Could not access notes. Check the private Jarvis state directory and try again.")
