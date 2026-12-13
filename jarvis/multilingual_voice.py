"""Optional local multilingual dictation after a cheap offline wake-word gate."""
import asyncio
from dataclasses import dataclass
import json
import os
from pathlib import Path
import re
import shutil
import time

from process_tools import owned_argv, terminate
from command_recognition import MAX_COMMAND_PCM, command_transcript
from speech_endpoint import FRAME_BYTES, SpeechEndpoint, SileroVad
from voice import Microphone
from whisper_decode import WhisperDecoder


@dataclass(frozen=True)
class _Request:
    segment: object
    epoch: int
    wake_seen: bool
    arm_revision: int
    segment_id: int = 0


class WhisperMicrophone(Microphone):
    """One recorder, VAD endpoints, and at most one running/one queued decode.

    Optional factories are narrow deterministic test seams. They never change the
    production model selection or enable capture without an explicit start().
    """
    def __init__(self, config, emit, submit, ignore=None, *, vad_factory=None,
                 decoder=None, wake_factory=None):
        super().__init__(config, emit, submit, ignore)
        self.decoder = decoder or WhisperDecoder(language="ru" if config.get("language") == "ru" else "auto")
        self._vad_factory = vad_factory or SileroVad
        self._wake_factory = wake_factory
        self._epoch = self._arm_revision = 0
        self._segment_id = 0
        self._queue = asyncio.Queue(maxsize=1)
        self._worker = self._decode_active = None
        self._pending = 0
        self._endpoint = self._vad = self._wake_decoder = None
        self._segment_wake = self._segment_armed = False
        self._starting = False
        self._capture_active = False
        self._closing = False
        self._ready = asyncio.Event()
        self._stop_lock = asyncio.Lock()
        self._check_draining = False
        self._recognition_error = False

    async def start(self):
        if self.task and not self.task.done():
            return
        self._closing = False
        self._ready.clear()
        await super().start()

    async def wait_ready(self, timeout=20):
        """Wait for actual recorder readiness, or return False after startup fails."""
        await asyncio.wait_for(self._ready.wait(), timeout)
        return self._capture_active

    @property
    def utterance_in_progress(self):
        return bool(self._pending or
                    (self._endpoint and self._endpoint.active and
                     (self._segment_wake or self._segment_armed)))

    def _clear_audio(self):
        if self._endpoint:
            self._endpoint.reset()
        if self._vad:
            self._vad.reset()
        if self._wake_decoder:
            self._wake_decoder.Reset()
        self._segment_wake = self._segment_armed = False

    def _discard_pending(self):
        self._epoch += 1
        while not self._queue.empty():
            request = self._queue.get_nowait()
            self.emit("timing", stage="transcription_cancelled", source="microphone", segmentId=request.segment_id)
            self._queue.task_done()
            self._pending -= 1
        if self._decode_active and not self._decode_active.done() and not self._decode_active.cancelling():
            self._decode_active.cancel()

    def arm_utterance(self, seconds=20):
        self._discard_pending()
        self._clear_audio()
        self._arm_revision += 1
        self._recognition_error = False
        deadline = self.wake.arm(seconds)
        self._quiet_hint = ""
        if self._capture_active:
            self._sync_phase()
        return deadline

    async def transcribe_file(self, path):
        # This path deliberately never imports VAD/NumPy or starts a recorder.
        return await self.decoder.transcribe_file(path)

    def _new_check_microphone(self, emit, submit):
        return WhisperMicrophone(self.config, emit, submit, self.ignore,
                                 vad_factory=self._vad_factory, decoder=self.decoder,
                                 wake_factory=self._wake_factory)

    async def _finish_check_capture(self):
        # Stop physical capture at the check deadline, then allow only an
        # already-ended VAD segment to finish its bounded local transcription.
        self._check_draining = True
        process = self.process
        if process and process.returncode is None:
            await terminate(process)
        task = self.task
        if task:
            try:
                await asyncio.wait_for(asyncio.shield(task), 33)
            except asyncio.TimeoutError:
                await self._stop_capture()

    def _sync_phase(self):
        if self.ignore():
            self._phase_status("suppressed", self._diagnostic_message("suppressed"))
        elif self._endpoint and self._endpoint.active:
            self._phase_status("hearing", "Speech detected; waiting for the end of your phrase.")
        elif self._pending:
            self._phase_status("transcribing", "Recognizing local multilingual speech.", state="transcribing")
        elif self._recognition_error:
            self._phase_status("error", "Local multilingual speech could not be recognized. Check the installed speech models.", state="error")
        else:
            self._show_idle()

    async def _new_wake_decoder(self):
        if self._wake_factory:
            return self._wake_factory()
        import vosk
        model = await self._get_model()
        return vosk.KaldiRecognizer(model, 16000, self.wake_vocabulary())

    @staticmethod
    def _wake_text(raw, key):
        if not isinstance(raw, str) or len(raw) > 65536:
            return ""
        try:
            data = json.loads(raw)
            return str(data.get(key, ""))[:8192].replace("[unk]", "").strip() if isinstance(data, dict) else ""
        except (ValueError, TypeError):
            return ""

    def _mark_wake(self, text, now):
        if not self._segment_wake and self.wake.pattern.search(text):
            self._segment_wake = True
            self._accepted_wakes += 1
            self._arm_revision += 1
            # Arm immediately, rather than at late Whisper completion. A next
            # utterance can begin while the name-only recording is decoding.
            self.wake.arm(12, now=now)
            self.emit("wake", source="microphone", word=self.wake.word)

    def _feed_frame(self, frame, now=None):
        now = time.monotonic() if now is None else now
        if self.ignore():
            self._suppressed_seen = True
            self._discard_pending()
            self._clear_audio()
            self.wake.clear()
            self._phase_status("suppressed", self._diagnostic_message("suppressed"))
            self._observe_audio(frame, speech=False, now=now)
            return
        was_active = self._endpoint.active
        probability = self._vad.probability(frame)
        segment = self._endpoint.feed(frame, probability, now)
        if not was_active and self._endpoint.active:
            self._recognition_error = False
            self._segment_wake = False
            self._segment_armed = self.wake.accepts_utterance(self._endpoint.started_at, now=now)
        ended = (was_active and not self._endpoint.active) or segment is not None
        result = self._wake_decoder.AcceptWaveform(frame)
        if self._endpoint.active or segment:
            if result:
                self._mark_wake(self._wake_text(self._wake_decoder.Result(), "text"), now)
            else:
                self._mark_wake(self._wake_text(self._wake_decoder.PartialResult(), "partial"), now)
        if not ended:
            self._sync_phase()
            self._observe_audio(frame, speech=probability >= .35, now=now)
            return
        # Force final grammar output at our VAD boundary; Vosk's own endpoint
        # must not postpone a wake name or discard the already buffered command.
        if segment:
            self._mark_wake(self._wake_text(self._wake_decoder.FinalResult(), "text"), now)
            if self._segment_wake or self._segment_armed:
                self._segment_id += 1
                self.emit("timing", stage="end_detected", source="microphone", segmentId=self._segment_id,
                          audioMs=round(len(segment.pcm) / 32),
                          voicedMs=segment.voiced_ms, reason=segment.reason)
                request = _Request(segment, self._epoch, self._segment_wake, self._arm_revision, self._segment_id)
                if not self._queue.full():
                    self._pending += 1
                    self._queue.put_nowait(request)
                    if self._segment_armed and not self._segment_wake:
                        self.wake.clear()
                        self._arm_revision += 1
                else:
                    self.emit("timing", stage="recognition_busy", source="microphone", segmentId=request.segment_id)
                    self.emit("status", channel="microphone", phase="transcribing", device=self._device_label(), state="transcribing",
                              active=self._capture_active,
                              message="Speech recognition is busy; please wait for the current response.")
            else:
                self._quiet_hint = "no_accepted_wake"
        self._clear_audio()
        self._sync_phase()
        self._observe_audio(frame, speech=probability >= .35, now=now)

    async def _decode_request(self, request):
        if request.epoch != self._epoch or self.ignore():
            return
        started = time.monotonic()
        self._recognition_error = False
        self._phase_status("transcribing", "Recognizing local multilingual speech.", state="transcribing")
        self.emit("timing", stage="transcription_started", source="microphone", segmentId=request.segment_id,
                  audioMs=round(len(request.segment.pcm) / 32))
        pcm = request.segment.pcm
        text = ""
        engine = "whisper"
        if (self.model is not None and self.config.get("language") == "ru"
                and not self.config.get("voskModelPath") and len(pcm) <= MAX_COMMAND_PCM):
            wake_word = "джарвис" if self.wake.word == "jarvis" else self.wake.word
            job = asyncio.create_task(asyncio.to_thread(command_transcript, self.model, pcm, wake_word))
            try:
                text = await asyncio.shield(job)
            except asyncio.CancelledError:
                # Do not leave native threads running against a retired model,
                # or start another decode on rapid Talk/Stop before this exits.
                await job
                raise
        if text:
            engine = "vosk-command"
        elif request.epoch == self._epoch and not self.ignore():
            text = await self.decoder.decode_pcm(pcm)
        if request.epoch != self._epoch or self.ignore():
            return
        text = str(text).strip()[:8192]
        # Whisper's standard non-speech markers cannot become computer commands.
        recognized = bool(text) and not re.fullmatch(r"[\[(].*[\])]", text, re.DOTALL)
        self.emit("timing", stage="transcription_completed", source="microphone", segmentId=request.segment_id,
                  elapsedMs=round((time.monotonic() - started) * 1000), recognized=recognized, engine=engine)
        if not recognized:
            self._quiet_hint = "no_transcript"
            return
        match = self.wake.pattern.search(text)
        prompt = text[match.end():].strip(" ,.!?:;—-") if match else text
        self.emit("transcript", text=text)
        if prompt:
            if request.arm_revision == self._arm_revision:
                self.wake.clear()
                self._arm_revision += 1
            self.submit(prompt, "microphone", None)

    async def _decode_loop(self):
        while True:
            request = await self._queue.get()
            self._decode_active = asyncio.create_task(self._decode_request(request))
            try:
                # Worker cancellation must not interrupt a decoder's owned
                # subprocess cleanup after arm()/Stop already cancelled it.
                await asyncio.shield(self._decode_active)
            except asyncio.CancelledError:
                if asyncio.current_task().cancelling():
                    if not self._decode_active.done() and not self._decode_active.cancelling():
                        self._decode_active.cancel()
                    await asyncio.gather(self._decode_active, return_exceptions=True)
                    raise
            except Exception:
                if request.epoch == self._epoch:
                    self.emit("timing", stage="transcription_failed", source="microphone", segmentId=request.segment_id)
                    self._recognition_error = True
                    self._phase_status("error", "Local multilingual speech could not be recognized. Check the installed speech models.", state="error")
            finally:
                if request.epoch != self._epoch or self.ignore():
                    self.emit("timing", stage="transcription_cancelled", source="microphone", segmentId=request.segment_id)
                self._decode_active = None
                self._pending -= 1
                self._queue.task_done()
                if self._capture_active and request.epoch == self._epoch:
                    self._sync_phase()

    async def _run(self):
        self._starting = True
        self._check_draining = False
        self._phase_status("starting", "Preparing local multilingual speech.", state="starting", active=False, force=True)
        try:
            args = self._recorder_args()
            self._endpoint = SpeechEndpoint(self.config.get("recognitionPauseMs", 800))
            model_path = os.environ.get("DEV_ISLAND_VAD_MODEL", "")
            # ONNX session creation can briefly load disk pages; never block UI
            # service processing, cancellation, or text requests on that work.
            self._vad = await asyncio.to_thread(self._vad_factory, model_path)
            self._wake_decoder = await self._new_wake_decoder()
            self._active_decoders = (self._wake_decoder,)
            self.process = await asyncio.create_subprocess_exec(
                *owned_argv(args), stdin=asyncio.subprocess.DEVNULL,
                stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL,
                start_new_session=True)
            self._capture_active = True
            self._starting = False
            self._worker = asyncio.create_task(self._decode_loop())
            self._begin_capture_diagnostics()
            pending = bytearray()
            while data := await self.process.stdout.read(FRAME_BYTES * 4):
                pending.extend(data)
                while len(pending) >= FRAME_BYTES:
                    frame = bytes(pending[:FRAME_BYTES])
                    del pending[:FRAME_BYTES]
                    self._feed_frame(frame)
            if not self._check_draining:
                self._phase_status("error", "Microphone recording ended. Check the selected input device.", state="error", active=False)
        except asyncio.CancelledError:
            raise
        except Exception:
            self._phase_status("error", "Local multilingual speech could not start. Check the installed speech models and input device.", state="error", active=False)
        finally:
            self._closing = True
            self._starting = self._capture_active = False
            self._ready.set()
            await self._end_capture_diagnostics()
            if self._check_draining and self._pending:
                try:
                    await asyncio.wait_for(self._queue.join(), 31)
                except asyncio.TimeoutError:
                    pass
            self._discard_pending()
            if self._worker:
                self._worker.cancel()
                await asyncio.gather(self._worker, return_exceptions=True)
                self._worker = None
            self._clear_audio()
            self._active_decoders = ()
            self._endpoint = self._vad = self._wake_decoder = None
            self.model = None
            await self._stop_process()

    async def _stop_capture(self):
        async with self._stop_lock:
            self._discard_pending()
            self.wake.clear()
            self._capture_active = False
            self._ready.set()
            task = self.task
            if task:
                if not task.done() and not task.cancelling() and not self._closing:
                    task.cancel()
                # A simultaneous Stop/close must not send a second cancellation
                # into the recorder/decoder's owned-process cleanup.
                await asyncio.shield(asyncio.gather(task, return_exceptions=True))
                if self.task is task:
                    self.task = None
            await self._end_capture_diagnostics()
            await self._stop_process()
            self._clear_audio()
            self._phase_status("off", "Microphone is off.", state="off", active=False, force=True)
