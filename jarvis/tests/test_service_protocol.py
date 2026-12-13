import asyncio
import json
from pathlib import Path
import shlex
import sys
import tempfile
import unittest


class ProtocolTests(unittest.IsolatedAsyncioTestCase):
    async def test_service_parent_death_does_not_orphan_codex_children(self):
        with tempfile.TemporaryDirectory() as root:
            root = Path(root)
            directory = Path(__file__).resolve().parent.parent
            config = root / "config.json"
            config.write_text(json.dumps({"command": shlex.join([sys.executable, str(directory / "tests/fake_codex.py")]),
                                          "project": str(root), "stateDirectory": str(root / "state")}))
            process = await asyncio.create_subprocess_exec(sys.executable, str(directory / "island_service.py"), "--config", str(config), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
            try:
                self.assertEqual(json.loads(await asyncio.wait_for(process.stdout.readline(), 5))["event"], "ready")
                process.stdin.write(b'{"action":"text","text":"slow"}\n')
                await process.stdin.drain()
                for _ in range(200):
                    if (root / "started").exists():
                        break
                    await asyncio.sleep(.01)
                self.assertTrue((root / "started").exists())
                process.kill()
                await process.wait()
                await asyncio.sleep(1)
                self.assertFalse((root / "orphan.txt").exists())
            finally:
                if process.returncode is None:
                    process.kill()
                    await process.wait()

    async def test_real_stdio_lifecycle_lock_and_response(self):
        with tempfile.TemporaryDirectory() as root:
            root = Path(root)
            project = root / "project"
            project.mkdir()
            directory = Path(__file__).resolve().parent.parent
            config = root / "config.json"
            config.write_text(json.dumps({
                "command": shlex.join([sys.executable, str(directory / "tests/fake_codex.py")]),
                "project": str(project), "stateDirectory": str(root / "state"),
                "telegramEnabled": False, "microphoneEnabled": False,
                "accessMode": "danger-full-access",
            }))
            async def spawn():
                return await asyncio.create_subprocess_exec(sys.executable, str(directory / "island_service.py"), "--config", str(config), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
            process = await spawn()
            try:
                ready = json.loads(await asyncio.wait_for(process.stdout.readline(), 5))
                self.assertEqual(ready, {"event": "ready", "protocol": 1})
                rival = await spawn()
                await asyncio.wait_for(rival.communicate(), 5)
                self.assertEqual(rival.returncode, 75)
                process.stdin.write(json.dumps({"action": "text", "text": "hello", "id": "e2e"}).encode() + b"\n")
                await process.stdin.drain()
                while True:
                    event = json.loads(await asyncio.wait_for(process.stdout.readline(), 5))
                    if event["event"] == "message" and event["role"] == "assistant":
                        self.assertEqual(event["id"], "e2e")
                        self.assertEqual(event["text"], "Պատասխան՝ hello")
                        break
                process.stdin.write(b'{"action":"shutdown"}\n')
                await process.stdin.drain()
                await asyncio.wait_for(process.communicate(), 5)
                self.assertEqual(process.returncode, 0)
            finally:
                if process.returncode is None:
                    process.kill()
                    await process.wait()


if __name__ == "__main__":
    unittest.main()
