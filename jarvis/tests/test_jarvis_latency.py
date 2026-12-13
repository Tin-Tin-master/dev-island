"""Offline response-boundary regressions; no model or Telegram network calls."""
import asyncio
from datetime import datetime, timezone
import json
import os
from pathlib import Path
import shlex
import sys
import tempfile
import time
import unittest
from unittest.mock import patch

from aiogram import Bot, Dispatcher, types
from aiogram.client.session.base import BaseSession

from codex_bridge import CodexBridge, CodexError
from codex_handlers import register_codex_handlers


class DeferredProgressSession(BaseSession):
    """Progress delivery waits for an explicit release, unlike final replies."""
    def __init__(self):
        super().__init__()
        self.release = asyncio.Event()
        self.progress_started = asyncio.Event()
        self.final = asyncio.Event()
        self.calls = []

    async def close(self):
        pass

    async def make_request(self, bot, method, timeout=None):
        self.calls.append(method)
        if method.__api_method__ == "sendChatAction":
            return True
        if (getattr(method, "text", "") or "").startswith("🛠"):
            self.progress_started.set()
            await self.release.wait()
        else:
            self.final.set()
        return types.Message(message_id=999, date=datetime.now(timezone.utc),
                             chat=types.Chat(id=7, type="private"), text="sent")

    async def stream_content(self, *args, **kwargs):
        if False:
            yield b""


class LatencyTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.script = self.root / "provider.py"
        self.script.write_text(
            "import json,os,pathlib,subprocess,sys,time\n"
            "args=sys.argv[1:]; prompt=sys.stdin.read()\n"
            "pathlib.Path('inherited-credentials.json').write_text(json.dumps([key for key in os.environ if key in ('GEMINI_API_KEY','GOOGLE_API_KEY','GEMINI_LIVE_API_KEY','GOOGLE_GENAI_API_KEY')]))\n"
            "print(json.dumps({'type':'thread.started','thread_id':'latency-thread'}),flush=True)\n"
            "answer='offline completed answer'\n"
            "pathlib.Path(args[args.index('--output-last-message')+1]).write_text(answer)\n"
            "print(json.dumps({'type':'item.completed','item':{'type':'agent_message','text':answer}}),flush=True)\n"
            "if prompt!='incomplete': print(json.dumps({'type':'turn.completed'}),flush=True)\n"
            "if prompt in ('held-pipes','failed','incomplete'):\n"
            " child=subprocess.Popen([sys.executable,'-c',\"import pathlib,time; pathlib.Path('child-started').touch(); time.sleep(30); pathlib.Path('child-tail').touch()\"])\n"
            " pathlib.Path('child-pid').write_text(str(child.pid))\n"
            " while not pathlib.Path('child-started').exists(): time.sleep(.005)\n"
            "sys.exit(1 if prompt=='failed' else 0)\n",
            encoding="utf-8",
        )
        self.bridge = CodexBridge(self.root / "state.db",
                                  shlex.join([sys.executable, str(self.script)]),
                                  project=str(self.root), timeout=10)

    async def _wait_file(self, name):
        deadline = time.monotonic() + 5
        while not (self.root / name).exists():
            if time.monotonic() >= deadline:
                self.fail("Owned offline provider did not reach the fixture boundary")
            await asyncio.sleep(.01)

    async def test_completed_process_cleans_children_before_waiting_for_pipe_eof(self):
        task = asyncio.create_task(self.bridge.run(7, "held-pipes"))
        try:
            await self._wait_file("child-started")
            answer = await asyncio.wait_for(asyncio.shield(task), 5)
            self.assertEqual(answer, "offline completed answer")
            self.assertFalse(self.bridge.busy)
            self.assertFalse((self.root / "child-tail").exists())
            pid = int((self.root / "child-pid").read_text())
            status = Path(f"/proc/{pid}/stat")
            deadline = time.monotonic() + 5
            while status.exists():
                try:
                    state = status.read_text().split(")", 1)[1].split()[0]
                except FileNotFoundError:
                    break
                if state == "Z":
                    break
                if time.monotonic() >= deadline:
                    self.fail("The completed task left an owned child running")
                await asyncio.sleep(.01)
        finally:
            if not task.done():
                await self.bridge.cancel()
            await asyncio.gather(task, return_exceptions=True)

    async def test_process_exit_and_completed_event_are_still_both_required(self):
        for prompt in ("failed", "incomplete"):
            with self.subTest(prompt=prompt):
                (self.root / "child-started").unlink(missing_ok=True)
                task = asyncio.create_task(self.bridge.run(7, prompt))
                try:
                    await self._wait_file("child-started")
                    with self.assertRaises(CodexError):
                        await asyncio.wait_for(asyncio.shield(task), 5)
                    self.assertFalse(self.bridge.busy)
                finally:
                    if not task.done():
                        await self.bridge.cancel()
                    await asyncio.gather(task, return_exceptions=True)

    async def test_slow_telegram_progress_does_not_block_provider_or_final_reply(self):
        session = DeferredProgressSession()
        bot = Bot("123456:offline-test-token", session=session)
        dispatcher = Dispatcher()
        register_codex_handlers(dispatcher, bot, 7, self.bridge)
        update = types.Update(update_id=1, message=types.Message(
            message_id=1, date=datetime.now(timezone.utc),
            chat=types.Chat(id=7, type="private"),
            from_user=types.User(id=7, is_bot=False, first_name="Test"),
            text="/codex hello"))
        task = asyncio.create_task(dispatcher.feed_update(bot, update))
        try:
            await asyncio.wait_for(session.progress_started.wait(), 5)
            await asyncio.wait_for(asyncio.shield(task), 5)
            self.assertTrue(session.final.is_set())
            self.assertFalse(session.release.is_set())
            self.assertEqual(self.bridge.state(7)["thread_id"], "latency-thread")
        finally:
            session.release.set()
            if not task.done():
                task.cancel()
            await asyncio.gather(task, return_exceptions=True)
            await bot.session.close()

    async def test_gemini_credentials_are_not_inherited_by_computer_tasks(self):
        names = ("GEMINI_API_KEY", "GOOGLE_API_KEY", "GEMINI_LIVE_API_KEY", "GOOGLE_GENAI_API_KEY")
        with patch.dict(os.environ, {name: "offline-only-sentinel" for name in names}):
            self.assertEqual(await self.bridge.run(7, "hello"), "offline completed answer")
        self.assertEqual(json.loads((self.root / "inherited-credentials.json").read_text()), [])

    async def test_failed_progress_delivery_does_not_prevent_authorized_turn(self):
        class FailedProgressSession(DeferredProgressSession):
            async def make_request(self, bot, method, timeout=None):
                if (getattr(method, "text", "") or "").startswith("🛠"):
                    raise RuntimeError("offline progress delivery failure")
                return await super().make_request(bot, method, timeout)

        session = FailedProgressSession()
        bot = Bot("123456:offline-test-token", session=session)
        dispatcher = Dispatcher()
        register_codex_handlers(dispatcher, bot, 7, self.bridge)
        update = types.Update(update_id=2, message=types.Message(
            message_id=2, date=datetime.now(timezone.utc),
            chat=types.Chat(id=7, type="private"),
            from_user=types.User(id=7, is_bot=False, first_name="Test"),
            text="/codex hello"))
        try:
            await dispatcher.feed_update(bot, update)
            self.assertTrue(session.final.is_set())
            self.assertEqual(self.bridge.state(7)["thread_id"], "latency-thread")
        finally:
            await bot.session.close()


if __name__ == "__main__":
    unittest.main()
