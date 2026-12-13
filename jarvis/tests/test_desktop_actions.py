"""Exact local intent routing and acknowledged host execution; no desktop/API."""
import asyncio
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, Mock, patch

from desktop_actions import desktop_intent
from island_service import JarvisService, ObservedBridge, read_config, ConfigurationError


class IntentTests(unittest.TestCase):
    def test_known_russian_english_aliases_are_exact_desktop_intents(self):
        for phrase, target in (("открывай Telegram", "telegram"), ("Открой телеграм!", "telegram"),
                               ("please open YouTube", "youtube"), ("открой, Telegram.", "telegram"),
                               ("открой, YouTube.", "youtube"), ("запусти ноушен", "notion"),
                               ("Open music, please", "music"), ("открой терминал", "terminal"),
                               ("открой главное меню", "home"), ("launch shortcuts", "shortcuts")):
            with self.subTest(phrase=phrase):
                self.assertEqual((desktop_intent(phrase).action, desktop_intent(phrase).target), ("open_section", target))
        for phrase, target in (("пауза", "pause"), ("поставь музыку на паузу", "pause"),
                               ("resume music", "play"), ("следующий трек", "next"),
                               ("previous track", "previous")):
            self.assertEqual((desktop_intent(phrase).action, desktop_intent(phrase).target), ("media_control", target))

    def test_negations_discussion_quotes_multistep_and_shell_text_are_never_actions(self):
        for phrase in ("не открывай Telegram", "don't open Telegram", "скажи как открыть Telegram",
                       '"open Telegram"', "открой Telegram и YouTube", "open Telegram; reboot",
                       "открой, Telegram, потом YouTube", "открой, Telegram, YouTube",
                       "open telegram$(touch /tmp/x)", "open telegram\nreboot", "перепиши open Telegram",
                       "maybe open Telegram", "open Telegrarn", "открой Telegraph", "",
                       "open https://telegram.org", "open /tmp/telegram", "restart", None):
            with self.subTest(phrase=phrase):
                self.assertIsNone(desktop_intent(phrase))

    def test_only_two_exact_speech_aliases_repair_known_navigation_without_general_correction(self):
        for phrase in ("открывает Telegram", "открывает, Telegram.", "открои YouTube"):
            with self.subTest(phrase=phrase):
                self.assertIsNone(desktop_intent(phrase))
                intent = desktop_intent(phrase, allow_speech_aliases=True)
                self.assertEqual(intent.action, "open_section")
                self.assertTrue(intent.speech_alias)
        for phrase in ("открывает Telegram?", "открывает Telegram？", "не открывает Telegram",
                       "он открывает Telegram", '"открывает Telegram"', "открывает Telegram и YouTube",
                       "открывает Telegram, потом YouTube", "открывает pause", "открывает lock",
                       "открывает reboot", "открои /tmp/file", "открои браузер", "открыла Telegram"):
            with self.subTest(phrase=phrase):
                self.assertIsNone(desktop_intent(phrase, allow_speech_aliases=True))


class DesktopServiceTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.events = []
        self.service = JarvisService(dict(stateDirectory=self.temp.name, language="ru", speechEnabled=True,
                                          accessMode="danger-full-access"), self.events.append)
        self.service.core = SimpleNamespace(busy=False, cancel=AsyncMock(return_value=False), close=AsyncMock())
        self.service.bridge = SimpleNamespace(run=AsyncMock(return_value="Codex result"), cancel=AsyncMock(return_value=False), reset=lambda _id: None)
        self.service.schedule_speech = lambda text: self.events.append({"event": "test_speech", "text": text})
        await self.service.action({"action": "desktop_capabilities", "actions": ["open_section", "media_control"]})

    async def asyncTearDown(self):
        await self.service.close()

    async def begin(self, phrase="открывай Telegram", source="text"):
        before = sum(event["event"] == "desktop_action" for event in self.events)
        task = asyncio.create_task(self.service._text(phrase, source, "local-1"))
        async def wait():
            while sum(event["event"] == "desktop_action" for event in self.events) == before:
                await asyncio.sleep(0)
        await asyncio.wait_for(wait(), 1)
        event = [event for event in self.events if event["event"] == "desktop_action"][-1]
        return task, event

    async def ack(self, event, *, ok=True, state="requested", message="Request accepted"):
        await self.service.action(dict(action="desktop_result", requestId=event["requestId"], ok=ok, state=state, message=message))

    async def test_local_open_receipt_records_history_without_any_codex_and_without_opened_claim(self):
        task, event = await self.begin(source="microphone")
        self.assertEqual((event["action"], event["target"], event["sequence"]), ("open_section", "telegram", 1))
        self.assertEqual(len(event["requestId"]), 36)
        self.assertEqual([m["role"] for m in self.service.messages], ["user"])
        await self.ack(event)
        await task
        self.service.bridge.run.assert_not_awaited()
        self.assertEqual(self.service.messages[-1]["text"], "Запрос передан: Telegram.")
        self.assertEqual([e["text"] for e in self.events if e["event"] == "test_speech"], ["Запрос передан: Telegram."])
        self.assertFalse(self.events[-1]["value"])

    async def test_completed_media_receipt_uses_explicit_action_and_monotonic_sequence(self):
        for sequence, phrase, target in ((1, "pause music", "pause"), (2, "play music", "play")):
            task, event = await self.begin(phrase)
            self.assertEqual((event["action"], event["target"], event["sequence"]), ("media_control", target, sequence))
            await self.ack(event, state="completed")
            await task
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.service.messages[-1]["text"].startswith("Выполнено:"))

    async def test_mic_speech_alias_routes_but_preserves_actual_history_and_typed_statement_does_not(self):
        task, event = await self.begin("открывает Telegram", source="microphone")
        self.assertEqual(event["target"], "telegram")
        self.assertEqual(self.service.messages[0]["text"], "открывает Telegram")
        self.assertTrue(any("Распознано как команда" in e.get("message", "") for e in self.events))
        await self.ack(event)
        await task
        self.service.bridge.run.assert_not_awaited()
        await self.service._text("открывает Telegram", "text", None)
        self.service.bridge.run.assert_awaited_once_with(0, "открывает Telegram")
        await self.service._text("открывает Telegram?", "microphone", None)
        self.assertEqual(self.service.bridge.run.await_count, 2)

    async def test_local_command_is_independent_of_busy_codex_and_keeps_busy_state(self):
        self.service.core.busy = True
        task, event = await self.begin()
        await self.ack(event)
        await task
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.events[-1]["value"])

    async def test_codex_completion_cannot_clear_busy_while_desktop_receipt_is_pending(self):
        task, event = await self.begin()
        self.service.emit("busy", value=False)
        self.assertTrue(self.events[-1]["value"])
        await self.ack(event)
        await task
        self.assertFalse(self.events[-1]["value"])

    async def test_local_receipt_does_not_overlap_an_existing_streamed_reply_tail(self):
        self.service.config["readTextReplies"] = True
        self.service.turn_speech = SimpleNamespace(active=True, cancel=AsyncMock())
        task, event = await self.begin()
        await self.ack(event)
        await task
        self.assertTrue(self.service.messages[-1]["text"].startswith("Запрос передан:"))
        self.assertFalse(any(e["event"] == "test_speech" for e in self.events))

    async def enable_followup_listener(self):
        previous = self.service.microphone.task
        if previous is not None and not previous.done():
            previous.cancel()
            await asyncio.gather(previous, return_exceptions=True)
        self.service.config["fastConversation"] = True
        self.service.wake_enabled = True
        self.service.capture_blocked = False
        self.service.microphone.task = asyncio.create_task(asyncio.Event().wait())
        self.service.microphone._capture_active = True
        self.service.microphone.arm_utterance = Mock()

    async def test_local_spoken_reply_arms_twenty_second_followup_only_after_audio_finishes(self):
        await self.enable_followup_listener()
        release = asyncio.Event()
        def schedule(_text):
            self.service.speech_task = asyncio.create_task(release.wait())
        self.service.schedule_speech = schedule
        task, event = await self.begin(source="microphone")
        await self.ack(event)
        await task
        self.service.microphone.arm_utterance.assert_not_called()
        release.set()
        await self.service.speech_task
        await asyncio.sleep(0)
        self.service.microphone.arm_utterance.assert_called_once_with(20)
        statuses = [e for e in self.events if e.get("channel") == "microphone" and e.get("state") == "listening"]
        self.assertEqual(statuses[-1]["phase"], "listening_command")

    async def test_local_receipt_with_speech_disabled_immediately_arms_existing_listener(self):
        await self.enable_followup_listener()
        self.service.config["speechEnabled"] = False
        task, event = await self.begin(source="microphone")
        await self.ack(event)
        await task
        await asyncio.sleep(0)
        self.service.microphone.arm_utterance.assert_called_once_with(20)
        statuses = [e for e in self.events if e.get("channel") == "microphone" and e.get("state") == "listening"]
        self.assertEqual(statuses[-1]["phase"], "listening_command")

    async def test_local_followup_never_enables_microphone_when_listening_preference_is_off(self):
        self.service.config.update(fastConversation=True, speechEnabled=False)
        self.service.microphone.start = AsyncMock()
        self.service.microphone.arm_utterance = Mock()
        task, event = await self.begin(source="microphone")
        await self.ack(event)
        await task
        await asyncio.sleep(0)
        self.service.microphone.start.assert_not_awaited()
        self.service.microphone.arm_utterance.assert_not_called()
        self.assertIsNone(self.service.microphone.task)

    async def test_local_followup_does_not_arm_while_a_microphone_task_is_still_loading(self):
        await self.enable_followup_listener()
        self.service.microphone._capture_active = False
        self.service._schedule_local_followup()
        await asyncio.sleep(0)
        self.service.microphone.arm_utterance.assert_not_called()

    async def test_cancellation_check_stop_or_new_talk_cannot_late_arm_local_reply_followup(self):
        actions = ({"action": "cancel"}, {"action": "microphone_check"},
                   {"action": "listen", "enabled": False}, {"action": "talk"})
        for action in actions:
            with self.subTest(action=action):
                await self.enable_followup_listener()
                release = asyncio.Event()
                def schedule(_text):
                    self.service.speech_task = asyncio.create_task(release.wait())
                self.service.schedule_speech = schedule
                async def start_capture():
                    if self.service.microphone.task is None:
                        self.service.microphone.task = asyncio.create_task(asyncio.Event().wait())
                self.service.microphone.start = start_capture
                self.service.microphone.start_check = AsyncMock()
                task, event = await self.begin(source="microphone")
                await self.ack(event)
                await task
                audio = self.service.speech_task
                await self.service.action(action)
                expected = self.service.microphone.arm_utterance.call_count
                release.set()
                await asyncio.gather(audio, return_exceptions=True)
                await asyncio.sleep(0)
                self.assertEqual(self.service.microphone.arm_utterance.call_count, expected)
                await self.service.clear_talk_timer()

    async def test_scheduled_local_followup_is_fenced_by_generations_and_explicit_speech_stop(self):
        for changed in ("talk_generation", "speech_stop_epoch"):
            await self.enable_followup_listener()
            self.service._schedule_local_followup()
            setattr(self.service, changed, getattr(self.service, changed) + 1)
            await asyncio.sleep(0)
            self.service.microphone.arm_utterance.assert_not_called()
        await self.enable_followup_listener()
        self.service._schedule_local_followup()
        self.service.desktop.cancel()
        await asyncio.sleep(0)
        self.service.microphone.arm_utterance.assert_not_called()

    async def test_missing_handshake_and_unsupported_capability_preserve_codex_fallback(self):
        await self.service.action({"action": "desktop_capabilities", "actions": []})
        await self.service._text("открывай Telegram", "text", None)
        await self.service.action({"action": "desktop_capabilities", "actions": ["open_section"]})
        await self.service._text("pause music", "text", None)
        self.assertEqual(self.service.bridge.run.await_count, 2)
        self.assertFalse(any(e["event"] == "desktop_action" for e in self.events))

    async def test_restricted_or_missing_access_mode_cannot_bypass_codex_even_with_forged_capabilities(self):
        for mode in ("read-only", "workspace-write", None):
            with self.subTest(mode=mode):
                if mode is None:
                    self.service.config.pop("accessMode", None)
                else:
                    self.service.config["accessMode"] = mode
                await self.service.action({"action": "desktop_capabilities", "actions": ["open_section", "media_control"]})
                await self.service._text("открывай Telegram", "microphone", None)
                await self.service._text("pause music", "text", None)
        self.assertEqual(self.service.bridge.run.await_count, 6)
        self.assertFalse(any(e["event"] == "desktop_action" for e in self.events))

    async def test_negation_and_telegram_source_fall_through_unchanged(self):
        for phrase, source in (("не открывай Telegram", "microphone"), ("открывай Telegram", "telegram")):
            await self.service._text(phrase, source, None)
        self.assertEqual(self.service.bridge.run.await_count, 2)

    async def test_host_failure_and_timeout_never_retry_via_codex(self):
        task, event = await self.begin(source="microphone")
        await self.ack(event, ok=False, message="No native section available")
        await task
        with patch("desktop_actions.TIMEOUT_SECONDS", .01):
            task, event = await self.begin()
            await task
        await self.ack(event)  # Late acknowledgement cannot alter the outcome.
        self.service.bridge.run.assert_not_awaited()
        self.assertEqual(sum(e["event"] == "desktop_action" for e in self.events), 2)
        self.assertTrue(any(e.get("state") == "error" for e in self.events))
        self.assertTrue(any(e["event"] == "test_speech" for e in self.events))

    async def test_cancel_fences_stale_acknowledgement_and_new_request_has_fresh_identity(self):
        first, event = await self.begin()
        await self.service.action({"action": "cancel"})
        await first
        second, fresh = await self.begin()
        self.assertNotEqual(event["requestId"], fresh["requestId"])
        await self.ack(event)
        self.assertFalse(second.done())
        await self.ack(fresh)
        await second
        self.service.bridge.run.assert_not_awaited()
        self.assertEqual(fresh["sequence"], 2)

    async def test_pending_action_is_bounded_and_does_not_queue_or_fall_back(self):
        first, event = await self.begin()
        await self.service._text("open YouTube", "text", "second")
        self.assertEqual(sum(e["event"] == "desktop_action" for e in self.events), 1)
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.events[-1]["value"])
        await self.ack(event)
        await first

    async def test_cancel_after_receipt_but_before_continuation_does_not_speak_late_success(self):
        task, event = await self.begin(source="microphone")
        self.service.desktop.receive(dict(requestId=event["requestId"], ok=True, state="completed", message="Done"))
        self.service.desktop.cancel()
        await task
        self.assertFalse(any(e["event"] == "test_speech" for e in self.events))
        self.assertFalse(any(e.get("state") == "completed" for e in self.events))
        self.service.bridge.run.assert_not_awaited()

    async def test_cancel_fences_a_queued_text_command_before_its_task_can_dispatch(self):
        self.service.submit("открывай Telegram", "text")
        await self.service.action({"action": "cancel"})
        await asyncio.gather(*tuple(self.service.tasks))
        self.assertFalse(any(e["event"] == "desktop_action" for e in self.events))
        self.service.bridge.run.assert_not_awaited()

    async def test_listen_off_fences_queued_non_one_shot_microphone_commands(self):
        self.service.wake_enabled = True
        self.service.submit("открывай Telegram", "microphone")
        await self.service.action({"action": "listen", "enabled": False})
        await asyncio.gather(*tuple(self.service.tasks))
        self.assertFalse(any(e["event"] == "desktop_action" for e in self.events))
        self.service.bridge.run.assert_not_awaited()

    async def test_capability_revocation_cancels_queued_intent_without_codex_fallback(self):
        self.service.submit("открывай Telegram", "text")
        await self.service.action({"action": "desktop_capabilities", "actions": []})
        await asyncio.gather(*tuple(self.service.tasks))
        self.assertFalse(any(e["event"] == "desktop_action" for e in self.events))
        self.service.bridge.run.assert_not_awaited()

    async def test_queued_nonlocal_microphone_text_is_fenced_before_check_stop_new_talk_cancel_or_reset(self):
        mic = self.service.microphone
        mic.start, mic.stop, mic.start_check, mic.stop_check = AsyncMock(), AsyncMock(), AsyncMock(), AsyncMock()
        self.service.config["fastConversation"] = True
        actions = ({"action": "microphone_check"}, {"action": "listen", "enabled": False},
                   {"action": "talk"}, {"action": "cancel"}, {"action": "reset"})
        for action in actions:
            with self.subTest(action=action):
                self.service.capture_blocked = False
                self.service.talk_once = False
                self.service.wake_enabled = True
                self.service.submit("создай файл review-note.txt с текстом hello", "microphone")
                await self.service.action(action)
                await asyncio.gather(*tuple(self.service.tasks), return_exceptions=True)
                self.service.bridge.run.assert_not_awaited()
        self.assertFalse(any(e["event"] == "desktop_action" for e in self.events))

    async def test_cancel_and_stop_fence_microphone_text_before_waiting_for_capture_lock(self):
        self.service.microphone.start, self.service.microphone.stop = AsyncMock(), AsyncMock()
        for action in ({"action": "cancel"}, {"action": "listen", "enabled": False}):
            self.service.capture_blocked = False
            self.service.wake_enabled = True
            self.service.talk_once = False
            await self.service.talk_lock.acquire()
            async def release_lock():
                await asyncio.sleep(0)
                self.service.talk_lock.release()
            release = asyncio.create_task(release_lock())
            self.service.submit("создай файл review-note.txt с текстом hello", "microphone")
            await self.service.action(action)
            await release
            await asyncio.gather(*tuple(self.service.tasks), return_exceptions=True)
            self.service.bridge.run.assert_not_awaited()

    async def test_closed_service_cannot_launch_queued_microphone_or_typed_codex_requests(self):
        self.service.submit("создай файл review-note.txt с текстом hello", "microphone")
        self.service.submit("ordinary typed question", "text")
        await self.service.close()
        self.service.bridge.run.assert_not_awaited()

    async def test_typed_nonlocal_request_is_preserved_when_microphone_capture_is_stopped(self):
        self.service.submit("ordinary typed question", "text")
        await self.service.action({"action": "listen", "enabled": False})
        await asyncio.gather(*tuple(self.service.tasks))
        self.service.bridge.run.assert_awaited_once_with(0, "ordinary typed question")

    async def test_mic_cancel_during_fast_speech_cleanup_cannot_start_codex_afterwards(self):
        self.service.config["fastConversation"] = True
        self.service.config["speechEnabled"] = False
        core = SimpleNamespace(busy=False, run=AsyncMock(), close=AsyncMock(), cancel=AsyncMock())
        self.service.core = core
        self.service.bridge = ObservedBridge(self.service, core, 0)
        entered, release = asyncio.Event(), asyncio.Event()
        async def stop_speech():
            entered.set()
            await release.wait()
        self.service.stop_speech = stop_speech
        self.service.submit("создай файл review-note.txt с текстом hello", "microphone")
        await asyncio.wait_for(entered.wait(), 1)
        await self.service.action({"action": "listen", "enabled": False})
        release.set()
        await asyncio.gather(*tuple(self.service.tasks), return_exceptions=True)
        core.run.assert_not_awaited()

    async def test_malformed_receipt_cannot_be_success_and_capabilities_are_strict(self):
        for actions in (None, "open_section", ["shell"], ["open_section", "open_section"], [True]):
            before = self.service.desktop.capabilities
            await self.service.action({"action": "desktop_capabilities", "actions": actions})
            self.assertEqual(self.service.desktop.capabilities, before)
        task, event = await self.begin()
        await self.service.action(dict(action="desktop_result", requestId=event["requestId"], ok="true", state="completed"))
        await task
        self.assertFalse(any(e.get("state") == "completed" for e in self.events))
        self.service.bridge.run.assert_not_awaited()

    async def test_one_shot_capture_stops_before_host_action_is_dispatched(self):
        self.service.config["fastConversation"] = True
        self.service.microphone.start = AsyncMock()
        self.service.microphone.stop = AsyncMock()
        await self.service.action({"action": "talk"})
        await self.service.clear_talk_timer()
        self.service.submit("открывай Telegram", "microphone")
        async def wait():
            while not self.service.desktop.pending:
                await asyncio.sleep(0)
        await asyncio.wait_for(wait(), 1)
        self.service.microphone.stop.assert_awaited_once()
        event = [e for e in self.events if e["event"] == "desktop_action"][-1]
        await self.ack(event)
        await asyncio.gather(*tuple(self.service.tasks))
        self.service.bridge.run.assert_not_awaited()

    async def test_microphone_target_configuration_is_bounded_and_rejects_control_characters(self):
        path = Path(self.temp.name) / "config.json"
        for value in ("", "alsa_input.pci-0000_00_1f.3.analog-stereo"):
            path.write_text(json.dumps({"microphoneTarget": value}))
            self.assertEqual(read_config(path)["microphoneTarget"], value)
        for value in (None, 2, "a" * 257, "bad\nname", "bad\x00name", "bad\x85name", "-bad", " bad", "bad\u200bname"):
            path.write_text(json.dumps({"microphoneTarget": value}))
            with self.assertRaises(ConfigurationError):
                read_config(path)

    async def test_device_discovery_is_explicit_bounded_background_and_shutdown_fenced(self):
        entered, release = asyncio.Event(), asyncio.Event()
        async def discover():
            entered.set()
            await release.wait()
            return dict(devices=[dict(id="node.name", name="Built-in microphone")], error="")
        with patch.dict(sys.modules, {"microphone_devices": SimpleNamespace(discover_microphones=discover)}):
            await asyncio.wait_for(self.service.action({"action": "microphone_devices"}), .5)
            await entered.wait()
            first = self.service.microphone_devices_task
            await self.service.action({"action": "microphone_devices"})
            self.assertIs(self.service.microphone_devices_task, first)
            release.set()
            await first
        self.assertTrue(any(e["event"] == "microphone_devices" and e["devices"][0]["id"] == "node.name" for e in self.events))
        self.service.bridge.run.assert_not_awaited()

    async def test_microphone_check_is_explicit_background_only_and_keeps_listening_preference(self):
        mic = self.service.microphone
        mic.start_check, mic.stop_check = AsyncMock(), AsyncMock()
        mic.start, mic.stop = AsyncMock(), AsyncMock()
        await self.service.action({"action": "microphone_check"})
        mic.start_check.assert_awaited_once_with(seconds=8, resume_listener=False)
        self.assertFalse(self.service.wake_enabled)
        self.assertTrue(self.service.capture_blocked)
        self.assertIsNone(self.service.talk_timer)
        self.assertEqual(self.service.messages, [])
        self.service.bridge.run.assert_not_awaited()
        self.assertFalse(any(event["event"] == "desktop_action" for event in self.events))

    async def test_check_cancel_restores_only_the_previously_enabled_listener(self):
        mic = self.service.microphone
        mic.start_check, mic.stop_check = AsyncMock(), AsyncMock()
        mic.start, mic.stop = AsyncMock(), AsyncMock()
        self.service.wake_enabled = True
        await self.service.action({"action": "microphone_check"})
        mic.start_check.assert_awaited_once_with(seconds=8, resume_listener=True)
        await self.service.action({"action": "microphone_check_cancel"})
        mic.stop_check.assert_awaited_once()
        mic.start.assert_awaited_once()
        self.assertTrue(self.service.wake_enabled)
        self.assertFalse(self.service.capture_blocked)

    async def test_new_talk_cancels_isolated_microphone_check_before_arming_commands(self):
        self.service.config["fastConversation"] = True
        mic = self.service.microphone
        order = []
        async def stop_check(): order.append("check stopped")
        async def start(): order.append("normal capture started")
        mic.stop_check, mic.start, mic.stop = stop_check, start, AsyncMock()
        mic.arm_utterance = lambda _seconds: order.append("command armed")
        await self.service.action({"action": "talk"})
        self.assertEqual(order, ["check stopped", "normal capture started", "command armed"])
        self.service.bridge.run.assert_not_awaited()

    async def test_check_cancel_during_speech_cleanup_prevents_late_check_start(self):
        self.service.config["fastConversation"] = True
        capture = [False]
        async def start_capture(): capture[0] = True
        async def stop_capture(): capture[0] = False
        self.service.microphone.start = start_capture
        self.service.microphone.stop = stop_capture
        await self.service.action({"action": "talk"})
        self.assertTrue(capture[0])
        entered, release = asyncio.Event(), asyncio.Event()
        async def stop_speech():
            entered.set()
            await release.wait()
        self.service.stop_speech = stop_speech
        self.service.microphone.start_check = AsyncMock()
        self.service.microphone.stop_check = AsyncMock()
        start = asyncio.create_task(self.service.action({"action": "microphone_check"}))
        await asyncio.wait_for(entered.wait(), 1)
        await self.service.action({"action": "microphone_check_cancel"})
        self.assertFalse(capture[0])
        self.assertIsNone(self.service.talk_timer)
        self.assertFalse(self.service.talk_once)
        release.set()
        await asyncio.wait_for(start, 1)
        self.service.microphone.start_check.assert_not_awaited()
        self.service.bridge.run.assert_not_awaited()


if __name__ == "__main__":
    unittest.main()
