import asyncio
from pathlib import Path
import sys
import os
import signal
import json
import tempfile
import unittest

from process_tools import capture


class OwnedCommandTests(unittest.IsolatedAsyncioTestCase):
    async def test_output_is_bounded_and_control_input_is_not_inherited(self):
        code, out, error = await capture([sys.executable, "-c", "import sys; assert sys.stdin.read()==''; print('x'*200000);print('ok',file=sys.stderr)"], maximum=1000)
        self.assertEqual(code, 0)
        self.assertLess(len(out), 1100)
        self.assertIn("truncated", out)
        self.assertEqual(error.strip(), "ok")

    async def test_timeout_terminates_owned_children(self):
        with tempfile.TemporaryDirectory() as root:
            marker = Path(root) / "orphan"
            script = "import subprocess,sys,time; subprocess.Popen([sys.executable,'-c'," + repr("import time,pathlib;time.sleep(.7);pathlib.Path(" + repr(str(marker)) + ").touch()") + "]);time.sleep(30)"
            with self.assertRaises(asyncio.TimeoutError):
                await capture([sys.executable, "-c", script], timeout=.15)
            await asyncio.sleep(.8)
            self.assertFalse(marker.exists())

    async def test_parent_death_guardian_terminates_legacy_command_tree(self):
        with tempfile.TemporaryDirectory() as root:
            root = Path(root)
            marker = root / "orphan"
            started = root / "started"
            child = ("import pathlib,time;pathlib.Path(" + repr(str(started)) + ").touch();"
                     "time.sleep(.8);pathlib.Path(" + repr(str(marker)) + ").touch();time.sleep(30)")
            directory = Path(__file__).resolve().parent.parent
            program = "import asyncio;from process_tools import capture;asyncio.run(capture(" + repr([sys.executable, "-c", child]) + "))"
            process = await asyncio.create_subprocess_exec(sys.executable, "-c", program, cwd=directory)
            try:
                for _ in range(200):
                    if started.exists():
                        break
                    await asyncio.sleep(.01)
                self.assertTrue(started.exists())
                process.kill()
                await process.wait()
                await asyncio.sleep(1)
                self.assertFalse(marker.exists())
            finally:
                if process.returncode is None:
                    process.kill()
                    await process.wait()


if __name__ == "__main__":
    unittest.main()
