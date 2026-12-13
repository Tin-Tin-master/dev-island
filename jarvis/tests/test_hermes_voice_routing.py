import asyncio
from pathlib import Path
import tempfile
import unittest
from unittest.mock import AsyncMock, patch

from island_service import JarvisService


class HermesWithLiveVoiceTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        root = Path(directory.name)
        self.events = []
        self.service = JarvisService(
            {"assistantEngine": "hermes", "voiceProvider": "gemini-live",
             "project": str(root), "stateDirectory": str(root / "state"),
             "accessMode": "danger-full-access", "speechEnabled": False},
            self.events.append,
        )
        self.addAsyncCleanup(self.service.close)
        self.assertTrue(await self.service.start())

    async def test_typed_hermes_and_local_desktop_do_not_open_gemini(self):
        async def send(text):
            await self.service.action({"action": "text", "text": text, "id": text})
            await asyncio.wait_for(asyncio.gather(*self.service.tasks), 2)

        def acknowledge(event):
            self.events.append(event)
            if event.get("event") == "desktop_action":
                self.service.desktop.receive({"requestId": event["requestId"], "ok": True,
                                              "state": "requested", "message": "Requested"})

        self.service.emit_callback = acknowledge
        await self.service.action({"action": "desktop_capabilities", "actions": ["open_section"]})
        with (patch.object(self.service.core, "run", AsyncMock(return_value="Привет!")) as hermes,
              patch.object(self.service.live, "open", AsyncMock()) as live):
            await send("Как дела?")
            await send("Посчитай семь плюс пять")
            await send("Открывай Telegram")
            hermes.assert_awaited_once_with(self.service.bridge.chat_id, "Как дела?")
            live.assert_not_awaited()

        answers = [event["text"] for event in self.events
                   if event.get("event") == "message" and event.get("role") == "assistant"]
        self.assertEqual(answers[:2], ["Привет!", "12."])
        self.assertEqual(len(answers), 3)
        self.assertTrue(any(event.get("event") == "desktop_action" and event["target"] == "telegram"
                            for event in self.events))
        self.assertTrue(any(event.get("route") == "hermes" and event.get("state") == "answered"
                            for event in self.events))

    async def test_explicit_live_microphone_still_selects_gemini(self):
        with (patch.object(self.service.live, "open", AsyncMock()) as live,
              patch.object(self.service.core, "run", AsyncMock()) as hermes):
            await self.service.action({"action": "voice_start"})
            await asyncio.wait_for(asyncio.gather(*self.service.tasks), 2)
            live.assert_awaited_once_with(microphone=True)
            hermes.assert_not_awaited()
