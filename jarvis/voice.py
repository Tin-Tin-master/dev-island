"""Optional offline Vosk + ALSA microphone adapter; never downloads a model."""
import asyncio
import contextlib
import json
import math
import os
from pathlib import Path
import re
import shutil
import time
from process_tools import terminate, owned_argv
from microphone_diagnostics import MicrophoneDiagnostics


class WakeRecognizer:
    MAX_UTTERANCE_SECONDS = 30.0

    def __init__(self, word="jarvis"):
        self.word = word.strip().casefold() or "jarvis"
        words = {self.word}
        if self.word == "jarvis":
            words.update(("ջարվիս", "джарвис"))
        self.pattern = re.compile(r"(?<!\w)(?:" + "|".join(re.escape(w) for w in words) + r")(?!\w)", re.IGNORECASE)
        self.armed_until = 0.0
        self.armed_since = None

    def clear(self):
        self.armed_until = 0.0
        self.armed_since = None

    def arm(self, seconds=20, now=None):
        """Accept one following utterance for a bounded, explicit interval."""
        self.clear()
        if type(seconds) not in (int, float) or not math.isfinite(seconds) or seconds <= 0:
            raise ValueError("The speech follow-up interval must be positive and finite.")
        now = time.monotonic() if now is None else now
        self.armed_since = now
        self.armed_until = now + min(float(seconds), 20.0)
        return self.armed_until

    def accepts_utterance(self, started_at, now=None):
        """Read-only admission for speech which began during a bounded arm."""
        now = time.monotonic() if now is None else now
        return (type(started_at) in (int, float) and math.isfinite(started_at)
                and self.armed_since is not None and self.armed_until > 0
                and self.armed_since <= started_at <= self.armed_until
                and started_at <= now <= started_at + self.MAX_UTTERANCE_SECONDS)

    def consume(self, text, now=None, *, started_at=None):
        now = time.monotonic() if now is None else now
        text = str(text).strip()[:8192]
        match = self.pattern.search(text)
        if match:
            # A grammar decoder can spot the name before the full decoder
            # finalizes the same utterance. Preserve that utterance's onset.
            self.armed_since = (started_at if type(started_at) in (int, float)
                                and math.isfinite(started_at)
                                and started_at <= now <= started_at + self.MAX_UTTERANCE_SECONDS else now)
            self.armed_until = now + 12
            prompt = text[match.end():].strip(" ,.!?:;—-")
            if prompt:
                self.clear()
            return True, prompt
        admitted = (self.accepts_utterance(started_at, now) if started_at is not None
                    else self.armed_until > 0 and now <= self.armed_until)
        if text and admitted:
            self.clear()
            return False, text
        if now > self.armed_until and not admitted:
            self.clear()
        return False, ""


