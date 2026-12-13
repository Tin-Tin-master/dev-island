"""Offline integration: real Live transport, fake WebSocket, no cloud or device."""
import asyncio
import base64
import json
import os
from pathlib import Path
import shlex
import sys
import tempfile
import time
import unittest
from unittest.mock import AsyncMock, patch

from gemini_live import GeminiLive
from island_service import JarvisService, read_config, ConfigurationError
from voice import PCMPlayback, LiveMicrophone


class FakeSocket:
    def __init__(self):
        self.incoming = asyncio.Queue()
        self.sent = []
        self.closed = False
        self.completed_at = None
        self.work = []

    async def send_json(self, value):
        self.sent.append(value)
        if "setup" in value:
            await self.incoming.put({"setupComplete": {}})
        if "clientContent" in value or "text" in value.get("realtimeInput", {}):
            text = value.get("realtimeInput", {}).get("text") or value["clientContent"]["turns"][0]["parts"][0]["text"]
            if text == "local action":
                await self.incoming.put({"toolCall": {"functionCalls": [{"id": "task-1", "name": "run_local_task", "args": {"task": "offline fixture task"}}]}})
            else:
                await self.answer()
        if "toolResponse" in value:
            await self.answer()

    async def answer(self):
        await self.incoming.put({"serverContent": {
            "modelTurn": {"parts": [{"thought": True, "text": "PRIVATE_REASONING"}, {"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": base64.b64encode(b"\x01\x00" * 800).decode()}}]},
            "outputTranscription": {"text": "Բարեւ", "finished": True}}})
        async def finish():
            await asyncio.sleep(.04)
            self.completed_at = time.monotonic()
            await self.incoming.put({"serverContent": {"turnComplete": True}})
        self.work.append(asyncio.create_task(finish()))

    async def receive(self):
        value = await self.incoming.get()
        return json.dumps(value)

    async def close(self):
        self.closed = True
        for task in self.work:
            task.cancel()
        await asyncio.gather(*self.work, return_exceptions=True)


class FakeMicrophone:
    def __init__(self):
        self.starts, self.stops, self.resets = [], 0, 0
    async def start(self, wake_enabled=True):
        self.starts.append(wake_enabled)
    async def stop(self):
        self.stops += 1
    def reset_wake(self):
        self.resets += 1


class FakePlayback:
    def __init__(self, speaking, first):
        self.speaking, self.first = speaking, first
        self.fed, self.first_at, self.stops = [], None, 0
    async def feed(self, data, rate=24000):
        self.fed.append((data, rate))
        if self.first_at is None:
            self.first_at = time.monotonic()
            self.speaking(True)
            self.first()
    async def finish(self):
        self.speaking(False)
    async def stop(self):
        self.stops += 1
        self.speaking(False)


class GeminiServiceTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.addCleanup(self.tmp.cleanup)
        self.root = Path(self.tmp.name)
        self.project = self.root / "project"
        self.project.mkdir()
        self.events, self.sockets, self.created = [], [], []
        self.config = {"stateDirectory": str(self.root / "state"), "project": str(self.project),
                       "command": shlex.join([sys.executable, str(Path(__file__).with_name("fake_codex.py"))]),
                       "telegramEnabled": False, "microphoneEnabled": False, "speechEnabled": True,
                       "voiceProvider": "gemini-live", "geminiModel": "gemini-3.8-live"}
        async def connector(url, **kwargs):
            ws = FakeSocket()
            self.sockets.append(ws)
            return ws
        def factory(key, **kwargs):
            self.created.append(kwargs)
            return GeminiLive(key, connector=connector, **kwargs)
        self.service = JarvisService(self.config, self.events.append, live_factory=factory, playback_factory=FakePlayback)
        self.service.env = {"GEMINI_API_KEY": "offline-fixture-key-123456"}
        self.service.microphone = FakeMicrophone()
        self.assertTrue(await self.service.start())

    async def asyncTearDown(self):
        await self.service.close()

    async def until(self, predicate, timeout=3):
        async def wait():
            while not predicate():
                await asyncio.sleep(.005)
        await asyncio.wait_for(wait(), timeout)

    async def test_opt_in_no_connection_until_typed_or_voice_request(self):
        self.assertEqual(self.sockets, [])
        self.assertEqual(self.service.microphone.starts, [])
        await self.service.action({"action": "text", "text": "hello", "id": "typed-1"})
        await self.until(lambda: any(e.get("role") == "assistant" for e in self.events))
        self.assertFalse((self.project / "capture.json").exists(), "Ordinary chat must not invoke Codex")
        self.assertEqual(self.service.microphone.starts, [])
        self.assertNotIn("PRIVATE_REASONING", json.dumps(self.events))
        self.assertTrue(any(e.get("text") == "Բարեւ" for e in self.events))
        self.assertTrue(all(not e["active"] for e in self.events if e.get("channel") == "voice"))

    async def test_real_transport_audio_chunk_contract_and_first_playback(self):
        await self.service.action({"action": "voice_start"})
        await self.until(lambda: self.service.live.client is not None and not self.service.live.connecting)
        await self.service.live.audio(b"\x01\x00" * 9000)
        await self.until(lambda: sum(len(base64.b64decode(x["realtimeInput"]["audio"]["data"])) for x in self.sockets[0].sent if "audio" in x.get("realtimeInput", {})) == 18000)
        chunks = [base64.b64decode(x["realtimeInput"]["audio"]["data"]) for x in self.sockets[0].sent if "audio" in x.get("realtimeInput", {})]
        self.assertTrue(chunks)
        self.assertTrue(all(len(x) <= 1600 for x in chunks))
        started = time.monotonic()
        await self.sockets[0].answer()
        await self.until(lambda: self.sockets[0].completed_at is not None)
        self.assertLess(self.service.live.playback.first_at, self.sockets[0].completed_at)
        self.assertFalse((self.project / "capture.json").exists())
        print("SYNTHETIC_STREAM first_pcm_ms=%.2f full_turn_ms=%.2f codex_launches=0" % (
            (self.service.live.playback.first_at - started) * 1000,
            (self.sockets[0].completed_at - started) * 1000))
        self.assertEqual(self.service.microphone.starts, [False])
        self.assertTrue(any(e.get("channel") == "voice" and e.get("latencyMs") is not None for e in self.events))

    async def test_explicit_computer_tool_uses_existing_bridge_only_once(self):
        await self.service.action({"action": "text", "text": "local action", "id": "task"})
        await self.until(lambda: any("toolResponse" in x for x in self.sockets[0].sent) if self.sockets else False)
        capture = json.loads((self.project / "capture.json").read_text())
        self.assertEqual(capture["prompt"], "offline fixture task")
        self.assertFalse(capture["has_provider_key"])
        self.assertEqual(len([x for x in self.sockets[0].sent if "toolResponse" in x]), 1)

    async def test_missing_key_and_paid_model_never_open_transport(self):
        self.service.env = {}
        with patch.dict(os.environ, {}, clear=True):
            await self.service.action({"action": "voice_start"})
            await self.until(lambda: any(e.get("state") == "missing-key" for e in self.events))
        self.assertEqual(self.sockets, [])
        self.service.env = {"GEMINI_API_KEY": "offline-fixture-key-123456"}
        self.config["geminiModel"] = "some-paid-model"
        self.assertFalse(await self.service.live.open())
        self.assertEqual(self.sockets, [])

    async def test_cancel_reset_and_unknown_tool_cancellation_do_not_kill_unrelated_work(self):
        await self.service.live.open(microphone=True)
        self.service.bridge.cancel = AsyncMock(return_value=False)
        await self.sockets[0].incoming.put({"toolCallCancellation": {"ids": ["not-our-task"]}})
        await asyncio.sleep(.03)
        self.service.bridge.cancel.assert_not_awaited()
        await self.service.action({"action": "reset"})
        self.assertIsNone(self.service.live.client)
        self.assertTrue(self.sockets[0].closed)
        self.assertTrue(any(e["event"] == "cleared" for e in self.events))

    async def test_idle_returns_to_local_wake_and_muting_still_retains_transcript(self):
        self.config["speechEnabled"] = False
        self.service.wake_enabled = True
        self.service.live.idle_seconds = .05
        await self.service.action({"action": "text", "text": "hello", "id": "mute"})
        await self.until(lambda: any(e.get("role") == "assistant" for e in self.events))
        self.assertEqual(self.service.live.playback.fed, [])
        await self.until(lambda: self.service.live.client is None)
        self.assertEqual(self.service.microphone.stops, 0)
        self.assertTrue(self.service.wake_enabled)

    async def test_telegram_transcription_uses_real_transport_with_tools_disabled(self):
        fake_ffmpeg = self.root / "ffmpeg"
        fake_ffmpeg.write_text("#!" + sys.executable + "\nimport sys\nsys.stdout.buffer.write(b'\\x01\\x00'*4000)\n")
        fake_ffmpeg.chmod(0o700)
        original_factory = self.service.live.factory
        def factory(key, **kwargs):
            client = original_factory(key, **kwargs)
            original_send = client.send_audio
            sent = 0
            async def send(data):
                nonlocal sent
                await original_send(data)
                sent += 1
                if sent in (1, 3):
                    text = "առաջին հատված " if sent == 1 else "երկրորդ հատված"
                    await self.sockets[-1].incoming.put({"serverContent": {"inputTranscription": {"text": text, "finished": True}}})
                    await asyncio.sleep(.005)  # A pause must not end this recording.
            client.send_audio = send
            original_end = client.end_audio
            async def end():
                await original_end()
                await self.sockets[-1].incoming.put({"serverContent": {"turnComplete": True}})
                await asyncio.sleep(.03)  # Final server reply arrives before send drain returns.
            client.end_audio = end
            return client
        self.service.live.factory = factory
        with patch("island_service.shutil.which", return_value=str(fake_ffmpeg)):
            result = await self.service.transcribe_telegram_file(self.root / "owner.ogg")
        self.assertEqual(result, "առաջին հատված երկրորդ հատված")
        self.assertTrue(self.created[-1]["transcription_only"])
        self.assertFalse(self.created[-1]["tools_enabled"])
        self.assertNotIn("tools", self.sockets[-1].sent[0]["setup"])
        self.assertTrue(self.sockets[-1].sent[0]["setup"]["realtimeInputConfig"]["automaticActivityDetection"]["disabled"])
        markers = [x["realtimeInput"] for x in self.sockets[-1].sent if "realtimeInput" in x]
        self.assertEqual(markers[0], {"activityStart": {}})
        self.assertEqual(markers[-1], {"activityEnd": {}})
        self.assertEqual(sum("activityStart" in x for x in markers), 1)
        self.assertFalse((self.project / "capture.json").exists())

    async def test_failed_telegram_decoder_is_reported_without_waiting_for_idle_cloud(self):
        decoder = self.root / "ffmpeg"
        decoder.write_text("#!" + sys.executable + "\nimport sys\nsys.exit(3)\n")
        decoder.chmod(0o700)
        with patch("island_service.shutil.which", return_value=str(decoder)):
            with self.assertRaisesRegex(ValueError, "could not be decoded"):
                await asyncio.wait_for(self.service.transcribe_telegram_file(self.root / "bad.ogg"), 1)
        self.assertTrue(self.sockets[-1].closed)

    async def test_concurrent_typed_requests_reserve_the_turn_before_connecting(self):
        gate = asyncio.Event()
        async def connector(*args, **kwargs):
            await gate.wait()
            ws = FakeSocket()
            self.sockets.append(ws)
            return ws
        self.service.live.factory = lambda key, **kwargs: GeminiLive(key, connector=connector, **kwargs)
        first = asyncio.create_task(self.service.live.text("first", "one"))
        await self.until(lambda: self.service.live.connecting)
        await self.service.live.text("second", "two")
        gate.set()
        await first
        texts = [x["realtimeInput"]["text"] for x in self.sockets[0].sent if "text" in x.get("realtimeInput", {})]
        self.assertEqual(texts, ["first"])
        self.assertEqual(self.service.live.request_id, "one")

    async def test_wake_reuses_existing_text_connection_and_retains_preroll(self):
        await self.service.live.open()
        original = self.service.live.client
        self.service.wake_enabled = True
        self.service.live.wake(b"\x01\x00" * 4000)
        await self.until(lambda: bool(self.service.microphone.starts))
        self.assertIs(self.service.live.client, original)
        self.assertEqual(len(self.sockets), 1)
        await self.until(lambda: any("audio" in x.get("realtimeInput", {}) for x in self.sockets[0].sent))
        await self.service.live.close()
        self.assertTrue(self.sockets[0].closed)

    async def test_in_progress_does_not_complete_and_new_sessions_drop_partial_fragments(self):
        await self.service.live.open()
        self.service.live.pending = True
        await self.sockets[0].incoming.put({"serverContent": {"outputTranscription": {"text": "stale "}, "turnComplete": True, "interactionStatus": "IN_PROGRESS"}})
        await self.until(lambda: bool(self.service.live.fragments["assistant"]))
        self.assertTrue(self.service.live.pending)
        self.assertFalse(any(e.get("role") == "assistant" for e in self.events))
        await self.service.live.close()
        await self.service.live.open(microphone=True)
        await self.sockets[-1].incoming.put({"serverContent": {"outputTranscription": {"text": "fresh"}, "turnComplete": True}})
        await self.until(lambda: any(e.get("role") == "assistant" for e in self.events))
        self.assertEqual([e["text"] for e in self.events if e.get("role") == "assistant"], ["fresh"])

    async def test_cloud_close_leaves_authorized_background_task_running_until_explicit_cancel(self):
        gate, started = asyncio.Event(), asyncio.Event()
        async def local_work(*args):
            started.set()
            await gate.wait()
            return "background task completed"
        self.service.core.run = AsyncMock(side_effect=local_work)
        await self.service.live.open()
        await self.sockets[0].incoming.put({"toolCall": {"functionCalls": [{"id": "background", "name": "run_local_task", "args": {"task": "authorized fixture task"}}]}})
        await asyncio.wait_for(started.wait(), 1)
        await self.service.live.close("stopped", "Idle cloud close")
        self.assertTrue(self.service.live.tools)
        self.assertTrue(all(not task.done() for task in self.service.live.tools.values()))
        gate.set()
        await self.until(lambda: not self.service.live.tools)
        self.assertTrue(any(e.get("text") == "background task completed" for e in self.events))

    async def test_tool_ids_are_scoped_to_the_owning_live_session(self):
        gate, started = asyncio.Event(), asyncio.Event()
        async def work(*args):
            started.set()
            await gate.wait()
            return "old task finished"
        self.service.core.run = AsyncMock(side_effect=work)
        await self.service.live.open()
        event = {"toolCall": {"functionCalls": [{"id": "same-id", "name": "run_local_task", "args": {"task": "owned task"}}]}}
        await self.sockets[0].incoming.put(event)
        await asyncio.wait_for(started.wait(), 1)
        await self.service.live.close()
        await self.service.live.open()
        await self.sockets[-1].incoming.put(event)
        await self.until(lambda: len(self.service.live.tools) == 2)
        await self.sockets[-1].incoming.put({"toolCallCancellation": {"ids": ["same-id"]}})
        await self.until(lambda: len(self.service.live.tools) == 1)
        self.assertFalse(next(iter(self.service.live.tools.values())).done())
        gate.set()
        await self.until(lambda: not self.service.live.tools)

    async def test_interim_input_is_not_committed_and_playback_error_keeps_stop_visible(self):
        await self.service.live.open(microphone=True)
        self.service.live.playback.feed = AsyncMock(side_effect=ValueError("no player"))
        await self.sockets[-1].incoming.put({"serverContent": {
            "interimInputTranscription": {"text": "par"},
            "inputTranscription": {"text": "ամբողջ խոսքը", "finished": True},
            "modelTurn": {"parts": [{"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": "AQA="}}]},
            "turnComplete": True}})
        await self.until(lambda: any(e.get("role") == "user" for e in self.events))
        self.assertEqual([e["text"] for e in self.events if e.get("role") == "user"], ["ամբողջ խոսքը"])
        self.assertTrue(any(e.get("state") == "error" and e.get("active") is True for e in self.events))

    async def test_committed_voice_turn_blocks_typed_context_replacement_until_complete(self):
        await self.service.live.open(microphone=True)
        await self.sockets[-1].incoming.put({"serverContent": {
            "inputTranscription": {"text": "spoken request", "finished": True},
            "outputTranscription": {"text": "first "}}})
        await self.until(lambda: bool(self.service.live.fragments["assistant"]))
        self.assertTrue(self.service.live.pending)
        self.assertTrue(any(e.get("event") == "busy" and e["value"] for e in self.events))
        await self.service.live.text("typed replacement", "new-request")
        self.assertTrue(any(e.get("event") == "error" and e.get("id") == "new-request" for e in self.events))
        self.assertFalse(any("text" in x.get("realtimeInput", {}) for x in self.sockets[-1].sent))
        await self.sockets[-1].incoming.put({"serverContent": {
            "outputTranscription": {"text": "reply"}, "turnComplete": True}})
        await self.until(lambda: any(e.get("role") == "assistant" for e in self.events))
        messages = [e for e in self.events if e.get("event") == "message"]
        self.assertEqual([(e["role"], e["text"], e["source"]) for e in messages], [
            ("user", "spoken request", "microphone"), ("assistant", "first reply", "microphone")])

    async def test_direct_live_capture_forwards_pcm_without_loading_an_english_decoder(self):
        recorder = self.root / "pw-record"
        pcm = b"\x05\x00" * 6000
        recorder.write_text("#!" + sys.executable + "\nimport sys,time\nsys.stdout.buffer.write(" + repr(pcm) + ");sys.stdout.buffer.flush()\ntime.sleep(30)\n")
        recorder.chmod(0o700)
        self.service.microphone = LiveMicrophone(self.config, self.service.emit, self.service.submit, lambda: False,
            cloud_active=self.service.live.capturing, on_audio=self.service.live.audio, on_wake=self.service.live.wake)
        self.service.microphone._get_model = AsyncMock(side_effect=AssertionError("Direct voice must not need Vosk dictation"))
        with patch("voice.shutil.which", side_effect=lambda name: str(recorder) if name == "pw-record" else None):
            await self.service.live.open(microphone=True)
            await self.until(lambda: sum(len(base64.b64decode(x["realtimeInput"]["audio"]["data"])) for x in self.sockets[0].sent if "audio" in x.get("realtimeInput", {})) == len(pcm))
        self.service.microphone._get_model.assert_not_awaited()
        captured = b"".join(base64.b64decode(x["realtimeInput"]["audio"]["data"]) for x in self.sockets[0].sent if "audio" in x.get("realtimeInput", {}))
        self.assertEqual(captured, pcm)
        await self.service.live.close()


class PlaybackTests(unittest.IsolatedAsyncioTestCase):
    async def test_normal_finish_preserves_delayed_eof_tail_but_cancel_is_prompt(self):
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            player = root / "pw-play"
            marker = root / "played"
            player.write_text("#!" + sys.executable + "\nimport pathlib,sys,time\ndata=sys.stdin.buffer.read()\ntime.sleep(.08)\npathlib.Path(" + repr(str(marker)) + ").write_bytes(data)\n")
            player.chmod(0o700)
            states = []
            playback = PCMPlayback(states.append)
            data = b"\x01\x00" * 1200
            with patch("voice.shutil.which", side_effect=lambda name: str(player) if name == "pw-play" else None):
                await playback.feed(data)
                await playback.finish()
            self.assertEqual(marker.read_bytes(), data)
            self.assertFalse(states[-1])
            marker.unlink()
            playback = PCMPlayback(states.append)
            with patch("voice.shutil.which", side_effect=lambda name: str(player) if name == "pw-play" else None):
                await playback.feed(data)
                await asyncio.sleep(.02)
                before = time.monotonic()
                await playback.stop()
                self.assertLess(time.monotonic() - before, .5)
            self.assertFalse(marker.exists())


if __name__ == "__main__":
    unittest.main()
