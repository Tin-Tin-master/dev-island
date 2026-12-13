"""Decoder endpoint ordering and bounded utterance admission; no audio device."""
import asyncio
import json
import os
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, patch

from voice import Microphone, WakeRecognizer


class UtteranceAdmissionTests(unittest.TestCase):
    def test_speech_started_before_the_deadline_can_finish_after_it_once(self):
        wake = WakeRecognizer()
        wake.arm(now=100)
        self.assertEqual(wake.consume("открой Firefox", now=121, started_at=119),
                         (False, "открой Firefox"))
        self.assertEqual(wake.consume("ещё одна команда", now=122, started_at=119),
                         (False, ""))

    def test_late_or_prearmed_speech_does_not_extend_the_admission_window(self):
        for onset in (99, 120.01, float("nan"), float("inf"), "119", True):
            with self.subTest(onset=onset):
                wake = WakeRecognizer()
                wake.arm(now=100)
                self.assertEqual(wake.consume("открой Firefox", now=121, started_at=onset),
                                 (False, ""))

    def test_an_unfinished_utterance_cannot_hold_capture_forever(self):
        wake = WakeRecognizer()
        wake.arm(now=100)
        self.assertEqual(wake.consume("открой Firefox", now=151, started_at=119),
                         (False, ""))
        self.assertEqual(wake.armed_until, 0)

    def test_a_future_onset_and_audio_from_before_talk_are_rejected_even_before_expiry(self):
        for onset in (99, 112):
            with self.subTest(onset=onset):
                wake = WakeRecognizer()
                wake.arm(now=100)
                self.assertEqual(wake.consume("открой Firefox", now=110, started_at=onset),
                                 (False, ""))


class LegacyEndpointTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.addCleanup(self.directory.cleanup)
        self.events, self.prompts, self.decoders = [], [], []
        self.listening = asyncio.Event()
        self.clock = 100.0
        self.mode = "early-wake"
        self.playing = False
        self.process = SimpleNamespace(stdout=asyncio.StreamReader(), returncode=None)
        self.microphone = Microphone({"language": "ru", "voskModelPath": self.directory.name},
                                     self._emit, lambda *args: self.prompts.append(args),
                                     lambda: self.playing)
        self.microphone._get_model = AsyncMock(return_value=object())
        parent = self

        class Decoder:
            def __init__(decoder, _model, _rate, *grammar):
                decoder.grammar = bool(grammar)
                decoder.text = ""
                decoder.seen = []
                decoder.resets = 0
                parent.decoders.append(decoder)

            def AcceptWaveform(decoder, data):
                decoder.seen.append(data)
                if decoder.grammar:
                    decoder.text = "джарвис" if data == b"named-command" else ""
                    return data == b"named-command"
                if data == b"named-command":
                    decoder.text = ("открой Firefox" if parent.mode == "same-frame"
                                    else "джарвис открой Firefox")
                    return parent.mode == "same-frame"
                if data == b"command-start":
                    decoder.text = "открой Firefox"
                    return False
                if data == b"background":
                    decoder.text = "разговор без обращения"
                return True

            def Result(decoder):
                text, decoder.text = decoder.text, ""
                return json.dumps({"text": text})

            def PartialResult(decoder):
                return json.dumps({"partial": decoder.text})

            def Reset(decoder):
                decoder.text = ""
                decoder.resets += 1

        vosk = SimpleNamespace(SetLogLevel=lambda _level: None, KaldiRecognizer=Decoder)
        for active in (
                patch.dict("sys.modules", {"vosk": vosk}),
                patch("voice.shutil.which", side_effect=lambda name: "/fake/pw-record" if name == "pw-record" else None),
                patch("voice.asyncio.create_subprocess_exec", AsyncMock(return_value=self.process)),
                patch("voice.terminate", AsyncMock(side_effect=self._terminate)),
                patch("voice.time", SimpleNamespace(monotonic=lambda: self.clock))):
            active.start()
            self.addCleanup(active.stop)
        self.addAsyncCleanup(self.microphone.stop)

    def _emit(self, event, **fields):
        self.events.append({"event": event, **fields})
        if fields.get("state") == "listening":
            self.listening.set()

    async def _terminate(self, process):
        process.returncode = 0

    async def _start(self):
        await self.microphone.start()
        await asyncio.wait_for(self.listening.wait(), 2)

    async def _feed(self, data):
        before = len(self.decoders[0].seen)
        resets = self.decoders[0].resets
        self.process.stdout.feed_data(data)
        async def observed():
            while (self.decoders[0].resets == resets if self.playing
                   else len(self.decoders[0].seen) == before):
                await asyncio.sleep(0)
        await asyncio.wait_for(observed(), 2)

    async def test_earlier_grammar_endpoint_preserves_the_whole_pending_command(self):
        await self._start()
        await self._feed(b"named-command")
        self.assertEqual(self.prompts, [])
        await self._feed(b"silence")
        self.assertEqual(self.prompts, [("открой Firefox", "microphone", None)])
        self.assertEqual(self.decoders[0].resets, 0)
        self.assertEqual(sum(event["event"] == "wake" for event in self.events), 1)
        await self._feed(b"silence")
        self.assertEqual(len(self.prompts), 1)

    async def test_same_frame_wake_authorizes_a_full_result_that_missed_the_name(self):
        self.mode = "same-frame"
        await self._start()
        await self._feed(b"named-command")
        self.assertEqual(self.prompts, [("открой Firefox", "microphone", None)])
        self.assertEqual(sum(event["event"] == "wake" for event in self.events), 1)
        await self._feed(b"silence")
        self.assertEqual(len(self.prompts), 1)

    async def test_partial_onset_allows_one_talk_result_after_the_window_closes(self):
        await self._start()
        self.microphone.arm_utterance()
        self.clock = 119
        await self._feed(b"command-start")
        self.clock = 121
        self.assertTrue(self.microphone.utterance_in_progress)
        await self._feed(b"silence")
        self.assertEqual(self.prompts, [("открой Firefox", "microphone", None)])
        self.assertFalse(self.microphone.utterance_in_progress)

    async def test_late_partial_does_not_revive_an_expired_talk_window(self):
        await self._start()
        self.microphone.arm_utterance()
        self.clock = 121
        await self._feed(b"command-start")
        self.assertFalse(self.microphone.utterance_in_progress)
        await self._feed(b"silence")
        self.assertEqual(self.prompts, [])

    async def test_background_and_own_tts_do_not_become_commands_or_extend_capture(self):
        await self._start()
        await self._feed(b"background")
        self.assertEqual(self.prompts, [])
        self.microphone.arm_utterance()
        await self._feed(b"command-start")
        self.assertTrue(self.microphone.utterance_in_progress)
        self.playing = True
        await self._feed(b"named-command")
        self.assertEqual(self.microphone.wake.armed_until, 0)
        self.assertFalse(self.microphone.utterance_in_progress)
        self.playing = False
        await self._feed(b"silence")
        self.assertEqual(self.prompts, [])


