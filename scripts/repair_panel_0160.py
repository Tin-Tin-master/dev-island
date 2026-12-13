#!/usr/bin/env python3
"""Backed-up UI-only repair for the already installed 0.16.0 panel package."""
import argparse
import datetime
import fcntl
import hashlib
import json
import os
import re
from pathlib import Path
import stat
import sys
import tempfile
import uuid

PLUGIN = "com.tigran.devisland.fullpanel.v0160"
FILES = ("PanelVisibilityLease.qml", "main.qml", "PanelHost.qml", "DrawerState.qml", "ShortcutDrawer.qml")
OPTIONAL = {"PanelVisibilityLease.qml"}


def compatible_source(name, data):
    # Keep the feature URI of the retained v0160 native plugin.
    if name == "ShortcutDrawer.qml":
        data = re.sub(rb"\bDevIslandFeaturesV[0-9]+\b", b"DevIslandFeaturesV0160", data)
    return data


def snapshot(path, name):
    if name in OPTIONAL and not path.exists() and not path.is_symlink():
        return None, 0o644
    return read_regular(path)


def read_regular(path, limit=1024 * 1024):
    info = path.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_size > limit:
        raise RuntimeError(f"Expected a small regular file; preserved: {path}")
    return path.read_bytes(), stat.S_IMODE(info.st_mode)


def atomic_write(path, data, mode):
    fd, name = tempfile.mkstemp(prefix=".island-repair-", dir=path.parent)
    try:
        with os.fdopen(fd, "wb") as out:
            out.write(data)
            out.flush()
            os.fsync(out.fileno())
            os.fchmod(out.fileno(), mode)
        os.replace(name, path)
    finally:
        if os.path.exists(name):
            os.unlink(name)


def repair(source, data_root, config_root):
    package = data_root / "plasma/plasmoids" / PLUGIN
    target = package / "contents/ui"
    if package.is_symlink() or (package / "contents").is_symlink() or target.is_symlink():
        raise RuntimeError("The panel package is managed through a link; no files were changed. Use the full 1.0.0 installer.")
    metadata_bytes, _ = read_regular(package / "metadata.json", 65536)
    document = json.loads(metadata_bytes)
    metadata = document.get("KPlugin", {}) if isinstance(document, dict) else {}
    if not isinstance(metadata, dict) or metadata.get("Id") != PLUGIN or metadata.get("Version") != "0.16.0":
        raise RuntimeError("This repair accepts only the installed Dev Island 0.16.0 full-panel package. Nothing was changed.")

    if b"artworkModel" in read_regular(source / "ShortcutDrawer.qml")[0]:
        raise RuntimeError("This UI requires the 1.0.0 native backend. Use the full installer: dev-island --enable-panel-mode <your-top-panel-id>. No UI files were changed.")

    # Lock outside the package: a linked or missing package is never modified.
    state = config_root / "dev-island"
    state.mkdir(parents=True, exist_ok=True)
    lock_path = state / "panel-repair.lock"
    lock_fd = os.open(lock_path, os.O_WRONLY | os.O_CREAT | os.O_NOFOLLOW, 0o600)
    with os.fdopen(lock_fd, "w") as lock:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError as error:
            raise RuntimeError("Another panel repair is running. No files were changed.") from error
        before = {name: snapshot(target / name, name) for name in FILES}
        after = {name: compatible_source(name, read_regular(source / name)[0]) for name in FILES}
        if all(before[name][0] == after[name] for name in FILES):
            return None
        backup = state / "panel-hotfix-backups" / (
            datetime.datetime.now().strftime("%Y%m%d-%H%M%S-") + uuid.uuid4().hex[:8])
        backup.mkdir(parents=True, mode=0o700)
        for name in FILES:
            if before[name][0] is not None:
                atomic_write(backup / name, before[name][0], before[name][1])
        atomic_write(backup / "repair.json", json.dumps({
            "plugin": PLUGIN, "repair": "1.0.0", "target": str(target),
            "before": {name: hashlib.sha256(before[name][0]).hexdigest() if before[name][0] is not None else None for name in FILES},
            "after": {name: hashlib.sha256(after[name]).hexdigest() for name in FILES},
        }, indent=2).encode(), 0o600)
        written = []
        try:
            for name in FILES:
                if read_regular(package / "metadata.json", 65536)[0] != metadata_bytes:
                    raise RuntimeError("The package changed during repair.")
                if snapshot(target / name, name)[0] != before[name][0]:
                    raise RuntimeError(f"{name} changed during repair; the newer edit was preserved.")
                atomic_write(target / name, after[name], before[name][1])
                written.append(name)
        except Exception as error:
            failures = []
            for name in reversed(written):
                try:
                    # Do not roll back a newer edit that appeared after ours.
                    if snapshot(target / name, name)[0] == after[name]:
                        if before[name][0] is None:
                            (target / name).unlink()
                        else:
                            atomic_write(target / name, before[name][0], before[name][1])
                except Exception as rollback_error:
                    failures.append(str(rollback_error))
            detail = "\nRollback: " + "; ".join(failures) if failures else ""
            raise RuntimeError(f"Repair failed: {error}\nBackup: {backup}{detail}") from error
        return backup


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-ui", type=Path, default=Path(__file__).resolve().parent.parent / "panel/full/package/contents/ui")
    args = parser.parse_args()
    data_root = Path(os.environ.get("XDG_DATA_HOME") or Path.home() / ".local/share")
    config_root = Path(os.environ.get("XDG_CONFIG_HOME") or Path.home() / ".config")
    try:
        backup = repair(args.source_ui, data_root, config_root)
    except (OSError, ValueError, RuntimeError) as error:
        print(error, file=sys.stderr)
        return 1
    print("Panel UI repaired." if backup else "Panel UI already contains this repair.")
    if backup:
        print(f"Backup: {backup}")
    print("Restart Plasma Shell once to load the repaired UI: systemctl --user restart plasma-plasmashell.service")
    print("Restarting ends the native Island's embedded sessions; saved settings and panel widgets are kept.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
