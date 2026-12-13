"""Explicit, read-only literal search of the currently selected Jarvis project."""
import asyncio
from contextlib import contextmanager
import os
from pathlib import Path
import re
import stat
import threading
import time


_ENTRIES = 1200
_BYTES = 1024 * 1024
_FILE_BYTES = 64 * 1024
_DEPTH = 6
_RESULTS = 5
_SECONDS = 0.35
_DIR = os.O_DIRECTORY | os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
_FILE = os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK
_EXT = frozenset("md markdown rst txt adoc py cpp cc c cxx h hpp asm s nix qml js ts css rs go java sh toml".split())
_NAMES = frozenset(("readme", "license", "cmakelists.txt", "makefile"))
_GENERATED = frozenset("build dist target node_modules vendor result venv".split())
_PRIVATE = frozenset("env private keystore keyrings vault auth".split())
_SENSITIVE = re.compile(r"credential|secret|password|passwd|token|private.?key|api.?key|\.env(?:\.|$)|"
                        r"^(?:auth|oauth|keys?|env|netrc)(?:\.|$)|"
                        r"^id_(?:ed25519|rsa|ecdsa|dsa)(?:\.|$)|^kubeconfig(?:\.|$)")
_MODES = frozenset(("read-only", "workspace-write", "danger-full-access"))


def search_query(text):
    if isinstance(text, str):
        parts = text.strip().split(maxsplit=1)
        if parts and parts[0] == "/find":
            return parts[1] if len(parts) == 2 else ""
    return None


@contextmanager
def _open(name, flags, *, parent=None):
    fd = os.open(name, flags, dir_fd=parent)
    try:
        yield fd
    finally:
        os.close(fd)


def _permitted_name(name):
    name = name.casefold()
    return name.isprintable() and not name.startswith(".") and name not in _PRIVATE and not _SENSITIVE.search(name)


def _walk(root, query, stop, russian):
    deadline = time.monotonic() + _SECONDS
    pattern = re.compile(re.escape(query), re.IGNORECASE)
    hits = []
    entries = 0
    remaining = _BYTES
    limited = False

    def expired():
        return stop.is_set() or time.monotonic() >= deadline

    def visit(folder, prefix, depth, device):
        nonlocal entries, remaining, limited
        with os.scandir(folder) as listing:
            for entry in listing:
                if expired() or entries == _ENTRIES or len(hits) == _RESULTS or remaining == 0:
                    limited = True
                    return
                entries += 1
                name = entry.name
                if not _permitted_name(name) or name.casefold() in _GENERATED:
                    continue
                try:
                    info = entry.stat(follow_symlinks=False)
                    if device != info.st_dev:
                        continue
                    if stat.S_ISDIR(info.st_mode):
                        if depth == _DEPTH:
                            limited = True
                        else:
                            with _open(name, _DIR, parent=folder) as subdir:
                                if os.fstat(subdir).st_dev == device:
                                    visit(subdir, prefix + name + "/", depth + 1, device)
                        continue
                    if not stat.S_ISREG(info.st_mode) or info.st_nlink != 1:
                        continue
                    if name.casefold() not in _NAMES and Path(name).suffix[1:].casefold() not in _EXT:
                        continue
                    if info.st_size > _FILE_BYTES:
                        continue
                    if info.st_size + 1 > remaining:
                        limited = True
                        continue
                    with _open(name, _FILE, parent=folder) as doc:
                        current = os.fstat(doc)
                        if (current.st_dev, current.st_ino, current.st_nlink) != (device, info.st_ino, 1):
                            continue
                        data = os.read(doc, info.st_size + 1)
                    remaining -= len(data)
                    if len(data) != info.st_size or b"\x00" in data:
                        continue
                    content = data.decode("utf-8")
                    if any(ord(c) < 32 and c not in "\r\n\t" for c in content):
                        continue
                    path = (prefix + name)
                    if len(path) > 256:
                        continue
                    for number, line in enumerate(content.splitlines(), 1):
                        match = pattern.search(line)
                        if match:
                            snippet = line[max(0, match.start() - 28):match.end() + 64].strip()
                            snippet = "".join(c if c.isprintable() else " " for c in snippet)
                            hits.append(f"{path}:{number}  {snippet}")
                            break
                    else:
                        if pattern.search(name):
                            hits.append(path)
                except (OSError, UnicodeError):
                    continue

    # Starting at / and opening each directory relative to the previous fd
    # rejects symlinks even if a selected project path is replaced after /project.
    folder = os.open("/", _DIR)
    try:
        for part in root.parts[1:]:
            if expired():
                raise TimeoutError()
            new = os.open(part, _DIR, dir_fd=folder)
            os.close(folder)
            folder = new
        visit(folder, "", 0, os.fstat(folder).st_dev)
    finally:
        os.close(folder)
    if not hits:
        hits.append("Совпадений в просмотренных файлах нет." if russian else "No matches in the files searched.")
    if limited:
        hits.append("Достигнут предел поиска." if russian else "Search limit reached.")
    return "\n".join(hits)


async def search_project(project, query, *, access_mode, russian=False):
    unavailable = ("Выбери отдельную папку проекта в настройках Jarvis или через /project."
                   if russian else "Select a dedicated project folder in Jarvis settings or with /project.")
    if access_mode not in _MODES:
        return "Чтение проекта недоступно." if russian else "Project read access is unavailable."
    if not query or len(query) > 96 or not query.isprintable():
        return ("Введи /find и текст для поиска, до 96 символов." if russian else
                "Enter /find followed by literal text of up to 96 characters.")
    root = Path(project) if isinstance(project, (str, Path)) else Path()
    home = Path.home()
    if (not root.is_absolute() or root == Path("/") or root == home or root in home.parents
            or ".." in root.parts or any(not _permitted_name(part) for part in root.parts[1:])):
        return unavailable
    stop = threading.Event()
    try:
        return await asyncio.wait_for(asyncio.to_thread(_walk, root, query, stop, russian), 0.75)
    except TimeoutError:
        return "Достигнут предел времени поиска." if russian else "Search time limit reached."
    except OSError:
        return unavailable
    finally:
        stop.set()
