"""Local Codex CLI adapter. Does not invoke a shell or make direct API calls."""
import asyncio
import contextlib
import json
import logging
import os
from pathlib import Path
import shlex
import signal
import sqlite3
import sys
import tempfile

from codex_diagnostics import provider_failure, startup_failure

logger = logging.getLogger(__name__)


class CodexError(Exception):
    pass


class CodexBridge:
    def __init__(self, state_path, command="codex", project="", timeout=900,
                 model="", sandbox="workspace-write"):
        self.command = shlex.split(command)
        if not self.command:
            raise ValueError("CODEX_COMMAND must not be empty")
        if sandbox not in ("read-only", "workspace-write", "danger-full-access"):
            raise ValueError("CODEX_SANDBOX must be read-only, workspace-write or danger-full-access")
        self.default_project = project
        self.timeout = float(timeout)
        if self.timeout <= 0:
            raise ValueError("CODEX_TIMEOUT must be positive")
        self.model = model
        self.sandbox = sandbox
        self.state_path = Path(state_path)
        self.state_path.parent.mkdir(parents=True, exist_ok=True)
        with self._db() as db:
            db.execute("""CREATE TABLE IF NOT EXISTS codex_chats (
                chat_id INTEGER PRIMARY KEY, project TEXT NOT NULL DEFAULT '',
                backend TEXT NOT NULL DEFAULT 'auto', thread_id TEXT)
            """)
        self.state_path.chmod(0o600)
        self._lock = asyncio.Lock()
        self._proc = None
        self._cancelled = False
        self.on_progress = None
        self._last_progress = ""

    def report_progress(self, message):
        if self.on_progress and message != self._last_progress:
            self._last_progress = message
            try:
                self.on_progress(message)
            except Exception:
                # Reporting is best effort; a broken UI must not stop the CLI.
                self.on_progress = None

    @contextlib.contextmanager
    def _db(self):
        with contextlib.closing(sqlite3.connect(self.state_path)) as db:
            with db:
                yield db

    def state(self, chat_id):
        with self._db() as db:
            row = db.execute(
                "SELECT project, backend, thread_id FROM codex_chats WHERE chat_id = ?",
                (chat_id,),
            ).fetchone()
        return dict(zip(("project", "backend", "thread_id"), row)) if row else {
            "project": self.default_project, "backend": "auto", "thread_id": None,
        }

    def has_state(self, chat_id):
        with self._db() as db:
            return db.execute("SELECT 1 FROM codex_chats WHERE chat_id = ?", (chat_id,)).fetchone() is not None

    def _save(self, chat_id, **changes):
        state = self.state(chat_id)
        state.update(changes)
        with self._db() as db:
            db.execute("""INSERT INTO codex_chats VALUES (?, ?, ?, ?)
                ON CONFLICT(chat_id) DO UPDATE SET project=excluded.project,
                    backend=excluded.backend, thread_id=excluded.thread_id
                """, (chat_id, state["project"], state["backend"], state["thread_id"]))

    @property
    def busy(self):
        return self._lock.locked()

    def project(self, chat_id):
        raw = self.state(chat_id)["project"]
        if not raw:
            raise CodexError("Նախ ընտրիր նախագիծը՝ /project /home/tigran/projects/my-project")
        path = Path(raw).expanduser()
        if not path.is_absolute() or not path.is_dir():
            raise CodexError("Նախագծի պանակը չկա։ Նշիր ամբողջական ուղին՝ /project /home/tigran/...")
        return path.resolve()

    def set_project(self, chat_id, raw):
        if self.busy:
            raise CodexError("Codex-ն աշխատում է։ Սպասիր կամ գրիր /codex_cancel։")
        path = Path(raw.strip()).expanduser()
        if not path.is_absolute() or not path.is_dir():
            raise CodexError("Նշիր գոյություն ունեցող պանակի ամբողջական ուղին։")
        # A new directory starts a new session; never reuse another project's thread.
        self._save(chat_id, project=str(path.resolve()), thread_id=None)
        return path.resolve()

    def set_backend(self, chat_id, backend):
        if backend not in ("auto", "codex"):
            raise CodexError("Օգտագործիր /ai codex կամ /ai auto")
        self._save(chat_id, backend=backend)

    def reset(self, chat_id):
        if self.busy:
            raise CodexError("Codex-ն աշխատում է։ Սպասիր կամ գրիր /codex_cancel։")
        self._save(chat_id, thread_id=None)

    def argv(self, thread_id, output_path):
        # Config overrides apply to both exec and exec resume, including saved threads.
        args = self.command + [
            "-c", 'approval_policy="never"',
            "-c", f'sandbox_mode="{self.sandbox}"',
            "exec",
        ]
        if thread_id:
            args.append("resume")
        args += ["--json", "--skip-git-repo-check", "--output-last-message", str(output_path)]
        if self.model:
            args += ["--model", self.model]
        if thread_id:
            args.append(thread_id)
        args.append("-")  # Send the prompt through stdin, not argv.
        return args

    async def _stop(self):
        proc = self._proc
        if proc is None:
            return
        # Each invocation owns its own process group, including any child commands.
        with contextlib.suppress(ProcessLookupError):
            os.killpg(proc.pid, signal.SIGTERM)
        try:
            await asyncio.wait_for(proc.wait(), timeout=3)
        except asyncio.TimeoutError:
            pass
        with contextlib.suppress(ProcessLookupError):
            os.killpg(proc.pid, signal.SIGKILL)
        await proc.wait()

    async def cancel(self):
        if not self.busy:
            return False
        self._cancelled = True
        await self._stop()
        return True

    async def run(self, chat_id, prompt):
        if not prompt.strip():
            raise CodexError("Նշիր առաջադրանքը՝ /codex Ուսումնասիրիր նախագիծը")
        if self.busy:
            raise CodexError("Codex-ն արդեն աշխատում է։ Սպասիր կամ գրիր /codex_cancel։")
        async with self._lock:
            project = self.project(chat_id)
            self._cancelled = False
            self._last_progress = ""
            thread_id = self.state(chat_id)["thread_id"]
            # Do not pass the Telegram/provider credentials to Codex subprocesses.
            env = os.environ.copy()
            for key in ("BOT_TOKEN", "OPENROUTER_API_KEY", "GEMINI_API_KEY", "GOOGLE_API_KEY",
                        "GEMINI_LIVE_API_KEY", "GOOGLE_GENAI_API_KEY", "GROQ_API_KEY", "TELEGRAM_BOT_TOKEN"):
                env.pop(key, None)
            with tempfile.TemporaryDirectory(prefix="jarvis-codex-") as tmp:
                output_path = Path(tmp) / "answer.txt"
                events = {"answer": "", "failed": False, "completed": False,
                          "thread_started": False, "diagnostic": ""}
                startup_stderr = bytearray()

                async def read_events():
                    buffer = b""
                    while chunk := await self._proc.stdout.read(65536):
                        buffer += chunk
                        while b"\n" in buffer:
                            line, buffer = buffer.split(b"\n", 1)
                            handle_event(line)
                        if len(buffer) > 8 * 1024 * 1024:
                            raise CodexError("Codex-ի ելքային հաղորդագրությունը չափազանց մեծ է։")
                    if buffer:
                        handle_event(buffer)

                def handle_event(line):
                    try:
                        event = json.loads(line)
                    except (ValueError, UnicodeDecodeError):
                        return
                    if not isinstance(event, dict):
                        return
                    kind = event.get("type")
                    if kind == "thread.started" and isinstance(event.get("thread_id"), str) and event["thread_id"]:
                        events["thread_started"] = True
                        self._save(chat_id, thread_id=event["thread_id"])
                        self.report_progress("Codex exec opened the conversation. Waiting for the turn to start.")
                    elif kind == "turn.started":
                        self.report_progress("Codex exec started the turn. Waiting for a reply.")
                    elif kind == "error":
                        message = event.get("message")
                        if isinstance(message, str) and message.startswith(("Reconnecting...", "Reconnecting…")):
                            self.report_progress("Codex is reconnecting to its provider.")
                        else:
                            events["diagnostic"] = provider_failure(message)
                    elif kind == "turn.failed":
                        events["failed"] = True
                        if event.get("error"):
                            events["diagnostic"] = provider_failure(event["error"])
                    elif kind == "turn.completed":
                        events["completed"] = True
                    item = event.get("item", {})
                    if (kind == "item.completed" and isinstance(item, dict)
                            and item.get("type") == "agent_message"):
                        events["answer"] = item.get("text", "")

                async def drain_errors():
                    while chunk := await self._proc.stderr.read(65536):
                        if not events["thread_started"] and len(startup_stderr) < 8192:
                            startup_stderr.extend(chunk[:8192 - len(startup_stderr)])

                tasks = []
                try:
                    self.report_progress("Starting Codex exec.")
                    self._proc = await asyncio.create_subprocess_exec(
                        sys.executable, str(Path(__file__).with_name("owned_process.py")),
                        str(os.getpid()), "--", *self.argv(thread_id, output_path),
                        cwd=str(project), env=env,
                        stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
                        stderr=asyncio.subprocess.PIPE, start_new_session=True,
                    )
                    async def execute():
                        async def finish_process():
                            # Process.wait() may itself wait for inherited pipes.
                            # Once the guardian has really exited, clean its
                            # remaining children before waiting for their EOF.
                            # A normal exit wakes the waiter immediately; the
                            # bounded check only matters for a child-held pipe.
                            waiter = asyncio.create_task(self._proc.wait())
                            try:
                                while self._proc.returncode is None:
                                    done, _ = await asyncio.wait({waiter}, timeout=.025)
                                    if done:
                                        break
                                await self._stop()
                                return await waiter
                            finally:
                                if not waiter.done():
                                    waiter.cancel()
                                await asyncio.gather(waiter, return_exceptions=True)

                        tasks.extend([asyncio.create_task(read_events()),
                                      asyncio.create_task(drain_errors()),
                                      asyncio.create_task(finish_process())])
                        try:
                            self._proc.stdin.write(prompt.encode("utf-8"))
                            await self._proc.stdin.drain()
                        except (BrokenPipeError, ConnectionResetError):
                            # A launcher can exit before accepting the prompt. Preserve
                            # its diagnostic and return code from the reader tasks.
                            pass
                        finally:
                            self._proc.stdin.close()
                        results = await asyncio.gather(*tasks)
                        return results[-1]

                    returncode = await asyncio.wait_for(execute(), timeout=self.timeout)
                    if self._cancelled:
                        raise CodexError("Codex-ի առաջադրանքը դադարեցվեց։ Արդեն կատարված փոփոխությունները կարող են մնացած լինել։")
                    if returncode or events["failed"] or not events["completed"]:
                        diagnostic = events["diagnostic"]
                        if not events["thread_started"]:
                            diagnostic = diagnostic or startup_failure(startup_stderr)
                        if not diagnostic and returncode in (126, 127) and not events["thread_started"]:
                            diagnostic = (f"The configured Codex launcher exited with code {returncode}. "
                                          "Check its executable path and dependencies in Jarvis settings.")
                        if not diagnostic and returncode:
                            diagnostic = f"Codex exec exited with code {returncode} before confirming a reply."
                        diagnostic = diagnostic or "Codex exec finished without confirming a completed turn."
                        if events["thread_started"]:
                            diagnostic += " Check any changes before retrying."
                        raise CodexError(diagnostic)
                    answer = ""
                    if output_path.exists():
                        with output_path.open("rb") as output:
                            data = output.read(8 * 1024 * 1024 + 1)
                        if len(data) > 8 * 1024 * 1024:
                            raise CodexError("Codex-ի պատասխանը չափազանց մեծ է։")
                        answer = data.decode("utf-8", errors="replace").strip()
                    answer = answer or events["answer"]
                    if not answer:
                        raise CodexError("Codex-ը պատասխան չվերադարձրեց։ Ստուգիր նախագիծը և CLI-ի կարգավորումները։")
                    return answer
                except FileNotFoundError as exc:
                    raise CodexError("Codex-ի գործարկիչը չի գտնվել։ Ստուգիր CODEX_COMMAND-ը։ Zsh alias-ը bot-ի մեջ չի գործում։") from exc
                except asyncio.TimeoutError as exc:
                    raise CodexError("Codex-ի ժամանակը սպառվեց։ Ստուգիր git diff-ը․ փոփոխությունները կարող են մասամբ կատարված լինել։") from exc
                finally:
                    await self._stop()
                    for task in tasks:
                        task.cancel()
                    if tasks:
                        await asyncio.gather(*tasks, return_exceptions=True)
                    self._proc = None
