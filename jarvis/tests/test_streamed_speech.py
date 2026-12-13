"""Owned streaming producer checks; the configured model case uses real CPU TTS."""
import asyncio
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
from local_speech import GOR_RATE, LocalSpeechError, stream_piper_chunks


class Sink:
    def __init__(self):
        self.first = asyncio.Event()
        self.data = bytearray()
        self.finished = False
        self.stopped = False
    async def feed_wait(self, data, rate=0):
        if rate != GOR_RATE:
            raise AssertionError("The voice sample rate changed")
        self.data.extend(data)
        self.first.set()
    async def finish(self): self.finished = True
    async def stop(self): self.stopped = True


class StreamedSpeechTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.program = self.root/"piper fixture"
        self.model, self.config = self.root/"voice.onnx", self.root/"voice.json"
        self.model.write_bytes(b"synthetic, not ONNX")
        self.config.write_text(json.dumps(dict(audio=dict(sample_rate=GOR_RATE))))
        self.input = self.root/"input.txt"
        self.starts = self.root/"starts.txt"
        child_code = ("import pathlib,time;pathlib.Path(" + repr(str(self.root/"child-started"))
                      + ").touch();time.sleep(.4);pathlib.Path(" + repr(str(self.root/"orphan")) + ").touch()")
        self.program.write_text("#!"+sys.executable+"\n"
            "import os,pathlib,subprocess,sys,time\n"
            "with open("+repr(str(self.starts))+",'a') as f:f.write(str(os.getpid())+'\\n')\n"
            "for line in sys.stdin:\n"
            " with open("+repr(str(self.input))+",'a') as f:f.write(line)\n"
            " if '[hold]' in line:\n"
            "  subprocess.Popen([sys.executable,'-c',"+repr(child_code)+"])\n"
            "  time.sleep(30)\n"
            " sys.stdout.buffer.write(b'\\1\\0'*100);sys.stdout.buffer.flush()\n")
        self.program.chmod(0o700)
        self.environment = patch.dict(os.environ, dict(DEV_ISLAND_PIPER_COMMAND=str(self.program),
            DEV_ISLAND_PIPER_RU_MODEL=str(self.model), DEV_ISLAND_PIPER_RU_CONFIG=str(self.config)))
        self.environment.start();self.addCleanup(self.environment.stop)
        self.sink, self.children = Sink(), []
    async def until(self, predicate):
        async def wait():
            while not predicate():await asyncio.sleep(.005)
        await asyncio.wait_for(wait(), 3)
    async def test_one_engine_plays_before_producer_finishes_and_drains_both_fragments(self):
        release = asyncio.Event()
        async def chunks():
            yield "Первая фраза."
            await release.wait()
            yield "Вторая фраза."
        task = asyncio.create_task(stream_piper_chunks(chunks(), self.sink, self.children.append, engine="piper-denis"))
        try:
            await asyncio.wait_for(self.sink.first.wait(), 3)
            self.assertFalse(task.done())
            self.assertFalse(release.is_set())
            self.assertEqual(self.input.read_text(), "Первая фраза.\n")
            release.set();await asyncio.wait_for(task, 3)
            self.assertEqual(self.input.read_text(), "Первая фраза.\nВторая фраза.\n")
            self.assertEqual(len(self.starts.read_text().splitlines()), 1)
            self.assertEqual(len(self.sink.data), 400)
            self.assertTrue(self.sink.finished and self.sink.stopped)
            self.assertIsNone(self.children[-1])
        finally:
            if not task.done():task.cancel()
            await asyncio.gather(task, return_exceptions=True)
    async def test_audio_budget_failure_reaps_the_owned_process(self):
        async def chunks(): yield "Too much audio."
        with self.assertRaises(LocalSpeechError):
            await stream_piper_chunks(chunks(), self.sink, self.children.append,
                                      engine="piper-denis", audio_budget=4)
        self.assertFalse(self.sink.finished)
        self.assertTrue(self.sink.stopped)
        self.assertIsNone(self.children[-1])
        self.assertIsNotNone(self.children[0].returncode)
    async def test_cancel_during_input_wait_reaps_owned_descendants(self):
        async def chunks():
            yield "[hold]"
            await asyncio.sleep(30)
        task = asyncio.create_task(stream_piper_chunks(chunks(), self.sink, self.children.append, engine="piper-denis"))
        await self.until((self.root/"child-started").exists)
        task.cancel()
        with self.assertRaises(asyncio.CancelledError):await task
        await asyncio.sleep(.5)
        self.assertFalse((self.root/"orphan").exists())
        self.assertIsNone(self.children[-1])
        self.assertIsNotNone(self.children[0].returncode)


class ActualStreamedSpeechTests(unittest.IsolatedAsyncioTestCase):
    async def test_packaged_den_is_plays_before_second_fragment_is_available(self):
        names=("JARVIS_TEST_PIPER_COMMAND", "JARVIS_TEST_PIPER_RU_MODEL", "JARVIS_TEST_PIPER_RU_CONFIG")
        values={name:os.environ.get(name,"") for name in names}
        if not any(values.values()):self.skipTest("Packaged Piper fixtures are not configured.")
        self.assertTrue(all(values.values()), "Configured streaming tests require all Piper fixtures")
        sink, release = Sink(), asyncio.Event()
        async def chunks():
            yield "Добрый вечер."
            await release.wait()
            yield "Я вас слушаю."
        environment=dict(DEV_ISLAND_PIPER_COMMAND=values[names[0]],
                         DEV_ISLAND_PIPER_RU_MODEL=values[names[1]],
                         DEV_ISLAND_PIPER_RU_CONFIG=values[names[2]])
        with patch.dict(os.environ, environment):
            task=asyncio.create_task(stream_piper_chunks(chunks(),sink,lambda _child:None,engine="piper-denis"))
            try:
                await asyncio.wait_for(sink.first.wait(), 30)
                self.assertFalse(task.done())
                first=len(sink.data)
                release.set();await asyncio.wait_for(task, 30)
                self.assertGreater(len(sink.data), first)
                self.assertTrue(sink.finished and sink.stopped)
                self.assertGreater(len(sink.data), GOR_RATE)
                self.assertNotIn("onnxruntime", sys.modules)
            finally:
                if not task.done():task.cancel()
                await asyncio.gather(task,return_exceptions=True)


if __name__=="__main__":unittest.main()
