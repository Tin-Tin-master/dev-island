#!/usr/bin/env python3
"""Dev Island 0.30 Jarvis check. The optional live turn uses the connected account."""
import argparse
import asyncio
import json
import os
import re
import subprocess
import tempfile
from pathlib import Path


def line(key, value):
    print(f"{key} = {value}", flush=True)


def read_object(path, limit):
    with path.open("rb") as stream:
        data = stream.read(limit + 1)
    if len(data) > limit:
        raise ValueError
    obj = json.loads(data)
    if not isinstance(obj, dict):
        raise ValueError
    return obj


def location(variable, fallback):
    value = Path(os.environ.get(variable) or fallback)
    return value if value.is_absolute() else Path(fallback)


def panel_info(config):
    try:
        mode = read_object(config / "dev-island/mode.json", 4096)
    except FileNotFoundError:
        mode = {"mode": "floating"}
    except (ValueError, OSError):
        mode = {}
    selected = mode.get("mode")
    line("Mode", selected if selected in ("panel", "floating") else "unknown")
    if selected != "panel":
        return
    panel = mode.get("panelId")
    if type(panel) is not int or panel <= 0:
        line("Panel", "invalid-id")
        return
    plugins = []
    try:
        prefix = re.compile(r"\[Containments\]\[" + str(panel) + r"\]\[Applets\]\[\d+\]")
        active = False
        with (config / "plasma-org.kde.plasma.desktop-appletsrc").open(errors="replace") as f:
            for row in f:
                row = row.strip()
                if row.startswith("["):
                    active = bool(prefix.fullmatch(row))
                elif active:
                    item = re.fullmatch(r"plugin=com\.tigran\.devisland\.fullpanel\.(v[0-9]{3,7})", row)
                    if item:
                        plugins.append(item[1])
        line("Panel " + str(panel), ", ".join(sorted(set(plugins))) or "no-saved-island-widget")
    except OSError:
        line("Panel " + str(panel), "cannot-read-saved-layout")


def active_service(state):
    try:
        pid = int((state / "service.lock").read_text()[:24])
        proc = Path("/proc") / str(pid)
        if pid <= 1 or proc.stat().st_uid != os.getuid():
            return None
        argv = (proc / "cmdline").read_bytes().decode(errors="replace").split("\0")
        for arg in argv:
            service = Path(arg)
            if service.is_absolute() and service.parts[-4:] == ("share", "dev-island", "jarvis", "island_service.py"):
                return service.parents[3]
    except (OSError, ValueError):
        pass
    return None


def version(prefix):
    try:
        result = subprocess.run([str(prefix / "bin/dev-island"), "--version"], stdout=subprocess.PIPE,
                                stderr=subprocess.DEVNULL, timeout=6, check=True,
                                env={**os.environ, "QT_QPA_PLATFORM": "offscreen"})
        match = re.search(rb"\bdev-island (\d+\.\d+\.\d+)\b", result.stdout)
        return match[1].decode() if match else "unknown"
    except (OSError, subprocess.SubprocessError):
        return "unavailable"


def enum(value, allowed):
    return value if value in allowed else "unknown"


def helper_program(python, args, timeout=16):
    try:
        run = subprocess.run([str(python), "-I", "-B", *args], stdout=subprocess.PIPE,
                             stderr=subprocess.DEVNULL, timeout=timeout, check=True)
        return json.loads(run.stdout.splitlines()[-1])
    except (OSError, ValueError, subprocess.SubprocessError, IndexError):
        return None


