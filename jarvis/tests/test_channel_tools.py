"""Exercise the installed worker's local-tool routes through real aiogram dispatch."""
import asyncio
from datetime import datetime, timezone
import importlib.util
import json
import os
from pathlib import Path
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import AsyncMock, Mock, PropertyMock, patch

from aiogram import types
from island_service import JarvisService
import island_runtime
from test_codex_handlers import RecordingSession


class PairedIslandFixture(unittest.IsolatedAsyncioTestCase):
    worker_options = {}

    async def asyncSetUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        environment = patch.dict(os.environ, {
            "JARVIS_STATE_DIR": str(self.root / "legacy"), "JARVIS_ENV_FILE": str(self.root / "absent"),
            "BOT_TOKEN": "123456:offline-test-token", "ALLOWED_USER_ID": "7",
        })
        environment.start()
        self.addCleanup(environment.stop)
        self.events = []
        self.service = JarvisService({
            "stateDirectory": str(self.root / "island"), "project": str(self.root),
            "command": "/bin/false", "language": "ru", "accessMode": "danger-full-access",
            "speechEnabled": False, **self.worker_options,
        }, self.events.append)
        self.assertTrue(await self.service.start())
        self.addAsyncCleanup(self.service.close)
        self.service.config["telegramEnabled"] = True  # inject updates without starting a network poller
        self.service.core.run = AsyncMock(return_value="provider reply")
        source = Path(__file__).resolve().parents[1] / "bot.py"
        spec = importlib.util.spec_from_file_location("island_paired_bot_fixture", source)
        self.module = importlib.util.module_from_spec(spec)
        with patch.object(island_runtime, "bridge", self.service.bridge):
            spec.loader.exec_module(self.module)
        self.session = RecordingSession()
        self.module.bot.session = self.session
        self.addAsyncCleanup(self.session.close)

        async def download(voice, destination):
            Path(destination).write_bytes(b"offline voice fixture")
        self.module.bot.download = AsyncMock(side_effect=download)
        self.module.run_bash_command = AsyncMock(return_value="fixture shell result")

    async def telegram(self, text=None, *, transcript=None, actor=7, chat=7, kind="private"):
        fields = {"text": text} if transcript is None else {
            "voice": types.Voice(file_id="voice", file_unique_id="unique", duration=1, file_size=10)}
        update = types.Update(update_id=1, message=types.Message(
            message_id=1, date=datetime.now(timezone.utc), from_user=types.User(id=actor, is_bot=False, first_name="Test"),
            chat=types.Chat(id=chat, type=kind), **fields))
        self.session.calls.clear()
        with patch.object(island_runtime, "transcribe", AsyncMock(return_value=transcript)):
            await self.service._feed_update(self.module, update)
        self.assertIsNone(island_runtime.telegram_tools.get())
        return [call.text for call in self.session.calls if call.__api_method__ == "sendMessage"]

    async def island(self, text, source="text"):
        if source == "text":
            await self.service.action({"action": "text", "text": text, "id": "fixture"})
        else:
            self.service.submit(text, source, "fixture")
        await asyncio.wait_for(asyncio.gather(*tuple(self.service.tasks)), 2)
        return self.service.messages[-1]["text"]


