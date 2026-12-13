"""Local OpenJarvis-format pipeline definitions using Dev Island's desktop tools."""
from dataclasses import dataclass
from functools import lru_cache
from pathlib import Path
import contextlib
import fcntl
import hashlib
import json
import os
import re
import stat
import uuid
import sys

from desktop_actions import DesktopIntent, desktop_intent
from island_calculator import calculator_reply
from island_notes import note_intent
from island_reminders import reminder_intent


_BUNDLED = ("work-mode", "music-mode")
_DIRECTORY = Path(__file__).resolve().parent / "skills"
_MAX_BYTES = 8192


@dataclass(frozen=True)
class IslandSkill:
    name: str
    label: str
    description: str
    phrases: tuple[str, ...]
    steps: tuple[DesktopIntent, ...]


def _keys(value, expected):
    if not isinstance(value, dict) or value.keys() != expected:
        raise ValueError("unsupported pipeline fields")


def _short_text(value, maximum):
    if not isinstance(value, str) or not 0 < len(value) <= maximum:
        raise ValueError("expected bounded text")
    if not value.isprintable() or value.strip() != value:
        raise ValueError("expected single-line text")
    return value


def _step(definition):
    _keys(definition, {"tool_name", "arguments_template", "output_key"})
    action = definition["tool_name"]
    # Static JSON target only. Placeholders, URLs, extra fields and repeated
    # keys cannot be interpreted as commands by the desktop host.
    template = _short_text(definition["arguments_template"], 128)
    match = re.fullmatch(r'\s*\{\s*"target"\s*:\s*"([a-z]+)"\s*\}\s*', template)
    if not match or action not in ("open_section", "media_control"):
        raise ValueError("unsupported tool or arguments")
    target = match[1]
    command = f"open {target}" if action == "open_section" else target
    intent = desktop_intent(command)
    if intent is None or (intent.action, intent.target) != (action, target):
        raise ValueError("unsupported desktop target")
    key = _short_text(definition["output_key"], 48)
    if not re.fullmatch(r"[a-z][a-z0-9_]*", key):
        raise ValueError("invalid output key")
    return key, intent


def _parse(name, document):
    _keys(document, {"skill", "dev_island"})
    skill = document["skill"]
    binding = document["dev_island"]
    _keys(skill, {"name", "version", "description", "steps"})
    _keys(binding, {"label", "phrases"})
    if skill["name"] != name or not re.fullmatch(r"\d+\.\d+\.\d+", _short_text(skill["version"], 32)):
        raise ValueError("invalid skill identity")
    if not isinstance(skill["steps"], list) or not 1 <= len(skill["steps"]) <= 4:
        raise ValueError("expected one to four desktop steps")
    steps = [_step(item) for item in skill["steps"]]
    if len({key for key, _ in steps}) != len(steps):
        raise ValueError("duplicate output key")
    phrases = binding["phrases"]
    if not isinstance(phrases, list) or not 1 <= len(phrases) <= 24:
        raise ValueError("invalid invocation phrases")
    for phrase in phrases:
        if not re.fullmatch(r"[^\W\d_]+(?: [^\W\d_]+)*", _short_text(phrase, 96)):
            raise ValueError("expected literal words for invocation")
    return IslandSkill(name, _short_text(binding["label"], 72), _short_text(skill["description"], 200),
                       tuple(phrases), tuple(intent for _, intent in steps))


@lru_cache(maxsize=1)
def _catalog():
    # Fixed paths relative to the installed worker. A failed add-on must not
    # prevent normal voice capture, chat or single desktop commands.
    skills = []
    seen = set()
    for name in _BUNDLED:
        try:
            import tomllib

            with (_DIRECTORY / name / "skill.toml").open("rb") as source:
                data = source.read(_MAX_BYTES + 1)
            if len(data) > _MAX_BYTES:
                raise ValueError("pipeline exceeds size limit")
            skill = _parse(name, tomllib.loads(data.decode("utf-8")))
            triggers = {phrase.casefold() for phrase in skill.phrases}
            if seen.intersection(triggers) or len(triggers) != len(skill.phrases):
                raise ValueError("duplicate invocation phrase")
            seen.update(triggers)
            skills.append(skill)
        except (ImportError, OSError, ValueError, RecursionError) as exc:
            print(f"Bundled Jarvis skill {name} could not be loaded ({type(exc).__name__}).",
                  file=sys.stderr)
    return tuple(skills)


