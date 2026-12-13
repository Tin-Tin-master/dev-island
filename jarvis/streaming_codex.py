"""Optional owned Codex app-server transport; never falls back or replays a turn.

Public-text callbacks are synchronous and must only enqueue bounded work. The
caller receives provisional agent text; only run() returning proves completion.
"""
import asyncio
import contextlib
import inspect
import json
import math
import os

from codex_bridge import CodexBridge, CodexError
from codex_diagnostics import provider_failure, startup_failure
from process_tools import owned_argv, terminate


MAX_FRAME = 1024 * 1024
MAX_TEXT = 256 * 1024
MAX_PROMPT = 64 * 1024
MAX_ITEMS = 128
MAX_CALLS = 16
CATALOG_TIMEOUT = 2
MAX_EARLY_EVENTS = 256
PHASES = {"commentary", "partial_answer", "final_answer"}
SECRET_ENVIRONMENT = ("BOT_TOKEN", "OPENROUTER_API_KEY", "GEMINI_API_KEY", "GOOGLE_API_KEY",
                      "GEMINI_LIVE_API_KEY", "GOOGLE_GENAI_API_KEY", "GROQ_API_KEY", "TELEGRAM_BOT_TOKEN")
DISCONNECTED = "Codex streaming connection ended. The request was not replayed; check any changes before retrying."


class _TurnEndedError(CodexError):
    """A matching terminal notification ended the turn without success."""


def identifier(value):
    return isinstance(value, str) and 0 < len(value) <= 256 and all(ord(c) > 32 for c in value)


def prompt_input(prompt):
    if not isinstance(prompt, str) or not prompt.strip() or len(prompt.encode("utf-8")) > MAX_PROMPT:
        raise CodexError("Enter a nonempty Jarvis message shorter than64KiB.")
    return [{"type": "text", "text": prompt, "text_elements": []}]


