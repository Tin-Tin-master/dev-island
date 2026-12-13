"""Mic visibility and diagnostic capture cannot execute recognized commands."""
import asyncio
import json
import os
from pathlib import Path
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

from multilingual_voice import WhisperMicrophone
from process_tools import capture
from speech_endpoint import SpeechEndpoint
from voice import Microphone

SPEECH = (8000).to_bytes(2, "little", signed=True) * 512
SILENCE = bytes(1024)


class Vad:
    def __init__(self, _path=""):
        pass
    def reset(self):
        pass
    def probability(self, frame):
        return .9 if abs(int.from_bytes(frame[:2], "little", signed=True)) >= 1000 else .0


class NoWake:
    def AcceptWaveform(self, _frame):
        return False
    def PartialResult(self):
        return '{"partial":""}'
    def FinalResult(self):
        return '{"text":""}'
    def Reset(self):
        pass


class Decoder:
    def __init__(self, text="Открывай Telegram."):
        self.text = text
        self.started = asyncio.Event()
        self.release = None
        self.pcms = []
    async def decode_pcm(self, pcm):
        self.pcms.append(pcm)
        self.started.set()
        if self.release:
            await self.release.wait()
        return self.text


class DiagnosticDeviceTests(unittest.TestCase):
    def test_explicit_pipewire_target_is_argv_literal_and_does_not_fall_back_to_alsa(self):
        microphone = Microphone({"microphoneTarget": "alsa_input.usb Test.capture"}, lambda *_a, **_k: None, lambda *_a: None)
        with patch("voice.shutil.which", side_effect=lambda name: "/bin/" + name):
            args = microphone._recorder_args()
        self.assertEqual(args[:3], ["/bin/pw-record", "--target", "alsa_input.usb Test.capture"])
        with patch("voice.shutil.which", side_effect=lambda name: None if name == "pw-record" else "/bin/arecord"):
            with self.assertRaises(ValueError):
                microphone._recorder_args()
        microphone.config["microphoneTarget"] = "--monitor"
        with self.assertRaises(ValueError):
            microphone._recorder_args()

    def test_custom_alsa_device_keeps_existing_routing_semantics(self):
        microphone = Microphone({"microphoneDevice": "hw:2,0"}, lambda *_a, **_k: None, lambda *_a: None)
        with patch("voice.shutil.which", side_effect=lambda name: "/bin/" + name):
            args = microphone._recorder_args()
        self.assertEqual(args[:4], ["/bin/arecord", "-q", "-D", "hw:2,0"])


class VisibilityTests(unittest.IsolatedAsyncioTestCase):
    def microphone(self, *, ignored=False):
        events, submits = [], []
        microphone = WhisperMicrophone({"language": "ru"}, lambda event, **fields: events.append((event, fields)),
                                      lambda *args: submits.append(args), lambda: ignored,
                                      decoder=Decoder(), vad_factory=Vad, wake_factory=NoWake)
        microphone._endpoint, microphone._vad, microphone._wake_decoder = SpeechEndpoint(), Vad(), NoWake()
        microphone._capture_active = True
        return microphone, events, submits

    async def test_pcm_fragment_then_stalled_open_pipe_cannot_remain_hearing_indefinitely(self):
        microphone, events, submits = self.microphone()
        microphone._capture_started_at = 100
        microphone._phase_status("hearing", "Speech detected.")
        microphone._observe_audio(SPEECH, speech=True, now=100.1)
        microphone._check_input_health(now=103.2)
        self.assertEqual(microphone._phase, "no_speech")
        status = next(data for event, data in reversed(events) if event == "status")
        self.assertEqual(status["hint"], "no_audio")
        self.assertTrue(status["active"])
        self.assertEqual(submits, [])
        microphone._phase_status("transcribing", "Recognizing.", state="transcribing")
        microphone._check_input_health(now=104)
        status = next(data for event, data in reversed(events) if event == "status")
        self.assertEqual(status["phase"], "transcribing")
        self.assertEqual(status["hint"], "no_audio")
        microphone._observe_audio(SPEECH, speech=True, now=104.1)
        self.assertEqual(microphone._quiet_hint, "")
        self.assertEqual(microphone._last_audio_at, 104.1)

    async def test_vad_hearing_then_unaccepted_wake_is_visible_without_authorizing_ambient_speech(self):
        microphone, events, submits = self.microphone()
        microphone._show_idle()
        now = time.monotonic()
        for index, frame in enumerate([SPEECH] * 8 + [SILENCE] * 25):
            microphone._feed_frame(frame, now + .032 * index)
        phases = [data["phase"] for event, data in events if event == "status"]
        self.assertIn("hearing", phases)
        self.assertEqual(phases[-1], "waiting_wake")
        statuses = [data for event, data in events if event == "status"]
        self.assertEqual(statuses[-1].get("hint"), "no_accepted_wake")
        self.assertEqual(submits, [])
        self.assertEqual(microphone.decoder.pcms, [])
        self.assertTrue(any(data["speech"] for event, data in events if event == "microphone_level"))

    async def test_armed_and_echo_suppressed_phases_are_distinct_and_ignore_resets_audio(self):
        microphone, events, submits = self.microphone(ignored=True)
        microphone.arm_utterance()
        microphone._feed_frame(SPEECH)
        self.assertEqual(microphone._phase, "suppressed")
        self.assertEqual(microphone.wake.armed_until, 0)
        self.assertFalse(microphone._endpoint.active)
        self.assertEqual(submits, [])
        microphone.ignore = lambda: False
        microphone.arm_utterance()
        self.assertEqual(microphone._phase, "listening_command")


class SelfCheckTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.release = self.root / "release"
        self.starts = self.root / "starts"
        self.pcm = self.root / "fixture.pcm"
        self.script = self.root / "recorder.py"
        self.script.write_text("import pathlib,sys,time\n"
            "with pathlib.Path(sys.argv[3]).open('a') as target: target.write('started\\n')\n"
            "pathlib.Path(sys.argv[4]).touch()\n"
            "while not pathlib.Path(sys.argv[2]).exists(): time.sleep(.002)\n"
            "sys.stdout.buffer.write(pathlib.Path(sys.argv[1]).read_bytes());sys.stdout.buffer.flush()\n"
            "time.sleep(30)\n")
        self.events, self.submits, self.clones = [], [], []
        self.finished = asyncio.Event()
        self.decoder = Decoder()
        outer = self
        class Adapter(WhisperMicrophone):
            def _recorder_args(adapter):
                marker = getattr(adapter, "fixture_ready", outer.root / "main-ready")
                return [sys.executable, str(outer.script), str(outer.pcm), str(outer.release), str(outer.starts), str(marker)]
            async def _wait_capture_ready(adapter, timeout=20):
                ready = await super()._wait_capture_ready(timeout)
                if ready:
                    # The 80 ms tests exercise sample classification, not
                    # interpreter startup. Start their clock only once this
                    # owned fixture process has reached its release gate.
                    deadline = time.monotonic() + 3
                    while not adapter.fixture_ready.exists():
                        if time.monotonic() >= deadline:
                            raise AssertionError("The owned PCM fixture never reached its readiness gate")
                        await asyncio.sleep(.002)
                return ready
            def _new_check_microphone(adapter, emit, submit):
                clone = Adapter(adapter.config, emit, submit, adapter.ignore,
                                decoder=adapter.decoder, vad_factory=adapter._vad_factory,
                                wake_factory=adapter._wake_factory)
                clone.fixture_ready = outer.root / ("ready-" + str(len(outer.clones)))
                outer.clones.append(clone)
                return clone
        def emit(event, **fields):
            self.events.append((event, fields))
            if event == "microphone_check" and fields["state"] == "listening":
                self.release.touch()
            if event == "microphone_check" and fields["state"] in ("finished", "error"):
                self.finished.set()
        self.microphone = Adapter({"language": "ru", "microphoneEnabled": False}, emit,
                                  lambda *args: self.submits.append(args), decoder=self.decoder,
                                  vad_factory=Vad, wake_factory=NoWake)
        self.addAsyncCleanup(self.microphone.stop)

    def result(self):
        return next(fields for event, fields in reversed(self.events)
                    if event == "microphone_check" and fields["state"] in ("finished", "error"))

    async def test_recognized_action_is_displayed_but_never_submitted_and_off_preference_is_preserved(self):
        self.pcm.write_bytes(SPEECH * 8 + SILENCE * 25)
        await self.microphone.start_check(.5, resume_listener=False)
        self.assertTrue(self.microphone.check_active)
        await asyncio.wait_for(self.finished.wait(), 3)
        await asyncio.sleep(0)
        self.assertEqual(self.result()["reason"], "recognized")
        self.assertEqual(self.result()["text"], "Открывай Telegram.")
        self.assertEqual(self.submits, [])
        self.assertIsNone(self.microphone.task)
        self.assertFalse(self.microphone.config["microphoneEnabled"])
        self.assertTrue(self.clones)
        self.assertTrue(all(clone.process is None and clone.task is None for clone in self.clones))

    async def test_silent_and_missing_capture_produce_different_action_free_results(self):
        for pcm, reason in ((SILENCE * 25, "no_sound"), (b"", "no_audio"),
                            ((10).to_bytes(2, "little") * 512 * 25, "too_quiet")):
            with self.subTest(reason=reason):
                self.finished.clear()
                self.release.unlink(missing_ok=True)
                self.pcm.write_bytes(pcm)
                await self.microphone.start_check(.08)
                await asyncio.wait_for(self.finished.wait(), 3)
                self.assertEqual(self.result()["reason"], reason)
                self.assertEqual(self.submits, [])
                self.assertEqual(self.decoder.pcms, [])

    async def test_check_then_cancel_does_not_restore_listener_or_allow_late_result(self):
        self.pcm.write_bytes(SPEECH * 8 + SILENCE * 25)
        self.decoder.release = asyncio.Event()
        await self.microphone.start_check(1, resume_listener=True)
        await asyncio.wait_for(self.decoder.started.wait(), 3)
        await self.microphone.stop_check()
        self.decoder.release.set()
        await asyncio.sleep(.01)
        self.assertFalse(self.microphone.check_active)
        self.assertIsNone(self.microphone.task)
        self.assertEqual(self.submits, [])
        self.assertFalse(any(event == "microphone_check" and fields["state"] == "finished" for event, fields in self.events))
        self.assertTrue(all(clone.process is None for clone in self.clones))

    async def test_natural_completion_restores_existing_listener_after_check_recorder_stops(self):
        self.pcm.write_bytes(SPEECH * 8 + SILENCE * 25)
        self.microphone.config["microphoneEnabled"] = True
        await self.microphone.start_check(.5, resume_listener=True)
        await asyncio.wait_for(self.finished.wait(), 3)
        deadline = time.monotonic() + 2
        while self.microphone.task is None:
            self.assertLess(time.monotonic(), deadline)
            await asyncio.sleep(.005)
        self.assertTrue(await self.microphone.wait_ready())
        self.assertTrue(self.microphone.config["microphoneEnabled"])
        self.assertEqual(self.submits, [])
        self.assertTrue(all(clone.process is None for clone in self.clones))
        deadline = time.monotonic() + 2
        while len(self.starts.read_text().splitlines()) < 2:
            self.assertLess(time.monotonic(), deadline)
            await asyncio.sleep(.005)
        self.assertEqual(len(self.starts.read_text().splitlines()), 2)

    async def test_deadline_stops_capture_then_drains_only_already_ended_utterance(self):
        self.pcm.write_bytes(SPEECH * 8 + SILENCE * 25)
        self.decoder.release = asyncio.Event()
        await self.microphone.start_check(.08)
        await asyncio.wait_for(self.decoder.started.wait(), 3)
        await asyncio.sleep(.15)
        self.assertTrue(self.microphone.check_active)
        self.assertFalse(self.clones[0]._capture_active)
        self.assertIsNotNone(self.clones[0].process.returncode)
        self.decoder.release.set()
        await asyncio.wait_for(self.finished.wait(), 3)
        self.assertEqual(self.result()["reason"], "recognized")
        self.assertEqual(self.submits, [])

    async def test_noisy_non_speech_is_not_decoded_and_check_duration_is_bounded(self):
        class NoiseVad(Vad):
            def probability(self, _frame):
                return 0
        self.microphone._vad_factory = NoiseVad
        self.pcm.write_bytes(SPEECH * 25)
        await self.microphone.start_check(.08)
        await asyncio.wait_for(self.finished.wait(), 3)
        self.assertEqual(self.result()["reason"], "no_speech")
        self.assertEqual(self.decoder.pcms, [])
        with self.assertRaises(ValueError):
            await self.microphone.start_check(9)

    async def test_decoder_failure_is_visible_and_never_exposes_internal_error_or_executes(self):
        self.pcm.write_bytes(SPEECH * 8 + SILENCE * 25)
        async def fail(_pcm):
            raise ValueError("PRIVATE_DECODER_DIAGNOSTIC")
        self.decoder.decode_pcm = fail
        await self.microphone.start_check(.08)
        await asyncio.wait_for(self.finished.wait(), 3)
        self.assertEqual(self.result()["state"], "error")
        self.assertEqual(self.result()["reason"], "error")
        self.assertTrue(any(event == "status" and fields.get("phase") == "error" for event, fields in self.events))
        self.assertNotIn("PRIVATE_DECODER_DIAGNOSTIC", repr(self.events))
        self.assertEqual(self.submits, [])


