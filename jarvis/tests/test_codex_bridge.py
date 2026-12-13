import asyncio
import json
import os
from pathlib import Path
import shlex
import sys
import tempfile
import unittest
from unittest.mock import patch

from codex_bridge import CodexBridge, CodexError
from codex_diagnostics import ACCESS, AUTH, LIMIT, MODEL, NETWORK, SANDBOX, SERVER, provider_failure

FIXTURE = Path(__file__).with_name("fake_codex.py")


class BridgeTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.project = self.root / "project with spaces"
        self.project.mkdir()
        self.command = shlex.join([sys.executable, str(FIXTURE)])
        self.bridge = CodexBridge(self.root / "state.db", self.command)
        self.bridge.set_project(7, str(self.project))

    async def test_prompt_is_stdin_and_credentials_are_not_inherited(self):
        prompt = "Հայերեն; $(touch injected); `id`\n'\""
        with patch.dict(os.environ, {"BOT_TOKEN": "test-only", "OPENROUTER_API_KEY": "test-only"}):
            self.assertEqual(await self.bridge.run(7, prompt), "Պատասխան՝ " + prompt)
        call = json.loads((self.project / "capture.json").read_text())
        self.assertEqual(call["prompt"], prompt)
        self.assertNotIn(prompt, call["argv"])
        self.assertFalse(call["has_bot_token"])
        self.assertFalse(call["has_provider_key"])
        self.assertFalse((self.project / "injected").exists())
        self.assertEqual(call["cwd"], str(self.project))
        self.assertIn('approval_policy="never"', call["argv"])
        self.assertIn('sandbox_mode="workspace-write"', call["argv"])

    async def test_resume_survives_restart_and_project_change_resets(self):
        await self.bridge.run(7, "first")
        thread = self.bridge.state(7)["thread_id"]
        restarted = CodexBridge(self.root / "state.db", self.command)
        restarted.set_backend(7, "codex")
        await restarted.run(7, "second")
        call = json.loads((self.project / "capture.json").read_text())
        self.assertIn("resume", call["argv"])
        self.assertEqual(call["argv"][-2], thread)
        other = self.root / "other"
        other.mkdir()
        restarted.set_project(7, str(other))
        self.assertIsNone(restarted.state(7)["thread_id"])
        self.assertEqual(restarted.state(7)["backend"], "codex")
        self.assertIsNone(restarted.state(8)["thread_id"])

    async def test_large_stream_and_missing_output_file(self):
        self.assertEqual(len(await self.bridge.run(7, "large")), 200000)
        self.assertEqual(await self.bridge.run(7, "no-output-file"), "Պատասխան՝ no-output-file")

    async def test_failed_and_incomplete_turns_are_not_reported_as_success(self):
        for prompt in ("failure", "incomplete"):
            with self.subTest(prompt=prompt), self.assertRaises(CodexError):
                await self.bridge.run(7, prompt)
        self.assertFalse(self.bridge.busy)

    async def test_progress_tracks_protocol_events_including_retries(self):
        statuses = []
        self.bridge.on_progress = statuses.append
        for _ in range(2):
            self.assertEqual(await self.bridge.run(7, "retry-then-reply"), "Պատասխան՝ retry-then-reply")
            self.assertEqual(statuses, [
                "Starting Codex exec.",
                "Codex exec opened the conversation. Waiting for the turn to start.",
                "Codex exec started the turn. Waiting for a reply.",
                "Codex is reconnecting to its provider.",
            ])
            statuses.clear()

    async def test_failure_exposes_only_bounded_public_diagnostics(self):
        for mode, expected in (("unauthorized", AUTH), ("startup-policy", SANDBOX),
                               ("private-tool-error", "exited with code 1")):
            with self.subTest(mode=mode), self.assertRaises(CodexError) as caught:
                await self.bridge.run(7, mode)
            self.assertIn(expected, str(caught.exception))
            self.assertNotIn("private fixture", str(caught.exception))

    def test_error_info_and_older_exec_error_messages(self):
        cases = [
            ({"codexErrorInfo": "modelNotFound"}, MODEL),
            ({"codexErrorInfo": "usageLimitExceeded"}, LIMIT),
            ({"codexErrorInfo": {"httpConnectionFailed": {"httpStatusCode": 403}}}, ACCESS),
            ({"codexErrorInfo": {"responseStreamDisconnected": {}}}, NETWORK),
            ({"message": "unexpected status 503 Service Unavailable: private details"}, SERVER),
            ({"message": "thread/start: thread/start failed: error creating thread: failed to load AGENTS.md "
                         "instructions for environment `local`: fs sandbox helper failed with status 1"}, SANDBOX),
            ({"message": "log content: unexpected status 401"}, ""),
        ]
        for value, expected in cases:
            with self.subTest(value=value):
                self.assertEqual(provider_failure(value), expected)

    async def test_timeout_kills_child_processes(self):
        self.bridge.timeout = 0.3
        with self.assertRaises(CodexError):
            await self.bridge.run(7, "timeout")
        await asyncio.sleep(1)
        self.assertFalse((self.project / "orphan.txt").exists())
        self.assertFalse(self.bridge.busy)

    async def test_cancel_and_concurrent_requests(self):
        task = asyncio.create_task(self.bridge.run(7, "slow"))
        for _ in range(100):
            if (self.project / "started").exists():
                break
            await asyncio.sleep(0.01)
        self.assertTrue((self.project / "started").exists())
        with self.assertRaises(CodexError):
            await self.bridge.run(7, "concurrent")
        with self.assertRaises(CodexError):
            self.bridge.reset(7)
        with self.assertRaises(CodexError):
            self.bridge.set_project(7, str(self.root))
        self.assertTrue(await self.bridge.cancel())
        with self.assertRaises(CodexError):
            await task
        await asyncio.sleep(1)
        self.assertFalse((self.project / "orphan.txt").exists())
        self.assertFalse(await self.bridge.cancel())

    async def test_no_default_home_fallback_and_missing_executable(self):
        unconfigured = CodexBridge(self.root / "other.db", self.command)
        with self.assertRaises(CodexError):
            await unconfigured.run(7, "hello")
        self.bridge.command = [str(self.root / "nonexistent-command")]
        with self.assertRaisesRegex(CodexError, "configured Codex launcher exited with code 127"):
            await self.bridge.run(7, "hello")

    async def test_explicit_full_current_user_access_uses_the_requested_sandbox(self):
        bridge = CodexBridge(self.root / "full.db", self.command,
                             project=str(self.project), sandbox="danger-full-access")
        self.assertEqual(await bridge.run(7, "inspect only"), "Պատասխան՝ inspect only")
        call = json.loads((self.project / "capture.json").read_text())
        self.assertIn('sandbox_mode="danger-full-access"', call["argv"])
        self.assertEqual(call["cwd"], str(self.project))

    async def test_invalid_settings_and_paths(self):
        with self.assertRaises(ValueError):
            CodexBridge(self.root / "unsafe.db", sandbox="invalid-mode")
        with self.assertRaises(CodexError):
            self.bridge.set_project(7, "relative-path")
        with self.assertRaises(CodexError):
            self.bridge.set_project(7, str(self.root / "missing"))
        with self.assertRaises(CodexError):
            self.bridge.set_backend(7, "unknown")
        self.assertEqual(self.bridge.state(7)["project"], str(self.project))


if __name__ == "__main__":
    unittest.main()