class Microphone:
    def __init__(self, config, emit, submit, ignore=None):
        self.config, self.emit, self.submit = config, emit, submit
        self.ignore = ignore or (lambda: False)
        self.process = None
        self.task = None
        self.model = None
        self.model_lock = asyncio.Lock()
        self.wake = WakeRecognizer(config.get("wakeWord", "jarvis"))
        self._active_decoders = ()
        self._utterance_started_at = None
        self._wake_announced = False
        self._phase = "off"
        self._phase_signature = None
        self._capture_active = False
        self._closing = False
        self._capture_started_at = self._last_speech_at = self._last_audio_at = None
        self._quiet_hint = ""
        self._accepted_wakes = 0
        self._health_task = None
        self._ready = asyncio.Event()
        self._stop_lock = asyncio.Lock()
        self._check_task = self._check_microphone = None
        self._check_generation = 0
        self._check_stop_lock = asyncio.Lock()
        self._suppressed_seen = False
        self._diagnostic_only = False
        self.diagnostics = MicrophoneDiagnostics(emit, self._device_label())

    def _device_label(self):
        return str(self.config.get("microphoneTarget", "") or self.config.get("microphoneDevice", "default") or "default")[:256]

    def _phase_status(self, phase, message, *, state="listening", active=None, force=False, **fields):
        capture_active = self._capture_active if active is None else bool(active)
        signature = (phase, state, message, capture_active, fields.get("hint", ""), self._device_label())
        if not force and self._phase_signature == signature:
            return
        self._phase = phase
        self._phase_signature = signature
        self.emit("status", channel="microphone", state=state, phase=phase,
                  active=capture_active,
                  device=self._device_label(), message=message, **fields)

    def _idle_phase(self):
        if self._quiet_hint:
            return "waiting_wake" if self._quiet_hint == "no_accepted_wake" else "no_speech"
        return "listening_command" if self.wake.armed_until > time.monotonic() else "waiting_wake"

    def _show_idle(self, *, force=False):
        phase = self._idle_phase()
        self._phase_status(phase, self._diagnostic_message(self._quiet_hint) if self._quiet_hint else
                           "Listening for your instruction." if phase == "listening_command" else
                           "Waiting for " + self.wake.word + "." if phase == "waiting_wake" else
                           self._diagnostic_message(self._quiet_hint), force=force,
                           **({"hint": self._quiet_hint} if self._quiet_hint else {}))

    @staticmethod
    def _diagnostic_message(reason):
        return {"no_audio": "No microphone samples arrived. Check the selected input and audio service.",
                "no_sound": "The input is silent. Check mute, recording permission, and the selected microphone.",
                "too_quiet": "The input is very quiet. Raise the input volume or move closer to the microphone.",
                "no_speech": "Sound is arriving, but no speech was detected. Check the selected input.",
                "no_accepted_wake": "Speech was detected, but the wake name was not recognized. Try Talk or Check microphone.",
                "suppressed": "Microphone recognition is paused while Jarvis is speaking.",
                "speech_detected": "Speech is reaching the recognizer.",
                "no_transcript": "Speech was detected, but no completed phrase was recognized. Pause after speaking and try again.",
                "error": "Microphone check could not complete. Check the selected input and speech models.",
                "recognized": "Microphone check recognized your speech. No actions were executed."}.get(reason, "No completed speech was recognized. Try again.")

    def _observe_audio(self, pcm, *, speech=False, now=None):
        now = time.monotonic() if now is None else now
        if pcm:
            self._last_audio_at = now
            if self._quiet_hint == "no_audio":
                self._quiet_hint = ""
        if speech:
            self._last_speech_at = now
            self._quiet_hint = ""
        self.diagnostics.feed(pcm, speech=speech, phase=self._phase, now=now)

    def _begin_capture_diagnostics(self):
        self.diagnostics.reset()
        self._capture_active = True
        self._capture_started_at = time.monotonic()
        self._last_speech_at = self._last_audio_at = None
        self._quiet_hint = ""
        self._accepted_wakes = 0
        self._suppressed_seen = False
        if self._health_task:
            self._health_task.cancel()
        self._health_task = asyncio.create_task(self._monitor_input())
        self._ready.set()
        self._show_idle(force=True)

    def _check_input_health(self, now=None):
        now = time.monotonic() if now is None else now
        if self.ignore():
            self._phase_status("suppressed", self._diagnostic_message("suppressed"))
            return
        latest_audio = self._last_audio_at if self._last_audio_at is not None else self._capture_started_at
        if latest_audio is not None and now - latest_audio >= 3:
            self._quiet_hint = "no_audio"
            if self._phase == "transcribing":
                self._phase_status("transcribing", "No new microphone samples are arriving; finishing the recorded phrase.",
                                   state="transcribing", hint="no_audio")
            else:
                self._phase_status("no_speech", self._diagnostic_message("no_audio"), hint="no_audio")
            return
        latest_speech = self._last_speech_at if self._last_speech_at is not None else self._capture_started_at
        if latest_speech is not None and now - latest_speech >= 3 and self._phase not in ("hearing", "transcribing", "error"):
            # Current amplitude, not a loud sample captured minutes ago, guides
            # quiet/mute hints. This never authorizes speech or commands.
            if self.diagnostics.last_peak <= self.diagnostics.SILENT_PEAK:
                reason = "no_sound"
            elif self.diagnostics.last_level < self.diagnostics.QUIET_RMS:
                reason = "too_quiet"
            elif self._last_speech_at is not None and not self._accepted_wakes:
                reason = "no_accepted_wake"
            else:
                reason = "no_speech"
            self._quiet_hint = reason
            self._show_idle()

    async def _monitor_input(self):
        while self._capture_active:
            await asyncio.sleep(1)
            self._check_input_health()

    async def _end_capture_diagnostics(self):
        self._capture_active = False
        self._ready.set()
        task, self._health_task = self._health_task, None
        if task and task is not asyncio.current_task():
            task.cancel()
            await asyncio.gather(task, return_exceptions=True)

    async def _wait_capture_ready(self, timeout=20):
        await asyncio.wait_for(self._ready.wait(), timeout)
        return self._capture_active

    def _recorder_args(self):
        target = self.config.get("microphoneTarget", "")
        from microphone_devices import valid_microphone_target
        if not valid_microphone_target(target):
            raise ValueError("The selected microphone target is invalid.")
        pipewire, recorder = shutil.which("pw-record"), shutil.which("arecord")
        device = str(self.config.get("microphoneDevice", "default"))[:256]
        if target:
            if not pipewire:
                raise ValueError("The selected PipeWire microphone requires pw-record.")
            return [pipewire, "--target", target, "--raw", "--format", "s16", "--rate", "16000", "--channels", "1", "-"]
        if pipewire and device == "default":
            return [pipewire, "--raw", "--format", "s16", "--rate", "16000", "--channels", "1", "-"]
        if recorder:
            return [recorder, "-q", "-D", device, "-f", "S16_LE", "-r", "16000", "-c", "1", "-t", "raw"]
        raise ValueError("Microphone capture tools are unavailable.")

    @property
    def check_active(self):
        return bool(self._check_task and not self._check_task.done())

    def _new_check_microphone(self, emit, submit):
        # A fresh adapter owns a separate wake/decoder epoch. Its submit target
        # is the private result collector, never the service's command router.
        return Microphone(self.config, emit, submit, self.ignore)

    async def start_check(self, seconds=8, resume_listener=False):
        if type(seconds) not in (int, float) or not math.isfinite(seconds) or not 0 < seconds <= 8:
            raise ValueError("The microphone check must last at most eight seconds.")
        await self.stop_check()
        self._check_generation += 1
        generation = self._check_generation
        self._check_task = asyncio.create_task(self._run_check(float(seconds), bool(resume_listener), generation))

    async def stop_check(self):
        async with self._check_stop_lock:
            self._check_generation += 1
            task, self._check_task = self._check_task, None
            if task and task is not asyncio.current_task():
                if not task.done() and not task.cancelling():
                    task.cancel()
                await asyncio.shield(asyncio.gather(task, return_exceptions=True))
                self.emit("microphone_check", state="cancelled", active=False, device=self._device_label())

    async def _finish_check_capture(self):
        await self._stop_capture()

    async def _run_check(self, seconds, resume_listener, generation):
        clone = None
        complete = asyncio.Event()
        recognized = ""
        failure = False
        def collect(text, *_args):
            nonlocal recognized
            if generation == self._check_generation and isinstance(text, str) and text.strip():
                recognized = text.strip()[:8192]
                complete.set()
        def check_emit(event, **fields):
            nonlocal recognized
            if generation != self._check_generation:
                return
            if event == "transcript":
                text = str(fields.get("text", "")).strip()[:8192]
                if text:
                    recognized = text
                    self.emit("microphone_check", state="recognized", active=True,
                              text=text, device=self._device_label())
            elif event != "wake":
                self.emit(event, **fields, **({"checking": True} if "checking" not in fields else {}))
        try:
            self.emit("microphone_check", state="starting", active=True, device=self._device_label())
            await self._stop_capture()
            if generation != self._check_generation:
                return
            clone = self._new_check_microphone(check_emit, collect)
            clone._diagnostic_only = True
            # A mode switch must not reset the public meter's 4 Hz budget.
            clone.diagnostics = self.diagnostics
            self._check_microphone = clone
            await clone.start()
            if not await clone._wait_capture_ready():
                failure = True
            else:
                clone.arm_utterance(seconds)
                self.emit("microphone_check", state="listening", active=True,
                          captureSeconds=seconds, device=self._device_label())
                try:
                    await asyncio.wait_for(complete.wait(), seconds)
                except asyncio.TimeoutError:
                    await clone._finish_check_capture()
            if generation != self._check_generation:
                return
            failure = failure or clone._phase == "error"
            summary = clone.diagnostics.summary(wake_accepted=bool(clone._accepted_wakes),
                                                suppressed=clone._suppressed_seen or clone.ignore())
            if failure:
                summary["reason"] = "error"
            elif recognized:
                summary["reason"] = "recognized"
            elif summary["reason"] in ("no_accepted_wake", "speech_detected"):
                summary["reason"] = "no_transcript"
            await clone.stop()
            if generation != self._check_generation:
                return
            self.emit("microphone_check", state="error" if failure else "finished", active=False,
                      text=recognized, message=self._diagnostic_message(summary["reason"]), **summary)
            if not recognized and not failure:
                self._phase_status("no_speech", self._diagnostic_message(summary["reason"]),
                                   active=False, force=True, hint=summary["reason"])
        except asyncio.CancelledError:
            raise
        except Exception:
            failure = True
            if generation == self._check_generation:
                self.emit("microphone_check", state="error", active=False, device=self._device_label(),
                          reason="error", message="Microphone check could not start. Check the selected input and speech models.")
        finally:
            if clone:
                await clone.stop()
            if self._check_microphone is clone:
                self._check_microphone = None
            if self._check_task is asyncio.current_task():
                self._check_task = None
            if generation == self._check_generation and resume_listener:
                await self.start()

    @property
    def utterance_in_progress(self):
        """A bounded speech-start hint; Vosk partial text is not a final command."""
        return self.wake.accepts_utterance(self._utterance_started_at)

    def arm_utterance(self, seconds=20):
        """Reset dictation and arm one utterance; this never enables capture."""
        self.wake.clear()
        self._utterance_started_at = None
        self._wake_announced = False
        for decoder in self._active_decoders:
            decoder.Reset()
        deadline = self.wake.arm(seconds)
        self._quiet_hint = ""
        if self._capture_active:
            self._show_idle(force=True)
        return deadline

    def model_path(self):
        """An explicit user model always wins over the packaged language model."""
        return str(self.config.get("voskModelPath", "") or
                   (os.environ.get("DEV_ISLAND_VOSK_RU_MODEL", "") if self.config.get("language") == "ru" else ""))

    def wake_vocabulary(self):
        # Russian Vosk's lexicon uses Cyrillic. Passing English "jarvis" to
        # that decoder silently drops the wake name as out of vocabulary.
        word = "джарвис" if self.config.get("language") == "ru" and self.wake.word == "jarvis" else self.wake.word
        return json.dumps([word, "[unk]"], ensure_ascii=False)

    async def _get_model(self):
        import vosk
        async with self.model_lock:
            if self.model is None:
                path = self.model_path()
                if not path or not Path(path).expanduser().is_dir():
                    raise ValueError("Select an installed Vosk model first.")
                vosk.SetLogLevel(-1)
                self.model = await asyncio.to_thread(vosk.Model, str(Path(path).expanduser()))
            return self.model

    async def transcribe_file(self, path):
        """Owner Telegram voice only: bounded local decoding, no microphone."""
        import vosk
        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg:
            raise ValueError("ffmpeg is unavailable for Telegram voice.")
        model = await self._get_model()
        recognizer = vosk.KaldiRecognizer(model, 16000)
        process = await asyncio.create_subprocess_exec(
            *owned_argv([ffmpeg, "-v", "error", "-nostdin", "-i", str(path), "-t", "60",
                        "-f", "s16le", "-ar", "16000", "-ac", "1", "pipe:1"]),
            stdin=asyncio.subprocess.DEVNULL, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL, start_new_session=True)
        try:
            async def decode():
                words = []
                while data := await process.stdout.read(4000):
                    if recognizer.AcceptWaveform(data):
                        words.append(json.loads(recognizer.Result()).get("text", ""))
                words.append(json.loads(recognizer.FinalResult()).get("text", ""))
                if await process.wait():
                    raise ValueError("The voice recording could not be decoded.")
                return " ".join(words).strip()[:8192]
            return await asyncio.wait_for(decode(), 90)
        finally:
            await terminate(process)
            if not self.task or self.task.done():
                self.model = None

    async def start(self):
        if self.task and not self.task.done():
            return
        self._closing = False
        self._ready.clear()
        self.task = asyncio.create_task(self._run())

    async def _run(self):
        configured_path = self.model_path()
        path = Path(configured_path).expanduser()
        pipewire = shutil.which("pw-record")
        recorder = shutil.which("arecord")
        if not configured_path or not path.is_dir():
            self._phase_status("error", "Select an installed Vosk speech model in Jarvis settings.", state="unavailable", active=False)
            self._ready.set()
            return
        if not recorder and not pipewire:
            self._phase_status("error", "Microphone tools are unavailable. Install PipeWire or alsa-utils.", state="unavailable", active=False)
            self._ready.set()
            return
        try:
            import vosk
        except ImportError:
            self._phase_status("error", "Python Vosk is unavailable in the selected Jarvis runtime.", state="unavailable", active=False)
            self._ready.set()
            return
        try:
            # Models are loaded only for an explicitly enabled microphone or
            # an owner-sent Telegram voice message, never for idle text mode.
            vosk.SetLogLevel(-1)
            model = await self._get_model()
            recognizer = vosk.KaldiRecognizer(model, 16000)
            # A small wake vocabulary recognizes the name reliably. The full
            # decoder runs alongside it so "Jarvis, open my notes" can retain
            # its command; a name-only call arms the next utterance for12s.
            wake_decoder = vosk.KaldiRecognizer(model, 16000, self.wake_vocabulary())
            self._active_decoders = (recognizer, wake_decoder)
            args = self._recorder_args()
            self.process = await asyncio.create_subprocess_exec(*owned_argv(args), stdin=asyncio.subprocess.DEVNULL, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL, start_new_session=True)
            self._begin_capture_diagnostics()
            while data := await self.process.stdout.read(4000):
                if self.ignore():
                    self._suppressed_seen = True
                    recognizer.Reset()
                    wake_decoder.Reset()
                    self.wake.clear()
                    self._utterance_started_at = None
                    self._wake_announced = False
                    self._phase_status("suppressed", self._diagnostic_message("suppressed"))
                    self._observe_audio(data, speech=False)
                    continue
                now = time.monotonic()
                text = None
                final = recognizer.AcceptWaveform(data)
                if final:
                    raw = recognizer.Result()
                    if len(raw) <= 65536:
                        text = str(json.loads(raw).get("text", ""))
                else:
                    # The packaged 0.3.45 recognizer has no endpoint tuning
                    # API. A partial is only a speech-start hint, never an
                    # executable command or proof that the user has finished.
                    partial_result = getattr(recognizer, "PartialResult", None)
                    if partial_result:
                        raw = partial_result()
                        if len(raw) <= 65536 and json.loads(raw).get("partial", ""):
                            if self._utterance_started_at is None:
                                self._utterance_started_at = now
                if text and self._utterance_started_at is None:
                    self._utterance_started_at = now
                wake_text = None
                if wake_decoder.AcceptWaveform(data):
                    raw = wake_decoder.Result()
                    if len(raw) <= 65536:
                        wake_text = str(json.loads(raw).get("text", "")).replace("[unk]", "").strip()
                if wake_text and self.wake.pattern.search(wake_text) and not self._wake_announced:
                    # Authorize this same frame before consuming full text.
                    # Do not reset its decoder: the pending command may still
                    # contain the beginning of "Jarvis, open my notes".
                    self.wake.consume(self.wake.word, now, started_at=self._utterance_started_at)
                    self._wake_announced = True
                    self._accepted_wakes += 1
                    self.emit("wake", source="microphone", word=self.wake.word)
                    self.emit("transcript", text=self.wake.word)
                if text:
                    wake, prompt = self.wake.consume(text, now, started_at=self._utterance_started_at)
                    if wake and not self._wake_announced:
                        self._accepted_wakes += 1
                        self.emit("wake", source="microphone", word=self.wake.word)
                    if prompt or (wake and not self._wake_announced):
                        self.emit("transcript", text=str(text)[:8192])
                    if prompt:
                        self.submit(prompt, "microphone", None)
                    if wake or prompt:
                        wake_decoder.Reset()
                    else:
                        self._quiet_hint = "no_accepted_wake"
                speech = bool(text or self._utterance_started_at is not None)
                if speech:
                    self._phase_status("hearing", "Speech is reaching the recognizer.")
                else:
                    self._show_idle()
                self._observe_audio(data, speech=speech, now=now)
                if final:
                    self._utterance_started_at = None
                    self._wake_announced = False
                    self._show_idle()
            self._phase_status("error", "Microphone recording ended. Check the selected input device.", state="error", active=False)
        except asyncio.CancelledError:
            raise
        except Exception:
            self._phase_status("error", "Speech recognition could not start. Check the Vosk model and microphone device.", state="error", active=False)
        finally:
            self._closing = True
            await self._end_capture_diagnostics()
            self._active_decoders = ()
            self._utterance_started_at = None
            self._wake_announced = False
            await self._stop_process()
            self.model = None

    async def _stop_process(self):
        if self.process and self.process.returncode is None:
            await terminate(self.process)
        self.process = None

    async def stop(self):
        await self.stop_check()
        await self._stop_capture()

    async def _stop_capture(self):
        async with self._stop_lock:
            self.wake.clear()
            self._utterance_started_at = None
            self._wake_announced = False
            task = self.task
            if task:
                if not task.done() and not task.cancelling() and not self._closing:
                    task.cancel()
                await asyncio.shield(asyncio.gather(task, return_exceptions=True))
                if self.task is task:
                    self.task = None
            await self._end_capture_diagnostics()
            await self._stop_process()
            self._phase_status("off", "Microphone is off.", state="off", active=False, force=True)


