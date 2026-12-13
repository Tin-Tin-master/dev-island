"""Isolated real-engine probe; synthetic PCM only, no device or network."""
import asyncio
import json
import os
from pathlib import Path
import sys
import time

# Executing this fixture helper as a file sets sys.path[0] to tests/, including
# in the Nix sandbox. Resolve production imports independently of caller CWD.
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from multilingual_voice import WhisperMicrophone
from speech_endpoint import FRAME_BYTES, SpeechEndpoint, SileroVad
from whisper_decode import WhisperDecoder


async def main():
    pcm = (Path(__file__).with_name("fixtures") / "mixed-ru-en-firefox.pcm").read_bytes()
    decoder = WhisperDecoder(command=os.environ["JARVIS_TEST_WHISPER_COMMAND"],
                             model=os.environ["JARVIS_TEST_WHISPER_MODEL"], language="ru")
    events, prompts = [], []
    microphone = WhisperMicrophone(
        {"language": "ru", "voskModelPath": os.environ["JARVIS_TEST_VOSK_RU_MODEL"]},
        lambda kind, **fields: events.append((kind, fields)),
        lambda *args: prompts.append(args), decoder=decoder)
    microphone._endpoint = SpeechEndpoint(800)
    microphone._vad = SileroVad(os.environ["JARVIS_TEST_VAD_MODEL"])
    microphone._wake_decoder = await microphone._new_wake_decoder()
    microphone._capture_active = True
    microphone._worker = asyncio.create_task(microphone._decode_loop())
    microphone.arm_utterance(20)
    started = time.monotonic()
    try:
        # Fast PCM feeding verifies stateful production integration. The paced
        # full-worker probe separately measures response latency.
        for offset in range(0, len(pcm), FRAME_BYTES):
            frame = pcm[offset:offset + FRAME_BYTES].ljust(FRAME_BYTES, b"\0")
            microphone._feed_frame(frame, started + offset / 32000)
        if not microphone.utterance_in_progress:
            raise AssertionError("Actual VAD did not enqueue the mixed utterance")
        await asyncio.wait_for(microphone._queue.join(), 40)
        print(json.dumps({"prompts": prompts,
                          "wakeCount": sum(kind == "wake" for kind, _ in events),
                          "endCount": sum(kind == "timing" and data["stage"] == "end_detected" for kind, data in events),
                          "recorderOpened": microphone.process is not None,
                          "timingStages": [data["stage"] for kind, data in events if kind == "timing"]},
                         ensure_ascii=False))
    finally:
        microphone._discard_pending()
        microphone._worker.cancel()
        await asyncio.gather(microphone._worker, return_exceptions=True)
        microphone.model = None


if __name__ == "__main__":
    asyncio.run(main())