def hermes_status(python, scripts, custom_command):
    # Resolve the executable exactly like the Island service, including an XDG out-link.
    lookup = """import json, os, shlex, sys
sys.path.insert(0, sys.argv[1])
from island_service import assistant_launcher
from hermes_bridge import runtime_for
command = sys.argv[2] or os.environ.get("DEV_ISLAND_HERMES_COMMAND")
argv = [os.path.expanduser(command)] if command and os.path.isfile(os.path.expanduser(command)) else shlex.split(command or "hermes")
argv[0] = assistant_launcher(argv[0], "hermes", configured=bool(command))
print(json.dumps(runtime_for(argv)[0]))
"""
    resolved = helper_program(python, ["-c", lookup, str(scripts), custom_command])
    if not isinstance(resolved, str):
        line("Hermes runtime", "not-found-or-invalid")
        return False
    # Hermes' documented read-only status API. Model selection uses local configuration/catalog only.
    probe = """import json, os, sys
def read_only(event, args):
    if (event == "open" and args[2] & (os.O_WRONLY | os.O_RDWR | os.O_CREAT | os.O_TRUNC | os.O_APPEND)
            or event in {"os.mkdir", "os.chmod", "os.chown", "os.rename", "os.remove",
                         "os.rmdir", "os.link", "os.symlink", "os.truncate", "os.utime",
                         "socket.connect", "subprocess.Popen"}):
        raise PermissionError("local read-only status")
sys.addaudithook(read_only)
# Normal config loading seeds a Hermes profile and changes directory permissions. Skip that
# initialization specifically for the offline snapshot while retaining the real lookup.
from hermes_cli import config
config.ensure_hermes_home = lambda: None
sys.path.insert(0, sys.argv[1])
from hermes_cli.auth import get_codex_auth_status
from hermes_worker import selected_model
from urllib.parse import urlparse
status = get_codex_auth_status()
host = urlparse(status.get("base_url") or "https://chatgpt.com").hostname
print(json.dumps([bool(status.get("logged_in")), bool(selected_model("")), host == "chatgpt.com"]))
"""
    snapshot = helper_program(resolved, ["-c", probe, str(scripts)])
    if not isinstance(snapshot, list) or len(snapshot) != 3:
        line("Hermes runtime", "import-or-status-failed")
        return False
    logged_in, model, official = snapshot
    line("Hermes runtime", "ok")
    line("ChatGPT login (Hermes)", "found" if logged_in else "missing")
    line("Model (local selection)", "found" if model else "missing")
    if not official:
        line("Provider endpoint", "custom")
    return logged_in and model and official


def project_status(python, scripts, settings):
    selected_env = settings.get("jarvisEnvFile", str(Path.home() / "JarvisYnger/.env"))
    selected_project = settings.get("jarvisProjectDirectory", "")
    if not isinstance(selected_env, str) or not isinstance(selected_project, str):
        line("Configured project", "invalid")
        return
    # Use the same dotenv reader and precedence as the service. No path or dotenv value is printed.
    probe = """import json, sys
from pathlib import Path
sys.path.insert(0, sys.argv[1])
from island_service import read_environment
env = read_environment(sys.argv[2])
choice = sys.argv[3] or env.get("CODEX_PROJECT_DIR") or str(Path.home())
p = Path(choice).expanduser()
print(json.dumps(p.is_absolute() and p.is_dir()))
"""
    ok = helper_program(python, ["-c", probe, str(scripts), str(Path(selected_env).expanduser()) if selected_env else "", selected_project])
    line("Configured project", "ok" if ok is True else "missing-or-relative" if ok is False else "env-unreadable")


def classified_error(event):
    msg = event.get("message", "").lower()
    for token, label in (("login", "auth"), ("limit", "limit-or-timeout"), ("usage", "quota"),
                         ("model", "model"), ("reach", "network"), ("runtime", "runtime"),
                         ("installation", "installation")):
        if token in msg:
            return label
    return "service-error"