class ActualLegacyEndpointTests(unittest.IsolatedAsyncioTestCase):
    async def test_actual_russian_same_utterance_wake_keeps_the_complete_command(self):
        """Real configured Vosk, pinned synthetic PCM, no device or service."""
        model = os.environ.get("JARVIS_TEST_VOSK_RU_MODEL", "")
        if not model:
            self.skipTest("The packaged Russian Vosk model is needed for the real endpoint regression.")
        self.assertTrue(Path(model).is_dir(), "A configured actual-decoder regression must have its model.")
        fixture = Path(__file__).with_name("fixtures") / "jarvis-open-browser-ru.pcm"
        pcm = fixture.read_bytes() + bytes(96000)
        events, prompts = [], []
        listening = asyncio.Event()
        process = SimpleNamespace(stdout=asyncio.StreamReader(), returncode=None)

        def emit(event, **fields):
            events.append({"event": event, **fields})
            if fields.get("state") == "listening":
                listening.set()

        async def terminate(child):
            child.returncode = 0

        microphone = Microphone({"language": "ru", "voskModelPath": model},
                                emit, lambda *args: prompts.append(args))
        with patch("voice.shutil.which", side_effect=lambda name: "/fake/pw-record" if name == "pw-record" else None), \
                patch("voice.asyncio.create_subprocess_exec", AsyncMock(return_value=process)), \
                patch("voice.terminate", terminate):
            try:
                await microphone.start()
                await asyncio.wait_for(listening.wait(), 20)
                for offset in range(0, len(pcm), 4000):
                    process.stdout.feed_data(pcm[offset:offset + 4000])
                    await asyncio.sleep(0)
                process.stdout.feed_eof()
                await asyncio.wait_for(microphone.task, 20)
            finally:
                await microphone.stop()
        self.assertEqual(prompts, [("открой браузер", "microphone", None)])
        self.assertEqual(sum(event["event"] == "wake" for event in events), 1)
        self.assertIsNone(microphone.process)


if __name__ == "__main__":
    unittest.main()
