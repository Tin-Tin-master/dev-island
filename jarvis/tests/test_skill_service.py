"""Exercise bundled skills at the worker protocol boundary with a controlled host."""
import asyncio
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, Mock

from island_service import JarvisService, MAX_MESSAGES, ObservedBridge


class LocalToolServiceTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.events = []
        self.requests = asyncio.Queue()
        self.service = JarvisService({
            "stateDirectory": temp.name, "language": "ru", "speechEnabled": False,
            "accessMode": "danger-full-access",
        }, self.emit)
        self.service.core = SimpleNamespace(busy=False, cancel=AsyncMock(), close=AsyncMock())
        self.service.bridge = SimpleNamespace(run=AsyncMock(), cancel=AsyncMock())
        await self.capabilities("open_section", "media_control")

    async def asyncTearDown(self):
        await self.service.close()

    def emit(self, event):
        self.events.append(event)
        if event["event"] == "desktop_action":
            self.requests.put_nowait(event)

    async def capabilities(self, *tools):
        await self.service.action({"action": "desktop_capabilities", "actions": list(tools)})

    async def run_text(self, text):
        await self.service.action({"action": "text", "id": "island-test", "text": text})
        await self.finish()

    async def finish(self):
        await asyncio.wait_for(asyncio.gather(*tuple(self.service.tasks)), 1)

    async def request(self, action, target):
        event = await asyncio.wait_for(self.requests.get(), 1)
        self.assertEqual((event["action"], event["target"]), (action, target))
        return event

    async def ack(self, event, ok=True, state="requested", message="Accepted"):
        await self.service.action({"action": "desktop_result", "requestId": event["requestId"],
                                   "ok": ok, "state": state, "message": message})

    async def test_music_scene_waits_for_each_receipt_and_reports_each_truthfully(self):
        await self.service.action({"action": "text", "text": "Start music mode", "id": "mix"})
        first = await self.request("open_section", "music")
        self.assertTrue(self.requests.empty())
        self.assertEqual(len(self.service.messages), 1)
        await self.ack(first)
        second = await self.request("media_control", "play")
        self.assertGreater(second["sequence"], first["sequence"])
        self.assertNotEqual(first["requestId"], second["requestId"])
        await self.ack(first, state="completed")
        self.assertEqual(len(self.service.messages), 1)
        await self.ack(second, state="completed")
        await self.finish()
        self.service.bridge.run.assert_not_awaited()
        self.assertEqual(self.service.messages[-1]["text"], "Попросил Island открыть раздел «Музыка». Воспроизведение запущено.")
        self.assertEqual([e["state"] for e in self.events if e.get("channel") == "desktop"],
                         ["executing", "executing", "requested"])
        self.assertEqual([e["id"] for e in self.events if e["event"] == "message"], ["mix", "mix"])
        trace = [e for e in self.events if e["event"] == "command_trace"]
        self.assertEqual([(e["route"], e["state"]) for e in trace],
                         [("pending", "accepted"), ("desktop", "executing"), ("desktop", "executing"), ("desktop", "requested")])
        self.assertTrue(all(set(e) == {"event", "sequence", "source", "route", "state", "elapsedMs"} for e in trace))
        self.assertTrue(all(e["source"] == "text" and e["elapsedMs"] >= 0 and e["sequence"] == 1 for e in trace))

    async def test_newer_voice_command_suppresses_an_older_model_completion(self):
        started, release = asyncio.Event(), asyncio.Event()

        async def model_reply(chat_id, text):
            started.set()
            await release.wait()
            return "private reply"

        self.service.core.run = model_reply
        self.service.bridge = ObservedBridge(self.service, self.service.core, 0)
        old = asyncio.create_task(self.service._text("private question", "text", "previous"))
        try:
            await asyncio.wait_for(started.wait(), 1)
            await self.service._text("Сколько будет 7 плюс 5", "microphone", None)
        finally:
            release.set()
            await old
        await self.service._text("private remote question", "telegram", None)
        trace = [e for e in self.events if e["event"] == "command_trace"]
        self.assertEqual([(e["sequence"], e["source"], e["state"], e["route"]) for e in trace],
                         [(1, "text", "accepted", "pending"), (1, "text", "executing", "codex"),
                          (2, "microphone", "accepted", "pending"), (2, "microphone", "answered", "local")])
        await self.service._text("another private question", "text", "next")
        trace = [e for e in self.events if e["event"] == "command_trace"]
        self.assertEqual((trace[-1]["sequence"], trace[-1]["state"], trace[-1]["route"]), (3, "answered", "codex"))

    async def test_failed_media_step_keeps_first_receipt_and_never_retries(self):
        self.service.submit("Включи музыкальный режим", "microphone")
        await self.ack(await self.request("open_section", "music"))
        await self.ack(await self.request("media_control", "play"), ok=False, message="Select a player")
        await self.finish()
        reply = self.service.messages[-1]["text"]
        self.assertIn("Попросил Island открыть раздел «Музыка»", reply)
        self.assertIn("2/2", reply)
        self.assertNotIn("Выполнено", reply)
        self.assertTrue(any("Select a player" in e.get("message", "") and e.get("state") == "error"
                            for e in self.events))
        self.assertTrue(self.requests.empty())
        self.service.bridge.run.assert_not_awaited()
        trace = [e for e in self.events if e["event"] == "command_trace"]
        self.assertEqual((trace[-1]["source"], trace[-1]["route"], trace[-1]["state"]), ("microphone", "desktop", "error"))

    async def test_first_step_failure_stops_music_before_play(self):
        self.service.submit("Start music mode")
        await self.ack(await self.request("open_section", "music"), ok=False, message="Page unavailable")
        await self.finish()
        self.assertIn("1/2", self.service.messages[-1]["text"])
        self.assertTrue(self.requests.empty())
        self.service.bridge.run.assert_not_awaited()

    async def test_cancel_or_revoke_after_first_receipt_before_continuation_never_starts_play(self):
        for action in ({"action": "cancel"}, {"action": "desktop_capabilities", "actions": ["open_section"]}):
            with self.subTest(action=action):
                await self.capabilities("open_section", "media_control")
                self.service.submit("Start music mode")
                await self.ack(await self.request("open_section", "music"))
                await self.service.action(action)
                await self.finish()
                self.assertTrue(self.requests.empty())
                self.assertIn("отменено", self.service.messages[-1]["text"])
        self.service.bridge.run.assert_not_awaited()

    async def test_work_scene_uses_one_shot_capture_and_preserves_spoken_phrase(self):
        self.service.config["fastConversation"] = True
        self.service.microphone.start = AsyncMock()
        self.service.microphone.stop = AsyncMock()
        await self.service.action({"action": "talk"})
        self.service.submit("Включи рабочий режим.", "microphone")
        event = await self.request("open_section", "notion")
        self.service.microphone.stop.assert_awaited_once()
        self.assertEqual(self.service.messages[0]["text"], "Включи рабочий режим.")
        await self.ack(event, state="completed")
        await self.finish()
        self.assertEqual(self.service.messages[-1]["text"], "Открыл Notion.")
        self.service.bridge.run.assert_not_awaited()

    async def test_ineligible_scenes_return_local_help_without_dispatching_or_delegating(self):
        await self.capabilities("open_section")
        await self.run_text("Start music mode")
        self.assertIn("Dev Island", self.service.messages[-1]["text"])
        await self.capabilities("open_section", "media_control")
        for mode in ("read-only", "workspace-write", None):
            self.service.config["accessMode"] = mode
            await self.run_text("Start work mode")
            self.assertIn("Full computer access", self.service.messages[-1]["text"])
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.requests.empty())
        await self.run_text("Open YouTube")
        self.service.config["accessMode"] = "danger-full-access"
        await self.service._text("Start music mode", "telegram", None)
        await self.run_text("Don't start music mode")
        await self.run_text("Start work mode and open Terminal")
        self.assertEqual(self.service.bridge.run.await_count, 4)
        self.assertTrue(self.requests.empty())

    async def test_queued_scene_revoked_before_start_never_runs_or_falls_back(self):
        self.service.submit("Start music mode")
        await self.capabilities("open_section")
        await self.finish()
        self.assertEqual(self.service.messages, [])
        self.assertTrue(any(e.get("state") == "cancelled" for e in self.events))
        self.assertTrue(self.requests.empty())
        self.service.bridge.run.assert_not_awaited()

    async def test_two_step_scene_stores_only_one_bounded_history_turn(self):
        self.service.messages.extend({"role": "user", "source": "text", "text": str(index)}
                                    for index in range(MAX_MESSAGES))
        self.service.submit("Start music mode")
        await self.ack(await self.request("open_section", "music"))
        await self.ack(await self.request("media_control", "play"))
        await self.finish()
        history = self.service.messages
        self.assertEqual(len(history), MAX_MESSAGES)
        self.assertEqual(history[0]["text"], "2")
        self.assertEqual([entry["role"] for entry in history[-2:]], ["user", "assistant"])
        self.assertEqual(len([e for e in self.events if e["event"] == "message"]), 2)
        self.assertEqual(history[-1]["text"],
                         "Попросил Island открыть раздел «Музыка». Попросил плеер начать воспроизведение.")

    async def test_discovery_without_dispatch_advertises_only_available_scenes(self):
        await self.capabilities("open_section")
        await self.run_text("Что ты умеешь?")
        text = self.service.messages[-1]["text"].casefold()
        self.assertIn("рабочий режим", text)
        self.assertIn("telegram", text)
        self.assertIn("посчитай семь плюс пять", text)
        self.assertNotIn("музыкальный режим", text)
        self.assertNotIn("следующий трек", text)
        await self.capabilities("open_section", "media_control")
        await self.run_text("Какие команды ты знаешь?")
        self.assertIn("Музыкальный режим.", self.service.messages[-1]["text"])
        await self.run_text("What can you do?")
        text = self.service.messages[-1]["text"].casefold()
        for example in ("work mode", "music mode", "next track", "open telegram", "7 plus 5"):
            self.assertIn(example, text)
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.requests.empty())

    async def test_read_only_help_and_arithmetic_need_no_host_or_codex(self):
        self.service.config.update(accessMode="read-only", speechEnabled=True)
        self.service.schedule_speech = Mock()
        for capabilities in ((), ("open_section", "media_control")):
            await self.capabilities(*capabilities)
            await self.run_text("What can you do?")
            help_text = self.service.messages[-1]["text"].casefold()
            self.assertIn("7 plus 5", help_text)
            self.assertNotIn("mode", help_text)
            self.assertNotIn("telegram", help_text)
            self.service.submit("Сколько будет 7 плюс 5", "microphone")
            await self.finish()
            self.assertIn("12", self.service.messages[-1]["text"])
        self.assertEqual(self.service.schedule_speech.call_count, 2)
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.requests.empty())

    async def test_cancel_fences_queued_calculation_and_discovery(self):
        for phrase in ("What is 7 plus 5", "Что ты умеешь?"):
            self.service.submit(phrase, "text")
            await self.service.action({"action": "cancel"})
            await self.finish()
        self.assertEqual(self.service.messages, [])
        self.service.bridge.run.assert_not_awaited()
        self.assertTrue(self.requests.empty())

    async def test_gemini_text_and_telegram_math_keep_their_existing_entry_points(self):
        self.service.live = SimpleNamespace(text=AsyncMock(), close=AsyncMock(), pending=False)
        await self.run_text("What is 7 plus 5")
        self.service.live.text.assert_awaited_once_with("What is 7 plus 5", "island-test")
        await self.service._text("What is 7 plus 5", "telegram", None)
        self.service.bridge.run.assert_awaited_once_with(0, "What is 7 plus 5")
        self.assertTrue(self.requests.empty())
