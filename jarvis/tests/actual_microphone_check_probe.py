"""Real local models, synthetic PCM, and an action-free microphone check."""
import asyncio
import json
import os
from pathlib import Path
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from multilingual_voice import WhisperMicrophone
from whisper_decode import WhisperDecoder


async def main():
    os.environ["DEV_ISLAND_VAD_MODEL"] = os.environ["JARVIS_TEST_VAD_MODEL"]
    fixture = Path(__file__).with_name("fixtures") / "mixed-ru-en-firefox.pcm"
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        release, recorder = root / "release", root / "recorder.py"
        recorder.write_text("import pathlib,sys,time\n"
            "while not pathlib.Path(sys.argv[2]).exists(): time.sleep(.002)\n"
            "sys.stdout.buffer.write(pathlib.Path(sys.argv[1]).read_bytes());sys.stdout.buffer.flush()\n"
            "time.sleep(30)\n")
        events, submitted, clones = [], [], []
        finished = asyncio.Event()
        class FixtureMicrophone(WhisperMicrophone):
            def _recorder_args(self):
                return [sys.executable, str(recorder), str(fixture), str(release)]
            def _new_check_microphone(self, emit, submit):
                clone = FixtureMicrophone(self.config, emit, submit, self.ignore,
                                          decoder=self.decoder, vad_factory=self._vad_factory,
                                          wake_factory=self._wake_factory)
                clones.append(clone)
                return clone
        def emit(event, **fields):
            events.append((event, fields))
            if event == "microphone_check" and fields["state"] == "listening":
                release.touch()
            if event == "microphone_check" and fields["state"] in ("finished", "error"):
                finished.set()
        decoder = WhisperDecoder(command=os.environ["JARVIS_TEST_WHISPER_COMMAND"],
                                 model=os.environ["JARVIS_TEST_WHISPER_MODEL"], language="ru")
        microphone = FixtureMicrophone(
            {"language": "ru", "voskModelPath": os.environ["JARVIS_TEST_VOSK_RU_MODEL"], "microphoneEnabled": False},
            emit, lambda *args: submitted.append(args), decoder=decoder)
        try:
            await microphone.start_check(8, resume_listener=False)
            task = microphone._check_task
            await asyncio.wait_for(finished.wait(), 40)
            await task
            result = next(fields for event, fields in reversed(events)
                          if event == "microphone_check" and fields["state"] in ("finished", "error"))
            print(json.dumps({"result": result, "submissions": submitted,
                              "originalRecorderOpened": microphone.process is not None,
                              "checkRecordersStopped": all(clone.process is None and clone.task is None for clone in clones),
                              "preferenceEnabled": microphone.config["microphoneEnabled"],
                              "levelEvents": sum(event == "microphone_level" for event, _ in events),
                              "codexImported": "codex_bridge" in sys.modules}, ensure_ascii=False))
        finally:
            await microphone.stop()


if __name__ == "__main__":
    asyncio.run(main())
