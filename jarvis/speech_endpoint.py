"""Small streaming speech endpoint; inference dependencies stay lazy and local."""
from collections import deque
from dataclasses import dataclass
import math
from pathlib import Path

SAMPLE_RATE = 16000
FRAME_SAMPLES = 512
FRAME_BYTES = FRAME_SAMPLES * 2
FRAME_SECONDS = FRAME_SAMPLES / SAMPLE_RATE


@dataclass(frozen=True)
class SpeechSegment:
    pcm: bytes
    started_at: float
    ended_at: float
    voiced_ms: int
    reason: str


class SpeechEndpoint:
    """Hysteresis, bounded pre-roll and a real silence endpoint over VAD scores."""
    def __init__(self, pause_ms=800, *, minimum_voice_ms=160, maximum_seconds=20,
                 pre_roll_ms=200, onset_threshold=.6, offset_threshold=.35):
        if type(pause_ms) not in (int, float) or not math.isfinite(pause_ms) or not 500 <= pause_ms <= 2000:
            raise ValueError("The speech pause must be between 500 and 2000 milliseconds.")
        self.pause_frames = math.ceil(pause_ms / (FRAME_SECONDS * 1000))
        self.minimum_frames = math.ceil(minimum_voice_ms / (FRAME_SECONDS * 1000))
        self.maximum_frames = max(1, int(maximum_seconds / FRAME_SECONDS))
        self.pre_frames = max(1, math.ceil(pre_roll_ms / (FRAME_SECONDS * 1000)))
        self.onset_threshold, self.offset_threshold = onset_threshold, offset_threshold
        self.reset()

    def reset(self):
        self._pre = deque(maxlen=self.pre_frames)
        self._frames = []
        self.started_at = None
        self._voiced = self._silence = 0

    @property
    def active(self):
        return self.started_at is not None

    @property
    def buffered_bytes(self):
        return sum(map(len, self._frames)) + sum(map(len, self._pre))

    def feed(self, frame, probability, now):
        if len(frame) != FRAME_BYTES:
            raise ValueError("The speech endpoint requires one 512-sample PCM frame.")
        probability = float(probability)
        if not math.isfinite(probability):
            raise ValueError("The speech detector returned an invalid probability.")
        if not self.active:
            if probability < self.onset_threshold:
                self._pre.append(frame)
                return None
            self.started_at = float(now)
            self._frames = list(self._pre)
            self._pre.clear()
        self._frames.append(frame)
        if probability >= self.offset_threshold:
            self._voiced += 1
            self._silence = 0
        else:
            self._silence += 1
        reason = ("maximum" if len(self._frames) >= self.maximum_frames else
                  "silence" if self._silence >= self.pause_frames else None)
        if reason is None:
            return None
        result = None
        if self._voiced >= self.minimum_frames:
            # Keep a short acoustic tail, not all endpoint-waiting silence.
            tail = min(self._silence, max(0, self._silence - self.pre_frames))
            frames = self._frames[:-tail] if tail else self._frames
            result = SpeechSegment(b"".join(frames), self.started_at, float(now),
                                   round(self._voiced * FRAME_SECONDS * 1000), reason)
        self.reset()
        return result


class SileroVad:
    """Silero v5/v6 16k streaming ONNX, one CPU thread, no Torch or network."""
    def __init__(self, path):
        # Neither package is imported by idle text/Telegram transcription paths.
        import numpy as np
        import onnxruntime as ort
        model = Path(path).expanduser()
        if not model.is_file():
            raise ValueError("The installed speech detector is unavailable.")
        options = ort.SessionOptions()
        options.intra_op_num_threads = 1
        options.inter_op_num_threads = 1
        options.execution_mode = ort.ExecutionMode.ORT_SEQUENTIAL
        options.enable_cpu_mem_arena = False
        options.enable_mem_pattern = False
        options.add_session_config_entry("session.intra_op.allow_spinning", "0")
        options.log_severity_level = 3
        self._np = np
        self._session = ort.InferenceSession(str(model), options, providers=["CPUExecutionProvider"])
        names = {item.name for item in self._session.get_inputs()}
        if names != {"input", "state", "sr"}:
            raise ValueError("The installed speech detector has an unsupported interface.")
        self.reset()

    def reset(self):
        self._state = self._np.zeros((2, 1, 128), dtype=self._np.float32)
        self._context = self._np.zeros((1, 64), dtype=self._np.float32)

    def probability(self, frame):
        if len(frame) != FRAME_BYTES:
            raise ValueError("The speech detector requires one 512-sample PCM frame.")
        np = self._np
        samples = np.frombuffer(frame, dtype="<i2").astype(np.float32).reshape(1, -1) / 32768.0
        audio = np.concatenate((self._context, samples), axis=1)
        probability, state = self._session.run(None, {"input": audio, "state": self._state,
                                                     "sr": np.array(SAMPLE_RATE, dtype=np.int64)})
        self._state = state
        self._context = audio[:, -64:]
        return float(probability.reshape(-1)[0])