class LiveMicrophone(Microphone):
    """Local name spotting followed by raw PCM, never English dictation gating."""
    def __init__(self, config, emit, submit, ignore=None, *, cloud_active, on_audio, on_wake):
        super().__init__(config, emit, submit, ignore)
        self.cloud_active, self.on_audio, self.on_wake = cloud_active, on_audio, on_wake
        self.wake_enabled = False
        self._wake_pending = False

    async def start(self, wake_enabled=True):
        self.wake_enabled = wake_enabled
        if self.task and not self.task.done():
            return
        self._closing = False
        self._ready.clear()
        self.task = asyncio.create_task(self._run_live())

    def _check_input_health(self, now=None):
        if self.cloud_active() and not self.ignore():
            # The remote provider owns VAD in live mode. Report a stalled local
            # PCM stream, but do not classify audible cloud speech as non-speech.
            now = time.monotonic() if now is None else now
            latest = self._last_audio_at if self._last_audio_at is not None else self._capture_started_at
            if latest is None or now - latest < 3:
                return
        super()._check_input_health(now)

    async def _run_live(self):
        pipewire, recorder = shutil.which("pw-record"), shutil.which("arecord")
        if not pipewire and not recorder:
            self._phase_status("error", "Install PipeWire or ALSA capture tools.", state="unavailable", active=False)
            self._ready.set()
            return
        decoder = None
        model_task = None
        if self.wake_enabled:
            path = self.model_path()
            if path and Path(path).expanduser().is_dir():
                model_task = asyncio.create_task(self._get_model())
            elif not self.cloud_active():
                self._phase_status("error", "A local Vosk model is needed for wake-word listening. Start voice directly to talk without it.", state="unavailable", active=False)
                self._ready.set()
                return
        try:
            args = self._recorder_args()
        except ValueError:
            self._phase_status("error", "The selected microphone input is unavailable.", state="unavailable", active=False)
            self._ready.set()
            return
        ring = bytearray()
        try:
            self.process = await asyncio.create_subprocess_exec(*owned_argv(args), stdin=asyncio.subprocess.DEVNULL, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL, start_new_session=True)
            self._begin_capture_diagnostics()
            if self.cloud_active():
                self._phase_status("listening_command", "Voice capture is active.", state="live", force=True)
            while data := await self.process.stdout.read(1600):
                if self.ignore():
                    self._suppressed_seen = True
                    ring.clear()
                    if decoder:
                        decoder.Reset()
                    self._phase_status("suppressed", self._diagnostic_message("suppressed"))
                    self._observe_audio(data, speech=False)
                    continue
                if self.cloud_active():
                    ring.clear()
                    self._wake_pending = False
                    self._phase_status("listening_command", "Voice capture is active.", state="live")
                    self._observe_audio(data, speech=False)
                    await self.on_audio(data)
                    continue
                if not self.wake_enabled:
                    break
                if model_task and model_task.done() and decoder is None:
                    try:
                        import vosk
                        decoder = vosk.KaldiRecognizer(model_task.result(), 16000, self.wake_vocabulary())
                    except Exception:
                        self.emit("status", channel="microphone", state="unavailable", message="The local wake model could not load. Start voice directly to talk without it.")
                        break
                ring.extend(data)
                if len(ring) > 48000:
                    del ring[:-48000]  # At most1.5seconds of16kHz monoPCM.
                speech = False
                if decoder:
                    final = decoder.AcceptWaveform(data)
                    raw = decoder.Result() if final else decoder.PartialResult()
                    if len(raw) <= 65536:
                        words = json.loads(raw).get("text" if final else "partial", "")
                        speech = bool(str(words).replace("[unk]", "").strip())
                        if self.wake.pattern.search(str(words)) and not self._wake_pending:
                            self._wake_pending = True
                            self._accepted_wakes += 1
                            decoder.Reset()
                            # The callback schedules connection; capture continues
                            # buffering raw speech while its setup is in progress.
                            self.on_wake(bytes(ring))
                            ring.clear()
                if speech:
                    self._phase_status("hearing", "Speech is reaching the recognizer.")
                else:
                    self._show_idle()
                self._observe_audio(data, speech=speech)
            if self.wake_enabled or self.cloud_active():
                self._phase_status("error", "Microphone recording ended. Check the input device.", state="error", active=False)
        except asyncio.CancelledError:
            raise
        except Exception:
            self._phase_status("error", "Voice capture could not start. Check the input device.", state="error", active=False)
        finally:
            self._closing = True
            await self._end_capture_diagnostics()
            self._wake_pending = False
            if model_task and not model_task.done():
                model_task.cancel()
                await asyncio.gather(model_task, return_exceptions=True)
            await self._stop_process()
            self.model = None

    def reset_wake(self):
        self._wake_pending = False
        self.wake.clear()