class ChannelToolTests(PairedIslandFixture):
    async def test_paired_notes_share_across_four_inputs_without_plain_chat_history(self):
        self.assertIn("#1", await self.island("Save note: Tea in the drawer"))
        self.assertIn("Tea in the drawer", (await self.telegram("Find notes: tea"))[-1])
        self.assertIn("#2", (await self.telegram(transcript="Запиши заметку: Русский чай"))[-1])
        self.assertIn("Русский чай", await self.island("Мои заметки", "microphone"))
        self.assertIn("type:", (await self.telegram(transcript="Clear all notes"))[-1])
        self.assertIn("Tea in the drawer", (await self.telegram("Show note 1"))[-1])
        self.assertIn("Deleted note #1", (await self.telegram("Forget note 1"))[-1])
        self.assertNotIn("Tea in the drawer", await self.island("My notes"))
        self.assertEqual(await self.island("What is 7 plus 5?"), "12.")
        disk = json.loads((self.service.directory / "island-history.json").read_text())
        self.assertEqual([item["text"] for item in disk], ["What is 7 plus 5?", "12."])
        self.service.core.run.assert_not_awaited()

    async def test_owner_chat_gate_and_access_modes(self):
        for scope in ({"actor": 8}, {"kind": "group"}, {"chat": 8}):
            self.assertEqual(await self.telegram("Save note: hidden", **scope), [])
            self.assertEqual(await self.telegram(transcript="Save note: hidden", **scope), [])
        self.module.bot.download.assert_not_awaited()
        self.assertFalse((self.service.directory / "notes.sqlite3").exists())
        self.assertIn("#1", (await self.telegram("Save note: private text"))[-1])
        self.service.config["accessMode"] = "read-only"
        self.assertIn("private text", (await self.telegram("Show note 1"))[-1])
        self.assertIn("Full computer access", (await self.telegram("Clear all notes"))[-1])
        self.service.bridge.chat_id = self.module.ALLOWED_USER_ID = 8
        self.assertNotIn("private text", (await self.telegram("My notes", actor=8, chat=8))[-1])
        self.service.config["telegramEnabled"] = False
        self.assertEqual(await self.telegram("My notes", actor=8, chat=8), [])
        self.service.core.run.assert_not_awaited()

    async def test_tool_discovery_and_calculator_do_not_open_or_speak_on_laptop(self):
        await self.service.action({"action": "desktop_capabilities", "actions": ["open_section", "media_control"]})
        self.assertIn("Open Telegram", await self.island("What can you do?"))
        self.service.schedule_speech = Mock()
        self.service._schedule_local_followup = Mock()
        self.events.clear()
        for backend in ("auto", "codex"):
            self.service.bridge.set_backend(7, backend)
            help_text = (await self.telegram("What can you do?"))[-1]
            self.assertIn("My notes", help_text)
            self.assertIn("/menu", help_text)
            self.assertIn("/math", help_text)
            for local_only in ("Open Telegram", "mode", "/skill", "Remind me"):
                self.assertNotIn(local_only, help_text)
            self.assertEqual(await self.telegram("What is 7 plus 5?"), ["12."])
            self.assertEqual(await self.telegram("/math sqrt(81)"), ["9."])
            self.assertIn("sqrt(81)", (await self.telegram("/math"))[-1])
            self.assertEqual((await self.telegram(transcript="Сколько будет семь плюс два?"))[-1], "9.")
        self.assertFalse(any(event["event"] in ("desktop_action", "message") for event in self.events))
        self.service.schedule_speech.assert_not_called()
        self.service._schedule_local_followup.assert_not_called()
        self.service.core.run.assert_not_awaited()
        self.assertIn("provider reply", await self.telegram("/codex What is 7 plus 5?"))
        self.assertIn("What is 7 plus 5?", self.service.core.run.await_args.args[1])
        self.assertIn("provider reply", await self.telegram("Start work mode"))
        self.assertFalse(any(event["event"] == "desktop_action" for event in self.events))

    async def test_cancelled_or_stale_input_cannot_write_a_queued_local_note(self):
        self.service.submit("Save note: queued")
        await self.service.action({"action": "cancel"})
        await asyncio.gather(*tuple(self.service.tasks))
        await self.service._text("Save note: stale voice", "microphone", "stale",
                                 capture_generation=self.service.talk_generation - 1)
        self.assertFalse((self.service.directory / "notes.sqlite3").exists())
        self.assertEqual(await self.island("My notes"), "No matching notes.")
        self.service.core.run.assert_not_awaited()

    async def test_power_commands_in_auto_backend_require_an_affirmative_whole_request(self):
        self.service.bridge.set_backend(7, "auto")
        for text in ("Please explain shutdown", "do not hibernate", "How does nixos-rebuild work?"):
            await self.telegram(text)
        self.module.run_bash_command.assert_not_awaited()
        await self.telegram("NIXOS-REBUILD!")
        self.module.run_bash_command.assert_awaited_once_with("sudo nixos-rebuild switch --flake /etc/nixos/#nixos")
        self.module.run_bash_command.reset_mock()
        await self.telegram("/hibernate")
        self.module.run_bash_command.assert_awaited_once_with("sudo /run/current-system/sw/bin/systemctl hibernate")


class HermesChannelTests(PairedIslandFixture):
    worker_options = {"assistantEngine": "hermes", "hermesCommand": "/unused/fixture/hermes"}

    async def test_active_hermes_bridge_is_shared_by_text_voice_and_owner_telegram(self):
        self.service.core.run.side_effect = ["first", "second", "third", "fourth"]
        self.assertEqual(await self.island("inch ka chka"), "first")
        self.assertEqual(await self.island("А что ты посоветуешь?", "microphone"), "second")
        self.assertIn("third", await self.telegram("Как дела?"))
        self.assertIn("fourth", await self.telegram(transcript="Давай поговорим"))
        self.assertEqual([call.args[0] for call in self.service.core.run.await_args_list], [7] * 4)
        self.assertTrue(all("User message:" in call.args[1] for call in self.service.core.run.await_args_list))
        routes = [event["route"] for event in self.events
                  if event["event"] == "command_trace" and event["state"] == "answered"]
        self.assertEqual(routes, ["hermes", "hermes"])
        self.assertEqual(await self.island("/math sqrt(81)"), "9.")
        self.assertEqual(await self.telegram("from group", kind="group"), [])
        self.assertEqual(await self.telegram(transcript="untrusted", actor=8), [])
        self.assertEqual(self.service.core.run.await_count, 4)
        self.assertIn("Settings", (await self.telegram("/ai auto"))[-1])
        self.assertEqual(self.service.bridge.state(7)["backend"], "hermes")
        self.assertIn("/hermes", (await self.telegram("/hermes"))[-1])
        self.assertEqual(self.service.core.run.await_count, 4)


    async def test_one_shot_talk_without_streaming_and_busy_hermes_followup(self):
        mic = SimpleNamespace(start=AsyncMock(), stop=AsyncMock(), arm_utterance=Mock())
        with patch.object(self.service, "microphone", mic):
            await self.service.action({"action": "talk"})
            self.assertTrue(self.service.talk_once)
            mic.start.assert_awaited_once()
            mic.arm_utterance.assert_called_once()
            self.assertEqual(await self.island("Как прошёл день?", "microphone"), "provider reply")
            self.assertFalse(self.service.talk_once)
            mic.stop.assert_awaited_once()
        self.service.config["fastConversation"] = True
        before = list(self.service.messages)
        with patch.object(type(self.service.core), "busy", new_callable=PropertyMock, return_value=True):
            await self.service._text("Второй вопрос", "text", "busy")
        self.assertEqual(self.service.messages, before)
        self.assertIn("Wait", self.events[-1]["message"])
        self.service.core.run.assert_awaited_once()
        await self.service._text("/codex second question", "text", "wrong-provider")
        self.assertTrue(any(e.get("event") == "error" and e.get("id") == "wrong-provider" for e in self.events))
        self.service.core.run.assert_awaited_once()


if __name__ == "__main__":
    unittest.main()
