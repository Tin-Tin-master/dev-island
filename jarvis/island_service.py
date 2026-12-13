"""Owned, optional Dev Island Jarvis worker. Standard input/output are NDJSON.

Ordinary conversations run in the configured Hermes or Codex runtime.
Telegram and offline microphone dependencies are imported only when enabled.
"""
import argparse
import asyncio
import contextlib
import contextvars
from dataclasses import dataclass
import fcntl
import importlib
import json
import os
from pathlib import Path
import re
import shutil
import signal
import stat
import sys
import tempfile
import time

from codex_bridge import CodexBridge, CodexError
from voice import Microphone, LiveMicrophone, PCMPlayback
from process_tools import assistant_launcher, owned_argv, terminate
from local_speech import (LocalSpeechError, MAX_SPEECH_CHARACTERS, SPEECH_TEST, RUSSIAN_SPEECH_TEST,
                          speech_environment, stream_piper, stream_piper_chunks, MAX_AUDIO_BYTES)
from turn_speech import TurnSpeech
from desktop_actions import DesktopActions, DesktopActionError, DesktopActionCancelled, desktop_intent
from island_calculator import calculator_reply
from island_notes import note_intent, notes_reply
from project_search import search_project, search_query
from island_reminders import Reminders, atomic_json, reminder_intent
from island_skills import UserSkills, available_skills, skill_intent
from microphone_devices import valid_microphone_target

MAX_FRAME = 65536
MAX_PROMPT = 32768
MAX_MESSAGES = 120
PROJECT_UNAVAILABLE = ("The selected Jarvis project folder is unavailable. Restore it or update the project "
                       "in Jarvis Settings or the selected .env. Local commands are available.")
ENV_UNAVAILABLE = ("Jarvis cannot read the selected .env. Check its permissions, UTF-8 encoding and "
                   "1 MiB size limit, then restart Jarvis. Local commands are available.")
CHAT_ONLY = "Hermes can chat in a separate temporary conversation with file and terminal tools disabled."
TALK_WINDOW_SECONDS = 20
# An utterance may start just before the Talk window closes. Allow that
# bounded capture (20s) and local decode (30s) to finish, plus cleanup margin.
TALK_COMPLETION_SECONDS = 55
TALK_POLL_SECONDS = 0.1
_request_context = contextvars.ContextVar("jarvis_request", default=("telegram", None))
_capture_context = contextvars.ContextVar("jarvis_capture_generation", default=None)
_trace_context = contextvars.ContextVar("jarvis_command_trace", default=None)


@dataclass
class CommandTrace:
    sequence: int
    source: str
    started_at: float
    route: str = "pending"
    finished: bool = False


def local_receipt(step, label, requested, *, scene, russian):
    if scene and step.action == "open_section":
        target = f"раздел «{label}»" if russian and step.target == "music" else label
        if russian:
            return (f"Попросил Island открыть {target}." if requested else f"Открыл {target}.")
        return (f"Asked the Island to open {target}." if requested else f"Opened {target}.")
    if scene and (step.action, step.target) == ("media_control", "play"):
        if russian:
            return "Попросил плеер начать воспроизведение." if requested else "Воспроизведение запущено."
        return "Asked the player to start playback." if requested else "Playback started."
    if russian:
        return ("Запрос передан: " if requested else "Выполнено: ") + label + "."
    return ("Requested: " if requested else "Completed: ") + label + "."


class ConfigurationError(Exception):
    pass


class ProjectUnavailable(CodexError):
    pass


def owner_update(update, owner):
    message = getattr(update, "message", None)
    actor = getattr(message, "from_user", None)
    if message is None:
        callback = getattr(update, "callback_query", None)
        message = getattr(callback, "message", None)
        actor = getattr(callback, "from_user", None)
    return (owner > 0 and actor is not None and actor.id == owner
            and message is not None and message.chat.type == "private" and message.chat.id == owner)


def is_discovery(text):
    question = " ".join(text.casefold().split()).rstrip(".!?")
    return question in ("что ты умеешь", "какие команды ты знаешь", "what can you do", "list commands", "/help")


def read_config(path):
    path = Path(path)
    if not path.is_absolute() or not path.is_file() or path.stat().st_size > MAX_FRAME:
        raise ConfigurationError("Jarvis configuration is unavailable.")
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict):
        raise ConfigurationError("Jarvis configuration must be an object.")
    for key in ("telegramEnabled", "microphoneEnabled", "speechEnabled", "readTextReplies", "fastConversation"):
        if key in data and type(data[key]) is not bool:
            raise ConfigurationError("Jarvis channel settings must be true or false.")
    for key in ("command", "hermesCommand", "assistantEngine", "project", "model", "accessMode", "stateDirectory", "envFile", "wakeWord", "voskModelPath", "microphoneDevice", "speechVoice", "voiceProvider", "geminiModel", "speechEngine", "language", "recognitionEngine"):
        if key in data and (not isinstance(data[key], str) or len(data[key]) > 4096 or "\x00" in data[key]):
            raise ConfigurationError("Jarvis text settings are invalid.")
    if data.get("assistantEngine", "codex") not in ("hermes", "codex"):
        raise ConfigurationError("Choose Hermes Agent or Codex as the assistant.")
    if data.get("accessMode", "workspace-write") not in ("read-only", "workspace-write", "danger-full-access"):
        raise ConfigurationError("Unsupported Jarvis access mode.")
    if data.get("voiceProvider", "offline") not in ("offline", "gemini-live"):
        raise ConfigurationError("Choose Offline or Gemini Live conversation.")
    if data.get("speechEngine", "system") not in ("system", "piper-gor", "piper-denis"):
        raise ConfigurationError("Choose System speech, Piper Gor Armenian or Piper Denis Russian.")
    if data.get("language", "default") not in ("default", "ru"):
        raise ConfigurationError("Choose the default conversation language or Russian.")
    if data.get("recognitionEngine", "vosk") not in ("auto", "whisper", "vosk"):
        raise ConfigurationError("Choose Automatic, Russian + English, or the existing Vosk model for speech recognition.")
    if (type(data.get("recognitionPauseMs", 800)) is not int
            or not 500 <= data.get("recognitionPauseMs", 800) <= 2000):
        raise ConfigurationError("The speech ending pause must be between 500 and 2000 milliseconds.")
    target = data.get("microphoneTarget", "")
    if not valid_microphone_target(target):
        raise ConfigurationError("The microphone target is invalid.")
    if data.get("geminiModel", "gemini-3.8-live") != "gemini-3.8-live":
        raise ConfigurationError("Only the audited Gemini Live model is supported.")
    if type(data.get("geminiIdleSeconds", 25)) is not int or not 10 <= data.get("geminiIdleSeconds", 25) <= 120:
        raise ConfigurationError("Gemini idle time must be between10and120seconds.")
    return data


def read_environment(path):
    """Read explicitly selected dotenv data without executing it or logging it."""
    if not path:
        return {}
    path = Path(path).expanduser()
    if not path.is_absolute() or not path.is_file():
        return {}
    if path.stat().st_size > 1024 * 1024:
        raise ConfigurationError("The selected Jarvis environment file is too large.")
    try:
        from dotenv import dotenv_values
    except ImportError:
        # Basic quoted KEY=value files still work for text-only installations.
        values = {}
        for line in path.read_text(encoding="utf-8").splitlines():
            match = re.fullmatch(r"\s*(?:export\s+)?([A-Za-z_][A-Za-z_0-9]*)\s*=\s*(.*?)\s*", line)
            if not match:
                continue
            value = match.group(2)
            if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
                value = value[1:-1]
            values[match.group(1)] = value
        return values
    return {key: value for key, value in dotenv_values(path, interpolate=False).items() if isinstance(value, str)}