class PCMPlayback:
    """Bounded streamed PCM playback; no full-turn audio accumulation."""
    def __init__(self, speaking, first_audio=None, *, environment=None):
        self.speaking, self.first_audio = speaking, first_audio
        self.environment = environment
        self.queue = asyncio.Queue(maxsize=32)
        self.worker = self.process = None
        self.rate = None
        self.started = False
        self.total_bytes = 0

    def _prepare(self, data, rate):
        if not isinstance(data, bytes) or len(data) > 65536 or len(data) % 2 or rate not in (16000, 22050, 24000, 48000):
            raise ValueError("Invalid streamed PCM audio.")
        if not data:
            return False
        if self.worker is None:
            self.rate = rate
            self.worker = asyncio.create_task(self._play())
        if rate != self.rate or self.worker.done():
            raise ValueError("The audio player is unavailable.")
        return True

    async def feed(self, data, rate=24000):
        if not self._prepare(data, rate):
            return
        self.queue.put_nowait(data)
        self.total_bytes += len(data)

    async def feed_wait(self, data, rate=24000):
        """Backpressure for an owned local producer which can synthesize faster than playback."""
        if not self._prepare(data, rate):
            return
        queued = asyncio.create_task(self.queue.put(data))
        try:
            done, _ = await asyncio.wait((queued, self.worker), return_when=asyncio.FIRST_COMPLETED)
            if self.worker in done:
                await self.worker
                raise ValueError("The audio player is unavailable.")
            await queued
            self.total_bytes += len(data)
        finally:
            queued.cancel()
            await asyncio.gather(queued, return_exceptions=True)

    async def _play(self):
        pipewire, alsa = shutil.which("pw-play"), shutil.which("aplay")
        args = ([pipewire, "--raw", "--format", "s16", "--rate", str(self.rate), "--channels", "1", "-"] if pipewire else
                [alsa, "-q", "-t", "raw", "-f", "S16_LE", "-r", str(self.rate), "-c", "1"] if alsa else None)
        if not args:
            raise ValueError("No PCM playback program is available.")
        try:
            self.process = await asyncio.create_subprocess_exec(*owned_argv(args), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL, start_new_session=True, env=self.environment)
            while True:
                data = await self.queue.get()
                try:
                    self.process.stdin.write(data)
                    await asyncio.wait_for(self.process.stdin.drain(), 3)
                    if not self.started:
                        self.started = True
                        self.speaking(True)
                        if self.first_audio:
                            self.first_audio()
                finally:
                    self.queue.task_done()
        finally:
            # Cancellation of this producer is not evidence that the player's
            # device buffer drained. finish()/stop() own the speaking flag.
            pass

    async def finish(self):
        if not self.worker:
            return
        joined = asyncio.create_task(self.queue.join())
        try:
            done, _ = await asyncio.wait((joined, self.worker), timeout=30, return_when=asyncio.FIRST_COMPLETED)
            if self.worker in done:
                await self.worker
            if joined not in done:
                raise ValueError("Audio playback did not drain in time.")
            self.worker.cancel()
            await asyncio.gather(self.worker, return_exceptions=True)
            self.worker = None
            if self.process and self.process.returncode is None:
                self.process.stdin.close()
                allowance = min(90, max(3, self.total_bytes / (2 * self.rate) + 2))
                await asyncio.wait_for(self.process.wait(), allowance)
            if self.process and self.process.returncode:
                raise ValueError("Audio playback failed.")
        finally:
            joined.cancel()
            await asyncio.gather(joined, return_exceptions=True)
            await self.stop()

    async def stop(self):
        if self.worker:
            self.worker.cancel()
            await asyncio.gather(self.worker, return_exceptions=True)
            self.worker = None
        while not self.queue.empty():
            self.queue.get_nowait()
            self.queue.task_done()
        if self.process:
            if self.process.returncode is None:
                if self.process.stdin:
                    self.process.stdin.close()
                await terminate(self.process)
            self.process = None
        self.started = False
        self.rate = None
        self.total_bytes = 0
        self.speaking(False)
