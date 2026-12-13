"""Local retrieval through the worker and its actual per-chat project selection."""
import asyncio
import os
from pathlib import Path
import tempfile
import unittest
from unittest.mock import AsyncMock, Mock, patch

from island_service import JarvisService
import project_search


class ProjectSearchTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.temp = Path(temp.name)
        self.project = self.temp / "repo"
        self.project.mkdir()
        self.events = []
        self.service = JarvisService({
            "stateDirectory": str(self.temp / "state"), "project": str(self.project),
            "language": "default", "accessMode": "read-only", "speechEnabled": True, "readTextReplies": True,
            "command": "/bin/false",
        }, self.events.append)
        self.assertTrue(await self.service.start())
        self.addAsyncCleanup(self.service.close)
        self.service.core.run = AsyncMock(return_value="provider")
        self.service.schedule_speech = Mock()

    async def send(self, text):
        await self.service.action({"action": "text", "text": text, "id": "find-test"})
        await asyncio.wait_for(asyncio.gather(*tuple(self.service.tasks)), 3)
        return self.service.messages[-1]["text"]

    async def test_selected_project_live_switch_russian_snippet_and_session_only_results(self):
        (self.project / "wire.cpp").write_text("int x;\n// Привет мир!\n", encoding="utf-8")
        self.assertIn("wire.cpp:2  // Привет мир!", await self.send("/find привет мир"))
        self.assertEqual(await self.send("/find WIRE.CPP"), "wire.cpp")
        alternate = self.temp / "other-repo"
        alternate.mkdir()
        (alternate / "new.md").write_text("Привет мир!\n")
        self.service.bridge.set_project(0, str(alternate))
        self.assertEqual(await self.send("/find привет мир"), "new.md:1  Привет мир!")
        self.service.schedule_speech.assert_not_called()
        self.service.core.run.assert_not_awaited()
        await self.send("What is 7 plus 5?")
        history = (self.service.directory / "island-history.json").read_text()
        self.assertNotIn("new.md", history)
        self.assertNotIn("/find", history)

    async def test_symlinks_hardlinks_hidden_credentials_binary_oversize_and_fifo_excluded(self):
        outside = self.temp / "outside"
        outside.mkdir()
        (outside / "outside.md").write_text("needle")
        (self.project / "symbol.md").symlink_to(outside / "outside.md")
        (self.project / "docs").symlink_to(outside, target_is_directory=True)
        os.link(outside / "outside.md", self.project / "hard.md")
        for dirname in (".git", "node_modules", "private"):
            hidden = self.project / dirname
            hidden.mkdir()
            (hidden / "visible.md").write_text("needle")
        for filename in ("api_key.md", "some.credentials.txt", ".env.txt", "id_rsa.txt", ".hidden.py"):
            (self.project / filename).write_text("needle")
        (self.project / "needle.txt").write_bytes(b"needle\x00rest")
        (self.project / "bad.txt").write_bytes(b"needle\xff")
        (self.project / "huge.cpp").write_bytes(b"needle" + b"x" * project_search._FILE_BYTES)
        os.mkfifo(self.project / "pipe.txt")
        (self.project / "real.asm").write_text("db 'needle*'\n")
        self.assertEqual(await self.send("/find needle"), "real.asm:1  db 'needle*'")
        self.assertEqual(await self.send("/find needle*"), "real.asm:1  db 'needle*'")
        self.assertIn("No matches", await self.send("/find needle.*"))
        self.service.core.run.assert_not_awaited()

    async def test_project_roots_modes_and_bounded_directory_scan(self):
        for target in (Path("/"), Path.home(), self.project / "missing"):
            reply = await project_search.search_project(target, "x", access_mode="read-only")
            self.assertIn("dedicated project folder", reply)
        symlink = self.temp / "redirect"
        symlink.symlink_to(self.project, target_is_directory=True)
        self.assertIn("dedicated project", await project_search.search_project(symlink, "x", access_mode="read-only"))
        for i in range(50):
            (self.project / f"read{i}.md").write_text("docs")
        with patch.object(project_search, "_ENTRIES", 4):
            answer = await self.send("/find docs")
        self.assertEqual(answer.count(".md:1"), 4)
        self.assertIn("limit reached", answer)
        self.assertIn("literal text", await self.send("/find"))
        self.service.config["accessMode"] = "invalid"
        self.assertIn("read access", await self.send("/find docs"))
        self.service.core.run.assert_not_awaited()

    async def test_generated_names_in_selected_path_are_allowed_but_internal_outputs_are_skipped(self):
        selected = self.temp / "build" / "target"
        selected.mkdir(parents=True)
        (selected / "source.md").write_text("needle")
        nested = selected / "build"
        nested.mkdir()
        (nested / "output.md").write_text("needle")
        self.service.bridge.set_project(0, str(selected))
        self.assertEqual(await self.send("/find needle"), "source.md:1  needle")
        private = self.temp / "private" / "repo"
        private.mkdir(parents=True)
        (private / "source.md").write_text("needle")
        self.service.bridge.set_project(0, str(private))
        self.assertIn("dedicated project folder", await self.send("/find needle"))
        self.service.core.run.assert_not_awaited()

    async def test_cancel_or_switch_while_searching_cannot_show_stale_snippets(self):
        new = self.temp / "alternative"
        new.mkdir()
        for fence in ("project", "cancel"):
            started, release = asyncio.Event(), asyncio.Event()
            async def search(*args, **kwargs):
                started.set()
                await release.wait()
                return "stale snippet"
            with patch("island_service.search_project", side_effect=search):
                self.service.submit("/find docs")
                await asyncio.wait_for(started.wait(), 1)
                if fence == "project":
                    self.service.bridge.set_project(0, str(new))
                else:
                    await self.service.action({"action": "cancel"})
                release.set()
                await asyncio.gather(*tuple(self.service.tasks))
            self.assertFalse(any(event.get("text") == "stale snippet" for event in self.events))
        self.service.core.run.assert_not_awaited()

    async def test_explicit_private_tools_reserved_when_gemini_live_is_selected(self):
        from types import SimpleNamespace
        self.service.config["accessMode"] = "danger-full-access"
        self.service.live = SimpleNamespace(text=AsyncMock(), close=AsyncMock(), pending=False)
        (self.project / "live.md").write_text("Local note")
        self.assertIn("#1", await self.send("Save note: private draft"))
        self.assertIn("private draft", await self.send("Show note 1"))
        self.assertEqual(await self.send("/find Local note"), "live.md:1  Local note")
        self.assertIn("Offline voice", await self.send("Remind me in 1 hour to look at a draft"))
        self.assertIn("Offline voice", await self.send("/skill add Private phrase = Open Telegram"))
        self.assertFalse(self.service.reminders.items)
        self.assertFalse((self.service.directory / "skills").exists())
        self.service.live.text.assert_not_awaited()
        self.service.core.run.assert_not_awaited()
        self.service.schedule_speech.assert_not_called()
        self.assertFalse((self.service.directory / "island-history.json").exists())


if __name__ == "__main__":
    unittest.main()
