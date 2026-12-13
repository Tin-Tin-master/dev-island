"""One-shot Island reminders. All calls run on the locked worker's event loop."""
import asyncio
import json
import math
import os
from pathlib import Path
import re
import stat
import tempfile
import time


_LIMIT = 32
_BODY = 256
_MAX_FILE = 128 * 1024
_MAX_ID = 2**53 - 1
_DAY = 86400
_UNITS = {
    "second": 1, "seconds": 1, "секунду": 1, "секунды": 1, "секунд": 1,
    "minute": 60, "minutes": 60, "минуту": 60, "минуты": 60, "минут": 60,
    "hour": 3600, "hours": 3600, "час": 3600, "часа": 3600, "часов": 3600,
    "day": _DAY, "days": _DAY, "день": _DAY, "дня": _DAY, "дней": _DAY,
}
_NUMBERS = {s: i for words in ("one two three four five six seven eight nine ten",
                               "один два три четыре пять шесть семь восемь девять десять")
            for i, s in enumerate(words.split(), 1)}
_NUMBERS.update({"a": 1, "an": 1, "одну": 1, "одна": 1, "две": 2})
_PREFIX = re.compile(r"^(remind me in|напомни(?: мне)? через|cancel reminder|отмени напоминание)\b", re.I)
_LIST = ("list reminders", "my reminders", "мои напоминания", "покажи напоминания")


def _number(token):
    if re.fullmatch(r"[1-9][0-9]{0,15}", token):
        return int(token)
    return _NUMBERS.get(token.casefold(), 0)


def reminder_intent(text):
    if not isinstance(text, str):
        return None
    text = text.strip()
    if text.casefold().rstrip(".!?") in _LIST:
        return "list", not text.isascii(), 0, ""
    prefix = _PREFIX.match(text)
    if not prefix:
        return None
    rus = not prefix[0].isascii()
    rest = text[prefix.end():].strip()
    if len(rest) > 512:
        return "invalid", rus, 0, ""
    if prefix[0].casefold() in ("cancel reminder", "отмени напоминание"):
        return "cancel", rus, _number(rest.rstrip(".!").lstrip("#")), ""
    if rus and rest.partition(" ")[0].rstrip(",").casefold() in _UNITS:
        rest = "1 " + rest
    parts = re.fullmatch(r"(\w+)[ \t]+(\w+)[, \t]+(.+)", rest)
    if parts:
        duration = _number(parts[1]) * _UNITS.get(parts[2].casefold(), 0)
        body = parts[3].strip()
        if not rus and (body.casefold().startswith("to ") or body.casefold() == "to"):
            body = body[3:].strip()
        if 1 <= duration <= 365 * _DAY and _valid_body(body):
            return "add", rus, duration, body
    return "invalid", rus, 0, ""


def _valid_body(body):
    return isinstance(body, str) and 0 < len(body) <= _BODY and bool(body.strip()) and body.isprintable()


def atomic_json(path, data, *, sync=True):
    temporary = None
    try:
        with tempfile.NamedTemporaryFile("w", dir=path.parent, prefix=".jarvis-", encoding="utf-8", delete=False) as file:
            temporary = Path(file.name)
            json.dump(data, file, separators=(",", ":"), ensure_ascii=False)
            if sync:
                file.flush()
                os.fsync(file.fileno())
        os.replace(temporary, path)
    finally:
        if temporary:
            temporary.unlink(missing_ok=True)


def _read(path):
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK)
    except FileNotFoundError:
        return 1, []
    with os.fdopen(fd, encoding="utf-8") as file:
        info = os.fstat(file.fileno())
        if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid() or info.st_nlink != 1
                or info.st_mode & 0o077 or info.st_size > _MAX_FILE):
            raise ValueError("invalid reminders file")
        data = json.load(file)
    if not isinstance(data, dict):
        raise ValueError("invalid reminders file")
    seq, rows = data.get("next"), data.get("items")
    if not (type(seq) is int and 1 <= seq <= _MAX_ID and isinstance(rows, list) and len(rows) <= _LIMIT):
        raise ValueError("invalid reminders file")
    seen = set()
    for row in rows:
        if not (isinstance(row, list) and len(row) == 4 and type(row[0]) is int and 0 < row[0] < seq
                and row[0] not in seen and type(row[1]) in (float, int) and 0 <= row[1] <= 253402300799
                and type(row[2]) is bool and _valid_body(row[3])):
            raise ValueError("invalid reminder")
        seen.add(row[0])
    return seq, rows