def available_skills(capabilities, *, user=None):
    """Only advertise pipelines for which every step is supported by the host."""
    if not capabilities:
        return ()
    catalog = _catalog() + (user.skills if user else ())
    return tuple(skill for skill in catalog
                 if all(step.action in capabilities for step in skill.steps))


def skill_intent(text, *, user=None):
    """Match an entire spoken or typed phrase; ordinary conversation passes through."""
    if not isinstance(text, str) or not 0 < len(text) <= 512:
        return None
    phrase = " ".join(text.casefold().split()).rstrip(".!")
    phrase = re.sub(r"^(?:пожалуйста|please),? |,? (?:пожалуйста|please)$", "", phrase, count=1)
    sequence = _sequence_intent(phrase)
    if sequence is not None:
        return sequence
    for skill in _catalog() + (user.skills if user else ()):
        if any(phrase == trigger.casefold() for trigger in skill.phrases):
            return skill
    return None


def _sequence_intent(phrase):
    """Plan only an explicitly ordered sequence made entirely of native requests."""
    if phrase.startswith("сначала "):
        body = phrase[len("сначала "):]
        delimiter = r",? (?:а |и )?(?:затем|потом) "
    elif phrase.startswith("first "):
        body = phrase[len("first "):]
        delimiter = r",? (?:and )?then "
    else:
        return None
    if any(mark in body for mark in ("?", "？", "¿", ";", "!", "«", "»", '"')):
        return None
    parts = re.split(delimiter, body)
    if not 2 <= len(parts) <= 4:
        return None
    steps = tuple(desktop_intent(part) for part in parts)
    if any(step is None for step in steps):
        return None
    return IslandSkill("ordered-commands", phrase, "", (), steps)


