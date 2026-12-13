"""Small PCM input meter and capture hints; no decoder, device access or recording.

``level`` is linear RMS relative to full-scale signed 16-bit PCM; ``peak`` is
absolute peak on the same 0..1 scale. Amplitude is diagnostic information only:
callers must supply actual recognition/VAD activity through ``speech``.
"""
from array import array
import math
import sys
import time


class MicrophoneDiagnostics:
    SAMPLE_RATE = 16000
    EMIT_INTERVAL = .25
    QUIET_RMS = .003
    SILENT_PEAK = 2 / 32768
    _CHUNK_BYTES = 16384
    _MAX_COUNT = (1 << 63) - 1

    def __init__(self, emit, device="default", clock=time.monotonic):
        self.emit = emit
        self.device = str(device or "default")[:256]
        self.clock = clock
        self.reset()

    @staticmethod
    def _valid_time(value):
        if type(value) not in (int, float) or not math.isfinite(value):
            raise ValueError("The microphone meter requires a finite monotonic time.")
        return float(value)

    def reset(self, now=None):
        """Clear only bounded statistics; no PCM is retained except an odd byte."""
        if now is not None:
            self._valid_time(now)
        # Mode switches can reset recognition repeatedly. Keep the emitter's
        # existing budget so those resets cannot bypass the global rate cap.
        self._last_emit = getattr(self, "_last_emit", None)
        self._partial_byte = None
        self._sample_count = self._speech_samples = 0
        self._last_level = self._last_peak = 0.0
        self._max_level = self._max_peak = 0.0
        self._window_squares = self._window_samples = 0
        self._window_peak = 0
        self._window_speech = False

    @property
    def last_level(self):
        """RMS of the latest complete PCM read, independent of cumulative peaks."""
        return self._last_level

    @property
    def last_peak(self):
        return self._last_peak

    def feed(self, pcm, *, speech=False, phase="waiting_wake", now=None):
        """Observe S16LE PCM and emit at most four meter updates per second.

        Odd pipe reads are joined using one retained byte. Large reads are
        traversed with bounded temporary arrays rather than copied in full.
        A missing/slow consumer never creates an internal event or audio queue.
        """
        now = self._valid_time(self.clock() if now is None else now)
        if not isinstance(pcm, (bytes, bytearray, memoryview)):
            raise ValueError("The microphone meter requires PCM bytes.")
        try:
            data = memoryview(pcm).cast("B")
        except (TypeError, ValueError) as error:
            raise ValueError("The microphone meter requires contiguous PCM bytes.") from error
        count = squares = peak = 0
        offset = 0
        if self._partial_byte is not None and len(data):
            sample = self._partial_byte | (data[0] << 8)
            if sample >= 32768:
                sample -= 65536
            count, squares, peak = 1, sample * sample, abs(sample)
            offset = 1
            self._partial_byte = None
        end = len(data)
        if (end - offset) % 2:
            self._partial_byte = int(data[end - 1])
            end -= 1
        for start in range(offset, end, self._CHUNK_BYTES):
            samples = array("h")
            samples.frombytes(data[start:min(start + self._CHUNK_BYTES, end)])
            if sys.byteorder != "little":
                samples.byteswap()
            count += len(samples)
            for sample in samples:
                squares += sample * sample
                peak = max(peak, abs(sample))
        if not count:
            return
        level = min(1.0, math.sqrt(squares / count) / 32768)
        normalized_peak = min(1.0, peak / 32768)
        self._last_level, self._last_peak = level, normalized_peak
        self._sample_count = min(self._MAX_COUNT, self._sample_count + count)
        if speech:
            self._speech_samples = min(self._MAX_COUNT, self._speech_samples + count)
        self._max_level = max(self._max_level, level)
        self._max_peak = max(self._max_peak, normalized_peak)
        self._window_squares += squares
        self._window_samples += count
        self._window_peak = max(self._window_peak, peak)
        self._window_speech |= bool(speech)
        if self._last_emit is None or now - self._last_emit >= self.EMIT_INTERVAL:
            self.emit("microphone_level",
                      level=min(1.0, math.sqrt(self._window_squares / self._window_samples) / 32768),
                      peak=min(1.0, self._window_peak / 32768),
                      speech=self._window_speech,
                      phase=str(phase)[:64], device=self.device)
            self._last_emit = now
            self._window_squares = self._window_samples = 0
            self._window_peak = 0
            self._window_speech = False

    def summary(self, wake_accepted=False, suppressed=False):
        """Return capture evidence, never infer speech or authorization from RMS."""
        if suppressed:
            reason = "suppressed"
        elif not self._sample_count:
            reason = "no_audio"
        elif self._max_peak <= self.SILENT_PEAK:
            reason = "no_sound"
        elif self._max_level < self.QUIET_RMS:
            reason = "too_quiet"
        elif not self._speech_samples:
            reason = "no_speech"
        elif not wake_accepted:
            reason = "no_accepted_wake"
        else:
            reason = "speech_detected"
        return {"reason": reason, "device": self.device,
                "sampleCount": self._sample_count,
                "audioMs": round(self._sample_count * 1000 / self.SAMPLE_RATE),
                "speechMs": round(self._speech_samples * 1000 / self.SAMPLE_RATE),
                "maxLevel": self._max_level, "maxPeak": self._max_peak}