class Reminders:
    def __init__(self, directory, deliver, report, *, clock=time.time):
        self.path = Path(directory) / "reminders.json"
        self.deliver, self.report, self.clock = deliver, report, clock
        self.timer = None
        self.active = False
        self.items = []
        self.seq = 1

    def start(self):
        try:
            self.seq, self.items = _read(self.path)
        except (ValueError, OSError, RecursionError):
            self.report("Could not read private Island reminders. Check the Jarvis state directory.")
            return
        self.active = True
        self._arm()

    def close(self):
        self.active = False
        if self.timer:
            self.timer.cancel()
            self.timer = None

    def _save(self, next_id, items):
        atomic_json(self.path, {"next": next_id, "items": items})
        self.seq, self.items = next_id, items

    def _arm(self, retry=False):
        if self.timer:
            self.timer.cancel()
            self.timer = None
        if self.active and self.items:
            # CLOCK_REALTIME can move during suspend; re-evaluate within one minute.
            remaining = min(row[1] for row in self.items) - self.clock()
            delay = 60 if retry else max(0, min(60, remaining))
            self.timer = asyncio.get_running_loop().call_later(delay, self._fire)

    def _fire(self):
        self.timer = None
        now = self.clock()
        due = sorted((row for row in self.items if row[1] <= now), key=lambda row: (row[1], row[0]))
        try:
            for identifier, _, rus, body in due:
                text = ("Напоминание" if rus else "Reminder") + f" #{identifier}: {body}"
                # The receipt enters the shared durable UI history before dequeue.
                # A worker restarting between writes recognizes the same receipt.
                self.deliver(identifier, text)
                self._save(self.seq, [row for row in self.items if row[0] != identifier])
        except OSError:
            self.report("Could not finish posting an Island reminder. Jarvis will retry.")
            self._arm(retry=True)
            return
        self._arm()

    def command(self, text, access_mode):
        intent = reminder_intent(text)
        if not intent:
            return None
        action, rus, value, body = intent
        if access_mode != "danger-full-access":
            return ("Для напоминаний выбери Full computer access." if rus else
                    "Island reminders require Full computer access.")
        if not self.active:
            return ("Локальные напоминания недоступны." if rus else "Local reminders are unavailable.")
        if action == "invalid":
            return ("Например: «Напомни через 5 минут выпить воды». Максимум 365 дней и 256 символов." if rus else
                    "Try “Remind me in 5 minutes to drink water”. Maximum 365 days and 256 characters.")
        if action == "list":
            if not self.items:
                return "Нет ожидающих напоминаний." if rus else "No pending reminders."
            unit = "с" if rus else "s"
            return "\n".join(f"#{num} (+{max(0, math.ceil(due - self.clock()))}{unit}) {item}"
                             for num, due, _, item in sorted(self.items, key=lambda row: (row[1], row[0])))
        try:
            if action == "cancel":
                remaining = [row for row in self.items if row[0] != value]
                if len(remaining) == len(self.items):
                    return "Номер напоминания не найден." if rus else "Reminder number was not found."
                self._save(self.seq, remaining)
                reply = f"Отменил напоминание #{value}." if rus else f"Cancelled reminder #{value}."
            else:
                if len(self.items) >= _LIMIT or self.seq >= _MAX_ID:
                    return ("Лимит напоминаний исчерпан." if rus else "The reminder limit has been reached.")
                identifier = self.seq
                self._save(identifier + 1, [*self.items, [identifier, self.clock() + value, rus, body]])
                reply = (f"Запланировал напоминание #{identifier} в чате Island." if rus else
                         f"Scheduled reminder #{identifier} in Island chat.")
        except OSError:
            return "Не удалось сохранить напоминания." if rus else "Could not save the reminder change."
        self._arm()
        return reply