class UserSkills:
    """The active Linux user's static local scenes, opened on first use or /skill reload."""

    limit = 16

    def __init__(self, directory):
        self.directory = Path(directory)
        self._skills = None
        self.rejected = 0

    @property
    def skills(self):
        if self._skills is None:
            self.reload()
        return self._skills

    @contextlib.contextmanager
    def _directory(self, *, create=False):
        if create:
            self.directory.mkdir(mode=0o700, exist_ok=True)
        fd = os.open(self.directory, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
        try:
            info = os.fstat(fd)
            if info.st_uid != os.getuid() or info.st_mode & 0o022:
                raise PermissionError("Untrusted skills directory.")
            yield fd
        finally:
            os.close(fd)

    def _scan(self, fd):
        import tomllib

        names = []
        rejected = 0
        with os.scandir(fd) as entries:
            for index, entry in enumerate(entries):
                if index >= 128:
                    raise ValueError("Skills directory is too large.")
                if re.fullmatch(r"[a-z][a-z0-9-]{0,63}\.toml", entry.name):
                    names.append(entry.name)
        seen = {phrase.casefold() for item in _catalog() for phrase in item.phrases}
        skills = []
        for name in sorted(names):
            try:
                with os.fdopen(os.open(name, os.O_RDONLY | os.O_NOFOLLOW | os.O_NONBLOCK,
                                       dir_fd=fd), "rb") as source:
                    info = os.fstat(source.fileno())
                    if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid()
                            or info.st_mode & 0o022 or info.st_size > _MAX_BYTES):
                        raise ValueError("Invalid manifest.")
                    data = source.read(_MAX_BYTES + 1)
                if len(data) > _MAX_BYTES:
                    raise ValueError("Manifest exceeds size limit.")
                skill = _parse(name[:-5], tomllib.loads(data.decode("utf-8")))
                phrases = {phrase.casefold() for phrase in skill.phrases}
                if (len(skills) >= self.limit or skill.name in _BUNDLED or len(phrases) != len(skill.phrases)
                        or seen.intersection(phrases) or any(_reserved_phrase(p) for p in phrases)):
                    raise ValueError("Reserved, duplicate or excess skill.")
                seen.update(phrases)
                skills.append(skill)
            except (OSError, ValueError, RecursionError):
                rejected += 1
        self._skills = tuple(skills)
        self.rejected = rejected

    def reload(self):
        self._skills, self.rejected = (), 0
        try:
            with self._directory() as fd:
                self._scan(fd)
        except FileNotFoundError:
            pass
        except (ImportError, OSError, ValueError):
            self.rejected = 1

    def manage(self, text, *, access_mode, source, russian):
        usage = ("/skill add Время учиться = открой Notion\n/skill list\n/skill remove Время учиться\n/skill reload"
                 if russian else "/skill add Study time = Open Notion\n/skill list\n/skill remove Study time\n/skill reload")
        if source != "text":
            return ("Настраивай свои команды в текстовом поле Jarvis." if russian
                    else "Manage personal commands in the Jarvis text box.")
        parts = text.strip().split(None, 2)
        verb = parts[1].casefold() if len(parts) > 1 else ""
        if len(parts) == 2 and verb in ("list", "reload"):
            self.reload()
            lines = [s.phrases[0] + " → " + ", ".join(step.label for step in s.steps) for s in self.skills]
            if not lines:
                lines.append("Своих команд пока нет." if russian else "No personal commands yet.")
            if self.rejected:
                lines.append((f"Пропущено определений: {self.rejected}." if russian
                              else f"Skipped definitions: {self.rejected}."))
            return "\n".join(lines)
        if len(parts) != 3 or verb not in ("add", "remove"):
            return usage
        if access_mode != "danger-full-access":
            return ("Для изменения своих команд нужен Full computer access." if russian
                    else "Changing personal commands requires Full computer access.")
        argument = parts[2].strip()
        if len(argument) > 512:
            return usage
        try:
            with self._directory(create=verb == "add") as fd:
                fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
                self._scan(fd)
                if verb == "remove":
                    match = next((s for s in self.skills if s.name == argument or
                                  any(p.casefold() == argument.casefold() for p in s.phrases)), None)
                    if not match:
                        return "Команда не найдена." if russian else "Personal command not found."
                    os.unlink(match.name + ".toml", dir_fd=fd)
                    self._skills = None
                    return ("Удалена команда: " if russian else "Removed command: ") + match.label
                phrase, separator, commands = argument.partition("=")
                phrase = " ".join(phrase.split())
                if (not separator or len(phrase) > 72 or
                        not re.fullmatch(r"[^\W\d_]+(?: [^\W\d_]+)*", phrase)):
                    return usage
                if (_reserved_phrase(phrase.casefold()) or skill_intent(phrase, user=self)
                        or len(self.skills) >= self.limit):
                    return ("Фраза занята или достигнут предел в 16 команд." if russian
                            else "Phrase reserved or the 16-command limit has been reached.")
                steps = [desktop_intent(part.strip()) for part in commands.split(";")]
                if not 1 <= len(steps) <= 4 or any(step is None for step in steps):
                    return ("Укажи от 1 до 4 команд открытия страниц или управления музыкой." if russian
                            else "Use one to four page or playback commands separated by semicolons.")
                self._save(fd, phrase, steps)
                self._skills = None
                return ("Запомнил команду: " if russian else "Saved command: ") + phrase
        except FileNotFoundError:
            return "Команда не найдена." if russian else "Personal command not found."
        except (ImportError, OSError, ValueError):
            return ("Не удалось изменить файл команды. Проверь папку skills или повтори попытку." if russian
                    else "Could not change the command file. Check the skills folder or retry.")

    @staticmethod
    def _save(fd, phrase, steps):
        name = "user-" + hashlib.sha256(phrase.casefold().encode()).hexdigest()[:20]
        quoted = json.dumps(phrase, ensure_ascii=False)
        lines = ["[skill]", f'name = "{name}"', 'version = "1.0.0"', f"description = {quoted}"]
        for index, step in enumerate(steps, start=1):
            target = json.dumps({"target": step.target})
            lines.extend(["", "[[skill.steps]]", f'tool_name = "{step.action}"',
                          f"arguments_template = '{target}'", f'output_key = "step{index}"'])
        lines.extend(["", "[dev_island]", f"label = {quoted}", f"phrases = [{quoted}]", ""])
        temporary = "." + uuid.uuid4().hex
        flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL | os.O_NOFOLLOW
        with os.fdopen(os.open(temporary, flags, 0o600, dir_fd=fd), "w", encoding="utf-8") as stream:
            try:
                stream.write("\n".join(lines))
                stream.flush()
                os.fsync(stream.fileno())
                os.link(temporary, name + ".toml", src_dir_fd=fd, dst_dir_fd=fd)
            finally:
                os.unlink(temporary, dir_fd=fd)


def _reserved_phrase(phrase):
    words = set(phrase.split())
    return (bool(words.intersection(("не", "нет", "никогда", "no", "not", "never", "please", "пожалуйста")))
            or phrase in ("что ты умеешь", "какие команды ты знаешь", "what can you do", "list commands")
            or note_intent(phrase) is not None or reminder_intent(phrase) is not None
            or calculator_reply(phrase) is not None
            or _sequence_intent(phrase) is not None
            or desktop_intent(phrase, allow_speech_aliases=True) is not None)
