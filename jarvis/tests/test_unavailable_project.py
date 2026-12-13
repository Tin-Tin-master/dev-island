import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import AsyncMock, patch

from island_service import ENV_UNAVAILABLE, PROJECT_UNAVAILABLE, JarvisService

WORKER = """
import json, os, sys
for line in sys.stdin:
    request = json.loads(line)
    reply = {"path": os.getcwd(), "access": request["access"], "thread": request["session"],
             "previous": [m["content"] for m in request["history"] if m["role"] == "user"]}
    print(json.dumps({"turn": request["turn"], "event": "result", "text": json.dumps(reply)}), flush=True)
"""


class UnavailableProjectTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        temporary = tempfile.TemporaryDirectory()
        self.addCleanup(temporary.cleanup)
        self.root = Path(temporary.name)
        self.home = self.root / "home"
        self.home.mkdir()
        self.project = self.root / "project"
        self.project.mkdir()
        executable = self.root / "bin/hermes"
        executable.parent.mkdir()
        executable.touch(mode=0o700)
        executable.with_name("python3").symlink_to(sys.executable)
        helper = self.root / "worker.py"
        helper.write_text(WORKER)
        self.enterContext(patch("hermes_bridge.HELPER", helper))
        self.enterContext(patch.dict(os.environ, HOME=str(self.home), ALLOWED_USER_ID="0"))
        self.config = dict(stateDirectory=str(self.root / "state"), assistantEngine="hermes",
                           hermesCommand=str(executable), project=str(self.project),
                           speechEnabled=False, accessMode="danger-full-access")
        self.events = []

    async def start(self):
        service = JarvisService(self.config, self.events.append)
        self.assertTrue(await service.start())
        self.addAsyncCleanup(service.close)
        return service

    async def test_missing_explicit_folder_keeps_local_and_isolated_chat_until_remount(self):
        service = await self.start()
        original = json.loads(await service.bridge.run(0, "Original project marker"))
        await service.close()
        backup = self.project.rename(self.root / "unmounted")
        service = await self.start()
        self.assertTrue(any(PROJECT_UNAVAILABLE in e.get("message", "") for e in self.events))
        await service._text("calculate 23 + 19", "text", "math")
        self.assertEqual(service.messages[-1]["text"], "42.")
        service.desktop.configure(["open_section"])
        with patch.object(service.desktop, "execute", AsyncMock(return_value={"state":"completed","ok":True})) as execute:
            await service._text("open Telegram", "microphone", "voice")
            self.assertEqual(execute.await_args.args[0].target, "telegram")

        first = json.loads(await service.bridge.run(0, "Temporary marker"))
        self.assertEqual(first["access"], "read-only")
        self.assertEqual(first["previous"], [])
        self.assertNotIn(first["path"], (str(self.home), str(self.project)))
        second = json.loads(await service.bridge.run(0, "Remember?"))
        self.assertEqual(first["thread"], second["thread"])
        self.assertIn("Temporary marker", second["previous"][0])
        self.assertNotIn("Temporary marker", (service.directory / "island-history.json").read_text())
        self.assertEqual(service.core.state(0)["thread_id"], original["thread"])

        backup.rename(self.project)
        restored = json.loads(await service.bridge.run(0, "Original conversation?"))
        self.assertEqual(restored["thread"], original["thread"])
        self.assertEqual(restored["access"], "danger-full-access")
        self.assertEqual(restored["path"], str(self.project))
        self.assertEqual(restored["previous"], ["Original project marker"])
        self.assertFalse(Path(first["path"]).exists())

    async def test_stale_dotenv_folder_never_reads_previous_folder_and_respects_new_selection(self):
        env = self.root / "jarvis.env"
        self.config.update(project="", envFile=str(env), accessMode="workspace-write")
        env.write_text("CODEX_PROJECT_DIR=" + str(self.project))
        service = await self.start()
        (self.project / "public.md").write_text("old-project-marker")
        previous = json.loads(await service.bridge.run(0, "Old project"))
        await service.close()
        chosen = self.root / "not-mounted"
        env.write_text("CODEX_PROJECT_DIR=" + str(chosen))
        service = await self.start()
        with patch("island_service.search_project", new_callable=AsyncMock) as search:
            await service._text("/find old-project-marker", "text", "find")
            search.assert_not_awaited()
        self.assertTrue(any(e.get("message") == PROJECT_UNAVAILABLE for e in self.events))
        temporary = json.loads(await service.bridge.run(0, "Scoped chat"))
        self.assertNotEqual(temporary["thread"], previous["thread"])
        self.assertEqual(temporary["previous"], [])
        self.assertEqual(temporary["access"], "read-only")
        chosen.mkdir()
        restored = json.loads(await service.bridge.run(0, "New project"))
        self.assertEqual(restored["path"], str(chosen))
        self.assertEqual(restored["access"], "workspace-write")
        self.assertEqual(restored["previous"], [])

    async def test_unreadable_optional_env_disables_ambient_accounts_and_preserves_project(self):
        env = self.root / "legacy.env"
        env.write_bytes(b"BOT_TOKEN=secret-sentinel\n#\xff\n")
        self.config.update(telegramEnabled=True, voiceProvider="gemini-live", envFile=str(env))
        self.enterContext(patch.dict(os.environ, BOT_TOKEN="ambient-secret", ALLOWED_USER_ID="8123",
                                     GEMINI_API_KEY="ambient-secret"))
        with patch.object(JarvisService, "_telegram", new_callable=AsyncMock) as poll:
            service = await self.start()
            self.assertEqual(service.bridge.chat_id, 0)
            self.assertEqual(service.live.key(), "")
            poll.assert_not_called()
            self.assertTrue(any(e.get("channel") == "telegram" and e.get("message") == ENV_UNAVAILABLE
                                for e in self.events))
            await service._text("calculate 23 + 19", "text", "math")
            self.assertEqual(service.messages[-1]["text"], "42.")
            response = json.loads(await service.bridge.run(0, "A harmless greeting"))
            self.assertEqual(response["previous"], [])
            self.assertEqual(response["access"], "read-only")
            self.assertFalse(service.core.has_state(0))
            self.assertFalse(service.core.has_state(8123))
            self.assertNotIn("secret-sentinel", json.dumps(self.events))
            self.assertNotIn("ambient-secret", json.dumps(self.events))
