"""An on-demand, owned Hermes Agent runtime shared by the Island's chat inputs."""
import asyncio
import json
import os
from pathlib import Path
import shutil
import shlex
import tempfile
import uuid

from codex_bridge import CodexBridge, CodexError
from process_tools import assistant_launcher, owned_argv, terminate


MAX_FRAME = 256 * 1024
MAX_REPLY = 16000
HISTORY_LIMIT = 64000
HELPER = Path(__file__).with_name("hermes_worker.py")
MISSING_RUNTIME = "Hermes Agent is unavailable. Install the Dev Island Hermes runtime and check its executable in Settings."
ERRORS = {
    "auth": "Hermes needs a ChatGPT login. From the Dev Island source directory, run bash scripts/install-hermes.sh --connect.",
    "network": "Hermes could not reach the ChatGPT service. Check the connection and try again.",
    "limit": "ChatGPT reported a usage limit to Hermes. Check your account's available usage.",
    "model": "The selected ChatGPT model is unavailable. Check the model in Hermes or Codex settings.",
    "runtime": MISSING_RUNTIME,
    "unsupported": "The installed Hermes runtime does not support the requested account or access settings.",
    "incomplete": "Hermes did not confirm a completed reply. Check any changes before retrying.",
    "size": "The Hermes reply is too large for the Island chat.",
    "provider": "Hermes could not finish this turn with the selected ChatGPT account.",
}
STAGES = {
    "loading": "Loading Hermes Agent…",
    "auth": "Hermes is checking the ChatGPT login…",
    "waiting": "Hermes is waiting for ChatGPT…",
    "tool": "Hermes is using a tool…",
    "receiving": "Hermes is receiving the reply…",
}


def runtime_for(command):
    """Use the interpreter in the official Nix/portable manifest or Hermes venv."""
    if len(command) != 1:
        raise CodexError("Set the path to the Hermes executable without extra arguments.")
    found = shutil.which(command[0])
    if not found:
        raise CodexError(MISSING_RUNTIME)
    # A Nix profile can symlink bin/hermes across multiple store outputs.
    root = Path(found).resolve().parent.parent
    adjacent = Path(found).absolute().parent / "python3"
    for candidate in (root, Path(found).absolute().parent.parent):
        manifest = candidate / "manifest.json"
        if not manifest.is_file():
            continue
        try:
            spec = json.loads(manifest.read_text())["runtime"]["storePython"]
            binary = candidate / spec
        except (ValueError, OSError, KeyError, TypeError):
            continue
        if binary.is_file() and os.access(binary, os.X_OK):
            return str(binary), str(candidate)
    for binary in (adjacent, root / "bin/python3"):
        if binary.is_file() and os.access(binary, os.X_OK):
            return str(binary), None
    raise CodexError(MISSING_RUNTIME)


def bounded_history(messages):
    """Keep only complete user/assistant pairs, newest first when space is scarce."""
    used = 0
    pairs = []
    for i in range(len(messages) - 2, -1, -2):
        user, answer = messages[i:i + 2]
        if user["role"] != "user" or answer["role"] != "assistant":
            break
        used += len(user["content"]) + len(answer["content"])
        if used > HISTORY_LIMIT or len(pairs) >= 20:
            break
        pairs.append((user, answer))
    return [message for pair in reversed(pairs) for message in pair]


def package_environment(root):
    """Restore the runtime resource paths that the upstream Nix launcher exports."""
    bundle = Path(root)
    command_map = bundle / "command-map.json"
    if command_map.is_file():
        mapping = json.loads(command_map.read_text()).get("env", {})
        names = ("HERMES_INSTALL_ROOT", "HERMES_BUNDLED_SKILLS", "HERMES_BUNDLED_PLUGINS",
                 "HERMES_BUNDLED_LOCALES", "HERMES_NODE", "HERMES_PYTHON")
        return {name: mapping[name] for name in names if isinstance(mapping.get(name), str)}
    manifest = json.loads((bundle / "manifest.json").read_text())
    return {"HERMES_INSTALL_ROOT": str(bundle / manifest.get("repo", "."))}


class TemporaryChat:
    """An isolated, in-memory conversation while the configured project is unavailable."""
    def __init__(self, owner):
        self.owner = owner
        self.thread = uuid.uuid4().hex
        self.history = []
        self.directory = tempfile.TemporaryDirectory(prefix="island-hermes-chat-")


