"""Owned subprocess helpers for explicit legacy owner commands."""
import asyncio
import contextlib
import os
import shutil
import signal
import sys
import time
from pathlib import Path

_PROC_ROOT = Path("/proc")
_GROUP_STOP_SECONDS = 2


def assistant_launcher(executable, engine, *, configured):
    if configured:
        # Expand only the executable. Arguments may contain literal shell syntax.
        for prefix in ("~/", "$HOME/", "${HOME}/"):
            if executable.startswith(prefix):
                return str(Path.home()) + executable[len(prefix) - 1:]
        return executable
    if engine == "codex" and shutil.which(executable):
        return executable
    package = "hermes-agent" if engine == "hermes" else "codex-cli"
    for directory in (Path(os.environ.get("XDG_DATA_HOME", "")), Path.home() / ".local/share"):
        if directory.is_absolute():
            installed = shutil.which(str(directory / "dev-island" / package / "bin" / executable))
            if installed:
                return installed
    return executable


def _group_exists(group):
    try:
        os.killpg(group, 0)
        return True
    except ProcessLookupError:
        return False


def _member_identity(path, group):
    """Only stat metadata from our fresh session, never another process's argv."""
    try:
        # Linux truncates comm by bytes, potentially splitting a UTF-8 name.
        fields = path.read_text(errors="replace").rsplit(")", 1)[1].split()
        if (int(fields[2]) == group and int(fields[3]) == group
                and fields[0] not in ("Z", "X", "x")):
            return fields[19]  # Linux starttime prevents following a reused PID.
    except (FileNotFoundError, ProcessLookupError):
        pass
    except PermissionError:
        # hidepid may expose other users' numeric directories while denying
        # their stat files. An unreadable member owned by us must fail closed.
        try:
            if path.parent.stat().st_uid == os.getuid():
                raise
        except FileNotFoundError:
            pass
    return None


def _live_group_members(group):
    members = {}
    for entry in _PROC_ROOT.iterdir():
        if entry.name.isdecimal():
            identity = _member_identity(entry / "stat", group)
            if identity is not None:
                members[entry.name] = identity
    return members


async def _wait_group_quiet(group):
    # Ordinarily the completed process was the group's last member. Avoid a
    # /proc scan on that fast path, including every ordinary speech chunk.
    if not sys.platform.startswith("linux") or not _group_exists(group):
        return
    deadline = time.monotonic() + _GROUP_STOP_SECONDS
    members = _live_group_members(group)
    rescanned = False
    while True:
        members = {pid: identity for pid, identity in members.items()
                   if _member_identity(_PROC_ROOT / pid / "stat", group) == identity}
        if not members and not rescanned:
            # A child may have forked while the first group signal was being
            # delivered. Check once more after the original members exited.
            rescanned = True
            members = _live_group_members(group) if _group_exists(group) else {}
        if not members:
            return
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError("The owned process group did not finish stopping.")
        await asyncio.sleep(min(.01, remaining))


def owned_argv(command):
    return [sys.executable, str(Path(__file__).with_name("owned_process.py")),
            str(os.getpid()), "--", *command]


async def terminate(process):
    with contextlib.suppress(ProcessLookupError):
        os.killpg(process.pid, signal.SIGTERM)
    try:
        await asyncio.wait_for(process.wait(), 2)
    except asyncio.TimeoutError:
        with contextlib.suppress(ProcessLookupError):
            os.killpg(process.pid, signal.SIGKILL)
        await process.wait()
    # The guardian kills its whole group, including itself. Its wait() can
    # finish while a descendant still has SIGKILL pending in the kernel.
    await _wait_group_quiet(process.pid)


async def capture(command, *, shell=False, timeout=30, maximum=128 * 1024):
    args = ["/bin/sh", "-c", command] if shell else list(command)
    process = await asyncio.create_subprocess_exec(
                          *owned_argv(args), stdin=asyncio.subprocess.DEVNULL,
                          stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE,
                          start_new_session=True)

    async def drain(stream):
        result = bytearray()
        clipped = False
        while chunk := await stream.read(16384):
            room = maximum - len(result)
            if room > 0:
                result.extend(chunk[:room])
            clipped |= len(chunk) > room
        return bytes(result).decode("utf-8", errors="replace") + ("\n[output truncated]" if clipped else "")

    tasks = [asyncio.create_task(drain(process.stdout)), asyncio.create_task(drain(process.stderr))]
    try:
        async def execute():
            out, error = await asyncio.gather(*tasks)
            return await process.wait(), out, error
        return await asyncio.wait_for(execute(), timeout)
    finally:
        await terminate(process)
        for task in tasks:
            task.cancel()
        await asyncio.gather(*tasks, return_exceptions=True)
