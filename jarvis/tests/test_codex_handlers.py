from datetime import datetime, timezone
import unittest
from unittest.mock import AsyncMock

from aiogram import Bot, Dispatcher, F, types
from aiogram.client.session.base import BaseSession

from codex_handlers import register_codex_handlers
import test_codex_bridge as bridge_tests


class RecordingSession(BaseSession):
    def __init__(self):
        super().__init__()
        self.calls = []

    async def close(self):
        pass

    async def make_request(self, bot, method, timeout=None):
        self.calls.append(method)
        if method.__api_method__ == "sendChatAction":
            return True
        return types.Message(message_id=999, date=datetime.now(timezone.utc),
                             chat=types.Chat(id=7, type="private"), text="sent")

    async def stream_content(self, *args, **kwargs):
        if False:
            yield b""


class HandlerTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        bridge_tests.BridgeTests.setUp(self)
        self.session = RecordingSession()
        self.bot = Bot("123456:offline-test-token", session=self.session)
        self.dp = Dispatcher()
        register_codex_handlers(self.dp, self.bot, 7, self.bridge)
        self.legacy_calls = []

        @self.dp.message(F.text)
        async def legacy(message):
            self.legacy_calls.append(message.text)

    async def send(self, text, user=7, chat_type="private"):
        update = types.Update(update_id=1, message=types.Message(
            message_id=1, date=datetime.now(timezone.utc),
            chat=types.Chat(id=7, type=chat_type),
            from_user=types.User(id=user, is_bot=False, first_name="Test"), text=text,
        ))
        await self.dp.feed_update(self.bot, update)

    async def test_real_dispatch_owner_private_and_legacy_routing(self):
        await self.send("/codex hello", user=8)
        await self.send("/codex hello", chat_type="group")
        self.assertFalse(self.session.calls)
        self.assertFalse((self.project / "capture.json").exists())
        await self.send("jarvis hello")
        self.assertEqual(self.legacy_calls, ["jarvis hello"])
        await self.send("/ai codex")
        await self.send("explain shutdown and cpu status")
        self.assertEqual(self.legacy_calls, ["jarvis hello"])
        self.assertTrue(any("Պատասխան՝ explain shutdown" in (getattr(c, "text", "") or "")
                            for c in self.session.calls))
        await self.send("/ai auto")
        await self.send("legacy again")
        self.assertEqual(self.legacy_calls[-1], "legacy again")

    async def test_real_dispatch_project_reset_and_markdown(self):
        await self.send("/codex int main() { x_y(); }")
        responses = [c for c in self.session.calls if getattr(c, "text", "").startswith("Պատասխան՝")]
        self.assertTrue(responses)
        self.assertIsNone(responses[-1].parse_mode)
        self.assertIsNotNone(self.bridge.state(7)["thread_id"])
        await self.send("/codex_reset")
        self.assertIsNone(self.bridge.state(7)["thread_id"])
        await self.send("/project " + str(self.project))
        self.assertEqual(self.bridge.state(7)["project"], str(self.project))

    async def test_long_answer_sent_as_document(self):
        await self.send("/codex large")
        docs = [c for c in self.session.calls if c.__api_method__ == "sendDocument"]
        self.assertEqual(len(docs), 1)
        self.assertEqual(len(docs[0].document.data), 200000)

    async def test_bridge_error_is_returned_without_provider_fallback(self):
        self.bridge.run = AsyncMock(side_effect=RuntimeError("offline simulated error"))
        with self.assertLogs("codex_handlers", level="ERROR"):
            await self.send("/codex hello")
        self.assertTrue(any("կապի սխալ" in (getattr(c, "text", "") or "") for c in self.session.calls))
        self.assertFalse(self.legacy_calls)
