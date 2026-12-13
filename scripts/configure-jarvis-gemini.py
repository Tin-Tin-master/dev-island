#!/usr/bin/env python3
"""Save a Gemini key locally without displaying it or changing other Jarvis settings."""
import argparse
import errno
import getpass
import os
from pathlib import Path
import re
import stat
import sys
import tempfile
import warnings


class KeySetupError(ValueError):
    """Local validation error with a fixed, credential-free explanation."""


def save_key(path, key):
    # New Google authorization keys include a period (AQ.); preserve it.
    if not isinstance(key, str) or not re.fullmatch(r"[A-Za-z0-9_.-]{20,256}", key):
        raise KeySetupError("Enter the complete API key only (including AQ. if present), "
                            "without quotes, spaces, or GEMINI_API_KEY=.")
    path = Path(path).expanduser()
    if not path.is_absolute():
        raise KeySetupError("Choose an absolute .env path.")
    path.parent.mkdir(parents=True, exist_ok=True, mode=0o700)
    if path.parent.stat().st_uid != os.getuid():
        raise KeySetupError("The .env directory must belong to your Linux user.")
    previous = None
    content = ""
    try:
        fd = os.open(path, os.O_RDONLY | os.O_NOFOLLOW | os.O_CLOEXEC)
    except FileNotFoundError:
        pass
    else:
        with os.fdopen(fd, "rb") as stream:
            info = os.fstat(stream.fileno())
            if (not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid()
                    or info.st_nlink != 1 or info.st_size > 1024 * 1024):
                raise KeySetupError("The .env must be your own regular file, at most 1 MiB.")
            previous = (info.st_dev, info.st_ino, info.st_mtime_ns, info.st_size)
            content = stream.read(1024 * 1024 + 1).decode("utf-8")
            if len(content.encode("utf-8")) > 1024 * 1024:
                raise KeySetupError("The .env changed while being read. Retry.")
    lines = content.splitlines(keepends=True)
    pattern = re.compile(r"\s*(?:export\s+)?GEMINI_API_KEY\s*=")
    kept = [line for line in lines if not pattern.match(line)]
    updated = "".join(kept)
    if updated and not updated.endswith(("\n", "\r")):
        updated += "\n"
    updated += 'GEMINI_API_KEY="' + key + '"\n'
    temporary = None
    try:
        with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="",
                                         dir=path.parent, prefix=".jarvis-key-", delete=False) as stream:
            temporary = Path(stream.name)
            os.fchmod(stream.fileno(), 0o600)
            stream.write(updated)
            stream.flush()
            os.fsync(stream.fileno())
        try:
            current = path.lstat()
            signature = (current.st_dev, current.st_ino, current.st_mtime_ns, current.st_size)
        except FileNotFoundError:
            signature = None
        if signature != previous:
            raise KeySetupError("The .env changed while saving. Retry after saving your editor changes.")
        os.replace(temporary, path)
        temporary = None
    finally:
        if temporary:
            temporary.unlink(missing_ok=True)
    return path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--env-file", type=Path, default=Path.home() / "JarvisYnger/.env")
    args = parser.parse_args()
    if not sys.stdin.isatty():
        print("Run this command in an interactive terminal for hidden key entry.")
        return 2
    print("Use an unbilled Google AI Studio project for the Free Tier.")
    print("The key is saved only in the selected local .env; existing bot settings are kept.")
    print("Paste the complete key, including AQ. if present, without quotes or GEMINI_API_KEY=.")
    try:
        with warnings.catch_warnings():
            warnings.simplefilter("error", getpass.GetPassWarning)
            key = getpass.getpass("Gemini API key (hidden): ").strip()
        path = save_key(args.env_file, key)
    except (KeyboardInterrupt, EOFError):
        print("\nCanceled.")
        return 130
    except getpass.GetPassWarning:
        print("Could not read a hidden key. Run this command in an interactive terminal.")
        return 1
    except UnicodeError:
        # Never print decoder messages: they may include bytes from the .env.
        print("Could not save the key: the .env text or path is not valid UTF-8.")
        return 1
    except KeySetupError as error:
        print("Could not save the key: " + str(error))
        return 1
    except OSError as error:
        # Raw OSError text may contain a credential-bearing path or OS details.
        explanations = {
            errno.EACCES: "Permission denied. Check that your .env directory is writable by your Linux user.",
            errno.EPERM: "Permission denied. Check that your .env directory is writable by your Linux user.",
            errno.ELOOP: "The selected .env is a symbolic link. Select your own regular .env file.",
            errno.EROFS: "The selected .env directory is on a read-only filesystem.",
            errno.ENOSPC: "The selected .env filesystem has no free space.",
            errno.EDQUOT: "The selected .env filesystem quota is exhausted.",
        }
        print("Could not save the key: " + explanations.get(error.errno, "Filesystem error (errno " + str(error.errno) + ")."))
        return 1
    except ValueError:
        print("Could not save the key: invalid local configuration. No credential details are displayed.")
        return 1
    print("Saved private Jarvis configuration: " + str(path))
    print("Select Gemini Live in Island Settings, then Apply. Restart Jarvis if it was already running.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