class ConfiguredActualCheckTests(unittest.IsolatedAsyncioTestCase):
    async def test_real_pcm_and_models_show_recognition_without_any_command_submission(self):
        names = ("JARVIS_TEST_WHISPER_COMMAND", "JARVIS_TEST_WHISPER_MODEL", "JARVIS_TEST_VAD_MODEL")
        values = {name: os.environ.get(name, "") for name in names}
        if not any(values.values()):
            self.skipTest("Set the installed Whisper and VAD paths to exercise the real microphone check.")
        self.assertTrue(all(values.values()), "Configured check tests require all real engine paths.")
        self.assertTrue(os.environ.get("JARVIS_TEST_VOSK_RU_MODEL"), "The configured check needs the actual wake model.")
        code, output, error = await capture(
            [sys.executable, str(Path(__file__).with_name("actual_microphone_check_probe.py"))],
            timeout=45, maximum=32768)
        self.assertEqual(code, 0, "The real microphone check probe failed.\n" + error[-4096:])
        result = json.loads(output)
        self.assertEqual(result["result"]["state"], "finished")
        self.assertEqual(result["result"]["reason"], "recognized")
        self.assertIn("firefox", result["result"]["text"].casefold())
        self.assertEqual(result["submissions"], [])
        self.assertFalse(result["originalRecorderOpened"])
        self.assertTrue(result["checkRecordersStopped"])
        self.assertFalse(result["preferenceEnabled"])
        self.assertFalse(result["codexImported"])
        self.assertGreater(result["levelEvents"], 0)


if __name__ == "__main__":
    unittest.main()
