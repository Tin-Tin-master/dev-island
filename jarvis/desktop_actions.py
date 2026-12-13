"""Small exact desktop intents and an acknowledged, bounded host transport."""
import asyncio
from dataclasses import dataclass
import re
import uuid

ACTIONS = frozenset(("open_section", "media_control"))
TIMEOUT_SECONDS = 12


@dataclass(frozen=True)
class DesktopIntent:
    action: str
    target: str
    label: str
    speech_alias: bool = False


_SECTIONS = {
    "telegram": ("Telegram", ("telegram", "телеграм", "телеграмм", "телегу", "телеграм десктоп", "telegram desktop")),
    "youtube": ("YouTube", ("youtube", "ютуб", "ютюб", "ютьюб")),
    "notion": ("Notion", ("notion", "ноушен", "ноушн")),
    "music": ("Музыка", ("music", "музыку", "музыка", "spotify", "спотифай")),
    "terminal": ("Терминал", ("terminal", "терминал")),
    "home": ("Главное меню", ("home", "main menu", "главное меню", "главную страницу")),
    "shortcuts": ("Ярлыки", ("shortcuts", "ярлыки", "шорткаты")),
}
_OPEN = r"(?:открой|открывай|откройте|открывайте|запусти|запускай|запустите|open|launch|start)"
_MEDIA = {
    "pause": ("Пауза", r"(?:пауза|поставь (?:музыку )?на паузу|останови музыку|pause(?: music)?)"),
    "play": ("Воспроизведение", r"(?:продолжи(?: музыку)?|включи музыку|play(?: music)?|resume(?: music)?)"),
    "next": ("Следующий трек", r"(?:следующий трек|следующая песня|next(?: track)?)"),
    "previous": ("Предыдущий трек", r"(?:предыдущий трек|предыдущая песня|previous(?: track)?)"),
}


def desktop_intent(text, *, allow_speech_aliases=False):
    """No fuzzy matches, negation rewriting, shell text or multi-step parsing."""
    if not isinstance(text, str) or not 0 < len(text) <= 512:
        return None
    question = any(mark in text for mark in ("?", "？", "¿"))
    text = " ".join(text.casefold().strip().split()).rstrip(".!?")
    speech_alias_text = text
    text = re.sub(r"^(?:please|пожалуйста),? ", "", text)
    # Only unambiguous requests addressed directly to the assistant. Keep
    # descriptive questions ("how do I open …?") on the conversation path.
    text = re.sub(r"^(?:можешь|можете) (?:пожалуйста,? )?(?:открыть|запустить) ", "открой ", text)
    text = re.sub(r"^(?:can|could|would) you (?:please )?(open|launch|start) ", r"\1 ", text)
    text = re.sub(r"^(" + _OPEN + r"),? (?:пожалуйста|please),? ", r"\1 ", text)
    text = re.sub(r",? (?:please|пожалуйста)$", "", text)
    for target, (label, aliases) in _SECTIONS.items():
        names = "|".join(re.escape(alias) for alias in aliases)
        if re.fullmatch(_OPEN + r",? (?:" + names + r")", text):
            return DesktopIntent("open_section", target, label)
        # These two observed Russian ASR outputs are allowed only in an
        # authorized microphone turn and only for non-destructive navigation.
        # They are not general correction rules or typed imperative aliases.
        if (allow_speech_aliases and not question
                and re.fullmatch(r"(?:открывает|открои),? (?:" + names + r")", speech_alias_text)):
            return DesktopIntent("open_section", target, label, speech_alias=True)
    for target, (label, pattern) in _MEDIA.items():
        if re.fullmatch(pattern, text):
            return DesktopIntent("media_control", target, label)
    return None


class DesktopActionError(Exception):
    pass


class DesktopActionCancelled(DesktopActionError):
    pass


class DesktopActions:
    def __init__(self, emit):
        self.emit = emit
        self.capabilities = frozenset()
        self.pending = None
        self.epoch = 0
        self.sequence = 0

    def configure(self, actions):
        if (not isinstance(actions, list) or len(actions) > len(ACTIONS)
                or any(not isinstance(action, str) or action not in ACTIONS for action in actions)
                or len(set(actions)) != len(actions)):
            raise ValueError("Invalid desktop capabilities.")
        selected = frozenset(actions)
        if selected != self.capabilities:
            self.cancel()
            self.capabilities = selected

    def cancel(self):
        self.epoch += 1
        if self.pending and not self.pending[1].done():
            self.pending[1].set_exception(DesktopActionCancelled("Desktop action waiting was cancelled."))

    def receive(self, value):
        pending = self.pending
        if not pending or value.get("requestId") != pending[0] or pending[2] != self.epoch:
            return False
        if pending[1].done():
            return False
        if (type(value.get("ok")) is not bool or value.get("state") not in ("requested", "completed")
                or not isinstance(value.get("message", ""), str)
                or len(value.get("message", "")) > 512 or "\x00" in value.get("message", "")):
            pending[1].set_exception(DesktopActionError("The desktop returned an invalid action receipt."))
            return False
        pending[1].set_result({"ok": value["ok"], "state": value["state"],
                               "message": value.get("message", "")})
        return True

    async def execute(self, intent):
        if self.pending:
            raise DesktopActionError("Another desktop action is awaiting confirmation.")
        request_id = str(uuid.uuid4())
        future = asyncio.get_running_loop().create_future()
        pending = self.pending = (request_id, future, self.epoch)
        try:
            self.sequence += 1
            self.emit("desktop_action", requestId=request_id, sequence=self.sequence,
                      action=intent.action, target=intent.target)
            try:
                result = await asyncio.wait_for(future, TIMEOUT_SECONDS)
                if pending[2] != self.epoch:
                    raise DesktopActionCancelled("Desktop action waiting was cancelled.")
                return result
            except asyncio.TimeoutError:
                raise DesktopActionError("The desktop did not confirm the action. It may already have happened; it was not repeated.") from None
        finally:
            if self.pending is pending:
                self.pending = None
            if not future.done():
                future.cancel()
            elif not future.cancelled():
                future.exception()
