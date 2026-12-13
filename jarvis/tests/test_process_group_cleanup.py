"""Owned process cleanup completion and metadata-only identity boundaries."""
import asyncio
from pathlib import Path
import signal
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import AsyncMock, Mock, patch

import process_tools
from process_tools import terminate


def stat_text(pid, *, group=11, session=11, state="R", start="1234"):
    fields = [state, "1", str(group), str(session)] + ["0"] * 15 + [start] + ["0"] * 6
    return f"{pid} (name with ) parentheses) " + " ".join(fields)


class GroupCleanupTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.proc = Path(self.temp.name)
        self.root_patch = patch("process_tools._PROC_ROOT", self.proc)
        self.root_patch.start()
        self.addCleanup(self.root_patch.stop)
        self.process = SimpleNamespace(pid=11, wait=AsyncMock(return_value=-signal.SIGKILL))

    def member(self, pid, **fields):
        folder = self.proc / str(pid)
        folder.mkdir(exist_ok=True)
        (folder / "stat").write_text(stat_text(pid, **fields))

    async def test_absent_group_returns_without_scanning_proc(self):
        def kill(group, sig):
            self.assertEqual(group, 11)
            if sig == 0:
                raise ProcessLookupError()
        with patch("process_tools.os.killpg", side_effect=kill), \
                patch("process_tools._live_group_members", side_effect=AssertionError("unexpected /proc scan")):
            await terminate(self.process)
        self.process.wait.assert_awaited_once()

    async def test_guardian_exit_waits_for_live_owned_member_to_become_zombie(self):
        self.member(22)
        self.member(33, group=99)
        self.member(44, session=99)
        self.member(55, state="Z")
        self.assertEqual(process_tools._live_group_members(11), {"22": "1234"})
        observed = []
        async def settle(delay):
            self.process.wait.assert_awaited_once()
            observed.append(delay)
            self.member(22, state="Z")
        with patch("process_tools.os.killpg"), patch("process_tools.asyncio.sleep", side_effect=settle):
            await terminate(self.process)
        self.assertEqual(observed, [.01])
        self.assertEqual(process_tools._live_group_members(11), {})

    async def test_reused_pid_is_not_followed_as_a_member_of_the_stopped_group(self):
        self.member(22, start="5678")
        with patch("process_tools.os.killpg"), \
                patch("process_tools._live_group_members", side_effect=[{"22": "1234"}, {}]), \
                patch("process_tools.asyncio.sleep", new=AsyncMock()) as sleep:
            await terminate(self.process)
        sleep.assert_not_awaited()

    async def test_truncated_multibyte_process_name_does_not_break_numeric_metadata(self):
        self.member(22)
        path = self.proc / "22" / "stat"
        path.write_bytes(path.read_bytes().replace(b"name with ) parentheses", b"name-\xd5"))
        self.assertEqual(process_tools._live_group_members(11), {"22": "1234"})

    async def test_initially_empty_snapshot_is_rescanned_before_reporting_quiet(self):
        self.member(22)
        async def settle(_delay):
            self.member(22, state="Z")
        with patch("process_tools.os.killpg"), \
                patch("process_tools._live_group_members", side_effect=[{}, {"22": "1234"}]) as scan, \
                patch("process_tools.asyncio.sleep", side_effect=settle) as sleep:
            await terminate(self.process)
        self.assertEqual(scan.call_count, 2)
        sleep.assert_awaited_once()

    async def test_timeout_escalation_also_waits_for_the_owned_descendant(self):
        self.member(22)
        self.process.wait.side_effect = [asyncio.TimeoutError(), -signal.SIGKILL]
        async def settle(_delay):
            self.assertEqual(self.process.wait.await_count, 2)
            self.member(22, state="Z")
        with patch("process_tools.os.killpg") as kill, \
                patch("process_tools.asyncio.sleep", side_effect=settle):
            await terminate(self.process)
        self.assertEqual(kill.call_args_list[0].args, (11, signal.SIGTERM))
        self.assertEqual(kill.call_args_list[1].args, (11, signal.SIGKILL))
        self.assertEqual(process_tools._live_group_members(11), {})

    async def test_live_member_cannot_make_cleanup_report_success_after_its_bound(self):
        self.member(22)
        now = [100.0]
        async def advance(_delay):
            now[0] += process_tools._GROUP_STOP_SECONDS + 1
        with patch("process_tools.os.killpg"), \
                patch("process_tools.time", SimpleNamespace(monotonic=lambda: now[0])), \
                patch("process_tools.asyncio.sleep", side_effect=advance):
            with self.assertRaisesRegex(RuntimeError, "did not finish stopping"):
                await terminate(self.process)


if __name__ == "__main__":
    unittest.main()