async def service_probe(python, scripts, settings, live):
    with tempfile.TemporaryDirectory(prefix="dev-island-check-") as tmp:
        base = Path(tmp)
        hermes_command = settings.get("jarvisHermesCommand", "") if live else str(base / "no-online-provider")
        cfg = {"assistantEngine": "hermes", "accessMode": "read-only", "project": tmp,
               "hermesCommand": hermes_command, "voiceProvider": "offline",
               "telegramEnabled": False, "microphoneEnabled": False, "speechEnabled": False,
               "envFile": "", "stateDirectory": str(base / "state")}
        config = base / "config.json"
        config.write_text(json.dumps(cfg))
        config.chmod(0o600)
        proc = await asyncio.create_subprocess_exec(str(python), "-B", str(scripts / "island_service.py"),
                      "--config", str(config), cwd=tmp, stdin=asyncio.subprocess.PIPE,
                      stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL)
        async def frame():
            raw = await proc.stdout.readline()
            if not raw:
                raise EOFError
            return json.loads(raw)
        async def ready():
            while True:
                event = await frame()
                if event.get("event") == "ready":
                    return event.get("protocol") == 1
                if event.get("event") == "error":
                    return False
        async def ask(tag, text):
            proc.stdin.write((json.dumps({"action": "text", "text": text, "id": tag}) + "\n").encode())
            await proc.stdin.drain()
            while True:
                event = await frame()
                if event.get("id") == tag:
                    if event.get("event") == "error":
                        return classified_error(event)
                    if event.get("role") == "assistant" and not event.get("history"):
                        reply = event.get("text", "")
                        if tag == "math":
                            return "ok" if "369" in reply else "unexpected-reply"
                        return "reply-received" if reply.strip() else "empty-reply"
        step = "Isolated service startup"
        try:
            started = await asyncio.wait_for(ready(), 12)
            line(step, "ok" if started else "failed")
            if not started:
                return
            step = "Local text (241 + 128)"
            local = await asyncio.wait_for(ask("math", "calculate 241 + 128"), 10)
            line(step, local)
            if live and local == "ok":
                step = "ChatGPT live text"
                answer = await asyncio.wait_for(ask("cloud", "Reply with just the word OK."), 45)
                line(step, answer)
        except asyncio.TimeoutError:
            line(step, "timeout")
        except (OSError, ValueError, EOFError):
            line(step, "closed-or-invalid-frame")
        finally:
            if proc.returncode is None:
                try:
                    proc.stdin.write(b'{"action":"shutdown"}\n')
                    await proc.stdin.drain()
                    proc.stdin.close()
                    await asyncio.wait_for(proc.wait(), 4)
                except (OSError, asyncio.TimeoutError):
                    if proc.returncode is None:
                        proc.terminate()
                        try:
                            await asyncio.wait_for(proc.wait(), 3)
                        except asyncio.TimeoutError:
                            proc.kill()
                            await proc.wait()


def main():
    parser = argparse.ArgumentParser(description="Dev Island-ի Jarvis-ի տեղային ստուգում։")
    parser.add_argument("project", nargs="?", type=Path, default=Path.cwd(),
                        help="Dev Island-ի աղբյուրների պանակը կամ պատրաստի Nix արդյունքը")
    parser.add_argument("--live", action="store_true",
                        help="ուղարկել մեկ կարճ փորձնական հարց ChatGPT-ին՝ քո Hermes հաշվով")
    args = parser.parse_args()
    config = location("XDG_CONFIG_HOME", Path.home() / ".config")
    data = location("XDG_DATA_HOME", Path.home() / ".local/share")
    panel_info(config)
    try:
        saved = read_object(config / "dev-island/settings.json", 16384)
        if saved.get("schemaVersion") != 1 or not isinstance(saved.get("settings"), dict):
            raise ValueError
        settings = saved["settings"]
        line("Settings", "saved")
    except FileNotFoundError:
        settings = {}
        line("Settings", "defaults")
    except (OSError, ValueError):
        settings = {}
        line("Settings", "unreadable-or-invalid")
    enabled = settings.get("jarvisEnabled", False)
    line("Jarvis enabled (saved)", "yes" if enabled is True else "no" if enabled is False else "invalid")
    line("Assistant (saved)", enum(settings.get("jarvisAssistantEngine", "hermes"), ("codex", "hermes")))
    line("Voice (saved)", enum(settings.get("jarvisVoiceProvider", "offline"), ("offline", "gemini-live")))
    state = data / "dev-island/jarvis"
    active = active_service(state)
    line("Active Jarvis worker", version(active) if active else "not-observed")
    project = args.project.resolve()
    choices = [project / "result", project, active]
    prefix = next((p for p in choices if p and (p / "share/dev-island/jarvis/island_service.py").is_file()), None)
    if not prefix:
        line("Build", "not-found")
        print("Գործարկիր վերջին dev-island-ի պանակից, որտեղ կա result հղումը։")
        return 1
    line("Build under test", version(prefix))
    scripts = prefix / "share/dev-island/jarvis"
    python = prefix / "share/dev-island/runtime/python/bin/python3"
    if not os.access(python, os.X_OK) or not (scripts / "hermes_worker.py").is_file():
        line("Packaged runtime", "missing-or-older-build")
        return 1
    command = settings.get("jarvisHermesCommand", "")
    if not isinstance(command, str):
        line("Hermes command", "invalid")
        return 1
    project_status(python, scripts, settings)
    ok = hermes_status(python, scripts, command)
    if args.live and not ok:
        line("ChatGPT live text", "skipped-account-or-runtime")
    if not args.live:
        line("ChatGPT live text", "not-requested")
    asyncio.run(service_probe(python, scripts, settings, args.live and ok))
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (OSError, ValueError):
        print("Check = unavailable")
        raise SystemExit(1)