class StreamingCodexBridge(CodexBridge):
    def __init__(self, *args, fast_reasoning=True, rpc_timeout=20, idle_seconds=60, **kwargs):
        super().__init__(*args, **kwargs)
        self.fast_reasoning = bool(fast_reasoning)
        self.rpc_timeout = max(.1, min(float(rpc_timeout), 60))
        self.idle_seconds = float(idle_seconds)
        if not math.isfinite(self.idle_seconds) or not .01 <= self.idle_seconds <= 3600:
            raise ValueError("The Codex idle timeout must be between .01 and3600seconds.")
        self._reader_task = self._errors_task = self._cleanup_task = None
        self._startup_stderr = None
        self._spawn_task = None
        self._pending = {}
        self._serial = self._generation = 0
        self._ready = self._closed = False
        self._loaded_threads = {}
        self._efforts = None
        self._active = None
        self._stop_lock = asyncio.Lock()
        self._write_lock = asyncio.Lock()
        self._idle_handle = self._idle_task = None

    @property
    def streaming(self):
        return True

    @property
    def busy(self):
        # A new user turn may wait briefly for an idle shutdown already in
        # progress; that housekeeping is not an active computer task.
        return self._active is not None and self._lock.locked()

    def _cancel_idle(self):
        if self._idle_handle is not None:
            self._idle_handle.cancel()
            self._idle_handle = None

    def _schedule_idle(self):
        self._cancel_idle()
        process, generation = self._proc, self._generation
        if self._closed or process is None or process.returncode is not None or not self._ready:
            return
        def expired():
            self._idle_handle = None
            self._idle_task = asyncio.create_task(self._expire_idle(process, generation))
        self._idle_handle = asyncio.get_running_loop().call_later(self.idle_seconds, expired)

    async def _expire_idle(self, process, generation):
        async with self._lock:
            if (self._closed or self._active is not None or process is not self._proc
                    or generation != self._generation):
                return
            if self._pending:
                self._schedule_idle()
                return
            await self._disconnect(process)

    def _fail_connection(self, message=DISCONNECTED):
        self._ready = False
        for future in tuple(self._pending.values()):
            if not future.done():
                future.set_exception(CodexError(message))
        active = self._active
        if (active is not None and active["server"] is not None
                and active["server"] is self._proc and not active["done"].done()):
            active["done"].set_exception(CodexError(message))

    async def _disconnect(self, process=None):
        async with self._stop_lock:
            if self._spawn_task is not None and (process is None or process is self._proc):
                spawn, self._spawn_task = self._spawn_task, None
                if not spawn.done():
                    spawn.cancel()
                result = (await asyncio.gather(spawn, return_exceptions=True))[0]
                if not isinstance(result, BaseException) and self._proc is None:
                    self._proc = result
            process = process or self._proc
            if process is None:
                return
            if process is not self._proc:
                await terminate(process)
                return
            self._fail_connection()
            self._proc = None
            self._startup_stderr = None
            self._loaded_threads.clear()
            self._efforts = None
            tasks = (self._reader_task, self._errors_task)
            self._reader_task = self._errors_task = None
            await terminate(process)
            for task in tasks:
                if task and task is not asyncio.current_task():
                    task.cancel()
            await asyncio.gather(*(t for t in tasks if t and t is not asyncio.current_task()),
                                 return_exceptions=True)

    async def _write(self, value):
        data = json.dumps(value, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode("utf-8") + b"\n"
        if len(data) > MAX_FRAME:
            raise CodexError("The Codex request exceeded its bounded frame size.")
        async with self._write_lock:
            process = self._proc
            if process is None or process.returncode is not None:
                raise CodexError(DISCONNECTED)
            try:
                process.stdin.write(data)
                await asyncio.wait_for(process.stdin.drain(), self.rpc_timeout)
            except (OSError, ConnectionError, asyncio.TimeoutError):
                raise CodexError(DISCONNECTED) from None

    async def _rpc(self, method, params):
        if len(self._pending) >= MAX_CALLS:
            raise CodexError("Too many pending Codex protocol requests.")
        self._serial += 1
        request_id = self._serial
        future = asyncio.get_running_loop().create_future()
        self._pending[request_id] = future
        try:
            await self._write({"id": request_id, "method": method, "params": params})
            return await asyncio.wait_for(future, self.rpc_timeout)
        except asyncio.TimeoutError:
            raise CodexError("Codex did not acknowledge the request. It was not replayed.") from None
        finally:
            self._pending.pop(request_id, None)
            if not future.done():
                future.cancel()
            elif not future.cancelled():
                # Retrieve an error even if a failed write prevented awaiting it.
                future.exception()

    async def _read(self, process):
        try:
            while line := await process.stdout.readline():
                if len(line) > MAX_FRAME:
                    raise ValueError()
                value = json.loads(line)
                if not isinstance(value, dict):
                    raise ValueError()
                await self._dispatch(value)
        except asyncio.CancelledError:
            raise
        except (OSError, ValueError, TypeError, UnicodeError, CodexError):
            self._fail_connection("Codex returned an incompatible or oversized streaming message. No request was replayed.")
        finally:
            if process is self._proc:
                failure = ""
                if self._startup_stderr is not None and self._errors_task is not None:
                    # The two pipes may report EOF in either order. A descendant
                    # holding stderr open must not prevent reporting a failed start.
                    await asyncio.wait([self._errors_task], timeout=.1)
                    failure = startup_failure(bytes(self._startup_stderr or b""))
                    self._startup_stderr = None
                    if not failure and process.returncode == 127:
                        failure = "Could not launch Codex. Check the executable in Jarvis settings."
                self._fail_connection(failure or DISCONNECTED)
                self._cleanup_task = asyncio.create_task(self._disconnect(process))

    async def _drain_errors(self, process):
        while chunk := await process.stderr.read(65536):
            if self._startup_stderr is not None:
                self._startup_stderr.extend(chunk[:8192 - len(self._startup_stderr)])

    async def _ensure_server(self, project):
        self._cancel_idle()
        if self._closed or self._cancelled:
            raise CodexError("The Jarvis request was cancelled.")
        if self._proc is not None and self._proc.returncode is None and self._ready:
            self._active["server"] = self._proc
            return
        await self._disconnect()
        self.report_progress("Connecting to Codex app-server…")
        environment = os.environ.copy()
        for name in SECRET_ENVIRONMENT:
            environment.pop(name, None)
        command = self.command + ["-c", 'approval_policy="never"',
                                  "-c", f'sandbox_mode="{self.sandbox}"', "app-server"]
        try:
            spawn = self._spawn_task = asyncio.create_task(asyncio.create_subprocess_exec(
                *owned_argv(command), cwd=str(project), env=environment,
                stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
                stderr=asyncio.subprocess.PIPE, start_new_session=True, limit=MAX_FRAME + 1))
            process = await asyncio.shield(spawn)
            if self._spawn_task is not spawn:
                await terminate(process)
                raise CodexError("The Jarvis request was cancelled before its server started.")
            self._proc = process
            self._spawn_task = None
            self._active["server"] = process
        except OSError:
            self._spawn_task = None
            raise CodexError("The Codex streaming launcher could not start. Check the selected command.") from None
        except asyncio.CancelledError:
            if self._cancelled or self._closed:
                raise CodexError("The Jarvis request was cancelled before its server started.") from None
            raise
        if self._closed or self._cancelled:
            await self._disconnect()
            raise CodexError("The Jarvis request was cancelled.")
        self._startup_stderr = bytearray()
        self._reader_task = asyncio.create_task(self._read(process))
        self._errors_task = asyncio.create_task(self._drain_errors(process))
        result = await self._rpc("initialize", {
            "clientInfo": {"name": "dev_island_jarvis", "title": "Dev Island Jarvis", "version": "0.30.1"},
            "capabilities": {"experimentalApi": True}})
        self._startup_stderr = None
        if not isinstance(result, dict) or not isinstance(result.get("userAgent"), str):
            raise CodexError("The installed Codex does not support this streaming protocol.")
        await self._write({"method": "initialized", "params": {}})
        self._ready = True

    async def _thread(self, chat_id, project):
        saved = self.state(chat_id)["thread_id"]
        if saved and not identifier(saved):
            raise CodexError("The saved Codex thread id is invalid; no new conversation was substituted.")
        if saved in self._loaded_threads:
            return saved, self.model or self._loaded_threads[saved]
        if len(self._loaded_threads) >= 16:
            # Project/reset churn must not accumulate indefinitely in the
            # persistent server. This happens before starting any new turn.
            self._active["server"] = None
            await self._disconnect()
            await self._ensure_server(project)
        params = {"cwd": str(project), "sandbox": self.sandbox, "approvalPolicy": "never"}
        if self.model:
            params["model"] = self.model
        if saved:
            params.update(threadId=saved, excludeTurns=True)
        self.report_progress("Opening the Codex conversation…")
        result = await self._rpc("thread/resume" if saved else "thread/start", params)
        if not isinstance(result, dict) or not isinstance(result.get("thread"), dict):
            raise CodexError("Codex returned no compatible thread. The saved conversation was kept.")
        actual_model = result.get("model")
        policy = {"read-only": "readOnly", "workspace-write": "workspaceWrite",
                  "danger-full-access": "dangerFullAccess"}[self.sandbox]
        actual_sandbox = result.get("sandbox")
        actual_directory = result.get("cwd")
        if (not isinstance(actual_model, str) or not actual_model or len(actual_model) > 4096
                or (self.model and actual_model != self.model)):
            raise CodexError("Codex did not confirm the selected model. No alternate model was used.")
        if (not isinstance(actual_sandbox, dict) or actual_sandbox.get("type") != policy
                or result.get("approvalPolicy") != "never" or not isinstance(actual_directory, str)
                or os.path.realpath(actual_directory) != str(project)):
            raise CodexError("Codex did not confirm the requested project and access settings. No turn was started.")
        status = result["thread"].get("status")
        if isinstance(status, dict) and status.get("type") == "active":
            raise CodexError("The saved Codex thread already has an active turn. No overlapping task was started.")
        thread_id = result["thread"].get("id")
        if not identifier(thread_id) or (saved and thread_id != saved):
            raise CodexError("Codex did not resume the requested conversation. No replacement turn was started.")
        self._save(chat_id, thread_id=thread_id)
        selected_model = self.model or actual_model
        self._loaded_threads[thread_id] = selected_model
        return thread_id, selected_model

    async def _low_effort(self, model):
        if not self.fast_reasoning or not isinstance(model, str) or not model:
            return None
        if self._efforts is None:
            self._efforts = {}
            try:
                # Effort discovery is optional. A slow or paginated catalog
                # must not hold the real turn behind network-sized deadlines.
                result = await asyncio.wait_for(self._rpc("model/list", {"limit": 100}), CATALOG_TIMEOUT)
                if not isinstance(result, dict) or not isinstance(result.get("data"), list):
                    return None
                for row in result["data"][:100]:
                    if not isinstance(row, dict):
                        continue
                    key = row.get("model") or row.get("id")
                    efforts = row.get("supportedReasoningEfforts", [])
                    if isinstance(key, str) and len(key) <= 512 and isinstance(efforts, list):
                        self._efforts[key] = {e.get("reasoningEffort") for e in efforts[:16]
                                              if isinstance(e, dict) and isinstance(e.get("reasoningEffort"), str)}
            except (CodexError, asyncio.TimeoutError):
                # Catalog failure never selects a different model or invents a
                # supported effort. Let the turn retain its existing settings.
                return None
        return "low" if "low" in self._efforts.get(model, ()) else None

    def _callback(self, kind, item_id, text, phase):
        active = self._active
        callback = active.get(kind)
        if callback is None:
            return
        try:
            result = callback({"generation": active["generation"], "threadId": active["thread"],
                               "turnId": active["turn"], "itemId": item_id, "phase": phase, "text": text})
            if inspect.isawaitable(result):
                if inspect.iscoroutine(result):
                    result.close()
                active[kind] = None
        except Exception:
            # UI/audio progress must not prevent an authorized computer task.
            active[kind] = None

    def _public_item(self, item_id, text, phase, *, delta=False, notify=True):
        active = self._active
        if not identifier(item_id) or not isinstance(text, str):
            raise CodexError("Codex returned malformed public text.")
        items = active["items"]
        if item_id not in items:
            if len(items) >= MAX_ITEMS:
                raise CodexError("The Codex turn exceeded its public item limit.")
            items[item_id] = {"text": "", "phase": None, "completed": False}
        entry = items[item_id]
        if delta and entry["completed"]:
            return
        old = entry["text"]
        updated = old + text if delta else text
        total = active["characters"] - len(old) + len(updated)
        if total > MAX_TEXT:
            raise CodexError("The Codex turn exceeded its public text limit.")
        active["characters"] = total
        entry["text"] = updated
        if isinstance(phase, str) and phase in PHASES:
            entry["phase"] = phase
        if text and notify:
            self.report_progress("Receiving Codex reply text…")
        if delta:
            if text and notify:
                self._callback("on_delta", item_id, text, entry["phase"])
        elif not entry["completed"]:
            entry["completed"] = True
            if notify:
                self._callback("on_message", item_id, text, entry["phase"])

    async def _dispatch(self, message, *, failure=""):
        method = message.get("method")
        if method is None and "id" in message:
            request_id = message["id"]
            if type(request_id) is not int:
                return
            future = self._pending.get(request_id)
            if future is None or future.done():
                return
            if "error" in message:
                detail = provider_failure(message["error"])
                future.set_exception(CodexError(detail or "The installed Codex rejected a streaming request. No alternate execution was used."))
            elif "result" in message:
                future.set_result(message["result"])
            else:
                future.set_exception(CodexError("Codex returned an incompatible streaming response."))
            return
        if not isinstance(method, str):
            raise CodexError("Malformed Codex streaming frame.")
        if "id" in message:
            # Noninteractive Jarvis does not grant newly requested permissions
            # or fabricate answers to provider questions.
            await self._write({"id": message["id"], "error": {"code": -32601,
                               "message": "Interactive requests are unavailable in Jarvis streaming mode."}})
            active = self._active
            if active and not active["done"].done():
                active["done"].set_exception(CodexError("Codex needs an interactive decision. Continue in its normal desktop or terminal client."))
            return
        active = self._active
        params = message.get("params", {})
        if active is None or not isinstance(params, dict) or params.get("threadId") != active["thread"]:
            return
        turn = params.get("turn")
        turn_id = params.get("turnId") or (turn.get("id") if isinstance(turn, dict) else None)
        if not identifier(turn_id):
            return
        if active["turn"] is None:
            if not active["start_sent"]:
                return
            # Replies and notifications can be interleaved. Only the turn id
            # returned to our own start RPC may bind this generation. Buffer
            # bounded pre-ack events and discard stale previous-turn events.
            if method not in ("turn/started", "turn/completed", "item/started", "item/completed",
                              "item/agentMessage/delta", "error"):
                return
            if method in ("item/started", "item/completed"):
                item = params.get("item", {})
                if not isinstance(item, dict):
                    return
                if item.get("type") != "agentMessage":
                    if method == "item/completed":
                        return
                    params = {**params, "item": {"id": item.get("id"), "type": item.get("type")}}
                    message = {"method": method, "params": params}
            elif method == "turn/completed" and isinstance(turn, dict):
                failure = provider_failure(turn.get("error"))
                items = turn.get("items", [])
                if not isinstance(items, list) or len(items) > MAX_ITEMS:
                    raise CodexError("Codex returned an oversized completed turn.")
                message = {"method": method, "params": {"threadId": active["thread"], "turn": {
                    "id": turn_id, "status": turn.get("status"),
                    "items": [item for item in items if isinstance(item, dict) and item.get("type") == "agentMessage"]}}}
            elif method == "error":
                failure = provider_failure(params.get("error"))
                message = {"method": method, "params": {"threadId": active["thread"], "turnId": turn_id,
                            "willRetry": params.get("willRetry")}}
            size = len(json.dumps(message, ensure_ascii=False).encode("utf-8")) + len(failure)
            if len(active["early"]) >= MAX_EARLY_EVENTS or active["early_bytes"] + size > MAX_FRAME:
                raise CodexError("Codex exceeded the bounded pre-acknowledgement stream.")
            active["early"].append((message, failure))
            active["early_bytes"] += size
            return
        if turn_id != active["turn"] or active["done"].done():
            return
        if method == "item/started":
            item = params.get("item", {})
            if not isinstance(item, dict) or not identifier(item.get("id")):
                return
            if len(active["types"]) >= MAX_ITEMS and item["id"] not in active["types"]:
                raise CodexError("The Codex turn exceeded its item limit.")
            active["types"][item["id"]] = item.get("type")
            if item.get("type") == "agentMessage":
                self._public_item(item["id"], "", item.get("phase"), delta=True, notify=False)
        elif method == "item/agentMessage/delta":
            item_id = params.get("itemId")
            if active["types"].get(item_id) == "agentMessage":
                self._public_item(item_id, params.get("delta"), None, delta=True)
        elif method == "item/completed":
            item = params.get("item", {})
            if isinstance(item, dict) and item.get("type") == "agentMessage":
                self._public_item(item.get("id"), item.get("text"), item.get("phase"))
        elif method == "error":
            if params.get("willRetry") is True:
                self.report_progress("Codex is retrying this turn…")
            else:
                detail = failure or provider_failure(params.get("error"))
                active["done"].set_exception(CodexError(detail or "Codex could not finish this turn. No alternate model or execution was used."))
        elif method == "turn/completed":
            if self._cancelled or self._closed:
                active["done"].set_exception(_TurnEndedError("The Jarvis task was cancelled. Changes already made may remain."))
                return
            if not isinstance(turn, dict) or turn.get("status") != "completed":
                text = "The Jarvis task was cancelled. Changes already made may remain." if self._cancelled or (isinstance(turn, dict) and turn.get("status") == "interrupted") else "Codex did not complete this turn. Check any changes before retrying."
                if isinstance(turn, dict) and turn.get("status") == "failed":
                    text = failure or provider_failure(turn.get("error")) or text
                ended_error = _TurnEndedError if isinstance(turn, dict) and turn.get("status") in ("failed", "interrupted") else CodexError
                active["done"].set_exception(ended_error(text))
                return
            snapshot = turn.get("items", [])
            if not isinstance(snapshot, list) or len(snapshot) > MAX_ITEMS:
                raise CodexError("Codex returned an oversized completed turn.")
            for item in snapshot:
                if isinstance(item, dict) and item.get("type") == "agentMessage":
                    self._public_item(item.get("id"), item.get("text"), item.get("phase"), notify=False)
            completed = [entry for entry in active["items"].values() if entry["completed"] and entry["text"].strip()]
            terminal = [entry["text"] for entry in completed if entry["phase"] == "final_answer"]
            compatible = [entry["text"] for entry in completed if entry["phase"] != "commentary"]
            answer = (terminal or compatible or [""])[-1].strip()
            if not answer:
                active["done"].set_exception(_TurnEndedError("Codex completed without a final reply. No success message was invented."))
            else:
                active["done"].set_result(answer)

    async def run(self, chat_id, prompt, *, on_delta=None, on_message=None):
        inputs = prompt_input(prompt)
        if type(chat_id) is not int:
            raise CodexError("Invalid Jarvis conversation id.")
        if self.busy:
            raise CodexError("Jarvis is already working. Steer the current task or wait for its reply.")
        if self._closed:
            raise CodexError("The Jarvis streaming service is closed.")
        admission_generation = self._generation
        self._cancel_idle()
        async with self._lock:
            if admission_generation != self._generation or self._closed:
                raise CodexError("Another Jarvis turn started while the idle connection was closing. No queued task was replayed.")
            self._cancelled = False
            self._last_progress = ""
            self._generation += 1
            done = asyncio.get_running_loop().create_future()
            self._active = {"chat": chat_id, "thread": None, "turn": None, "done": done, "server": None,
                            "generation": self._generation, "items": {}, "types": {}, "characters": 0,
                            "on_delta": on_delta, "on_message": on_message, "start_sent": False,
                            "early": [], "early_bytes": 0}
            try:
                async def execute():
                    project = self.project(chat_id)
                    await self._ensure_server(project)
                    thread, model = await self._thread(chat_id, project)
                    self._active["thread"] = thread
                    effort = await self._low_effort(model)
                    if self._cancelled or self._closed:
                        raise CodexError("The Jarvis request was cancelled.")
                    params = {"threadId": thread, "input": inputs, "approvalPolicy": "never"}
                    if self.model:
                        params["model"] = self.model
                    if effort:
                        params["effort"] = effort
                    self.report_progress("Waiting for Codex to accept the turn…")
                    self._active["start_sent"] = True
                    result = await self._rpc("turn/start", params)
                    turn = result.get("turn") if isinstance(result, dict) else None
                    turn_id = turn.get("id") if isinstance(turn, dict) else None
                    if not identifier(turn_id) or (self._active["turn"] is not None and self._active["turn"] != turn_id):
                        raise CodexError("Codex returned an incompatible turn id. No request was replayed.")
                    self._active["turn"] = turn_id
                    self.report_progress("Codex accepted the turn. Waiting for its reply…")
                    early, self._active["early"] = self._active["early"], []
                    self._active["early_bytes"] = 0
                    for event, failure in early:
                        await self._dispatch(event, failure=failure)
                    result = turn = None
                    return await done
                answer = await asyncio.wait_for(execute(), self.timeout)
                if self._cancelled or self._closed:
                    raise _TurnEndedError("The Jarvis task was cancelled. Changes already made may remain.")
                return answer
            except asyncio.TimeoutError:
                await self._disconnect()
                raise CodexError("The Jarvis task timed out. It was not replayed; check any changes before retrying.") from None
            except _TurnEndedError:
                raise
            except (CodexError, OSError, ValueError, ConnectionError):
                await self._disconnect()
                if self._cancelled:
                    raise CodexError("The Jarvis task was cancelled. Changes already made may remain.") from None
                raise
            except asyncio.CancelledError:
                await self._disconnect()
                raise
            finally:
                self._active = None
                if not done.done():
                    done.cancel()
                elif not done.cancelled():
                    done.exception()
                self._schedule_idle()

    async def steer(self, chat_id, prompt):
        inputs = prompt_input(prompt)
        active = self._active
        if type(chat_id) is not int or not self.busy or active is None or active["chat"] != chat_id or not identifier(active["turn"]):
            raise CodexError("There is no active Jarvis turn ready for this follow-up. No new task was started.")
        if self._cancelled or self._closed or active["done"].done():
            raise CodexError("The previous Jarvis turn already ended; send a new message.")
        expected = active["turn"]
        try:
            result = await self._rpc("turn/steer", {"threadId": active["thread"], "expectedTurnId": expected,
                                                   "input": inputs})
        except CodexError:
            raise CodexError("Codex could not acknowledge this follow-up. The current task was not restarted; check its status before retrying.") from None
        if not isinstance(result, dict) or result.get("turnId") != expected:
            await self._disconnect()
            raise CodexError("Codex did not acknowledge the same active turn. No replacement turn was started.")
        return True

    async def cancel(self):
        active = self._active
        if not self.busy or active is None or active["done"].done():
            return False
        self._cancelled = True
        if identifier(active["turn"]) and self._ready:
            try:
                await asyncio.wait_for(self._rpc("turn/interrupt", {"threadId": active["thread"],
                                                                   "turnId": active["turn"]}), 2)
                with contextlib.suppress(CodexError):
                    await asyncio.wait_for(asyncio.shield(active["done"]), 2)
                return True
            except (CodexError, asyncio.TimeoutError):
                pass
        await self._disconnect()
        return True

    async def close(self):
        self._closed = True
        self._cancelled = True
        self._cancel_idle()
        await self._disconnect()
        if self._cleanup_task is not None and self._cleanup_task is not asyncio.current_task():
            await asyncio.gather(self._cleanup_task, return_exceptions=True)
        if self._idle_task is not None and self._idle_task is not asyncio.current_task():
            await asyncio.gather(self._idle_task, return_exceptions=True)
