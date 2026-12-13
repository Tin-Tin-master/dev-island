"""Bounded second opinion for short, wake-authorized Russian microphone commands."""
import json
import re

from desktop_actions import desktop_intent
from island_calculator import calculator_reply
from island_skills import skill_intent
from speech_endpoint import SAMPLE_RATE


MAX_COMMAND_PCM = 6 * SAMPLE_RATE * 2
_HELP = ("какие команды ты знаешь", "что ты умеешь")
# Vosk's grammar is a vocabulary hint, not a reliable detector of intent. A
# restricted decoder can discard surrounding speech, even with [unk] enabled.
_CONTEXT = (
    "[unk]", "не", "не открывай", "не включай", "не запускай", "расскажи", "как",
    "объясни", "не надо", "давай поговорим", "вчера я", "кто", "зачем", "когда",
    "не надо открывать", "открой телеграм", "открывай телеграм", "запусти телеграм",
    "открой ютуб", "открой музыку", "открой терминал", "открой главное меню",
    "открой ярлыки", "рабочий режим", "включи рабочий режим", "запусти рабочий режим",
    "музыкальный режим", "включи музыкальный режим", "запусти музыкальный режим",
    *_HELP, "пауза", "продолжи музыку", "следующий трек", "предыдущий трек",
    "сколько будет", "посчитай", "вычисли", "ноль", "один два три четыре пять шесть семь восемь девять десять",
    "минус", "плюс", "умножить на", "разделить на",
)


def _read_words(recognizer, pcm, threshold):
    recognizer.SetWords(True)
    recognizer.AcceptWaveform(pcm)
    result = json.loads(recognizer.FinalResult())
    words = result.get("result") or ()
    if not words or len(words) > 14:
        return ""
    # Reject unmatched words, discarded tokens and low-confidence evidence.
    if any(not (threshold <= word["conf"] <= 1) for word in words):
        return ""
    text = result.get("text", "")
    if "[unk]" in text or " ".join(word["word"] for word in words) != text:
        return ""
    return text


def _comparable(text):
    # The Russian lexicon contains both spellings of the same app name and
    # can choose a different adjective ending before the identical noun.
    text = re.sub(r"\bтелеграмм\b", "телеграм", text)
    text = re.sub(r"\bрабочие (?=режим\b)", "рабочий ", text)
    return re.sub(r"\bмузыкальные (?=режим\b)", "музыкальный ", text)


def command_transcript(model, pcm, wake_word, *, recognizer_factory=None):
    """Return an actual constrained transcript only with full free-text agreement."""
    if not model or not pcm or len(pcm) > MAX_COMMAND_PCM:
        return ""
    try:
        if recognizer_factory is None:
            from vosk import KaldiRecognizer as recognizer_factory
        grammar = json.dumps((*_CONTEXT, wake_word), ensure_ascii=False)
        suggested = _read_words(recognizer_factory(model, SAMPLE_RATE, grammar), pcm, .84)
        prompt = suggested.removeprefix(wake_word + " ")
        if not (prompt and (desktop_intent(prompt) or skill_intent(prompt) or
                            prompt in _HELP or calculator_reply(prompt) is not None)):
            return ""
        heard = _read_words(recognizer_factory(model, SAMPLE_RATE), pcm, .5)
        return suggested if _comparable(suggested) == _comparable(heard) else ""
    except Exception:
        # Vosk's Python binding raises plain Exception for native decode and
        # model failures. Preserve the original audio for Whisper in that case.
        return ""
