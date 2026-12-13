"""Deterministic microphone endpoints, authorization and owned CLI regressions."""
import asyncio
import json
import os
from pathlib import Path
import stat
import sys
import tempfile
import threading
import time
import unittest
from unittest.mock import patch

from multilingual_voice import WhisperMicrophone
from process_tools import capture
from speech_endpoint import FRAME_BYTES, FRAME_SECONDS, SpeechEndpoint, SileroVad
from whisper_decode import MAXIMUM_PCM, WhisperDecoder

SILENCE = b"\x00\x00" * 512
SPEECH = b"\x01\x00" * 512
WAKE = b"\x02\x00" * 512


class EndpointTests(unittest.TestCase):
    def feed(self, endpoint, frame, probability, count, start=100):
        segments = []
        for index in range(count):
            result = endpoint.feed(frame, probability, start + index * FRAME_SECONDS)
            if result:
                segments.append(result)
        return segments

    def test_silence_and_short_noise_never_become_utterances(self):
        endpoint = SpeechEndpoint()
        self.assertEqual(self.feed(endpoint, SILENCE, .01, 1000), [])
        self.feed(endpoint, SPEECH, .9, 4)
        self.assertEqual(self.feed(endpoint, SILENCE, .01, 30), [])
        self.assertLessEqual(endpoint.buffered_bytes, 7 * FRAME_BYTES)

    def test_four_hundred_ms_pause_keeps_one_complete_utterance(self):
        endpoint = SpeechEndpoint()
        self.feed(endpoint, SILENCE, .01, 7)
        self.feed(endpoint, SPEECH, .9, 10, 101)
        self.assertEqual(self.feed(endpoint, SILENCE, .01, 13, 102), [])
        self.feed(endpoint, SPEECH, .4, 10, 103)
        self.assertEqual(self.feed(endpoint, SILENCE, .01, 24, 104), [])
        result = self.feed(endpoint, SILENCE, .01, 1, 105)
        self.assertEqual(len(result), 1)
        self.assertEqual(result[0].voiced_ms, 640)
        self.assertIn(SPEECH * 10 + SILENCE * 13 + SPEECH * 10, result[0].pcm)
        self.assertFalse(endpoint.active)

    def test_onset_hysteresis_requires_strong_start(self):
        endpoint = SpeechEndpoint()
        self.assertEqual(self.feed(endpoint, SPEECH, .5, 20), [])
        self.assertFalse(endpoint.active)
        self.feed(endpoint, SPEECH, .7, 1)
        self.feed(endpoint, SPEECH, .4, 4)
        result = self.feed(endpoint, SILENCE, .1, 25)
        self.assertEqual(len(result), 1)
        self.assertEqual(result[0].voiced_ms, 160)

    def test_twenty_second_limit_bounds_memory(self):
        endpoint = SpeechEndpoint()
        self.feed(endpoint, SILENCE, .0, 7)
        result = self.feed(endpoint, SPEECH, .9, 618)
        self.assertEqual(len(result), 1)
        self.assertEqual(result[0].reason, "maximum")
        self.assertLessEqual(len(result[0].pcm), 16000 * 2 * 20)
        self.assertLessEqual(endpoint.buffered_bytes, 7 * FRAME_BYTES)

    def test_pause_configuration_and_nonfinite_scores_are_rejected(self):
        for value in (499, 2001, float("nan"), True):
            with self.assertRaises(ValueError):
                SpeechEndpoint(value)
        with self.assertRaises(ValueError):
            SpeechEndpoint().feed(SPEECH, float("nan"), 100)

    def test_five_hundred_ms_lower_boundary_is_a_real_endpoint(self):
        endpoint = SpeechEndpoint(500)
        self.feed(endpoint, SPEECH, .9, 5)
        self.assertEqual(self.feed(endpoint, SILENCE, .0, 15), [])
        self.assertEqual(len(self.feed(endpoint, SILENCE, .0, 1)), 1)


