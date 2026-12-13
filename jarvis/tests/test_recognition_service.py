"""Recognition selection and bounded Talk completion, without audio devices."""
import asyncio
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, patch

from island_service import (ConfigurationError, JarvisService, ObservedBridge,
                            TALK_COMPLETION_SECONDS, TALK_WINDOW_SECONDS,
                            read_config)
from voice import Microphone, LiveMicrophone


class FakeWhisper:
    def __init__(self, config, emit, submit, ignore=None):
        self.config, self.emit, self.submit, self.ignore = config, emit, submit, ignore
        self.task = None
        self.in_progress = False
        self.starts = self.stops = self.arms = 0

    @property
    def utterance_in_progress(self):
        return self.in_progress

    async def start(self):
        self.starts += 1
        self.task = SimpleNamespace(done=lambda: False)

    def arm_utterance(self, seconds=20):
        self.arms += 1
        self.in_progress = False
        self.armed_seconds = seconds

    async def stop(self):
        self.stops += 1
        self.task = None
        self.in_progress = False

    def model_path(self):
        return "/packaged/multilingual/model"

    async def transcribe_file(self, path):
        return "открой Firefox и YouTube"


class RecognitionConfigTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.path = Path(self.temp.name) / "config.json"

    def read(self, data):
        self.path.write_text(json.dumps(data), encoding="utf-8")
        return read_config(self.path)

    def test_recognition_selector_and_pause_are_strict_and_backwards_compatible(self):
        self.assertNotIn("recognitionEngine", self.read({}))
        for engine in ("auto", "whisper", "vosk"):
            for pause in (500, 800, 2000):
                self.assertEqual(self.read(dict(recognitionEngine=engine,
                                                recognitionPauseMs=pause))["recognitionPauseMs"], pause)
        for engine in (None, True, 1, [], {}, "WHISPER", "unknown", "whisper\x00"):
            with self.subTest(engine=engine), self.assertRaises(ConfigurationError):
                self.read(dict(recognitionEngine=engine))
        for pause in (None, True, False, "800", 800.0, 499, 2001, [], {}):
            with self.subTest(pause=pause), self.assertRaises(ConfigurationError):
                self.read(dict(recognitionPauseMs=pause))

    def test_factory_keeps_old_and_custom_vosk_and_gemini_paths(self):
        with patch.dict(sys.modules, {"multilingual_voice": SimpleNamespace(WhisperMicrophone=FakeWhisper)}):
            for config in ({}, {"language": "ru"}, {"recognitionEngine": "vosk", "language": "ru"},
                           {"recognitionEngine": "auto", "language": "default"},
                           {"recognitionEngine": "auto", "language": "ru", "voskModelPath": "/custom/vosk"}):
                with self.subTest(config=config):
                    self.assertIs(type(JarvisService(config, lambda _event: None).microphone), Microphone)
            for config in ({"recognitionEngine": "auto", "language": "ru"},
                           {"recognitionEngine": "whisper", "language": "default"},
                           {"recognitionEngine": "whisper", "language": "ru", "voskModelPath": "/custom/vosk"}):
                with self.subTest(config=config):
                    service = JarvisService(config, lambda _event: None)
                    self.assertIs(type(service.microphone), FakeWhisper)
                    self.assertIsNone(service.microphone.task)
                    self.assertEqual(service.microphone.starts, 0)
            service = JarvisService(dict(voiceProvider="gemini-live", recognitionEngine="whisper", language="ru"),
                                    lambda _event: None)
            self.assertIs(type(service.microphone), LiveMicrophone)


class RecognitionLifecycleTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.events = []
        self.config = dict(recognitionEngine="whisper", language="ru", fastConversation=True,
                           microphoneEnabled=False, speechEnabled=False,
                           stateDirectory=str(Path(self.temp.name) / "state"))
        with patch.dict(sys.modules, {"multilingual_voice": SimpleNamespace(WhisperMicrophone=FakeWhisper)}):
            self.service = JarvisService(self.config, self.events.append)
        self.service.directory.mkdir(mode=0o700)
        self.mic = self.service.microphone
        self.requests = []
        async def run(_chat, prompt, **_kwargs):
            # One-shot capture has ended before any provider request starts.
            self.requests.append((prompt, self.mic.task))
            return "Готово."
        self.core = SimpleNamespace(busy=False, run=run, cancel=AsyncMock(return_value=False),
                                    close=AsyncMock(), reset=lambda _chat: None)
        self.service.core = self.core
        self.service.bridge = ObservedBridge(self.service, self.core, 0)

    async def asyncTearDown(self):
        await self.service.close()

    async def talk_without_timer(self):
        await self.service.action({"action": "talk"})
        await self.service.clear_talk_timer()

    async def drain(self):
        while self.service.tasks:
            await asyncio.gather(*tuple(self.service.tasks))

    async def test_mixed_utf8_utterance_stops_one_shot_then_reaches_russian_preference(self):
        await self.talk_without_timer()
        self.service.submit("Открой Firefox и найди C++ на YouTube", "microphone")
        self.service.submit("duplicate endpoint", "microphone")
        await self.drain()
        self.assertEqual(len(self.requests), 1)
        prompt, capture = self.requests[0]
        self.assertIsNone(capture)
        self.assertIn("respond in natural contemporary Russian", prompt)
        self.assertTrue(prompt.endswith("User message:\nОткрой Firefox и найди C++ на YouTube"))
        self.assertEqual(self.service.messages[0]["text"], "Открой Firefox и найди C++ на YouTube")
        self.assertFalse(self.service.wake_enabled)
        self.assertEqual(self.mic.starts, 1)
        self.assertEqual(self.mic.stops, 1)

    async def test_empty_endpoint_does_not_consume_talk_or_invent_a_prompt(self):
        await self.talk_without_timer()
        for empty in ("", "  \n", None, 1):
            self.service.submit(empty, "microphone")
        await self.drain()
        self.assertTrue(self.service.talk_once)
        self.assertIsNone(self.service.talk_submitted_generation)
        self.assertEqual(self.requests, [])
        self.assertEqual(self.service.messages, [])
        self.assertEqual(self.mic.stops, 0)
        self.service.submit("Теперь открой Notion", "microphone")
        await self.drain()
        self.assertEqual(len(self.requests), 1)

    async def test_no_speech_or_model_loading_expires_at_the_normal_window(self):
        await self.talk_without_timer()
        sleep = AsyncMock()
        with patch("island_service.asyncio.sleep", sleep):
            await self.service.expire_talk_once()
        sleep.assert_awaited_once_with(TALK_WINDOW_SECONDS)
        self.assertFalse(self.service.talk_once)
        self.assertEqual(self.mic.stops, 1)
        self.assertEqual(self.requests, [])

    async def test_cold_start_returns_to_stdin_and_arms_only_after_actual_capture_is_ready(self):
        loading, ready = asyncio.Event(), asyncio.Event()
        async def wait_ready():
            loading.set()
            await ready.wait()
            return True
        self.mic.wait_ready = wait_ready
        await asyncio.wait_for(self.service.action({"action": "talk"}), .5)
        await asyncio.wait_for(loading.wait(), .5)
        self.assertIsNone(self.service.talk_timer)
        self.assertEqual(self.mic.arms, 0)
        self.assertTrue(self.service.capture_blocked)
        self.assertFalse(any(event.get("state") == "listening" for event in self.events))
        setup = self.service.talk_setup_task
        ready.set()
        await asyncio.wait_for(setup, .5)
        self.assertEqual(self.mic.arms, 1)
        self.assertEqual(self.mic.armed_seconds, TALK_WINDOW_SECONDS)
        self.assertIsNotNone(self.service.talk_timer)
        self.assertIsNone(self.service.talk_setup_task)
        self.assertFalse(self.service.capture_blocked)

    async def test_stop_during_cold_start_cancels_setup_without_ever_arming(self):
        loading, ready = asyncio.Event(), asyncio.Event()
        async def wait_ready():
            loading.set()
            await ready.wait()
            return True
        self.mic.wait_ready = wait_ready
        await self.service.action({"action": "talk"})
        await asyncio.wait_for(loading.wait(), .5)
        setup = self.service.talk_setup_task
        await asyncio.wait_for(self.service.action({"action": "listen", "enabled": False}), .5)
        self.assertTrue(setup.cancelled())
        ready.set()
        self.assertEqual(self.mic.arms, 0)
        self.assertIsNone(self.service.talk_setup_task)
        self.assertIsNone(self.service.talk_timer)
        self.assertIsNone(self.mic.task)
        self.assertFalse(self.service.talk_once)

    async def test_failed_cold_start_never_reports_listening_or_starts_the_arm_timer(self):
        self.mic.wait_ready = AsyncMock(return_value=False)
        await self.service.action({"action": "talk"})
        setup = self.service.talk_setup_task
        await asyncio.wait_for(setup, .5)
        self.assertEqual(self.mic.arms, 0)
        self.assertIsNone(self.service.talk_timer)
        self.assertIsNone(self.mic.task)
        self.assertFalse(self.service.talk_once)
        self.assertFalse(any(event.get("state") == "listening" for event in self.events))
        self.assertTrue(any(event.get("state") == "error" and event.get("active") is False
                            for event in self.events))

    async def test_in_window_utterance_and_its_pending_decode_survive_the_arm_deadline(self):
        await self.talk_without_timer()
        generation = self.service.talk_generation
        self.mic.in_progress = True  # The frontend includes capture AND decode.
        polling, release = asyncio.Event(), asyncio.Event()
        calls = []
        async def sleep(seconds):
            calls.append(seconds)
            if len(calls) > 1:
                polling.set()
                await release.wait()
        with patch("island_service.asyncio.sleep", sleep):
            timer = asyncio.create_task(self.service.expire_talk_once(generation))
            await asyncio.wait_for(polling.wait(), 2)
            self.assertTrue(self.service.talk_once)
            self.assertEqual(self.mic.stops, 0)
            self.service.submit("Открой Visual Studio Code", "microphone")
            await self.drain()
            release.set()
            await timer
        self.assertEqual(len(self.requests), 1)
        self.assertIsNone(self.requests[0][1])
        self.assertEqual(self.mic.stops, 1)
        self.assertFalse(self.service.talk_once)

    async def test_stuck_frontend_cannot_extend_talk_forever(self):
        await self.talk_without_timer()
        self.mic.in_progress = True
        now = [100.0]
        calls = []
        async def sleep(seconds):
            calls.append(seconds)
            now[0] += seconds if len(calls) == 1 else TALK_COMPLETION_SECONDS + 1
        with patch("island_service.asyncio.sleep", sleep), patch("island_service.time", SimpleNamespace(monotonic=lambda: now[0])):
            await self.service.expire_talk_once()
        self.assertEqual(len(calls), 2)
        self.assertFalse(self.service.talk_once)
        self.assertEqual(self.mic.stops, 1)
        self.assertEqual(self.requests, [])

    async def test_old_endpoint_task_cannot_dispatch_after_new_talk_generation(self):
        await self.talk_without_timer()
        async with self.service.talk_lock:
            self.service.submit("old decode", "microphone")
            self.service.talk_generation += 1
        await self.drain()
        self.assertEqual(self.requests, [])
        self.assertTrue(self.service.talk_once)
        self.assertEqual(self.mic.stops, 0)

    async def test_new_talk_fences_reserved_and_arriving_old_endpoints_before_speech_cleanup(self):
        await self.talk_without_timer()
        old_generation = self.service.talk_generation
        cleanup_started, release_cleanup = asyncio.Event(), asyncio.Event()
        async def stop_speech():
            cleanup_started.set()
            await release_cleanup.wait()
        self.service.stop_speech = stop_speech
        async with self.service.talk_lock:
            # This old one-shot is already reserved, but cannot yet stop capture
            # or dispatch its provider request because the lock is occupied.
            self.service.submit("reserved old endpoint", "microphone")
            newer = asyncio.create_task(self.service.action({"action": "talk"}))
            await asyncio.wait_for(cleanup_started.wait(), .5)
            self.assertGreater(self.service.talk_generation, old_generation)
            self.assertTrue(self.service.capture_blocked)
        await self.drain()
        # The old decoder may finish after playback has cleared speaking while
        # owned audio cleanup is still pending. It must remain blocked as well.
        self.service.speaking = False
        self.service.submit("arriving old endpoint during cleanup", "microphone")
        await self.drain()
        self.assertEqual(self.requests, [])
        self.assertEqual(self.service.messages, [])
        release_cleanup.set()
        await asyncio.wait_for(newer, .5)
        self.assertTrue(self.service.talk_once)
        self.assertFalse(self.service.capture_blocked)
        self.service.submit("fresh instruction", "microphone")
        await self.drain()
        self.assertEqual(len(self.requests), 1)
        self.assertTrue(self.requests[0][0].endswith("fresh instruction"))

    async def test_stop_during_new_talk_speech_cleanup_cannot_be_rearmed_afterwards(self):
        await self.talk_without_timer()
        cleanup_started, release_cleanup = asyncio.Event(), asyncio.Event()
        async def stop_speech():
            cleanup_started.set()
            await release_cleanup.wait()
        self.service.stop_speech = stop_speech
        newer = asyncio.create_task(self.service.action({"action": "talk"}))
        await asyncio.wait_for(cleanup_started.wait(), .5)
        await self.service.action({"action": "listen", "enabled": False})
        release_cleanup.set()
        await asyncio.wait_for(newer, .5)
        self.assertIsNone(self.mic.task)
        self.assertTrue(self.service.capture_blocked)
        self.assertFalse(self.service.talk_once)
        self.assertEqual(self.mic.arms, 1)
        self.assertEqual(self.mic.starts, 1)

    async def test_cancel_stops_decode_without_waiting_for_the_completion_deadline(self):
        await self.talk_without_timer()
        generation = self.service.talk_generation
        self.mic.in_progress = True
        await self.service.action({"action": "cancel"})
        self.assertFalse(self.service.talk_once)
        self.assertGreater(self.service.talk_generation, generation)
        self.assertEqual(self.mic.stops, 1)
        self.assertIsNone(self.mic.task)
        self.assertIsNone(self.service.talk_timer)
        self.assertEqual(self.requests, [])

    async def test_late_endpoint_during_one_shot_stop_or_after_cancel_cannot_dispatch(self):
        await self.talk_without_timer()
        original_stop = self.mic.stop
        async def stop_with_late_callback():
            self.service.submit("late duplicate during cleanup", "microphone")
            await original_stop()
        self.mic.stop = stop_with_late_callback
        self.service.submit("original instruction", "microphone")
        await self.drain()
        self.assertEqual(len(self.requests), 1)
        self.assertTrue(self.requests[0][0].endswith("original instruction"))
        await self.talk_without_timer()
        await self.service.action({"action": "cancel"})
        self.service.submit("late callback after cancellation", "microphone")
        await self.drain()
        self.assertEqual(len(self.requests), 1)

    async def test_cancel_resets_enabled_wake_capture_but_keeps_the_preference(self):
        await self.service.action({"action": "listen", "enabled": True})
        self.mic.in_progress = True
        await self.service.action({"action": "cancel"})
        self.assertTrue(self.service.wake_enabled)
        self.assertEqual(self.mic.stops, 1)
        self.assertEqual(self.mic.starts, 2)
        self.assertIsNotNone(self.mic.task)
        self.assertFalse(self.mic.in_progress)

    async def test_listen_off_stops_pending_decode_and_stale_timer_cannot_stop_new_capture(self):
        await self.talk_without_timer()
        old = self.service.talk_generation
        self.mic.in_progress = True
        await self.service.action({"action": "listen", "enabled": False})
        self.assertIsNone(self.mic.task)
        await self.talk_without_timer()
        with patch("island_service.asyncio.sleep", AsyncMock()):
            await self.service.expire_talk_once(old)
        self.assertIsNotNone(self.mic.task)
        self.assertTrue(self.service.talk_once)
        self.assertEqual(self.mic.stops, 1)

    async def test_text_and_reset_invalidate_pending_one_shot_instead_of_dispatching_old_voice(self):
        await self.talk_without_timer()
        async with self.service.talk_lock:
            self.service.submit("stale voice", "microphone")
            # Equivalent to a UI change acquiring the capture lock first.
            self.service.talk_generation += 1
        await self.service.action({"action": "text", "text": "Use Firefox", "id": "typed"})
        await self.drain()
        self.assertEqual(len(self.requests), 1)
        self.assertTrue(self.requests[0][0].endswith("Use Firefox"))
        self.assertIsNone(self.requests[0][1])
        await self.talk_without_timer()
        self.mic.in_progress = True
        await self.service.action({"action": "reset"})
        self.assertFalse(self.service.talk_once)
        self.assertIsNone(self.mic.task)
        self.assertEqual(self.service.messages, [])


if __name__ == "__main__":
    unittest.main()