class ServiceLock:
    def __init__(self, directory):
        self.directory = Path(directory).expanduser()
        self.file = None

    def acquire(self):
        if not self.directory.is_absolute() or self.directory.is_symlink():
            raise ConfigurationError("Jarvis state directory must be an absolute private directory.")
        self.directory.mkdir(parents=True, exist_ok=True, mode=0o700)
        if self.directory.stat().st_uid != os.getuid():
            raise ConfigurationError("Jarvis state directory belongs to another user.")
        self.directory.chmod(0o700)
        path = self.directory / "service.lock"
        fd = os.open(path, os.O_RDWR | os.O_CREAT | os.O_NOFOLLOW | os.O_CLOEXEC, 0o600)
        self.file = os.fdopen(fd, "r+")
        info = os.fstat(fd)
        if not stat.S_ISREG(info.st_mode) or info.st_uid != os.getuid():
            self.close()
            raise ConfigurationError("Jarvis lock is not a private regular file.")
        os.fchmod(fd, 0o600)
        try:
            fcntl.flock(fd, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            self.close()
            return False
        self.file.seek(0)
        self.file.truncate()
        self.file.write(str(os.getpid()) + "\n")
        self.file.flush()
        return True

    def close(self):
        if self.file:
            self.file.close()
            self.file = None


class ObservedBridge:
    """One selected assistant and conversation shared by all three inputs."""
    def __init__(self, service, core, chat_id):
        self.service, self.core, self.chat_id = service, core, chat_id
        self.engine = service.assistant_engine

    def __getattr__(self, name):
        return getattr(self.core, name)

    def state(self, chat_id):
        return self.core.state(self.chat_id)

    def project(self, chat_id):
        self.service.require_project_configuration()
        return self.core.project(self.chat_id)

    def set_project(self, chat_id, path):
        self.service.require_project_configuration()
        return self.core.set_project(self.chat_id, path)

    def set_backend(self, chat_id, backend):
        return self.core.set_backend(self.chat_id, backend)

    def reset(self, chat_id):
        return self.core.reset(self.chat_id)

    def _request(self, prompt):
        request = prompt
        if self.service.config.get("language", "default") == "ru":
            request = ("Dev Island conversation preference: For ordinary conversation, respond in natural contemporary Russian, "
                       "unless the user explicitly requests another language. You are Jarvis, a calm, attentive male assistant. "
                       "Keep spoken replies concise and conversational; avoid repeatedly introducing yourself. "
                       "Use restrained humour only when appropriate. Follow the user's requested format and level of detail. "
                       "Carry out requested computer tasks using the available tools and never claim completion without evidence.\n\n"
                       "User message:\n" + prompt)
        if self.service.fast_conversation:
            request = ("Dev Island live conversation preference: Before a computer task that takes time, give one brief public "
                       "commentary sentence describing your next action, then use the tools. Speak only user-facing information, "
                       "never internal reasoning or raw command output. Do not announce success until the task has actually "
                       "succeeded. Keep ordinary answers concise unless the user asks for detail.\n\n" + request)
        return request

    async def run(self, chat_id, prompt):
        source, request_id = _request_context.get()
        capture_generation = _capture_context.get()
        if not self.service.capture_request_current(source, capture_generation):
            raise asyncio.CancelledError()
        fast = self.service.fast_conversation
        if fast and self.service.fast_starting:
            raise CodexError("Jarvis is starting the conversation. Wait for the current connection.")
        if self.core.busy:
            if self.engine == "hermes" or not fast or source not in ("text", "microphone"):
                raise CodexError("Jarvis is working. Wait for the current answer or press Cancel.")
            self.service.message("user", prompt, source, request_id)
            owner = self.service.fast_turn_owner
            prepared = await self.service.prepare_fast_final(owner, source)
            try:
                if not self.service.capture_request_current(source, capture_generation):
                    raise asyncio.CancelledError()
                await self.core.steer(self.chat_id, self._request(prompt))
            except BaseException:
                if prepared:
                    await prepared.cancel()
                raise
            # The final may arrive before the steer acknowledgement. A staged
            # helper stores it until acceptance, and explicit Stop fences it.
            if prepared and self.service.turn_speech is prepared:
                prepared.confirm()
            self.service.emit("status", channel="engine", state="working",
                              message="Your instruction was added to the current task.")
            self.service.trace_stage("steered", self.engine)
            return ""
        temporary = False
        try:
            self.service.require_project_configuration()
        except ProjectUnavailable:
            if self.engine != "hermes":
                raise
            temporary = True
        if self.engine == "hermes" and not temporary:
            try:
                self.core.project(self.chat_id)
            except CodexError:
                temporary = True
        self.service.message("user", prompt, source, request_id, persist=not temporary)
        self.service.emit("busy", value=True)
        owner = object() if fast else None
        speech = None
        if fast:
            self.service.fast_starting = True
            stop_epoch = self.service.speech_stop_epoch
            try:
                await self.service.stop_speech()
                if not self.service.capture_request_current(source, capture_generation):
                    raise asyncio.CancelledError()
                self.service.fast_turn_owner = owner
                speech = self.service.begin_fast_speech(source)
                if stop_epoch != self.service.speech_stop_epoch:
                    await speech.cancel()
            except BaseException:
                self.service.fast_starting = False
                self.service.emit("busy", value=False)
                raise
        try:
            if not self.service.capture_request_current(source, capture_generation):
                raise asyncio.CancelledError()
            request = self._request(prompt)
            options = {"chat_only": True} if temporary else {}
            if temporary:
                self.service.emit("status", channel="engine", state="progress", message=CHAT_ONLY)
                request = CHAT_ONLY + "\n\n" + request
            if fast:
                self.service.fast_starting = False
                answer = await self.core.run(self.chat_id, request,
                                             on_delta=speech.delta, on_message=speech.message, **options)
            else:
                answer = await self.core.run(self.chat_id, request, **options)
            self.service.message("assistant", answer, source, request_id, persist=not temporary)
            if fast:
                self.service.emit("timing", stage="turn_completed",
                                  elapsedMs=max(0, int((time.monotonic() - speech.started_at) * 1000)))
            if fast:
                current = self.service.turn_speech
                if self.service.fast_turn_owner is owner and current:
                    current.finish(answer)
            else:
                read_reply = source == "microphone" or (source == "text" and self.service.config.get("readTextReplies", False))
                if read_reply and self.service.config.get("speechEnabled", True) and not getattr(self.service, "live", None):
                    self.service.schedule_speech(answer)
            self.service.trace_stage("answered" if answer else "finished", self.engine)
            return answer
        except BaseException:
            if fast and self.service.fast_turn_owner is owner:
                await self.service.stop_speech()
                if speech and speech.used and not self.service.closed:
                    self.service.emit("status", channel="engine", state="incomplete",
                                      message="The streamed response did not finish. No final answer was saved.")
            raise
        finally:
            if not fast or self.service.fast_turn_owner is owner:
                self.service.fast_starting = False
                self.service.fast_turn_owner = None
                self.service.emit("busy", value=False)


class GeminiConversation:
    """On-demand audio/text session; computer work is an explicit local tool."""
    def __init__(self, service, factory=None, playback_factory=PCMPlayback, idle_seconds=None):
        self.service, self.factory = service, factory
        self.client = self.reader = self.sender = self.idler = self.finishing = None
        self.connecting = self.microphone_active = self.pending = False
        self.closing = False
        self.audio_buffer = bytearray()
        self.audio_ready = asyncio.Event()
        self.connection_lock = asyncio.Lock()
        self.tools = {}
        self.fragments = {"user": [], "assistant": []}
        self.transcript_source = ""
        self.source, self.request_id = "microphone", None
        self.started = self.last_activity = self.turn_started = time.monotonic()
        self.first_response = False
        self.idle_seconds = idle_seconds if idle_seconds is not None else config_idle(service.config)
        self.playback = playback_factory(self._speaking, self._first_audio)

    def status(self, state, message, latency=None):
        fields = {"channel": "voice", "state": state, "message": message,
                  "active": self.microphone_active and not self.closing}
        if latency is not None:
            fields["latencyMs"] = max(0, min(600000, int(latency)))
        self.service.emit("status", **fields)

    def key(self):
        if self.service.env_unreadable:
            return ""
        return (self.service.env.get("GEMINI_API_KEY") or self.service.env.get("GOOGLE_API_KEY")
                or os.environ.get("GEMINI_API_KEY") or os.environ.get("GOOGLE_API_KEY") or "")

    def capturing(self):
        return self.microphone_active and (self.connecting or self.client is not None) and not self.closing

    def _speaking(self, value):
        self.service.speaking = bool(value)
        self.service.emit("speaking", value=bool(value))

    def _first_audio(self):
        if not self.first_response:
            self.first_response = True
            self.status("playback", "Playing Gemini's streamed reply.", (time.monotonic() - self.turn_started) * 1000)

    def wake(self, pre_roll):
        if self.closing or self.service.closed or self.capturing():
            return
        self.microphone_active = True
        if self.client is None:
            self.connecting = True
        self.audio_buffer[:] = pre_roll[-48000:]
        self.audio_ready.set()
        self.service.emit("wake", source="microphone", word=self.service.config.get("wakeWord", "Jarvis"))
        self.service.submit_task(self.open(microphone=True))

    async def open(self, microphone=False):
        async with self.connection_lock:
            if self.service.closed:
                return False
            if microphone:
                self.microphone_active = True
                if not self.pending:
                    self.source, self.request_id = "microphone", None
            if self.client is not None and not self.connecting:
                if microphone:
                    await self.service.microphone.start(wake_enabled=self.service.wake_enabled)
                return True
            if not self.key():
                self.microphone_active = self.connecting = False
                self.audio_buffer.clear()
                self.service.microphone.reset_wake()
                self.status("missing-key", "Set GEMINI_API_KEY or GOOGLE_API_KEY in the selected local .env. No cloud connection was made.")
                return False
            if self.service.config.get("geminiModel", "gemini-3.8-live") != "gemini-3.8-live":
                self.microphone_active = self.connecting = False
                self.status("error", "Only the audited Gemini Live model is allowed; no fallback was used.")
                return False
            self.closing = False
            self.connecting = True
            self.fragments = {"user": [], "assistant": []}
            self.transcript_source = ""
            self.started = self.last_activity = self.turn_started = time.monotonic()
            self.first_response = False
            self.status("connecting", "Connecting to Gemini Live. Google controls your project's Free Tier and quota.")
            try:
                factory = self.factory
                if factory is None:
                    from gemini_live import GeminiLive
                    factory = GeminiLive
                client = factory(self.key(), model="gemini-3.8-live", idle_timeout=max(60, self.idle_seconds + 10), language="hy")
                self.client = client
                if self.microphone_active:
                    await self.service.microphone.start(wake_enabled=self.service.wake_enabled)
                await client.start()
                if self.client is not client or self.service.closed or self.closing:
                    await client.close()
                    return False
                self.connecting = False
                self.reader = asyncio.create_task(self._receive(client))
                self.sender = asyncio.create_task(self._send_audio(client))
                self.idler = asyncio.create_task(self._idle())
                self.audio_ready.set()
                self.status("listening", "Gemini is ready. Speak Armenian, Russian or English." if self.microphone_active else "Gemini is ready for typed conversation; microphone is off.")
                return True
            except asyncio.CancelledError:
                await self.close("stopped", "Voice connection cancelled.")
                raise
            except Exception as error:
                code = getattr(error, "code", "network")
                await self.close("quota" if code == "quota" else "error", "Gemini quota is unavailable. No paid or alternate model was used." if code == "quota" else "Gemini could not connect. Check the key, network and Free Tier project.")
                return False

    async def text(self, text, request_id):
        if self.pending:
            self.service.emit("error", message="Wait for the current Gemini reply or press Cancel.", id=request_id)
            return
        self.pending = True  # Reserve the turn before an awaited handshake.
        if not await self.open():
            self.pending = False
            self.service.emit("error", message="Gemini conversation is unavailable. Check its voice status and selected .env.", id=request_id)
            return
        await self._stop_playback()
        self.source, self.request_id = "text", request_id
        self.fragments = {"user": [], "assistant": []}
        self.transcript_source = ""
        self.pending = True
        self.turn_started = self.last_activity = time.monotonic()
        self.first_response = False
        self.service.message("user", text, "text", request_id)
        self.service.emit("busy", value=True)
        self.status("processing", "Gemini is answering. Computer tasks use the assistant selected in Settings.")
        try:
            await self.client.send_text(text)
        except Exception:
            await self.close("error", "Gemini could not accept the message. No alternate model was used.")
            self.service.emit("error", message="The Gemini request could not be sent.", id=request_id)

    async def audio(self, data):
        if not self.capturing() or self.service.speaking:
            return
        if len(self.audio_buffer) + len(data) > 128000:
            self.service.submit_task(self.close("error", "Voice connection was too slow; buffered audio was not uploaded. Start voice again."))
            return
        self.audio_buffer.extend(data)
        self.audio_ready.set()

    async def _send_audio(self, client):
        try:
            while self.client is client:
                await self.audio_ready.wait()
                self.audio_ready.clear()
                while self.audio_buffer and self.client is client:
                    data = bytes(self.audio_buffer[:1600])
                    del self.audio_buffer[:1600]
                    await asyncio.wait_for(client.send_audio(data), 5)
        except asyncio.CancelledError:
            raise
        except Exception:
            await self.close("error", "Gemini audio upload stopped. Check the network before starting voice again.")

    async def _receive(self, client):
        try:
            async for event in client.events():
                if self.client is not client:
                    return
                kind = event.get("type")
                if kind == "transcript":
                    role, text = event.get("role"), event.get("text", "")
                    if role not in self.fragments or not isinstance(text, str):
                        continue
                    self.last_activity = time.monotonic()
                    if role == "user":
                        self.service.emit("transcript", text=text[:12000])
                        if event.get("source") == "interim_input_audio":
                            continue  # Partial hypotheses do not start a committed turn.
                        self.source, self.request_id = "microphone", None
                        self.turn_started = time.monotonic()
                        self.first_response = False
                        if not self.pending:
                            self.pending = True
                            self.service.emit("busy", value=True)
                    source = event.get("source", "")
                    if source == "interim_input_audio":
                        continue  # Live partial hypotheses are HUD-only, not history.
                    if role == "assistant" and source == "output_audio" and self.transcript_source == "model_text":
                        self.fragments[role].clear()
                    if role == "assistant" and source == "model_text" and self.transcript_source == "output_audio":
                        continue
                    if role == "assistant":
                        self.transcript_source = source or self.transcript_source
                    fragments = self.fragments[role]
                    if not fragments or fragments[-1] != text:
                        fragments.append(text[:12000])
                        while sum(map(len, fragments)) > 12000 and len(fragments) > 1:
                            fragments.pop(0)
                    if role == "assistant" and not self.service.config.get("speechEnabled", True) and not self.first_response:
                        self.first_response = True
                        self.status("processing", "Gemini reply received; speech playback is muted.", (time.monotonic() - self.turn_started) * 1000)
                elif kind == "audio":
                    self.last_activity = time.monotonic()
                    if self.microphone_active and not self.pending:
                        self.pending = True
                        self.service.emit("busy", value=True)
                    if self.service.config.get("speechEnabled", True):
                        mime = str(event.get("mime_type", "audio/pcm;rate=24000"))
                        match = re.search(r"rate=(\d+)", mime)
                        rate = int(match.group(1)) if match else 24000
                        try:
                            await self.playback.feed(event.get("data", b""), rate)
                        except Exception:
                            await self._stop_playback()
                            self.status("error", "Audio playback is unavailable; Gemini transcripts remain available.")
                elif kind == "tool_call":
                    call_id = str(event.get("id", ""))[:128]
                    key = (client, call_id)
                    if not call_id or key in self.tools:
                        continue
                    task = self.service.submit_task(self._local_tool(client, event))
                    if task:
                        self.tools[key] = task
                        task.add_done_callback(lambda finished, key=key: self.tools.pop(key, None) if self.tools.get(key) is finished else None)
                elif kind == "tool_cancel":
                    cancelled = []
                    for key in event.get("ids", []):
                        task = self.tools.get((client, str(key)))
                        if task:
                            task.cancel()
                            cancelled.append(task)
                    if cancelled:
                        await asyncio.gather(*cancelled, return_exceptions=True)
                elif kind == "turn_complete":
                    if event.get("interaction_status", "IDLE") == "IN_PROGRESS":
                        self.last_activity = time.monotonic()
                        continue
                    for role in ("user", "assistant"):
                        text = "".join(self.fragments[role]).strip()
                        if text:
                            self.service.message(role, text, self.source, self.request_id)
                    self.fragments = {"user": [], "assistant": []}
                    self.transcript_source = ""
                    self.pending = False
                    self.service.emit("busy", value=bool(self.service.core.busy))
                    self.last_activity = time.monotonic()
                    self.finishing = asyncio.create_task(self._finish_turn())
                elif kind == "interrupted":
                    await self._stop_playback()
                    self.fragments = {"user": [], "assistant": []}
                    self.pending = False
                    self.service.emit("busy", value=bool(self.service.core.busy))
                elif kind in ("error", "closed", "go_away"):
                    quota = event.get("code") == "quota"
                    await self.close("quota" if quota else "stopped" if kind != "error" else "error", "Gemini quota ended; no paid or alternate model was used." if quota else "Gemini session ended. Start a new conversation to reconnect.")
                    return
        except asyncio.CancelledError:
            raise
        except Exception:
            await self.close("error", "Gemini connection ended. Start voice again when the network is available.")

    async def _local_tool(self, client, event):
        call_id = str(event.get("id", ""))[:128]
        args = event.get("args", {})
        task_text = args.get("task") if isinstance(args, dict) else None
        if event.get("name") != "run_local_task" or not isinstance(task_text, str) or not task_text.strip() or len(task_text.encode("utf-8")) > MAX_PROMPT:
            result = {"error": "Only an explicit run_local_task with a bounded task string is accepted."}
        else:
            token = _request_context.set((self.source, self.request_id))
            try:
                answer = await self.service.bridge.run(0, task_text)
                result = {"result": str(answer)[:16000]}
            except asyncio.CancelledError:
                raise
            except Exception:
                result = {"error": "The local task could not complete. Check assistant status and selected computer access."}
            finally:
                _request_context.reset(token)
        if self.client is client:
            with contextlib.suppress(Exception):
                await client.tool_response(call_id, result)
            self.last_activity = time.monotonic()

    async def _finish_turn(self):
        try:
            await self.playback.finish()
            if self.client:
                self.status("listening", "Gemini is ready for the next turn." if self.microphone_active else "Gemini is ready; microphone is off.")
        except asyncio.CancelledError:
            raise
        except Exception:
            await self.playback.stop()
            self.status("error", "Audio playback stopped; the text reply is retained.")

    async def _stop_playback(self):
        task, self.finishing = self.finishing, None
        if task and task is not asyncio.current_task():
            task.cancel()
            await asyncio.gather(task, return_exceptions=True)
        await self.playback.stop()

    async def _idle(self):
        while self.client:
            await asyncio.sleep(min(1, self.idle_seconds))
            now = time.monotonic()
            if now - self.started > 300 or (not self.tools and not self.service.speaking and now - self.last_activity > self.idle_seconds):
                await self.close("stopped", "Cloud voice disconnected while idle. Wake-word detection stays local.")
                return

    async def close(self, state="stopped", message="Gemini conversation stopped.", *, cancel_tools=False):
        if self.closing:
            return
        self.closing = True
        self.connecting = self.microphone_active = self.pending = False
        client, self.client = self.client, None
        self.audio_buffer.clear()
        self.fragments = {"user": [], "assistant": []}
        self.transcript_source = ""
        current = asyncio.current_task()
        owned_tools = list(self.tools.values()) if cancel_tools else []
        tasks = [task for task in (self.reader, self.sender, self.idler, *owned_tools) if task and task is not current]
        self.reader = self.sender = self.idler = None
        for task in tasks:
            task.cancel()
        if tasks:
            await asyncio.gather(*tasks, return_exceptions=True)
        if cancel_tools:
            self.tools.clear()
        await self._stop_playback()
        if client:
            with contextlib.suppress(Exception):
                await client.close()
        self.service.microphone.reset_wake()
        if not self.service.wake_enabled:
            await self.service.microphone.stop()
        self.service.emit("busy", value=bool(self.service.core and self.service.core.busy))
        self.status(state, message)
        self.closing = False


def config_idle(config):
    return max(10, min(120, config.get("geminiIdleSeconds", 25)))


def offline_microphone_class(config):
    """Old direct configurations keep Vosk; the UI explicitly opts into auto."""
    engine = config.get("recognitionEngine", "vosk")
    if engine == "whisper" or (engine == "auto" and config.get("language") == "ru"
                               and not config.get("voskModelPath", "")):
        # The ONNX and multilingual model dependencies stay unloaded in text
        # mode and for existing Vosk/Gemini configurations.
        from multilingual_voice import WhisperMicrophone
        return WhisperMicrophone
    return Microphone


class JarvisService:
    def __init__(self, config, emit=None, *, live_factory=None, playback_factory=PCMPlayback):
        self.config = config
        self.assistant_engine = config.get("assistantEngine", "codex")
        self.env_unreadable = False
        try:
            self.env = read_environment(config.get("envFile", ""))
        except (OSError, UnicodeError, ConfigurationError):
            self.env = {}
            self.env_unreadable = True
        self.pending_project = None
        directory = config.get("stateDirectory") or str(Path.home() / ".local/share/dev-island/jarvis")
        self.lock = ServiceLock(directory)
        self.directory = self.lock.directory
        self.user_skills = UserSkills(self.directory / "skills")
        self.reminders = Reminders(self.directory, self._post_reminder,
                                   lambda message: self.emit("error", message=message))
        self.emit_callback = emit
        self.trace_sequence = 0
        self.messages = []
        self.reminder_receipts = set()
        self.tasks = set()
        self.closed = False
        self.telegram_task = self.telegram_module = None
        self.speech_task = self.speech_process = None
        self.speech_run_task = None
        self.speech_pending = None
        self.speech_playback = None
        self.speech_lock = asyncio.Lock()
        self.turn_speech = None
        self.fast_turn_owner = None
        self.fast_starting = False
        self.speech_stop_epoch = 0
        self.talk_lock = asyncio.Lock()
        self.talk_generation = 0
        self.talk_submitted_generation = None
        self.talk_once = False
        self.talk_timer = None
        self.talk_setup_task = None
        self.capture_blocked = False
        self.desktop = DesktopActions(self.emit)
        self.microphone_devices_task = None
        self.microphone_check_epoch = 0
        self.microphone_check_setup = None
        self.speaking = False
        self.core = self.bridge = None
        self.wake_enabled = bool(config.get("microphoneEnabled", False))
        self.live = GeminiConversation(self, live_factory, playback_factory) if config.get("voiceProvider", "offline") == "gemini-live" else None
        self.microphone = (LiveMicrophone(config, self.emit, self.submit, lambda: self.speaking,
                           cloud_active=self.live.capturing, on_audio=self.live.audio, on_wake=self.live.wake)
                           if self.live else offline_microphone_class(config)(config, self.emit, self.submit, lambda: self.speaking))

    @property
    def live_handles_text(self):
        # Older Codex configurations also use Gemini for typed conversation.
        # Selecting Hermes makes the Live setting apply to voice only.
        return self.live is not None and self.assistant_engine != "hermes"

    @property
    def fast_conversation(self):
        return self.config.get("fastConversation", False) and self.config.get("voiceProvider", "offline") == "offline"

    def emit(self, event, **fields):
        if event == "status" and fields.get("channel") == "desktop":
            self.trace_stage(fields["state"], "desktop")
        if event == "busy" and self.live and self.live.pending:
            fields["value"] = True
        if (event == "busy" and not self.closed and getattr(self, "desktop", None)
                and self.desktop.pending):
            fields["value"] = True
        data = {"event": event, **fields}
        if "text" in data:
            data["text"] = str(data["text"])[:12000]
        if "message" in data:
            data["message"] = str(data["message"])[:2048]
        if self.emit_callback:
            self.emit_callback(data)
            return
        line = json.dumps(data, ensure_ascii=False, separators=(",", ":"))
        if len(line.encode("utf-8")) <= MAX_FRAME:
            print(line, flush=True)

    def trace_stage(self, state, route=None):
        trace = _trace_context.get()
        if not trace or trace.finished or trace.sequence != self.trace_sequence or self.closed:
            return
        if route:
            trace.route = route
        trace.finished = state not in ("accepted", "executing")
        # The protocol carries only enums, an ordinal, and elapsed time.
        self.emit("command_trace", sequence=trace.sequence, source=trace.source, route=trace.route,
                  state=state, elapsedMs=min(3600000, int((time.monotonic() - trace.started_at) * 1000)))

    def _assistant_progress(self, message):
        if not self.closed and self.core.busy:
            self.emit("status", channel="engine", state="progress", message=message)

    async def start(self):
        if not self.lock.acquire():
            self.emit("status", channel="engine", state="busy", message="Jarvis is already owned by another Island presentation.")
            return False
        project = self.config.get("project") or self.env.get("CODEX_PROJECT_DIR") or str(Path.home())
        mode = self.config.get("accessMode", "workspace-write")
        if self.assistant_engine == "hermes":
            from hermes_bridge import HermesBridge
            command = self.config.get("hermesCommand") or os.environ.get("DEV_ISLAND_HERMES_COMMAND")
            self.core = HermesBridge(self.directory / "hermes_state.sqlite3", command,
                                     project=project, sandbox=mode)
        else:
            command = self.config.get("command") or self.env.get("CODEX_COMMAND")
            model = self.config.get("model") or self.env.get("CODEX_MODEL", "")
            bridge_class = CodexBridge
            if self.fast_conversation:
                from streaming_codex import StreamingCodexBridge
                bridge_class = StreamingCodexBridge
            self.core = bridge_class(self.directory / "codex_state.sqlite3", command or "codex",
                                     project=project, model=model, sandbox=mode)
        self.core.command[0] = assistant_launcher(self.core.command[0], self.assistant_engine, configured=bool(command))
        if not self.live_handles_text:
            self.core.on_progress = self._assistant_progress
        try:
            owner = 0 if self.env_unreadable else int(self.env.get("ALLOWED_USER_ID", os.environ.get("ALLOWED_USER_ID", "0")))
        except ValueError:
            owner = 0
        self.bridge = ObservedBridge(self, self.core, owner if owner > 0 else 0)
        existed = self.core.has_state(self.bridge.chat_id)
        if not self.env_unreadable and not self._apply_project_configuration(project):
            self.pending_project = project
        if not existed and not self.env_unreadable:
            self.bridge.set_backend(0, self.assistant_engine)
        self._load_history()
        self.emit("ready", protocol=1)
        for message in self.messages:
            self.emit("message", **message, history=True)
        if not self.live_handles_text and mode == "danger-full-access":
            self.reminders.start()
        assistant = "Hermes Agent" if self.assistant_engine == "hermes" else "Codex"
        self.emit("status", channel="engine", state="ready", message=f"{assistant} selected. Computer access: {mode}")
        self.speech_status("ready", "Local speech is idle.")
        if not shutil.which(self.core.command[0]) and not self.live_handles_text:
            message = ("Hermes Agent was not found. Install the Hermes runtime or set its executable in Jarvis settings."
                       if self.assistant_engine == "hermes" else
                       "Codex launcher was not found. Set the real command in Jarvis settings or the selected .env.")
            self.emit("status", channel="engine", state="unavailable", message=message)
        if self.env_unreadable or self.pending_project is not None:
            reason = ENV_UNAVAILABLE if self.env_unreadable else PROJECT_UNAVAILABLE
            if self.assistant_engine == "hermes":
                reason += " " + CHAT_ONLY
            self.emit("status", channel="engine", state="unavailable",
                      message=reason)
        if self.config.get("telegramEnabled", False) and self.env_unreadable:
            self.emit("status", channel="telegram", state="unavailable", message=ENV_UNAVAILABLE)
        elif self.config.get("telegramEnabled", False):
            self.telegram_task = asyncio.create_task(self._telegram())
        else:
            self.emit("status", channel="telegram", state="off", message="Telegram is off.")
        if self.config.get("microphoneEnabled", False):
            await self.microphone.start()
        else:
            self.emit("status", channel="microphone", state="off", message="Microphone is off.")
        return True

    def require_project_configuration(self):
        # Do not run tools in a previous project or HOME when the selected
        # configuration is unavailable. A remounted folder can recover live.
        if self.env_unreadable:
            raise ProjectUnavailable(ENV_UNAVAILABLE)
        if self.pending_project is not None:
            if not self._apply_project_configuration(self.pending_project):
                raise ProjectUnavailable(PROJECT_UNAVAILABLE)
            self.pending_project = None

    def _apply_project_configuration(self, project):
        # /project is persistent state, so an unchanged default must not erase
        # it during a Panel/Floating handoff. Only an actual explicit setting
        # change (or changed env project) selects a new saved project/thread.
        source = "settings" if self.config.get("project") else "environment" if self.env.get("CODEX_PROJECT_DIR") else "home"
        try:
            selected = Path(project).expanduser()
            if not selected.is_absolute() or not selected.is_dir():
                return False
            resolved = str(selected.resolve(strict=True))
        except (OSError, RuntimeError, ValueError):
            return False
        wanted = {"source": source, "value": resolved}
        prefix = "hermes-project-config-" if self.assistant_engine == "hermes" else "project-config-"
        path = self.directory / (prefix + str(self.bridge.chat_id) + ".json")
        previous = None
        if path.exists() or path.is_symlink():
            if path.is_symlink() or path.stat().st_size > 16384:
                raise ConfigurationError("Jarvis project configuration metadata is invalid.")
            previous = json.loads(path.read_text(encoding="utf-8"))
            if (not isinstance(previous, dict) or set(previous) != {"source", "value"}
                    or previous["source"] not in ("settings", "environment", "home")
                    or not isinstance(previous["value"], str)):
                raise ConfigurationError("Jarvis project configuration metadata is invalid.")
        saved = self.core.state(self.bridge.chat_id)["project"]
        first_explicit_setting = previous is None and source == "settings"
        configuration_changed = previous is not None and previous != wanted
        if not saved or first_explicit_setting or configuration_changed:
            if saved != wanted["value"]:
                self.core.set_project(self.bridge.chat_id, wanted["value"])
        temporary = None
        try:
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", prefix=".project-", dir=self.directory, delete=False) as stream:
                temporary = Path(stream.name)
                os.chmod(temporary, 0o600)
                json.dump(wanted, stream)
            os.replace(temporary, path)
        finally:
            if temporary:
                temporary.unlink(missing_ok=True)
        return True

    def _load_history(self):
        path = self.directory / "island-history.json"
        try:
            if path.is_symlink() or path.stat().st_size > 6 * 1024 * 1024:
                return
            data = json.loads(path.read_text(encoding="utf-8"))
            if isinstance(data, list):
                if data and isinstance(data[0], dict):
                    ids = data[0].get("postedReminderIds", [])
                    if isinstance(ids, list) and len(ids) <= 32:
                        self.reminder_receipts.update(i for i in ids if type(i) is int and i > 0)
                for value in data[-MAX_MESSAGES:]:
                    if isinstance(value, dict) and value.get("role") in ("user", "assistant") and isinstance(value.get("text"), str):
                        message = {"role": value["role"], "text": value["text"][:12000], "source": str(value.get("source", "text"))[:32]}
                        identifier = value.get("reminderId")
                        if message["source"] == "system" and type(identifier) is int and identifier > 0:
                            message["reminderId"] = identifier
                        self.messages.append(message)
        except (OSError, ValueError):
            pass

    def _post_reminder(self, identifier, text):
        if identifier in self.reminder_receipts:
            return
        message = {"role": "assistant", "text": text, "source": "system", "reminderId": identifier}
        updated = [*self.messages, message][-MAX_MESSAGES:]
        self._save_history(updated, new_receipt=identifier)
        self.messages = updated
        self.emit("message", **message)

    def _save_history(self, messages, new_receipt=None):
        # Pending delivery receipts survive chat rotation and explicit Reset.
        # Once dequeue commits, the next history write drops the marker.
        receipts = self.reminder_receipts.copy()
        if self.reminders.active:
            receipts.intersection_update(row[0] for row in self.reminders.items)
        if new_receipt is not None:
            receipts.add(new_receipt)
        history = [item for item in messages if not item.get("sessionOnly")]
        if receipts:
            history.insert(0, {"postedReminderIds": sorted(receipts)})
        path = self.directory / "island-history.json"
        if history:
            atomic_json(path, history, sync=bool(receipts))
        else:
            path.unlink(missing_ok=True)
        self.reminder_receipts = receipts

    def message(self, role, text, source, request_id=None, *, persist=True):
        value = {"role": role, "text": str(text)[:12000], "source": source}
        self.messages.append(value if persist else {**value, "sessionOnly": True})
        self.messages = self.messages[-MAX_MESSAGES:]
        self.emit("message", **value, id=request_id)
        if not persist:
            # Read Latest can still read this turn during the current session.
            # Notes have their own store, search and delete operations.
            return
        try:
            self._save_history(self.messages)
        except OSError:
            pass

    def submit(self, text, source="text", request_id=None):
        if self.closed:
            return
        if self.speaking and source == "microphone":
            return
        if source == "microphone" and self.capture_blocked:
            return
        # An empty endpoint is silence, never a consumed Talk or a Codex turn.
        if source == "microphone" and (not isinstance(text, str) or not text.strip()
                                       or len(text.encode("utf-8")) > MAX_PROMPT):
            return
        desktop_epoch = self.desktop.epoch
        capture_generation = self.talk_generation if source == "microphone" else None
        if source == "microphone" and self.talk_once:
            generation = self.talk_generation
            if self.talk_submitted_generation == generation:
                return
            self.talk_submitted_generation = generation
            async def one_utterance():
                accepted = await self.finish_talk_once(generation)
                if accepted and not self.closed and generation == self.talk_generation:
                    await self._text(text, source, request_id, desktop_epoch=desktop_epoch,
                                     capture_generation=capture_generation)
            task = asyncio.create_task(one_utterance())
        else:
            task = asyncio.create_task(self._text(text, source, request_id, desktop_epoch=desktop_epoch,
                                                  capture_generation=capture_generation))
        self.tasks.add(task)
        task.add_done_callback(self.tasks.discard)

    def submit_task(self, coroutine):
        if self.closed or len(self.tasks) >= 16:
            coroutine.close()
            return None
        task = asyncio.create_task(coroutine)
        self.tasks.add(task)
        task.add_done_callback(self.tasks.discard)
        return task

    async def transcribe_telegram_file(self, path):
        """One bounded owner recording; transcription session has NO tools."""
        if not self.live:
            return await self.microphone.transcribe_file(path)
        if not self.live.key():
            raise ValueError("Set GEMINI_API_KEY or GOOGLE_API_KEY for Gemini voice transcription.")
        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg:
            raise ValueError("ffmpeg is unavailable for Telegram voice.")
        factory = self.live.factory
        if factory is None:
            from gemini_live import GeminiLive
            factory = GeminiLive
        client = factory(self.live.key(), model="gemini-3.8-live", language="hy", tools_enabled=False, transcription_only=True)
        process = None
        try:
            await client.start()
            process = await asyncio.create_subprocess_exec(
                *owned_argv([ffmpeg, "-v", "error", "-nostdin", "-i", str(path), "-t", "60", "-f", "s16le", "-ar", "16000", "-ac", "1", "pipe:1"]),
                stdin=asyncio.subprocess.DEVNULL, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL, start_new_session=True)
            recording_ended = asyncio.Event()
            async def send():
                total = 0
                while data := await process.stdout.read(1600):
                    total += len(data)
                    if total > 1920000:
                        raise ValueError("The voice recording is too long.")
                    await client.send_audio(data)
                if await process.wait():
                    raise ValueError("The voice recording could not be decoded.")
                recording_ended.set()
                await client.end_audio()
            async def receive():
                fragments = []
                async for event in client.events():
                    if event.get("type") == "transcript" and event.get("role") == "user":
                        if event.get("source") == "interim_input_audio":
                            continue
                        text = event.get("text", "")
                        if isinstance(text, str) and (not fragments or fragments[-1] != text):
                            fragments.append(text)
                        if sum(map(len, fragments)) > 8192:
                            raise ValueError("The voice transcript is too long.")
                    elif (event.get("type") == "turn_complete" and recording_ended.is_set()
                          and event.get("interaction_status", "IDLE") != "IN_PROGRESS"):
                        return "".join(fragments).strip()
                    elif event.get("type") in ("error", "closed", "go_away"):
                        raise ValueError("Gemini voice transcription is unavailable. Check the key, quota and network.")
                raise ValueError("Gemini voice transcription ended without a completed turn.")
            async def work():
                sender = asyncio.create_task(send())
                receiver = asyncio.create_task(receive())
                try:
                    _, result = await asyncio.gather(sender, receiver)
                    if not result:
                        raise ValueError("No speech was recognized.")
                    return result
                finally:
                    sender.cancel()
                    receiver.cancel()
                    await asyncio.gather(sender, receiver, return_exceptions=True)
            return await asyncio.wait_for(work(), 90)
        except asyncio.CancelledError:
            raise
        except ValueError:
            raise
        except Exception:
            raise ValueError("Gemini voice transcription is unavailable. No fallback model was used.") from None
        finally:
            if process:
                await terminate(process)
            await client.close()

    def capture_request_current(self, source, generation):
        return (not self.closed and (source != "microphone" or generation is None
                                    or generation == self.talk_generation))

    async def _text(self, text, source, request_id, *, desktop_epoch=None, capture_generation=None):
        if not self.capture_request_current(source, capture_generation):
            return
        token = _request_context.set((source, request_id))
        capture_token = _capture_context.set(capture_generation if source == "microphone" else None)
        trace = None
        if (source == "text" and not self.live_handles_text) or (source == "microphone" and not self.live):
            self.trace_sequence += 1
            trace = CommandTrace(self.trace_sequence, source, time.monotonic())
        trace_token = _trace_context.set(trace)
        try:
            self.trace_stage("accepted")
            if not isinstance(text, str) or not text.strip() or len(text.encode("utf-8")) > MAX_PROMPT:
                raise CodexError("Enter a message shorter than 32 KiB.")
            if await self._local_text(text, source, request_id, desktop_epoch=desktop_epoch):
                return
            task_prefix = "/" + self.assistant_engine + " "
            if text.startswith(("/hermes ", "/codex ")) and not text.startswith(task_prefix):
                raise CodexError("That assistant is not selected. Choose it in Island Settings first.")
            if self.live_handles_text and source == "text" and not text.startswith(task_prefix):
                await self.live.text(text, request_id)
            else:
                self.trace_stage("executing", self.assistant_engine)
                await self.bridge.run(0, text.removeprefix(task_prefix))
        except CodexError as error:
            self.trace_stage("error")
            self.emit("error", message=str(error), id=request_id)
            if self.fast_conversation and not self.fast_starting and not self.core.busy:
                self.emit("busy", value=False)
        except asyncio.CancelledError:
            self.trace_stage("cancelled")
            raise
        except Exception:
            self.trace_stage("error")
            self.emit("error", message="Jarvis could not complete the request. Check its CLI and selected project.", id=request_id)
            if self.fast_conversation and not self.fast_starting and not self.core.busy:
                self.emit("busy", value=False)
        finally:
            _trace_context.reset(trace_token)
            _capture_context.reset(capture_token)
            _request_context.reset(token)

    async def _local_text(self, text, source, request_id, *, desktop_epoch=None):
        if source not in ("text", "microphone"):
            return False
        note = note_intent(text)
        reminder = reminder_intent(text)
        command = text.strip().split(maxsplit=1)[0]
        skill_command = command == "/skill"
        query = search_query(text)
        if self.live and source != "text":
            return False
        if self.live_handles_text and not (note or reminder or skill_command or query is not None):
            return False
        discovery = is_discovery(text)
        answer = calculator_reply(text)
        can_use_desktop = self.config.get("accessMode") == "danger-full-access"
        capabilities = self.desktop.capabilities if can_use_desktop else frozenset()
        intent = skill = None
        if answer is None and not (discovery or note or reminder or skill_command or query is not None):
            if can_use_desktop:
                intent = desktop_intent(text, allow_speech_aliases=source == "microphone")
            if intent is None:
                skill = skill_intent(text, user=self.user_skills)
                if skill is None:
                    return False
        if desktop_epoch is None:
            desktop_epoch = self.desktop.epoch
        if desktop_epoch != self.desktop.epoch:
            self.emit("status", channel="desktop", state="cancelled",
                      message="The queued local command was cancelled before execution.")
            self.emit("busy", value=bool((self.core and self.core.busy) or self.desktop.pending))
            return True

        if query is not None:
            self.require_project_configuration()
            project = self.bridge.state(0)["project"]
            mode = self.config.get("accessMode", "workspace-write")
            answer = await search_project(project, query, access_mode=mode, russian=self.config.get("language") == "ru")
            if (not self.capture_request_current(source, _capture_context.get()) or self.desktop.epoch != desktop_epoch
                    or self.bridge.state(0)["project"] != project or self.config.get("accessMode", "workspace-write") != mode):
                self.trace_stage("cancelled", "local")
                return True
        elif self.live_handles_text and (reminder or skill_command):
            answer = ("Выбери Local speech recognition and playback для напоминаний и личных команд."
                      if self.config.get("language") == "ru" else
                      "Offline voice: select Local speech recognition and playback for reminders and personal commands.")
        elif note:
            answer = self._answer_note(note, source)
        elif reminder:
            answer = self.reminders.command(text, self.config.get("accessMode", "workspace-write"))
        elif discovery:
            answer = self._local_help(capabilities, russian=(self.config.get("language") == "ru"
                                      if text.strip() == "/help" else not text.isascii()))
        elif skill_command:
            answer = self.user_skills.manage(text, access_mode=self.config.get("accessMode"),
                                            source=source, russian=self.config.get("language") == "ru")
        if answer is not None:
            persist = note is None and reminder is None and query is None and not skill_command
            self.message("user", text, source, request_id, persist=persist)
            self._finish_local_reply(answer, source, request_id, success=True, persist=persist,
                                     read_aloud=query is None and not self.live)
            return True

        steps = skill.steps if skill else (intent,)
        if any(step.action not in capabilities for step in steps):
            if skill is None:
                return False
            russian = self.config.get("language") == "ru"
            if can_use_desktop:
                answer = ("Для этого режима нужны подключённые элементы управления Dev Island."
                          if russian else "This mode needs the desktop controls in the active Dev Island window.")
            else:
                answer = ("Этот режим доступен с настройкой Jarvis «Full computer access»."
                          if russian else "This mode requires Full computer access in Jarvis settings.")
            self.message("user", text, source, request_id)
            self.emit("status", channel="desktop", state="error", message=answer)
            self._finish_local_reply(answer, source, request_id, success=False)
            return True
        self.message("user", text, source, request_id)
        await self._run_local_steps(steps, source, request_id, desktop_epoch, scene=skill is not None)
        return True

    async def _run_local_steps(self, steps, source, request_id, desktop_epoch, *, scene):
        self.emit("busy", value=True)
        russian = self.config.get("language") == "ru"
        receipts = []
        state = "completed"
        try:
            for index, step in enumerate(steps, start=1):
                if (desktop_epoch != self.desktop.epoch
                        or not self.capture_request_current(source, _capture_context.get())
                        or self.config.get("accessMode") != "danger-full-access"
                        or step.action not in self.desktop.capabilities):
                    raise DesktopActionCancelled()
                label = step.target.capitalize() if scene and not russian else step.label
                if scene:
                    stage = (f"Шаг {index}/{len(steps)}: " if russian else f"Step {index}/{len(steps)}: ")
                elif step.speech_alias:
                    stage = "Распознано как команда: открыть " if russian else "Interpreted speech as: open "
                else:
                    stage = "Executing desktop action: "
                self.emit("status", channel="desktop", state="executing", message=stage + label)
                result = await self.desktop.execute(step)
                if not result["ok"]:
                    raise DesktopActionError(result["message"] or "The desktop could not perform the action.")
                requested = result["state"] == "requested"
                if requested:
                    state = "requested"
                receipts.append(local_receipt(step, label, requested, scene=scene, russian=russian))
            answer = " ".join(receipts)
            self.emit("status", channel="desktop", state=state, message=answer)
            success = True
        except DesktopActionCancelled:
            reason = ("Ожидание подтверждения отменено. Действие уже могло выполниться." if russian else
                      "Waiting was cancelled. The action may already have happened.")
            answer = " ".join([*receipts, reason])
            self.emit("status", channel="desktop", state="cancelled", message=answer)
            if not self.closed:
                self.message("assistant", answer, source, request_id)
                self.emit("busy", value=bool((self.core and self.core.busy) or self.desktop.pending))
            return
        except DesktopActionError as error:
            reason = ("Не удалось подтвердить команду. Подробности показаны в Island." if russian else
                      "Could not confirm the command. Details are shown in Island.")
            if scene:
                reason = (f"Шаг {index}/{len(steps)} ({label}): нет подтверждения."
                          if russian else f"Step {index}/{len(steps)} ({label}): no confirmation.")
            answer = " ".join([*receipts, reason])
            self.emit("status", channel="desktop", state="error", message=answer + " " + str(error))
            success = False
        if not self.closed:
            self._finish_local_reply(answer, source, request_id, success=success)

    def _answer_note(self, intent, source):
        return notes_reply(intent, directory=self.directory, source=source, access_mode=self.config.get("accessMode"),
                           owner_id=getattr(self.bridge, "chat_id", 0))

    def _local_help(self, capabilities, *, russian, island=True):
        examples = ["Посчитай семь плюс пять" if russian else "What is 7 plus 5", "/math sqrt(81)"]
        examples.append("Мои заметки" if russian else "My notes")
        if island:
            examples.append("/find README")
        if self.config.get("accessMode") == "danger-full-access":
            examples.append("Запиши заметку: купить кофе" if russian else "Save note: buy coffee")
            if island:
                examples.append("Напомни через 5 минут выпить воды" if russian else "Remind me in 5 minutes to drink water")
        if "open_section" in capabilities:
            examples.append("Открой Telegram" if russian else "Open Telegram")
        if "media_control" in capabilities:
            examples.append("Следующий трек" if russian else "Next track")
        for skill in available_skills(capabilities, user=self.user_skills if island else None):
            example = next((phrase for phrase in skill.phrases if phrase.isascii() != russian), None)
            if example:
                examples.append(example)
        if island and capabilities:
            examples.append("/skill list")
        if not island:
            examples.extend(("/menu", "/" + self.assistant_engine))
        intro = "Вот примеры команд. " if russian else "Here are some commands to try. "
        return intro + ". ".join(examples) + "."

    def _finish_local_reply(self, answer, source, request_id, *, success, persist=True, read_aloud=True):
        self.message("assistant", answer, source, request_id, persist=persist)
        speech_active = (self.speaking or (self.turn_speech and self.turn_speech.active)
                         or (self.speech_task and not self.speech_task.done()))
        read_reply = read_aloud and self._reads_source(source) and self.config.get("speechEnabled", True)
        if read_reply and not self.core.busy and not self.desktop.pending and not speech_active:
            self.schedule_speech(answer)
            if success and self.speech_task is not None:
                self._schedule_local_followup(self.speech_task)
        elif success and not read_reply and not speech_active:
            self._schedule_local_followup()
        self.trace_stage("answered", "local")
        self.emit("busy", value=bool((self.core and self.core.busy) or self.desktop.pending))

    def _schedule_local_followup(self, speech_task=None):
        generation, desktop_epoch = self.talk_generation, self.desktop.epoch
        sequence, stop_epoch = self.desktop.sequence, self.speech_stop_epoch
        def arm_followup(completed=None):
            if completed is not None:
                if completed.cancelled() or completed.exception() is not None:
                    return
                if self.speech_task is not completed:
                    return
            task = self.microphone.task
            if (self.closed or not self.fast_conversation or not self.wake_enabled
                    or self.capture_blocked or generation != self.talk_generation
                    or desktop_epoch != self.desktop.epoch or sequence != self.desktop.sequence
                    or stop_epoch != self.speech_stop_epoch or self.desktop.pending
                    or self.fast_starting or self.core is None or self.core.busy
                    or task is None or task.done() or not getattr(self.microphone, "_capture_active", False)
                    or self.speaking
                    or (self.turn_speech and self.turn_speech.active)
                    or (self.speech_task and not self.speech_task.done())):
                return
            self.microphone.arm_utterance(TALK_WINDOW_SECONDS)
            self.emit("status", channel="microphone", state="listening", phase="listening_command", active=True,
                      message="Listening for a follow-up for20seconds.")
        if speech_task is None:
            asyncio.get_running_loop().call_soon(arm_followup)
        else:
            speech_task.add_done_callback(arm_followup)

    async def _microphone_devices(self):
        try:
            from microphone_devices import discover_microphones
            result = await discover_microphones()
            if not self.closed:
                self.emit("microphone_devices", **result)
        except asyncio.CancelledError:
            raise
        except Exception:
            if not self.closed:
                self.emit("microphone_devices", devices=[], error="Microphone device discovery is unavailable.")
        finally:
            if self.microphone_devices_task is asyncio.current_task():
                self.microphone_devices_task = None

    async def action(self, value):
        if not isinstance(value, dict):
            self.emit("error", message="Jarvis expects a JSON object.")
            return
        request_id = value.get("id")
        if request_id is not None and (not isinstance(request_id, (str, int)) or len(str(request_id)) > 128):
            self.emit("error", message="Invalid request id.")
            return
        action = value.get("action")
        if action == "desktop_capabilities":
            try:
                self.desktop.configure(value.get("actions"))
            except ValueError as error:
                self.emit("error", message=str(error), id=request_id)
        elif action == "desktop_result":
            self.desktop.receive(value)
        elif action == "microphone_devices":
            if not self.closed and (self.microphone_devices_task is None or self.microphone_devices_task.done()):
                self.microphone_devices_task = asyncio.create_task(self._microphone_devices())
        elif action == "microphone_check":
            check = getattr(self.microphone, "start_check", None)
            if self.live or not callable(check):
                self.emit("microphone_check", state="error", reason="unavailable",
                          message="Choose an installed offline microphone engine to check speech.")
                return
            self.desktop.cancel()
            self.microphone_check_epoch += 1
            check_epoch = self.microphone_check_epoch
            self.capture_blocked = True
            self.talk_generation += 1
            generation = self.talk_generation
            setup = self.microphone_check_setup = (check_epoch, generation)
            await self.stop_speech()
            async with self.talk_lock:
                if (self.closed or generation != self.talk_generation
                        or check_epoch != self.microphone_check_epoch):
                    if self.microphone_check_setup == setup:
                        self.microphone_check_setup = None
                    return
                await self.clear_talk_setup()
                await self.clear_talk_timer()
                self.talk_once = False
                await self.microphone.stop()
                if self.microphone_check_setup == setup:
                    self.microphone_check_setup = None
                if (self.closed or generation != self.talk_generation
                        or check_epoch != self.microphone_check_epoch):
                    return
                await check(seconds=8, resume_listener=self.wake_enabled)
                if (self.closed or generation != self.talk_generation
                        or check_epoch != self.microphone_check_epoch):
                    await self.microphone.stop_check()
                    return
                self.capture_blocked = not self.wake_enabled
        elif action in ("microphone_check_cancel", "microphone_check_stop"):
            self.microphone_check_epoch += 1
            setup, self.microphone_check_setup = self.microphone_check_setup, None
            async with self.talk_lock:
                stop_check = getattr(self.microphone, "stop_check", None)
                if callable(stop_check):
                    await stop_check()
                if setup is not None and setup[1] == self.talk_generation:
                    self.talk_once = False
                    await self.clear_talk_setup()
                    await self.clear_talk_timer()
                    await self.microphone.stop()
                if self.wake_enabled and not self.closed:
                    await self.microphone.start()
                    self.capture_blocked = False
        elif action == "text":
            if len(self.tasks) >= 8:
                self.emit("error", message="Too many Jarvis requests.", id=request_id)
            else:
                if self.talk_once:
                    await self.cancel_capture()
                self.submit(value.get("text"), "text", request_id)
        elif action == "cancel":
            self.desktop.cancel()
            self.speech_stop_epoch += 1
            if self.live:
                await self.live.close(cancel_tools=True)
            else:
                await self.cancel_capture()
            if self.fast_conversation:
                stopped = await self.stop_speech()
                cancelled = await self.bridge.cancel() or stopped
            else:
                cancelled = await self.bridge.cancel()
                cancelled = await self.stop_speech() or cancelled
            self.emit("status", channel="engine", state="ready", message="Cancellation requested." if cancelled else "Jarvis is idle.", id=request_id)
        elif action in ("speak", "speech_test"):
            self.speech_stop_epoch += 1
            async with self.speech_lock:
                if not self.config.get("speechEnabled", True):
                    self.speech_status("unavailable", "Enable Speak replies in Jarvis settings first.")
                elif self.live is not None:
                    self.speech_status("unavailable", "Offline voice: select Local speech recognition and playback to read replies aloud.")
                else:
                    engine = self.config.get("speechEngine", "system")
                    test_text = (RUSSIAN_SPEECH_TEST if engine == "piper-denis"
                                 or (engine == "system" and self.config.get("language") == "ru") else SPEECH_TEST)
                    text = test_text if action == "speech_test" else next(
                        (message["text"] for message in reversed(self.messages)
                         if message.get("role") == "assistant" and message.get("text", "").strip()), "")
                    if not text:
                        self.speech_status("unavailable", "There is no assistant reply to read yet.")
                    else:
                        await self.stop_speech()
                        self.schedule_speech(text)
        elif action == "speech_stop":
            self.speech_stop_epoch += 1
            async with self.speech_lock:
                await self.stop_speech()
                self.speech_status("stopped", "Reply reading stopped.")
        elif action == "talk":
            if self.live:
                self.emit("error", message="Use Start voice for Gemini Live, or select local speech to talk to the assistant.", id=request_id)
            elif self.assistant_engine != "hermes" and not self.fast_conversation:
                self.emit("error", message="Enable Fast conversation for push-to-talk.", id=request_id)
            elif self.assistant_engine == "hermes" and self.core.busy:
                self.emit("error", message="Hermes is still answering. Wait or press Cancel before starting another turn.", id=request_id)
            else:
                # Fence the old capture before speech cleanup can yield. Both
                # newly arriving endpoints and already reserved one-shot tasks
                # belong to the previous instruction from this point onward.
                self.capture_blocked = True
                self.desktop.cancel()
                self.microphone_check_epoch += 1
                self.microphone_check_setup = None
                self.talk_generation += 1
                generation = self.talk_generation
                self.speech_stop_epoch += 1
                await self.stop_speech()
                async with self.talk_lock:
                    if self.closed or generation != self.talk_generation:
                        return
                    await self.clear_talk_setup()
                    await self.clear_talk_timer()
                    if self.closed or generation != self.talk_generation:
                        return
                    self.talk_once = not self.wake_enabled
                    self.capture_blocked = True
                    stop_check = getattr(self.microphone, "stop_check", None)
                    if callable(stop_check):
                        await stop_check()
                    await self.microphone.start()
                    if self.closed or generation != self.talk_generation:
                        return
                    wait_ready = getattr(self.microphone, "wait_ready", None)
                    if callable(wait_ready):
                        # Keep stdin responsive to Stop/Cancel while cold model
                        # loading completes; never hold the capture lock here.
                        self.talk_setup_task = asyncio.create_task(
                            self._arm_talk_when_ready(generation, wait_ready))
                    else:
                        self._arm_talk_locked()
        elif action == "listen":
            if type(value.get("enabled")) is not bool:
                self.emit("error", message="Listening must be true or false.", id=request_id)
            elif value["enabled"]:
                async with self.talk_lock:
                    self.wake_enabled = True
                    await self.clear_talk_setup()
                    await self.clear_talk_timer()
                    self.talk_generation += 1
                    self.talk_once = False
                    self.capture_blocked = False
                    stop_check = getattr(self.microphone, "stop_check", None)
                    if callable(stop_check):
                        await stop_check()
                    await self.microphone.start()
            else:
                self.desktop.cancel()
                self.wake_enabled = False
                self.capture_blocked = True
                self.talk_generation += 1
                generation = self.talk_generation
                async with self.talk_lock:
                    if self.closed or generation != self.talk_generation:
                        return
                    await self.clear_talk_setup()
                    await self.clear_talk_timer()
                    self.talk_once = False
                    if self.live:
                        await self.live.close(cancel_tools=True)
                    await self.microphone.stop()
        elif action == "voice_start":
            if self.live:
                self.submit_task(self.live.open(microphone=True))
            else:
                self.emit("status", channel="voice", state="error", active=False, message="Select Gemini Live in Jarvis settings to start a live conversation.")
        elif action == "voice_stop":
            if self.live:
                await self.live.close(cancel_tools=True)
        elif action == "reset":
            self.desktop.cancel()
            try:
                if self.live:
                    await self.live.close(cancel_tools=True)
                else:
                    await self.cancel_capture()
                self.bridge.reset(0)
                self.messages.clear()
                self._save_history([])
                self.emit("cleared", id=request_id)
            except CodexError as error:
                self.emit("error", message=str(error), id=request_id)
        elif action == "shutdown":
            self.closed = True
            self.reminders.close()
        else:
            self.emit("error", message="Unknown Jarvis action.", id=request_id)

    async def _telegram(self):
        token = self.env.get("BOT_TOKEN", os.environ.get("BOT_TOKEN", ""))
        owner = self.bridge.chat_id
        if not token or owner <= 0:
            self.emit("status", channel="telegram", state="unavailable", message="Set BOT_TOKEN and a positive ALLOWED_USER_ID in the selected Jarvis .env.")
            return
        try:
            for key in ("BOT_TOKEN", "ALLOWED_USER_ID", "LOCAL_MODEL", "OPENROUTER_API_KEY", "GEMINI_API_KEY", "GROQ_API_KEY"):
                if key in self.env:
                    os.environ[key] = self.env[key]
            os.environ["BOT_TOKEN"], os.environ["ALLOWED_USER_ID"] = token, str(owner)
            os.environ["JARVIS_STATE_DIR"] = str(self.directory / "legacy")
            if self.config.get("envFile"):
                os.environ["JARVIS_ENV_FILE"] = self.config["envFile"]
            import island_runtime
            island_runtime.bridge = self.bridge
            island_runtime.transcribe = self.transcribe_telegram_file
            module = importlib.import_module("bot")
            self.telegram_module = module
            from aiogram.exceptions import TelegramConflictError, TelegramUnauthorizedError
            self.emit("status", channel="telegram", state="connecting", message="Connecting the owner-only Telegram bot…")
            offset = None
            while not self.closed:
                try:
                    updates = await module.bot.get_updates(offset=offset, timeout=20, allowed_updates=module.dp.resolve_used_update_types())
                    self.emit("status", channel="telegram", state="ready", message="Telegram is ready for the configured owner's private chat.")
                    for update in updates:
                        offset = update.update_id + 1
                        if not owner_update(update, owner):
                            continue
                        # Keep polling while a long Codex request is in progress.
                        if len(self.tasks) >= 16:
                            self.emit("status", channel="telegram", state="busy", message="Jarvis has too many pending requests.")
                            continue
                        task = asyncio.create_task(self._feed_update(module, update))
                        self.tasks.add(task)
                        task.add_done_callback(self.tasks.discard)
                except TelegramConflictError:
                    self.emit("status", channel="telegram", state="error", message="Another Telegram poller or webhook owns this bot. Stop the existing bot before enabling it in Island.")
                    return
                except TelegramUnauthorizedError:
                    self.emit("status", channel="telegram", state="error", message="Telegram rejected the bot token. Check the selected .env.")
                    return
                except asyncio.CancelledError:
                    raise
                except Exception:
                    self.emit("status", channel="telegram", state="connecting", message="Telegram is unavailable; retrying in 10 seconds.")
                    await asyncio.sleep(10)
        except (ImportError, ValueError):
            self.emit("status", channel="telegram", state="unavailable", message="Telegram dependencies or configuration are unavailable in this runtime.")
        finally:
            if self.telegram_module:
                await self.telegram_module.bot.session.close()

    async def _feed_update(self, module, update):
        import island_runtime
        token = _request_context.set(("telegram", None))
        tools_token = island_runtime.telegram_tools.set(self.telegram_local_reply)
        try:
            await module.dp.feed_update(module.bot, update)
        except asyncio.CancelledError:
            raise
        except Exception:
            self.emit("status", channel="telegram", state="error", message="A Telegram request could not be completed.")
        finally:
            island_runtime.telegram_tools.reset(tools_token)
            _request_context.reset(token)

    def telegram_local_reply(self, message, text, *, voice=False):
        """Pure tools and explicit notes for the paired owner's private chat."""
        owner = getattr(self.bridge, "chat_id", 0)
        if (self.closed or not self.config.get("telegramEnabled") or type(owner) is not int or owner <= 0
                or not message.from_user or message.from_user.id != owner
                or message.chat.type != "private" or message.chat.id != owner):
            raise PermissionError("Inactive or unpaired Telegram channel.")
        if is_discovery(text):
            russian = self.config.get("language") == "ru" if text == "/help" else not text.isascii()
            return self._local_help(frozenset(), russian=russian, island=False)
        note = note_intent(text)
        if note:
            return self._answer_note(note, "telegram_voice" if voice else "telegram")
        return calculator_reply(text)

    async def clear_talk_timer(self):
        task, self.talk_timer = self.talk_timer, None
        if task and task is not asyncio.current_task():
            task.cancel()
            await asyncio.gather(task, return_exceptions=True)

    async def clear_talk_setup(self):
        task, self.talk_setup_task = self.talk_setup_task, None
        if task and task is not asyncio.current_task():
            task.cancel()
            await asyncio.gather(task, return_exceptions=True)

    def _arm_talk_locked(self):
        self.microphone.arm_utterance(TALK_WINDOW_SECONDS)
        self.capture_blocked = False
        if self.talk_once:
            self.talk_timer = asyncio.create_task(self.expire_talk_once(self.talk_generation))
        self.emit("status", channel="microphone", state="listening", phase="listening_command",
                  message="Listening for your next instruction.")

    async def _arm_talk_when_ready(self, generation, wait_ready):
        try:
            ready = await wait_ready()
        except asyncio.CancelledError:
            raise
        except Exception:
            ready = False
        async with self.talk_lock:
            if self.closed or generation != self.talk_generation:
                return
            self.talk_setup_task = None
            if ready:
                self._arm_talk_locked()
            else:
                self.talk_once = False
                self.capture_blocked = True
                await self.microphone.stop()
                self.emit("status", channel="microphone", state="error", active=False,
                          message="Microphone preparation did not finish. Check the installed speech models and input device, then try Talk again.")

    async def cancel_capture(self):
        """Fence pending local speech immediately, retaining the wake setting."""
        self.microphone_check_epoch += 1
        self.microphone_check_setup = None
        self.talk_generation += 1
        generation = self.talk_generation
        self.talk_once = False
        self.capture_blocked = True
        async with self.talk_lock:
            await self.clear_talk_setup()
            await self.clear_talk_timer()
            await self.microphone.stop()
            if self.wake_enabled and not self.closed and generation == self.talk_generation:
                await self.microphone.start()
                self.capture_blocked = False

    async def expire_talk_once(self, generation=None):
        if generation is None:
            generation = self.talk_generation
        await asyncio.sleep(TALK_WINDOW_SECONDS)
        completion_deadline = time.monotonic() + TALK_COMPLETION_SECONDS
        while True:
            async with self.talk_lock:
                if generation != self.talk_generation or not self.talk_once:
                    return
                # submit() reserves the one-shot synchronously. Its owner will
                # stop capture before dispatch, even if this timer wakes first.
                if self.talk_submitted_generation == generation:
                    return
                remaining = completion_deadline - time.monotonic()
                if not self.microphone.utterance_in_progress or remaining <= 0:
                    await self._finish_talk_once_locked()
                    return
            await asyncio.sleep(min(TALK_POLL_SECONDS, remaining))

    async def finish_talk_once(self, generation=None):
        async with self.talk_lock:
            if generation is not None and generation != self.talk_generation:
                return False
            return await self._finish_talk_once_locked()

    async def _finish_talk_once_locked(self):
        active = self.talk_once
        self.talk_once = False
        await self.clear_talk_setup()
        await self.clear_talk_timer()
        if active and not self.wake_enabled:
            self.capture_blocked = True
            await self.microphone.stop()
        return active

    def _reads_source(self, source):
        return source == "microphone" or (source == "text" and self.config.get("readTextReplies", False))

    def begin_fast_speech(self, source):
        speech = TurnSpeech(self, speak=self._reads_source(source) and self.config.get("speechEnabled", True))
        self.turn_speech = speech
        return speech

    async def prepare_fast_final(self, owner, source):
        if owner is None or self.fast_turn_owner is not owner or self.closed:
            return None
        stop_epoch = self.speech_stop_epoch
        await self.stop_speech()
        if self.fast_turn_owner is owner and self.core.busy and not self.closed:
            speech = TurnSpeech(self, speak=self._reads_source(source) and self.config.get("speechEnabled", True),
                                confirmed=False)
            self.turn_speech = speech
            if stop_epoch != self.speech_stop_epoch:
                await speech.cancel()
            return speech
        return None

    def finish_fast_speech(self, speech):
        if self.turn_speech is not speech or not speech.active or not speech.success or self.closed:
            return
        speech.active = False  # Late events cannot revive a completed audio turn.
        self.speech_status("ready", "Local speech is idle." if not speech.speak else
                           "Reply reading finished." if not speech.clipped else
                           "The first part of the reply was read; the speech limit was reached.")
        def arm_followup():
            task = self.microphone.task
            if (not self.closed and self.fast_conversation and self.turn_speech is speech
                    and self.wake_enabled and task is not None and not task.done()
                    and self.core is not None and not self.core.busy):
                self.microphone.arm_utterance(20)
                self.emit("status", channel="microphone", state="listening", phase="listening_command",
                          message="Listening for a follow-up for20seconds.")
        asyncio.get_running_loop().call_soon(arm_followup)

    async def speak_fast_burst(self, speech, chunks):
        if (self.closed or not speech.active or not self.config.get("speechEnabled", True)
                or self.turn_speech is not speech):
            return
        engine = self.config.get("speechEngine", "system")
        if engine == "system":
            async for text in chunks:
                if not speech.active or self.closed:
                    return
                remaining = 120 - speech.system_seconds
                if remaining <= 0:
                    raise LocalSpeechError("error", "The streamed reply audio limit was reached.")
                before = time.monotonic()
                await asyncio.wait_for(self._speak(text, strict=True), remaining)
                speech.system_seconds += time.monotonic() - before
            return
        if engine not in ("piper-gor", "piper-denis"):
            raise LocalSpeechError("unavailable", "Choose an installed local reply voice.")
        self.speaking = True
        self.emit("speaking", value=True)
        self.speech_status("starting", "Preparing streamed reply speech.")
        try:
            def first_audio():
                if speech.first_audio_at is None:
                    speech.first_audio_at = time.monotonic()
                    self.emit("timing", stage="first_pcm_queued",
                              elapsedMs=max(0, int((speech.first_audio_at - speech.started_at) * 1000)))
                self.speech_status("playing", "Speaking while the current task continues.")
            self.speech_playback = PCMPlayback(lambda _value: None, first_audio,
                                               environment=speech_environment())
            def set_process(process):
                self.speech_process = process
            def account_audio(size):
                speech.audio_bytes += size
            await asyncio.wait_for(stream_piper_chunks(
                chunks, self.speech_playback, set_process, engine=engine,
                audio_budget=MAX_AUDIO_BYTES - speech.audio_bytes,
                account_audio=account_audio), 180)
        finally:
            if self.speech_process:
                await terminate(self.speech_process)
            if self.speech_playback:
                await self.speech_playback.stop()
                self.speech_playback = None
            self.speech_process = None
            self.speaking = False
            self.emit("speaking", value=False)

    def schedule_speech(self, text):
        if self.closed or not self.config.get("speechEnabled", True):
            return
        if self.speech_task and self.speech_task.cancelling():
            return
        # One active read and one replaceable latest answer, never a queue of
        # models or full Codex responses. A cancelled read finishes all cleanup
        # before its replacement can touch the shared process/player fields.
        self.speech_pending = str(text)[:MAX_SPEECH_CHARACTERS + 1]
        self.speech_status("starting", "Preparing local reply speech.")
        if self.speech_task and not self.speech_task.done():
            task = self.speech_run_task
            if task and not task.done() and not task.cancelling():
                task.cancel()
            return
        self.speech_task = asyncio.create_task(self._speech_loop())

    async def _speech_loop(self):
        while self.speech_pending is not None and not self.closed:
            text, self.speech_pending = self.speech_pending, None
            self.speech_status("starting", "Preparing local reply speech.")
            child = self.speech_run_task = asyncio.create_task(self._speak(text))
            try:
                await asyncio.shield(child)
            except asyncio.CancelledError:
                if asyncio.current_task().cancelling():
                    if not child.done() and not child.cancelling():
                        child.cancel()
                    await asyncio.shield(asyncio.gather(child, return_exceptions=True))
                    raise
                # schedule_speech cancelled the old read, not this owner loop.
                await asyncio.shield(asyncio.gather(child, return_exceptions=True))
            finally:
                if self.speech_run_task is child:
                    self.speech_run_task = None

    def speech_status(self, state, message):
        self.emit("status", channel="speech", state=state, message=message)

    async def stop_speech(self):
        self.speech_pending = None
        streamed = self.turn_speech
        streamed_active = bool(streamed and streamed.active)
        if streamed:
            await streamed.cancel()
        task = self.speech_task
        active = streamed_active or bool(task and not task.done())
        if task and task is not asyncio.current_task():
            if not task.done() and not task.cancelling():
                task.cancel()
            # Cancellation of a caller must not interrupt owned-child cleanup.
            await asyncio.shield(asyncio.gather(task, return_exceptions=True))
            if self.speech_task is task:
                self.speech_task = None
        if active:
            self.speech_status("stopped", "Reply reading stopped.")
        return active

    async def _speak(self, text, *, strict=False):
        if self.closed or not self.config.get("speechEnabled", True):
            self.speech_status("stopped", "Reply reading is disabled.")
            if strict:
                raise LocalSpeechError("stopped", "Reply reading is disabled.")
            return
        text = str(text)
        if not text.strip():
            self.speech_status("unavailable", "There is no reply text to read.")
            return
        clipped = len(text) > MAX_SPEECH_CHARACTERS
        text = text[:MAX_SPEECH_CHARACTERS]
        self.speaking = True
        self.emit("speaking", value=True)
        try:
            engine = self.config.get("speechEngine", "system")
            if engine in ("piper-gor", "piper-denis"):
                def first_audio():
                    self.speech_status("playing", "Reading the first part of this long reply." if clipped else
                                       "Reading the reply with Denis." if engine == "piper-denis" else "Reading the reply with Gor.")
                # The service owns the speaking flag through synthesis and the
                # player's final device drain, suppressing microphone feedback.
                self.speech_playback = PCMPlayback(lambda _value: None, first_audio,
                                                   environment=speech_environment())
                def set_process(process):
                    self.speech_process = process
                await asyncio.wait_for(stream_piper(text, self.speech_playback, set_process, engine=engine), 180)
            elif engine == "system":
                program = shutil.which("espeak-ng")
                if not program:
                    raise LocalSpeechError("unavailable", "System speech is unavailable. Install espeak-ng or choose the packaged Gor voice.")
                args = [program, "--stdin"]
                voice = self.config.get("speechVoice", "") or ("ru" if self.config.get("language") == "ru" else "")
                if voice:
                    args.extend(("-v", voice))
                self.speech_process = await asyncio.create_subprocess_exec(*owned_argv(args), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL, start_new_session=True, env=speech_environment())
                self.speech_status("playing", "Reading the first part of this long reply." if clipped else "Reading the reply with the system voice.")
                await asyncio.wait_for(self.speech_process.communicate(text.encode("utf-8")), 120)
                if self.speech_process.returncode:
                    raise LocalSpeechError("error", "System speech could not play the reply. Check the selected voice and audio output.")
            else:
                raise LocalSpeechError("unavailable", "Choose System speech or an installed Piper voice in Jarvis settings.")
            self.speech_status("ready", "Reply reading finished.")
        except asyncio.CancelledError:
            self.speech_status("stopped", "Reply reading stopped.")
            raise
        except LocalSpeechError as error:
            self.speech_status(error.state, str(error))
            if strict:
                raise
        except (OSError, ValueError, asyncio.TimeoutError):
            self.speech_status("error", "Local speech could not finish. Check the installed voice and audio output.")
            if strict:
                raise LocalSpeechError("error", "Local speech playback failed.") from None
        finally:
            if self.speech_process:
                await terminate(self.speech_process)
            if self.speech_playback:
                await self.speech_playback.stop()
                self.speech_playback = None
            self.speech_process = None
            self.speaking = False
            self.emit("speaking", value=False)

    async def close(self):
        self.closed = True
        self.reminders.close()
        self.microphone_check_epoch += 1
        self.microphone_check_setup = None
        self.desktop.cancel()
        if self.microphone_devices_task:
            self.microphone_devices_task.cancel()
            await asyncio.gather(self.microphone_devices_task, return_exceptions=True)
            self.microphone_devices_task = None
        self.capture_blocked = True
        async with self.talk_lock:
            self.talk_once = False
            self.talk_generation += 1
            await self.clear_talk_setup()
            await self.clear_talk_timer()
        if self.telegram_task:
            self.telegram_task.cancel()
        cleanup = [self.microphone.stop()]
        if self.live:
            cleanup.append(self.live.close(cancel_tools=True))
        if self.telegram_task:
            cleanup.append(self.telegram_task)
        if self.core:
            cleanup.append(self.core.close() if self.assistant_engine == "hermes" or self.fast_conversation else self.core.cancel())
        cleanup.append(self.stop_speech())
        await asyncio.gather(*cleanup, return_exceptions=True)
        for task in self.tasks:
            task.cancel()
        await asyncio.gather(*self.tasks, return_exceptions=True)
        self.lock.close()


async def run(config):
    service = JarvisService(config)
    try:
        if not await service.start():
            return 75
        reader = asyncio.StreamReader(limit=MAX_FRAME + 1)
        protocol = asyncio.StreamReaderProtocol(reader)
        loop = asyncio.get_running_loop()
        current = asyncio.current_task()
        loop.add_signal_handler(signal.SIGTERM, current.cancel)
        transport, _ = await loop.connect_read_pipe(lambda: protocol, sys.stdin.buffer)
        try:
            while not service.closed:
                try:
                    line = await reader.readline()
                except (ValueError, asyncio.LimitOverrunError):
                    service.emit("error", message="Jarvis input frame is too large.")
                    return 2
                if not line:
                    break
                if len(line) > MAX_FRAME:
                    service.emit("error", message="Jarvis input frame is too large.")
                    return 2
                try:
                    value = json.loads(line)
                except (ValueError, UnicodeDecodeError):
                    service.emit("error", message="Jarvis input is not valid JSON.")
                    continue
                await service.action(value)
        finally:
            transport.close()
        return 0
    finally:
        await service.close()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--config", required=True)
    args = parser.parse_args()
    try:
        return asyncio.run(run(read_config(args.config)))
    except KeyboardInterrupt:
        return 0
    except asyncio.CancelledError:
        return 0
    except Exception:
        print(json.dumps({"event": "error", "message": "Jarvis could not initialize. Check its private state directory and configuration."}), flush=True)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