class HermesBridge(CodexBridge):
    streaming = True

    def __init__(self, state_path, command=None, project="", timeout=150,
                 model="", sandbox="workspace-write", *, idle_seconds=60):
        self.automatic_launcher = not command
        command = command or "hermes"
        path = os.path.expanduser(command)
        if os.path.isfile(path):
            command = shlex.quote(path)
        super().__init__(state_path, command, project, timeout, model, sandbox)
        self.idle_seconds = idle_seconds
        self._idle_handle = None
        self._idle_cleanup = None
        self._active_task = None
        self._scope = None
        self._closed = False
        self._temporary_chat = None
        with self._db() as db:
            db.execute("""CREATE TABLE IF NOT EXISTS hermes_context (
                chat_id INTEGER PRIMARY KEY, thread_id TEXT, project TEXT,
                access TEXT, model TEXT, history TEXT)""")

    @property
    def busy(self):
        return self._lock.locked() and self._idle_cleanup is None

    def set_backend(self, chat_id, backend):
        if backend not in ("auto", "hermes", "codex"):
            raise CodexError("Choose Hermes or automatic routing.")
        self._save(chat_id, backend=backend)

    def _context(self, chat_id, project):
        thread = self.state(chat_id)["thread_id"]
        with self._db() as db:
            row = db.execute("""SELECT history FROM hermes_context WHERE
                chat_id=? AND thread_id=? AND project=? AND access=? AND model=?""",
                (chat_id, thread, str(project), self.sandbox, self.model)).fetchone()
        if row:
            return thread, json.loads(row[0])
        return uuid.uuid4().hex, []

    def _remember(self, chat_id, thread, project, history):
        current = self.state(chat_id)
        with self._db() as db:
            db.execute("INSERT OR REPLACE INTO codex_chats VALUES (?,?,?,?)",
                       (chat_id, current["project"], current["backend"], thread))
            db.execute("INSERT OR REPLACE INTO hermes_context VALUES (?,?,?,?,?,?)",
                       (chat_id, thread, str(project), self.sandbox, self.model,
                        json.dumps(bounded_history(history), ensure_ascii=False)))

    def reset(self, chat_id):
        super().reset(chat_id)
        self._clear_temporary_chat()
        with self._db() as db:
            db.execute("DELETE FROM hermes_context WHERE chat_id=?", (chat_id,))

    def _clear_temporary_chat(self):
        if self._temporary_chat is not None:
            self._temporary_chat.directory.cleanup()
            self._temporary_chat = None

    def _cancel_idle(self):
        if self._idle_handle:
            self._idle_handle.cancel()
            self._idle_handle = None

    async def _reap(self):
        self._cancel_idle()
        proc, self._proc = self._proc, None
        self._scope = None
        if proc is not None:
            await terminate(proc)

    async def _expire(self, expected):
        async with self._lock:
            if self._proc is expected and self._idle_handle is None:
                self._idle_cleanup = asyncio.current_task()
                try:
                    await self._reap()
                finally:
                    self._idle_cleanup = None

    def _schedule_idle(self):
        proc = self._proc
        if proc is None or self._closed:
            return
        def fire():
            self._idle_handle = None
            asyncio.create_task(self._expire(proc))
        self._idle_handle = asyncio.get_running_loop().call_later(self.idle_seconds, fire)

    async def _start(self, scope):
        if self._proc and self._proc.returncode is None and self._scope == scope:
            return self._proc
        await self._reap()
        command = [assistant_launcher("hermes", "hermes", configured=False)] if self.automatic_launcher else self.command
        python, install_root = runtime_for(command)
        env = os.environ.copy()
        for key in ("BOT_TOKEN", "TELEGRAM_BOT_TOKEN", "TELEGRAM_TOKEN", "OPENROUTER_API_KEY",
                    "GEMINI_API_KEY", "GOOGLE_API_KEY", "GEMINI_LIVE_API_KEY",
                    "GOOGLE_GENAI_API_KEY", "GROQ_API_KEY", "HERMES_YOLO_MODE",
                    "HERMES_ACCEPT_HOOKS", "HERMES_TUI_GATEWAY_URL", "TERMINAL_CWD",
                    "OPENAI_API_KEY", "ANTHROPIC_API_KEY", "HERMES_KANBAN_TASK",
                    "HERMES_INTERACTIVE", "HERMES_GATEWAY_SESSION", "HERMES_EXEC_ASK",
                    "JARVIS_ENV_FILE"):
            env.pop(key, None)
        env["HERMES_SINGLE_QUERY_SESSION"] = "1"
        if install_root:
            env.update(package_environment(install_root))
        self.report_progress(STAGES["loading"])
        launch = asyncio.create_task(asyncio.create_subprocess_exec(
            *owned_argv([python, "-I", "-u", str(HELPER)]), cwd=scope[0], env=env,
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL, start_new_session=True, limit=MAX_FRAME))
        try:
            self._proc = await asyncio.shield(launch)
        except asyncio.CancelledError:
            self._proc = await launch
            raise
        self._scope = scope
        return self._proc

    async def _turn(self, chat_id, prompt, on_delta, on_message, chat_only):
        if chat_only:
            if self._temporary_chat is None or self._temporary_chat.owner != chat_id:
                self._clear_temporary_chat()
                self._temporary_chat = TemporaryChat(chat_id)
            transient = self._temporary_chat
            project, thread, history = transient.directory.name, transient.thread, transient.history
            access = "read-only"
        else:
            self._clear_temporary_chat()
            project = self.project(chat_id)
            thread, history = self._context(chat_id, project)
            access = self.sandbox
        proc = await self._start((str(project), chat_id, thread, access, self.model))
        turn = uuid.uuid4().hex
        request = dict(turn=turn, session=thread, model=self.model, access=access,
                       prompt=prompt, history=history, budget=self.timeout)
        proc.stdin.write(json.dumps(request, ensure_ascii=False).encode() + b"\n")
        await proc.stdin.drain()
        count = 0
        while line := await proc.stdout.readline():
            frame = json.loads(line)
            if not isinstance(frame, dict) or frame.get("turn") != turn:
                raise CodexError("Hermes returned an unexpected reply identifier.")
            event = frame.get("event")
            if event == "progress" and frame.get("stage") in STAGES:
                self.report_progress(STAGES[frame["stage"]])
            elif event == "delta":
                delta = frame.get("text")
                if not isinstance(delta, str):
                    raise CodexError("Hermes returned invalid reply text.")
                count += len(delta)
                if count > MAX_REPLY * 4:
                    raise CodexError(ERRORS["size"])
                self.report_progress(STAGES["receiving"])
                if on_delta:
                    on_delta(dict(itemId=turn, generation=turn, phase="partial_answer", text=delta))
            elif event == "error":
                raise CodexError(ERRORS.get(frame.get("code"), ERRORS["provider"]))
            elif event == "result":
                answer = frame.get("text")
                if not isinstance(answer, str) or not answer.strip():
                    raise CodexError(ERRORS["incomplete"])
                if len(answer) > MAX_REPLY:
                    raise CodexError(ERRORS["size"])
                messages = [
                    *history, {"role": "user", "content": prompt},
                    {"role": "assistant", "content": answer}]
                if chat_only:
                    transient.history = bounded_history(messages)
                else:
                    self._remember(chat_id, thread, project, messages)
                if on_message:
                    on_message(dict(itemId=turn, generation=turn, phase="final_answer", text=answer))
                return answer
        raise CodexError("The Hermes runtime closed before returning a reply. Check its installation.")

    async def run(self, chat_id, prompt, *, on_delta=None, on_message=None, chat_only=False):
        if self._idle_cleanup is not None:
            await asyncio.shield(self._idle_cleanup)
        if self._closed or self.busy:
            raise CodexError("Hermes is unavailable for a new turn. Wait or cancel the current turn.")
        if not isinstance(prompt, str) or not prompt.strip() or len(prompt.encode()) > 128 * 1024:
            raise CodexError("Enter a shorter, nonempty message for Hermes.")
        self._cancel_idle()
        async with self._lock:
            self._cancelled = False
            self._last_progress = ""
            self._active_task = asyncio.create_task(self._turn(chat_id, prompt, on_delta, on_message, chat_only))
            try:
                return await asyncio.wait_for(self._active_task, self.timeout)
            except asyncio.TimeoutError:
                await self._reap()
                raise CodexError("Hermes exceeded the turn time limit. Check any changes before retrying.") from None
            except asyncio.CancelledError:
                await self._reap()
                if self._cancelled:
                    raise CodexError("The Hermes turn was cancelled. Check any changes before retrying.") from None
                raise
            except CodexError:
                await self._reap()
                raise
            except (ValueError, OSError, TypeError, KeyError):
                await self._reap()
                raise CodexError("The Hermes runtime could not complete the request.") from None
            finally:
                self._active_task = None
                self._schedule_idle()

    async def steer(self, chat_id, prompt):
        raise CodexError("Hermes is already working. Wait for the reply or press Cancel before sending a new message.")

    async def cancel(self):
        task = self._active_task
        if task is None or task.done():
            return False
        self._cancelled = True
        task.cancel()
        # run() reaps the entire owned process group before releasing its lock.
        async with self._lock:
            return True

    async def close(self):
        self._closed = True
        await self.cancel()
        async with self._lock:
            await self._reap()
            self._clear_temporary_chat()
