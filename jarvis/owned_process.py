"""Linux process-group guardian for a single owned Codex invocation.

This is a separate single-threaded process, avoiding preexec_fn in the service
while its speech-model loader may use threads. It never reads prompts itself.
"""
import ctypes
import os
import signal
import subprocess
import sys


def stop_group(*_):
    os.killpg(os.getpgrp(), signal.SIGKILL)


def main():
    if len(sys.argv) < 4 or sys.argv[2] != "--":
        return 126
    expected_parent = int(sys.argv[1])
    # The caller creates a fresh session/group for this guardian and command.
    if os.getpgrp() != os.getpid():
        return 126
    signal.signal(signal.SIGTERM, stop_group)
    signal.signal(signal.SIGINT, stop_group)
    if sys.platform.startswith("linux"):
        if ctypes.CDLL(None).prctl(1, signal.SIGTERM, 0, 0, 0) != 0:
            return 126
    if os.getppid() != expected_parent:
        stop_group()
    try:
        child = subprocess.Popen(sys.argv[3:])
        result = child.wait()
        return result if result >= 0 else 128 - result
    except OSError:
        return 127


if __name__ == "__main__":
    raise SystemExit(main())
