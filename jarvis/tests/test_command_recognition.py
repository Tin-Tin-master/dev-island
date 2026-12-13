import asyncio
import json
import threading
import unittest
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch

from command_recognition import MAX_COMMAND_PCM, command_transcript
from multilingual_voice import WhisperMicrophone, _Request


class StubRecognizer:
    def __init__(self, text, confidence):
        self.text = text
        self.confidence = confidence

    def SetWords(self, enabled):
        assert enabled is True

    def AcceptWaveform(self, pcm):
        assert pcm

    def FinalResult(self):
        return json.dumps({"text": self.text, "result": [
            {"word": word, "conf": self.confidence} for word in self.text.split()]})


class CommandRecognitionTests(unittest.TestCase):
    def decode(self, constrained, free, *, first_conf=1., second_conf=1.):
        self.calls = []
        def create(_model, _sample_rate, *grammar):
            self.calls.append(bool(grammar))
            if grammar:
                self.assertIn("[unk]", json.loads(grammar[0]))
                return StubRecognizer(constrained, first_conf)
            return StubRecognizer(free, second_conf)
        return command_transcript(object(), b"pcm", "джарвис", recognizer_factory=create)

    def test_whole_utterance_must_agree_before_navigation_or_local_scene(self):
        for extra in ("не открывай телеграм", "я вчера открыл телеграм",
                      "открывай телеграм и найди сообщения", "когда открывай телеграм"):
            self.assertEqual(self.decode("открывай телеграм", extra), "")
        for phrase in ("кто придумал музыкальный режим", "кричим музыкальный режим"):
            self.assertEqual(self.decode("включи музыкальный режим", phrase), "")
        self.assertEqual(self.decode("открывай телеграм", "открывай телеграмм"), "открывай телеграм")
        self.assertEqual(self.decode("джарвис открывай телеграм", "открывай телеграм"), "")
        self.assertEqual(self.decode("открывай телеграм", "открывай телеграм", second_conf=.49), "")
        self.assertEqual(self.decode("открывай телеграм", "открывай телеграм", first_conf=.82), "")

    def test_context_alone_never_invokes_a_command(self):
        for text in ("не включай музыкальный режим", "[unk] открой телеграм",
                     "раскажи как работает", "поговорим", "ты умеешь"):
            self.assertEqual(self.decode(text, text), "")
            self.assertEqual(self.calls, [True])
        self.assertEqual(self.decode("сколько будет семь умножить на восемь",
                                     "сколько будет семь умножить на девять"), "")
        self.assertEqual(self.decode("какие команды ты знаешь", "какие команды ты знаешь"),
                         "какие команды ты знаешь")

    def test_long_utterances_and_no_loaded_model_never_construct_decoders(self):
        def reject(*_args):
            self.fail("unexpected decoder")
        self.assertEqual(command_transcript(None, b"pcm", "джарвис", recognizer_factory=reject), "")
        self.assertEqual(command_transcript(object(), bytes(MAX_COMMAND_PCM+2), "джарвис", recognizer_factory=reject), "")

    def test_unsupported_model_and_malformed_confidence_retain_whisper(self):
        def unavailable(*_args):
            raise RuntimeError("dynamic grammar unavailable")
        self.assertEqual(command_transcript(object(), b"pcm", "джарвис", recognizer_factory=unavailable), "")
        self.assertEqual(self.decode("включи рабочий режим", "включи рабочий режим", first_conf=float("nan")), "")


class CommandCaptureTests(unittest.IsolatedAsyncioTestCase):
    async def test_custom_wake_model_keeps_whisper_for_the_entire_request(self):
        for mode in ({"language": "ru", "voskModelPath": "/custom/wake"},
                     {"language": "default"}):
            with self.subTest(mode=mode):
                prompts = []
                mic = WhisperMicrophone(mode, lambda *args, **data: None,
                                        lambda *args: prompts.append(args))
                mic.model = object()
                req = _Request(SimpleNamespace(pcm=b"pcm"), mic._epoch, False, mic._arm_revision, 1)
                with patch.object(mic.decoder, "decode_pcm", new_callable=AsyncMock,
                                  return_value="открывай телеграм") as whisper, \
                     patch("multilingual_voice.command_transcript") as command:
                    await mic._decode_request(req)
                whisper.assert_awaited_once_with(b"pcm")
                command.assert_not_called()
                self.assertEqual(prompts, [("открывай телеграм", "microphone", None)])

    async def test_rearm_cancels_owned_native_check_and_drops_its_late_result(self):
        entered, release = threading.Event(), threading.Event()
        def delayed(*_args):
            entered.set()
            release.wait(2)
            return "открой телеграм"
        prompts = []
        mic = WhisperMicrophone({"language": "ru"}, lambda *args, **data: None,
                                lambda *args: prompts.append(args))
        mic.model = object()
        req = _Request(SimpleNamespace(pcm=b"pcm"), mic._epoch, False, mic._arm_revision, 1)
        with patch("multilingual_voice.command_transcript", delayed):
            mic._decode_active = asyncio.create_task(mic._decode_request(req))
            try:
                self.assertTrue(await asyncio.to_thread(entered.wait, 1))
                mic.arm_utterance()
                await asyncio.sleep(0)
                self.assertFalse(mic._decode_active.done())
            finally:
                release.set()
            with self.assertRaises(asyncio.CancelledError):
                await mic._decode_active
        self.assertEqual(prompts, [])
