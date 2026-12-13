"""Offline CLI fixture: no model calls, network access, or real file edits."""
import json
import os
from pathlib import Path
import subprocess
import sys
import time

args = sys.argv[1:]
prompt = sys.stdin.read()
capture = {
    "argv": args, "prompt": prompt, "cwd": os.getcwd(),
    "has_bot_token": "BOT_TOKEN" in os.environ,
    "has_provider_key": "OPENROUTER_API_KEY" in os.environ,
}
Path("capture.json").write_text(json.dumps(capture))

def emit(event):
    print(json.dumps(event), flush=True)

if prompt == "startup-policy":
    print("Error: `approval_policy = \"never\"` cannot be used because requirements do not allow "
          "`sandbox_mode = \"danger-full-access\"`; private fixture details", file=sys.stderr)
    sys.exit(1)

thread = args[-2] if "resume" in args else "00000000-0000-0000-0000-000000000007"
emit({"type": "thread.started", "thread_id": thread})
emit({"type": "turn.started"})
if prompt == "retry-then-reply":
    emit({"type": "error", "message": "Reconnecting... 1/5"})
    emit({"type": "error", "message": "Reconnecting... 2/5"})
if prompt == "unauthorized":
    emit({"type": "turn.failed", "error": {"codexErrorInfo": "unauthorized", "message": "private fixture"}})
    sys.exit(1)
if prompt == "private-tool-error":
    print("Error: unauthorized private fixture", file=sys.stderr)
    emit({"type": "turn.failed", "error": {"message": "Tool output was: unauthorized private fixture"}})
    sys.exit(1)
if prompt in ("slow", "timeout"):
    subprocess.Popen([sys.executable, "-c",
                      "import time,pathlib;time.sleep(0.8);pathlib.Path('orphan.txt').write_text('bad')"])
    Path("started").touch()
    time.sleep(30)
if prompt == "failure":
    emit({"type": "turn.failed", "error": {"message": "simulated failure"}})
    sys.exit(1)
if prompt == "incomplete":
    emit({"type": "item.completed", "item": {"type": "agent_message", "text": "partial"}})
    sys.exit(0)

answer = "x" * 200000 if prompt == "large" else "Պատասխան՝ " + prompt
sys.stderr.write("private progress\n" * 10000)
emit({"type": "item.completed", "item": {"type": "agent_message", "text": answer}})
if prompt != "no-output-file":
    Path(args[args.index("--output-last-message") + 1]).write_text(answer)
# No trailing newline: exercise the adapter's final buffered event.
print(json.dumps({"type": "turn.completed"}), end="", flush=True)
