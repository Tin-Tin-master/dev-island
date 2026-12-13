import importlib.util
import os
from pathlib import Path
import shlex
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, Mock, patch

from codex_bridge import CodexBridge
import island_runtime
from test_codex_handlers import RecordingSession


class LegacyIntegrationTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.environment = patch.dict(os.environ, {"JARVIS_STATE_DIR": str(self.root / "state"), "JARVIS_ENV_FILE": str(self.root / "absent.env"), "BOT_TOKEN": "123456:offline-test-token", "ALLOWED_USER_ID": "7"})
        self.environment.start()
        self.addCleanup(self.environment.stop)
        self.core = CodexBridge(self.root / "core.sqlite3", shlex.join([sys.executable, str(Path(__file__).with_name("fake_codex.py"))]), project=str(self.root))
        self.bridge_patch = patch.object(island_runtime, "bridge", self.core)
        self.bridge_patch.start()
        self.addCleanup(self.bridge_patch.stop)
        source = Path(__file__).resolve().parent.parent / "bot.py"
        spec = importlib.util.spec_from_file_location("jarvis_legacy_fixture", source)
        self.module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.module)
        self.module.bot.session = RecordingSession()

    async def asyncTearDown(self):
        await self.module.bot.session.close()
        await self.core.cancel()

    def message(self, owner=7, kind="private"):
        return SimpleNamespace(from_user=SimpleNamespace(id=owner), chat=SimpleNamespace(id=7, type=kind),
                               text="/exec fixture-only", answer=AsyncMock(), answer_document=AsyncMock())

    async def test_legacy_commands_keep_private_owner_guard(self):
        self.module.run_bash_command = AsyncMock(return_value="fixture output")
        for message in (self.message(owner=8), self.message(kind="group")):
            await self.module.exec_cmd(message)
            self.module.run_bash_command.assert_not_called()
        message = self.message()
        await self.module.exec_cmd(message)
        self.module.run_bash_command.assert_awaited_once_with("fixture-only")
        message.answer.assert_awaited_once_with("fixture output", parse_mode=None)
        self.assertIs(self.module.codex_bridge, self.core)

    async def test_service_and_logs_use_bounded_owned_capture(self):
        self.module.capture = AsyncMock(return_value=(0, "fake status", ""))
        self.assertIn("fake status", await self.module.check_service_status("example.service"))
        await self.module.get_service_logs("example.service", 1000000)
        self.assertEqual(self.module.capture.await_count, 3)
        for call in self.module.capture.await_args_list:
            self.assertLessEqual(call.kwargs["maximum"], 16384)
            self.assertEqual(call.kwargs["timeout"], 10)
        self.assertIn("100", self.module.capture.await_args_list[-1].args[0])

    async def test_gpu_diagnostic_is_bounded_and_owned_without_blocking_the_loop(self):
        self.module._system_status_base = Mock(return_value="CPU fixture\n")
        self.module.capture = AsyncMock(return_value=(0, "3,20,100", ""))
        response = await self.module.get_system_status()
        self.assertIn("CPU fixture", response)
        self.assertIn("20MB / 100MB", response)
        self.assertEqual(self.module.capture.await_args.kwargs, {"timeout": 3, "maximum": 1024})

    async def test_owner_telegram_voice_uses_local_transcription_and_shared_engine(self):
        async def download(voice, destination):
            Path(destination).write_bytes(b"offline voice fixture")
        self.module.bot.download = AsyncMock(side_effect=download)
        with patch.object(island_runtime, "transcribe", AsyncMock(return_value="voice fixture request")):
            message = self.message()
            message.voice = SimpleNamespace(duration=2, file_size=30)
            await self.module.voice_message_handler(message)
        capture = self.root / "capture.json"
        import json
        self.assertEqual(json.loads(capture.read_text())["prompt"], "voice fixture request")
        self.module.bot.download.assert_awaited_once()
        self.assertTrue(any("Պատասխան՝ voice fixture request" in str(call.args[0]) for call in message.answer.await_args_list))

    async def test_oversized_or_nonowner_voice_never_downloads(self):
        self.module.bot.download = AsyncMock()
        for message in (self.message(owner=8), self.message(kind="group"), self.message()):
            message.voice = SimpleNamespace(duration=61, file_size=30)
            await self.module.voice_message_handler(message)
        self.module.bot.download.assert_not_called()


if __name__ == "__main__":
    unittest.main()
