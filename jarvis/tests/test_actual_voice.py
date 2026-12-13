import asyncio
import importlib.util
import os
from pathlib import Path
import sys
import tempfile
import unittest
import wave
from unittest.mock import patch

from voice import Microphone
from local_speech import GOR_RATE, stream_piper


@unittest.skipUnless(os.environ.get("JARVIS_TEST_VOSK_MODEL"),
                     "An installed Vosk model/runtime is needed for the actual decoder test.")
class ActualVoiceTests(unittest.IsolatedAsyncioTestCase):
    async def test_actual_pcm_decoder_reaches_the_production_wake_adapter(self):
        """Synthetic speech through real Vosk; fake arecord, no microphone."""
        self.assertIsNotNone(importlib.util.find_spec("vosk"), "Configured voice tests require the packaged Vosk import")
        with tempfile.TemporaryDirectory() as root:
            root = Path(root)
            pcm = Path(__file__).with_name("fixtures") / "jarvis-en.pcm"
            recorder = root / "arecord"
            recorder.write_text("#!" + sys.executable + "\n"
                                "import pathlib,sys,time\n"
                                "sys.stdout.buffer.write(pathlib.Path(" + repr(str(pcm)) + ").read_bytes()+bytes(64000))\n"
                                "sys.stdout.buffer.flush()\n"
                                "time.sleep(10)\n")
            recorder.chmod(0o700)
            (root / "pw-record").symlink_to(recorder)
            events, prompts = [], []
            ready = asyncio.Event()
            def emit(event, **fields):
                events.append({"event": event, **fields})
                if event == "wake":
                    ready.set()
            microphone = Microphone({"voskModelPath": os.environ["JARVIS_TEST_VOSK_MODEL"], "wakeWord": "jarvis"},
                                    emit, lambda *args: prompts.append(args))
            with patch.dict(os.environ, {"PATH": str(root) + os.pathsep + os.environ.get("PATH", "")}):
                try:
                    await microphone.start()
                    await asyncio.wait_for(ready.wait(), 15)
                finally:
                    await microphone.stop()
            self.assertTrue(any(e["event"] == "wake" and e["word"] == "jarvis" for e in events))
            self.assertEqual(prompts, [])  # Name-only call must not invent a command.
            self.assertIsNone(microphone.process)


class ActualRussianVoiceTests(unittest.IsolatedAsyncioTestCase):
    async def test_packaged_russian_tts_reaches_actual_russian_transcription_without_a_microphone(self):
        """Real packaged Denis -> WAV -> ffmpeg -> Russian Vosk; no cloud/device."""
        names = ("JARVIS_TEST_VOSK_RU_MODEL", "JARVIS_TEST_PIPER_RU_MODEL", "JARVIS_TEST_PIPER_RU_CONFIG")
        values = {name: os.environ.get(name, "") for name in names}
        if not any(values.values()):
            self.skipTest("Set the packaged Russian Vosk and Piper fixtures to exercise real Russian speech.")
        self.assertTrue(all(values.values()), "Configured Russian speech tests need both complete models.")
        command = os.environ.get("JARVIS_TEST_PIPER_COMMAND", "")
        self.assertTrue(command, "Configured Russian speech tests require the real packaged Piper command.")
        self.assertIsNotNone(importlib.util.find_spec("vosk"))
        class Sink:
            data = bytearray()
            finished = False
            async def feed_wait(sink, data, rate=0):
                self.assertEqual(rate, GOR_RATE)
                self.assertEqual(len(data) % 2, 0)
                sink.data.extend(data)
                self.assertLessEqual(len(sink.data), GOR_RATE * 2 * 30)
            async def finish(sink): sink.finished = True
            async def stop(sink): pass
        sink = Sink()
        environment = {"DEV_ISLAND_PIPER_COMMAND": command,
                       "DEV_ISLAND_PIPER_RU_MODEL": values["JARVIS_TEST_PIPER_RU_MODEL"],
                       "DEV_ISLAND_PIPER_RU_CONFIG": values["JARVIS_TEST_PIPER_RU_CONFIG"],
                       "DEV_ISLAND_VOSK_RU_MODEL": values["JARVIS_TEST_VOSK_RU_MODEL"]}
        with tempfile.TemporaryDirectory() as directory, patch.dict(os.environ, environment):
            await asyncio.wait_for(stream_piper("Привет. Как дела? Добрый день.", sink, lambda _child: None,
                                                engine="piper-denis"), 45)
            self.assertTrue(sink.finished)
            self.assertGreater(len(sink.data), GOR_RATE)
            path = Path(directory) / "russian.wav"
            with wave.open(str(path), "wb") as output:
                output.setnchannels(1)
                output.setsampwidth(2)
                output.setframerate(GOR_RATE)
                output.writeframes(sink.data)
            microphone = Microphone({"language": "ru"}, lambda *_args, **_fields: None, lambda *_args: None)
            self.assertEqual(microphone.model_path(), values["JARVIS_TEST_VOSK_RU_MODEL"])
            transcript = await asyncio.wait_for(microphone.transcribe_file(path), 45)
            self.assertTrue(set(transcript.casefold().split()) & {"привет", "дела", "добрый", "день"},
                            "The real Russian decoder must recognize words from the synthesized Russian fixture.")
            self.assertIsNone(microphone.model)
            self.assertIsNone(microphone.process)
            self.assertIsNone(microphone.task)
        self.assertNotIn("onnxruntime", sys.modules)


if __name__ == "__main__":
    unittest.main()
