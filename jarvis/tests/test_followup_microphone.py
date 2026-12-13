"""One-shot follow-up capture with synthetic PCM boundaries, never a device."""
import asyncio
import json
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, patch

from voice import Microphone, WakeRecognizer


class FollowupWindowTests(unittest.TestCase):
    def test_explicit_window_accepts_one_nonempty_utterance_then_requires_wake(self):
        wake = WakeRecognizer()
        self.assertEqual(wake.consume("background", now=0), (False, ""))
        self.assertEqual(wake.arm(now=100), 120)
        self.assertEqual(wake.consume("   ", now=101), (False, ""))
        self.assertEqual(wake.consume("открой заметки", now=102), (False, "открой заметки"))
        self.assertEqual(wake.consume("background again", now=103), (False, ""))
        self.assertEqual(wake.armed_until, 0)

    def test_window_is_bounded_expires_and_does_not_change_named_wake(self):
        wake = WakeRecognizer()
        self.assertEqual(wake.arm(600, now=10), 30)
        self.assertEqual(wake.consume("too late", now=30.01), (False, ""))
        self.assertEqual(wake.armed_until, 0)
        self.assertEqual(wake.consume("Джарвис", now=40), (True, ""))
        self.assertEqual(wake.armed_until, 52)
        self.assertEqual(wake.consume("теперь открой заметки", now=41),
                         (False, "теперь открой заметки"))

    def test_invalid_window_clears_previous_arm_instead_of_listening_indefinitely(self):
        wake = WakeRecognizer()
        for value in (True, False, None, "20", 0, -1, float("inf"), float("nan")):
            with self.subTest(value=value):
                wake.arm(now=100)
                with self.assertRaises(ValueError):
                    wake.arm(value, now=101)
                self.assertEqual(wake.armed_until, 0)


class FollowupMicrophoneTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.events = []
        self.prompts = []
        self.listening = asyncio.Event()
        self.playing = False
        self.decoders = []
        self.process = SimpleNamespace(stdout=asyncio.StreamReader(), returncode=None)
        self.spawn = AsyncMock(return_value=self.process)
        self.terminated = AsyncMock(side_effect=self._terminate)
        self.microphone = Microphone({"language": "ru", "voskModelPath": self.temp.name},
                                     self._emit, lambda *args: self.prompts.append(args),
                                     lambda: self.playing)
        self.microphone._get_model = AsyncMock(return_value=object())
        parent = self

        class Decoder:
            def __init__(decoder, _model, _rate, *grammar):
                decoder.grammar = grammar
                decoder.reset_count = 0
                decoder.seen = []
                decoder.last = b""
                decoder.partial = ""
                parent.decoders.append(decoder)

            def AcceptWaveform(decoder, data):
                decoder.last = data
                decoder.seen.append(data)
                if data == b"fragment":
                    decoder.partial = "stale microphone fragment "
                    return False
                return True

            def Result(decoder):
                text = "" if decoder.grammar else {
                    b"before": "background before",
                    b"request": "открой заметки",
                    b"next": "background after",
                    b"own-speech": "джарвис открой браузер",
                    b"after-speech": "background after speaking",
                }.get(decoder.last, "")
                return json.dumps({"text": decoder.partial + text if text else text})

            def Reset(decoder):
                decoder.reset_count += 1
                decoder.last = b""
                decoder.partial = ""

        self.vosk = SimpleNamespace(SetLogLevel=lambda _level: None, KaldiRecognizer=Decoder)
        self.patches = [
            patch.dict("sys.modules", {"vosk": self.vosk}),
            patch("voice.shutil.which", side_effect=lambda name: "/fake/pw-record" if name == "pw-record" else None),
            patch("voice.asyncio.create_subprocess_exec", self.spawn),
            patch("voice.terminate", self.terminated),
        ]
        for active in self.patches:
            active.start()
            self.addCleanup(active.stop)
        self.addAsyncCleanup(self.microphone.stop)

    def _emit(self, event, **fields):
        self.events.append({"event": event, **fields})
        if fields.get("state") == "listening":
            self.listening.set()

    async def _terminate(self, process):
        process.returncode = 0

    async def _capture(self):
        await self.microphone.start()
        await asyncio.wait_for(self.listening.wait(), 2)

    async def _feed(self, data, *, ignored=False):
        before = len(self.decoders[0].seen)
        resets = self.decoders[0].reset_count
        self.process.stdout.feed_data(data)
        async def observed():
            while (self.decoders[0].reset_count == resets if ignored
                   else len(self.decoders[0].seen) == before):
                await asyncio.sleep(0)
        await asyncio.wait_for(observed(), 2)

    async def test_arming_a_stopped_microphone_never_starts_capture_or_loads_a_model(self):
        with patch("voice.time.monotonic", return_value=100):
            self.assertEqual(self.microphone.arm_utterance(), 120)
        self.spawn.assert_not_awaited()
        self.microphone._get_model.assert_not_awaited()
        self.assertIsNone(self.microphone.task)
        self.assertIsNone(self.microphone.process)
        await self.microphone.stop()
        self.assertEqual(self.microphone.wake.armed_until, 0)

    async def test_talk_resets_current_decoders_and_accepts_exactly_one_followup(self):
        await self._capture()
        await self._feed(b"fragment")
        self.assertEqual(self.prompts, [])
        self.microphone.arm_utterance()
        self.assertTrue(all(decoder.reset_count == 1 for decoder in self.decoders))
        await self.microphone.start()
        self.assertEqual(self.spawn.await_count, 1)
        self.microphone.arm_utterance()
        self.assertTrue(all(decoder.reset_count == 2 for decoder in self.decoders))
        await self._feed(b"request")
        self.assertEqual(self.prompts, [("открой заметки", "microphone", None)])
        await self._feed(b"next")
        self.assertEqual(len(self.prompts), 1)
        self.assertFalse(any(event["event"] == "wake" for event in self.events))
        await self.microphone.stop()
        self.assertIsNone(self.microphone.process)
        self.assertIsNone(self.microphone.task)
        self.assertEqual(self.microphone._active_decoders, ())

    async def test_own_tts_is_still_discarded_and_cannot_leave_an_armed_followup(self):
        await self._capture()
        self.microphone.arm_utterance()
        self.playing = True
        await self._feed(b"own-speech", ignored=True)
        self.assertEqual(self.microphone.wake.armed_until, 0)
        self.assertEqual(self.prompts, [])
        self.assertTrue(all(decoder.reset_count >= 2 for decoder in self.decoders))
        self.playing = False
        await self._feed(b"after-speech")
        self.assertEqual(self.prompts, [])
        self.assertFalse(any(event["event"] == "wake" for event in self.events))


if __name__ == "__main__":
    unittest.main()
