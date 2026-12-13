"""Small private SQLite history/facts store used by the supplied legacy bot."""
import contextlib
import os
from pathlib import Path
import sqlite3

_path = None


def configure(path):
    global _path
    _path = Path(path).expanduser()
    _path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    with _db() as db:
        db.execute("CREATE TABLE IF NOT EXISTS messages (id INTEGER PRIMARY KEY, user_id INTEGER NOT NULL, role TEXT NOT NULL, content TEXT NOT NULL)")
        db.execute("CREATE TABLE IF NOT EXISTS facts (user_id INTEGER NOT NULL, key TEXT NOT NULL, value TEXT NOT NULL, PRIMARY KEY(user_id,key))")
    _path.chmod(0o600)


@contextlib.contextmanager
def _db():
    global _path
    if _path is None:
        configure(Path(os.environ.get("JARVIS_STATE_DIR", Path.home() / ".local/share/dev-island/jarvis")) / "memory.sqlite3")
    with contextlib.closing(sqlite3.connect(_path)) as db:
        with db:
            yield db


def add_message(user_id, role, content):
    if role not in ("user", "assistant"):
        raise ValueError("Unsupported message role")
    with _db() as db:
        db.execute("INSERT INTO messages(user_id,role,content) VALUES(?,?,?)", (int(user_id), role, str(content)[:65536]))
        db.execute("DELETE FROM messages WHERE user_id=? AND id NOT IN (SELECT id FROM messages WHERE user_id=? ORDER BY id DESC LIMIT 200)", (int(user_id), int(user_id)))


def get_recent_history(user_id, limit=6):
    with _db() as db:
        rows = db.execute("SELECT role,content FROM messages WHERE user_id=? ORDER BY id DESC LIMIT ?", (int(user_id), max(0, min(int(limit), 200)))).fetchall()
    return [{"role": role, "content": content} for role, content in reversed(rows)]


def clear_history(user_id):
    with _db() as db:
        db.execute("DELETE FROM messages WHERE user_id=?", (int(user_id),))


def set_user_fact(user_id, key, value):
    if not str(key).strip() or len(str(key)) > 128:
        raise ValueError("Invalid fact key")
    with _db() as db:
        db.execute("INSERT INTO facts VALUES(?,?,?) ON CONFLICT(user_id,key) DO UPDATE SET value=excluded.value", (int(user_id), str(key), str(value)[:8192]))


def get_all_user_facts(user_id):
    with _db() as db:
        return dict(db.execute("SELECT key,value FROM facts WHERE user_id=? ORDER BY key LIMIT 100", (int(user_id),)).fetchall())