class FakeVad:
    def __init__(self, path=""):
        self.resets = 0
    def reset(self):
        self.resets += 1
    def probability(self, frame):
        return .9 if frame[0] else .0


class FakeWake:
    def __init__(self):
        self.seen = False
        self.frames = []
    def AcceptWaveform(self, frame):
        self.frames.append(frame)
        self.seen |= frame[0] == 2
        return False
    def PartialResult(self):
        return json.dumps({"partial": "джарвис" if self.seen else ""})
    def FinalResult(self):
        return json.dumps({"text": "джарвис" if self.seen else ""})
    def Reset(self):
        self.seen = False


class FakeDecoder:
    def __init__(self, texts):
        self.texts = iter(texts)
        self.pcms = []
        self.started = asyncio.Event()
        self.release = None
        self.ignore_cancellation = False
    async def decode_pcm(self, pcm):
        self.pcms.append(pcm)
        self.started.set()
        if self.release:
            try:
                await self.release.wait()
            except asyncio.CancelledError:
                if not self.ignore_cancellation:
                    raise
                await self.release.wait()
        return next(self.texts)
    async def transcribe_file(self, path):
        return "Открой YouTube Music"


class MicrophoneTests(unittest.IsolatedAsyncioTestCase):
    async def test_stop_joins_natural_recorder_eof_without_recancelling_decoder_cleanup(self):
        with tempfile.TemporaryDirectory() as directory:
            script = Path(directory) / "recorder.py"
            script.write_text("import sys,time\n"
                              "sys.stdout.buffer.write((b'\\x01\\x00'*512)*8+bytes(1024*25));sys.stdout.buffer.flush()\n"
                              "time.sleep(.1)\n")
            class CleaningDecoder:
                def __init__(self):
                    self.cleanup_started, self.release = asyncio.Event(), asyncio.Event()
                    self.completed = False
                async def decode_pcm(self, _pcm):
                    try:
                        await asyncio.Event().wait()
                    finally:
                        self.cleanup_started.set()
                        await self.release.wait()
                        self.completed = True
            decoder = CleaningDecoder()
            prompts = []
            microphone = WhisperMicrophone({}, lambda *_args, **_fields: None,
                                          lambda *args: prompts.append(args), decoder=decoder,
                                          vad_factory=FakeVad, wake_factory=FakeWake)
            microphone._recorder_args = lambda: [sys.executable, str(script)]
            try:
                microphone.arm_utterance()
                await microphone.start()
                await asyncio.wait_for(decoder.cleanup_started.wait(), 3)
                self.assertTrue(microphone._closing)
                self.assertEqual(microphone.task.cancelling(), 0)
                stopping = asyncio.create_task(microphone.stop())
                await asyncio.sleep(0)
                self.assertEqual(microphone.task.cancelling(), 0)
                decoder.release.set()
                await asyncio.wait_for(stopping, 3)
                self.assertTrue(decoder.completed)
                self.assertEqual(prompts, [])
            finally:
                decoder.release.set()
                await microphone.stop()

    async def test_stop_during_model_startup_releases_readiness_without_late_capture(self):
        entered, release = threading.Event(), threading.Event()
        def load_vad(_path):
            entered.set()
            release.wait(2)
            return FakeVad()
        microphone = WhisperMicrophone({}, lambda *_args, **_fields: None,
                                      lambda *_args: self.fail("Cancelled startup submitted speech"),
                                      vad_factory=load_vad, wake_factory=FakeWake)
        microphone._recorder_args = lambda: ["must-never-start"]
        try:
            await microphone.start()
            self.assertTrue(await asyncio.to_thread(entered.wait, 1))
            waiting = asyncio.create_task(microphone.wait_ready())
            await microphone.stop()
            self.assertFalse(await asyncio.wait_for(waiting, 1))
            release.set()
            await asyncio.sleep(.01)
            self.assertIsNone(microphone.process)
            self.assertIsNone(microphone.task)
        finally:
            release.set()
            await microphone.stop()

    async def test_owned_recorder_repeated_start_and_stop_fence_pending_decode(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            ready_file, count_file = root / "release", root / "starts"
            script = root / "recorder.py"
            script.write_text(
                "import pathlib,sys,time\n"
                "with pathlib.Path(sys.argv[2]).open('a') as target: target.write('started\\n')\n"
                "while not pathlib.Path(sys.argv[1]).exists(): time.sleep(.005)\n"
                "sys.stdout.buffer.write((b'\\x01\\x00'*512)*8+bytes(1024*25));sys.stdout.buffer.flush()\n"
                "time.sleep(30)\n")
            class SlowCleanupDecoder(FakeDecoder):
                def __init__(self):
                    super().__init__(["stale command"])
                    self.cleanup_started = asyncio.Event()
                    self.cleanup_release = asyncio.Event()
                    self.cleanup_completed = False
                async def decode_pcm(self, pcm):
                    try:
                        return await super().decode_pcm(pcm)
                    finally:
                        self.cleanup_started.set()
                        await self.cleanup_release.wait()
                        self.cleanup_completed = True
            decoder = SlowCleanupDecoder()
            decoder.release = asyncio.Event()
            prompts = []
            microphone = WhisperMicrophone({}, lambda *_args, **_fields: None,
                                          lambda *args: prompts.append(args), decoder=decoder,
                                          vad_factory=FakeVad, wake_factory=FakeWake)
            microphone._recorder_args = lambda: [sys.executable, str(script), str(ready_file), str(count_file)]
            try:
                await microphone.start()
                self.assertTrue(await microphone.wait_ready())
                microphone.arm_utterance()
                await microphone.start()
                ready_file.touch()
                await asyncio.wait_for(decoder.started.wait(), 3)
                self.assertTrue(microphone.utterance_in_progress)
                first_stop = asyncio.create_task(microphone.stop())
                await asyncio.wait_for(decoder.cleanup_started.wait(), 3)
                second_stop = asyncio.create_task(microphone.stop())
                await asyncio.sleep(0)
                decoder.cleanup_release.set()
                await asyncio.wait_for(asyncio.gather(first_stop, second_stop), 3)
                self.assertTrue(decoder.cleanup_completed)
                self.assertEqual(count_file.read_text().splitlines(), ["started"])
                self.assertEqual(prompts, [])
                self.assertIsNone(microphone.process)
                self.assertIsNone(microphone._worker)
                self.assertEqual(microphone._pending, 0)
            finally:
                decoder.release.set()
                decoder.cleanup_release.set()
                await microphone.stop()

    async def make_microphone(self, texts):
        events, prompts = [], []
        decoder = FakeDecoder(texts)
        microphone = WhisperMicrophone({"language": "ru"}, lambda kind, **data: events.append((kind, data)),
                                      lambda *args: prompts.append(args), decoder=decoder,
                                      vad_factory=FakeVad, wake_factory=FakeWake)
        microphone._endpoint = SpeechEndpoint()
        microphone._vad = FakeVad()
        microphone._wake_decoder = FakeWake()
        microphone._capture_active = True
        microphone._worker = asyncio.create_task(microphone._decode_loop())
        async def cleanup():
            microphone._discard_pending()
            microphone._worker.cancel()
            if decoder.release:
                decoder.release.set()
            await asyncio.gather(microphone._worker, return_exceptions=True)
        self.addAsyncCleanup(cleanup)
        return microphone, decoder, events, prompts

    def utterance(self, microphone, frames=None, start=None):
        start = time.monotonic() if start is None else start
        frames = frames or [SPEECH] * 8
        for index, frame in enumerate(frames + [SILENCE] * 25):
            microphone._feed_frame(frame, start + index * FRAME_SECONDS)

    async def test_unarmed_ambient_speech_never_runs_whisper(self):
        microphone, decoder, events, prompts = await self.make_microphone(["ambient"])
        self.utterance(microphone)
        await asyncio.sleep(0)
        self.assertEqual(decoder.pcms, [])
        self.assertEqual(prompts, [])
        self.assertFalse(microphone.utterance_in_progress)

    async def test_wake_and_same_utterance_command_preserve_all_audio_and_english(self):
        microphone, decoder, events, prompts = await self.make_microphone(["Джарвис, открой YouTube Music"])
        self.utterance(microphone, [WAKE] + [SPEECH] * 7)
        self.assertTrue(microphone.utterance_in_progress)
        await asyncio.wait_for(microphone._queue.join(), 2)
        self.assertEqual(prompts, [("открой YouTube Music", "microphone", None)])
        self.assertTrue(decoder.pcms[0].startswith(WAKE + SPEECH * 7))
        self.assertEqual(sum(kind == "wake" for kind, _ in events), 1)
        self.assertEqual([data["stage"] for kind, data in events if kind == "timing"],
                         ["end_detected", "transcription_started", "transcription_completed"])
        timings = [data for kind, data in events if kind == "timing"]
        self.assertEqual({data["segmentId"] for data in timings}, {1})
        self.assertTrue(timings[-1]["recognized"])
        self.assertFalse(microphone.utterance_in_progress)

    async def test_non_speech_marker_finishes_recognition_without_a_command(self):
        microphone, _, events, prompts = await self.make_microphone(["[Music]"])
        microphone.arm_utterance()
        self.utterance(microphone)
        await asyncio.wait_for(microphone._queue.join(), 2)
        completed = [data for kind, data in events if kind == "timing" and data["stage"] == "transcription_completed"]
        self.assertEqual(len(completed), 1)
        self.assertIs(completed[0]["recognized"], False)
        self.assertNotIn("text", completed[0])
        self.assertEqual(prompts, [])

    async def test_wake_name_only_allows_followup_that_starts_while_name_decode_waits(self):
        microphone, decoder, events, prompts = await self.make_microphone(["Джарвис", "Открой Firefox"])
        decoder.release = asyncio.Event()
        start = time.monotonic()
        self.utterance(microphone, [WAKE] + [SPEECH] * 7, start)
        await asyncio.wait_for(decoder.started.wait(), 2)
        self.utterance(microphone, start=start + 2)
        self.assertEqual(microphone._pending, 2)
        decoder.release.set()
        await asyncio.wait_for(microphone._queue.join(), 2)
        self.assertEqual(prompts, [("Открой Firefox", "microphone", None)])
        self.assertEqual(len(decoder.pcms), 2)

    async def test_speech_started_before_arm_deadline_survives_late_finalization(self):
        microphone, decoder, events, prompts = await self.make_microphone(["Открой Notion"])
        microphone.wake.arm(20, now=100)
        self.utterance(microphone, start=119.9)
        await asyncio.wait_for(microphone._queue.join(), 2)
        self.assertEqual(prompts, [("Открой Notion", "microphone", None)])
        microphone.wake.arm(20, now=100)
        self.utterance(microphone, start=121)
        await asyncio.sleep(0)
        self.assertEqual(len(decoder.pcms), 1)

    async def test_talk_resets_audio_and_fences_decode_even_if_cancellation_is_ignored(self):
        microphone, decoder, events, prompts = await self.make_microphone(["stale"])
        microphone.arm_utterance()
        decoder.release = asyncio.Event()
        decoder.ignore_cancellation = True
        self.utterance(microphone)
        await asyncio.wait_for(decoder.started.wait(), 2)
        microphone.arm_utterance()
        decoder.release.set()
        await asyncio.wait_for(microphone._queue.join(), 2)
        self.assertEqual(prompts, [])
        self.assertFalse(microphone._endpoint.active)

    async def test_queue_is_bounded_and_stop_epoch_prevents_any_late_submit(self):
        microphone, decoder, events, prompts = await self.make_microphone(["stale", "stale two"])
        decoder.release = asyncio.Event()
        self.utterance(microphone, [WAKE] + [SPEECH] * 7)
        await asyncio.wait_for(decoder.started.wait(), 2)
        self.utterance(microphone, [WAKE] + [SPEECH] * 7)
        self.utterance(microphone, [WAKE] + [SPEECH] * 7)
        self.assertEqual(microphone._pending, 2)
        self.assertEqual(microphone._queue.qsize(), 1)
        await microphone.stop()
        decoder.release.set()
        await asyncio.wait_for(microphone._queue.join(), 2)
        self.assertEqual(prompts, [])
        self.assertEqual(microphone._pending, 0)

    async def test_speaking_guard_discards_partial_audio_and_does_not_decode_echo(self):
        microphone, decoder, events, prompts = await self.make_microphone(["echo"])
        microphone.arm_utterance()
        microphone._feed_frame(SPEECH)
        microphone.ignore = lambda: True
        self.utterance(microphone, [WAKE] + [SPEECH] * 7)
        await asyncio.sleep(0)
        self.assertEqual(decoder.pcms, [])
        self.assertFalse(microphone._endpoint.active)
        self.assertEqual(microphone.wake.armed_until, 0)

    async def test_telegram_path_does_not_open_recorder_or_load_vad(self):
        microphone, decoder, events, prompts = await self.make_microphone([])
        microphone._capture_active = False
        result = await microphone.transcribe_file("owner-recording.ogg")
        self.assertEqual(result, "Открой YouTube Music")
        self.assertIsNone(microphone.process)
        self.assertIsNone(microphone.model)


class OwnedWhisperTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.model = self.root / "model.bin"
        self.model.write_bytes(b"offline-model-fixture")
        self.command = self.root / "whisper-fixture"
        self.audit = self.root / "audit.json"
        self.command.write_text("#!" + sys.executable + "\n" +
            "import json,pathlib,sys,wave,os,time\n"
            "args=sys.argv[1:]; audio=pathlib.Path(args[args.index('-f')+1]); output=pathlib.Path(args[args.index('-of')+1]+'.json')\n"
            "with wave.open(str(audio)) as stream: info=[stream.getnchannels(),stream.getsampwidth(),stream.getframerate(),stream.getnframes()]\n"
            "pathlib.Path(os.environ['WHISPER_AUDIT']).write_text(json.dumps({'args':args,'mode':audio.stat().st_mode&511,'directoryMode':audio.parent.stat().st_mode&511,'wave':info,'directory':str(audio.parent)}))\n"
            "mode=os.environ.get('WHISPER_FIXTURE_MODE','ok')\n"
            "if mode=='sleep': time.sleep(30)\n"
            "if mode=='large': output.write_bytes(b'x'*131073)\n"
            "elif mode=='bad': output.write_text('{}')\n"
            "else: output.write_text(json.dumps({'transcription':[{'text':'Открой YouTube'},{'text':'Music в Firefox'}]},ensure_ascii=False))\n",
            encoding="utf-8")
        self.command.chmod(0o700)

    async def test_owned_cpu_command_preserves_mixed_text_and_private_bounded_wav(self):
        decoder = WhisperDecoder(command=str(self.command), model=str(self.model))
        with patch.dict(os.environ, {"WHISPER_AUDIT": str(self.audit)}):
            self.assertEqual(await decoder.decode_pcm(SPEECH * 5), "Открой YouTube Music в Firefox")
        audit = json.loads(self.audit.read_text())
        self.assertEqual(audit["wave"], [1, 2, 16000, 2560])
        self.assertEqual(audit["mode"], 0o600)
        self.assertEqual(audit["directoryMode"], 0o700)
        self.assertEqual(audit["args"][audit["args"].index('-l') + 1], "auto")
        self.assertEqual(audit["args"][audit["args"].index('-t') + 1], "2")
        self.assertEqual(audit["args"][audit["args"].index('-bo') + 1], "1")
        self.assertEqual(audit["args"][audit["args"].index('-bs') + 1], "1")
        self.assertIn("-ng", audit["args"])
        self.assertNotIn("--translate", audit["args"])
        self.assertNotIn("-tr", audit["args"])
        self.assertFalse(Path(audit["directory"]).exists())

    async def test_russian_primary_language_keeps_multilingual_model_and_no_translation(self):
        decoder = WhisperDecoder(command=str(self.command), model=str(self.model), language="ru")
        with patch.dict(os.environ, {"WHISPER_AUDIT": str(self.audit)}):
            await decoder.decode_pcm(SPEECH * 5)
        args = json.loads(self.audit.read_text())["args"]
        self.assertEqual(args[args.index("-l") + 1], "ru")
        self.assertNotIn("--translate", args)
        microphone = WhisperMicrophone({"language": "ru"}, lambda *_args, **_fields: None, lambda *_args: None)
        self.assertEqual(microphone.decoder.language, "ru")

    async def test_oversized_audio_and_invalid_json_are_rejected(self):
        decoder = WhisperDecoder(command=str(self.command), model=str(self.model))
        for pcm in (b"", b"x", b"x" * (MAXIMUM_PCM + 2)):
            with self.assertRaises(ValueError):
                await decoder.decode_pcm(pcm)
        for mode in ("large", "bad"):
            with patch.dict(os.environ, {"WHISPER_AUDIT": str(self.audit), "WHISPER_FIXTURE_MODE": mode}):
                with self.assertRaises(ValueError):
                    await decoder.decode_pcm(SPEECH * 5)

    async def test_timeout_reaps_owned_decoder_and_removes_private_audio(self):
        decoder = WhisperDecoder(command=str(self.command), model=str(self.model), timeout=.2)
        with patch.dict(os.environ, {"WHISPER_AUDIT": str(self.audit), "WHISPER_FIXTURE_MODE": "sleep"}):
            with self.assertRaisesRegex(ValueError, "time limit"):
                await decoder.decode_pcm(SPEECH * 5)
        audit = json.loads(self.audit.read_text())
        self.assertFalse(Path(audit["directory"]).exists())


class ConfiguredActualMultilingualTests(unittest.IsolatedAsyncioTestCase):
    async def test_actual_vad_wake_and_whisper_keep_a_mixed_language_command(self):
        """Real packaged engines, fixture PCM; no device, API, or fake decoder."""
        names = ("JARVIS_TEST_WHISPER_COMMAND", "JARVIS_TEST_WHISPER_MODEL", "JARVIS_TEST_VAD_MODEL")
        values = {name: os.environ.get(name, "") for name in names}
        if not any(values.values()):
            self.skipTest("Set the installed Whisper and VAD paths to exercise the real offline engines.")
        self.assertTrue(all(values.values()), "Configured multilingual tests need all real engine paths.")
        vosk_path = os.environ.get("JARVIS_TEST_VOSK_RU_MODEL", "")
        self.assertTrue(vosk_path, "Configured multilingual tests need the real Russian wake model.")
        # Keep ONNX/NumPy in the isolated probe so existing idle/TTS import
        # regressions retain their original process-wide guarantees.
        returncode, output, _error = await capture(
            [sys.executable, str(Path(__file__).with_name("actual_multilingual_probe.py"))],
            timeout=45, maximum=16384)
        self.assertEqual(returncode, 0, "The configured real multilingual engine probe failed.\n" + _error[-4096:])
        result = json.loads(output)
        self.assertEqual(len(result["prompts"]), 1, "The real recording must submit exactly one command.")
        command = result["prompts"][0][0].casefold()
        self.assertRegex(command, r"откро[йи]")
        self.assertIn("firefox", command)
        self.assertIn("документац", command)
        self.assertEqual(result["prompts"][0][1:], ["microphone", None])
        self.assertEqual(result["wakeCount"], 1)
        self.assertEqual(result["endCount"], 1)
        self.assertEqual(result["timingStages"], ["end_detected", "transcription_started", "transcription_completed"])
        self.assertFalse(result["recorderOpened"])


if __name__ == "__main__":
    unittest.main()
