"""Local Gor adapter fixtures: real owned processes; no model, network or audio device."""
import asyncio
import json
import os
from pathlib import Path
import shlex
import sys
import tempfile
import unittest
from unittest.mock import AsyncMock, patch

from island_service import JarvisService, ConfigurationError, read_config
from local_speech import (GOR_RATE, MAX_SPEECH_CHARACTERS, MAX_SYNTHESIS_LINE,
                          SPEECH_TEST, RUSSIAN_SPEECH_TEST, piper_text, stream_piper)
from voice import PCMPlayback


class LocalSpeechTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.home = self.root / "home"
        self.home.mkdir(mode=0o700)
        self.model = self.root / "Gor voice model.onnx"
        self.model.write_bytes(b"synthetic model fixture, not ONNX")
        self.metadata = self.root / "Gor voice model.onnx.json"
        self.metadata.write_text(json.dumps({"audio": {"sample_rate": GOR_RATE}}))
        self.program = self.root / "piper gor fixture"
        self.player = self.root / "pw-play"
        self.stdin_file = self.root / "input.txt"
        self.args_file = self.root / "args.json"
        self.player_args = self.root / "player.json"
        self.audio_file = self.root / "played.pcm"
        self.started = self.root / "synth-started"
        self.orphan = self.root / "synth-orphan"
        self.player_tail = self.root / "player-drained"
        self.secret = "synthetic-private-provider-token"
        child = "import pathlib,time;time.sleep(.6);pathlib.Path(" + repr(str(self.orphan)) + ").touch()"
        self.program.write_text("#!" + sys.executable + "\n" +
            "import json,os,pathlib,subprocess,sys,time\n" +
            "text=sys.stdin.buffer.read()\n" +
            "pathlib.Path(" + repr(str(self.stdin_file)) + ").write_bytes(text)\n" +
            "pathlib.Path(" + repr(str(self.args_file)) + ").write_text(json.dumps({'args':sys.argv[1:],'secret':os.getenv('GEMINI_API_KEY')}))\n" +
            "pathlib.Path(" + repr(str(self.started)) + ").touch()\n" +
            "if b'[slow]' in text:\n" +
            " subprocess.Popen([sys.executable,'-c'," + repr(child) + "])\n" +
            " time.sleep(30)\n" +
            "if b'[failure]' in text:\n" +
            " sys.stderr.write(" + repr(self.secret) + ");sys.exit(3)\n" +
            "if b'[odd]' in text:\n" +
            " sys.stdout.buffer.write(b'abc');sys.exit(0)\n" +
            "if b'[inherited]' in text:\n" +
            " subprocess.Popen([sys.executable,'-c','import time;time.sleep(20)'])\n" +
            "count=589824 if b'[burst]' in text else 1200\n" +
            "sys.stdout.buffer.write(b'\\x01\\x00'*count)\n")
        self.program.chmod(0o700)
        self.player.write_text("#!" + sys.executable + "\n" +
            "import json,os,pathlib,sys,time\n" +
            "pathlib.Path(" + repr(str(self.player_args)) + ").write_text(json.dumps({'args':sys.argv[1:],'secret':os.getenv('GEMINI_API_KEY')}))\n" +
            "data=bytearray()\n" +
            "while chunk:=sys.stdin.buffer.read(4096):\n" +
            " data.extend(chunk);time.sleep(.001)\n" +
            "time.sleep(.04)\n" +
            "pathlib.Path(" + repr(str(self.audio_file)) + ").write_bytes(data)\n" +
            "pathlib.Path(" + repr(str(self.player_tail)) + ").touch()\n")
        self.player.chmod(0o700)
        environment = patch.dict(os.environ, {"HOME": str(self.home),
            "DEV_ISLAND_PIPER_COMMAND": str(self.program), "DEV_ISLAND_PIPER_MODEL": str(self.model),
            "DEV_ISLAND_PIPER_CONFIG": str(self.metadata), "GEMINI_API_KEY": self.secret,
            "PATH": str(self.root) + os.pathsep + os.environ.get("PATH", "")})
        environment.start()
        self.addCleanup(environment.stop)
        self.project = self.root / "project"
        self.project.mkdir()
        self.config = {"command": shlex.join([sys.executable, str(Path(__file__).with_name("fake_codex.py"))]),
                       "project": str(self.project), "stateDirectory": str(self.root / "state"),
                       "telegramEnabled": False, "microphoneEnabled": False,
                       "speechEngine": "piper-gor", "speechEnabled": True}
        self.events = []
        self.service = JarvisService(self.config, self.events.append)
        self.assertTrue(await self.service.start())

    async def asyncTearDown(self):
        await self.service.close()

    async def until(self, predicate):
        async def wait():
            while not predicate():
                await asyncio.sleep(.005)
        await asyncio.wait_for(wait(), 3)

    async def finished(self):
        task = self.service.speech_task
        if task:
            await asyncio.wait_for(task, 5)

    def status(self):
        return [event for event in self.events if event.get("channel") == "speech"]

    async def test_opt_in_voice_is_idle_until_requested_and_starts_no_model_or_microphone(self):
        self.assertIsNone(self.service.speech_task)
        self.assertIsNone(self.service.speech_process)
        self.assertIsNone(self.service.microphone.task)
        self.assertFalse(self.started.exists())
        self.assertNotIn("onnxruntime", sys.modules)

    async def test_read_uses_latest_assistant_utf8_without_shell_and_exact_22050_playback(self):
        self.service.message("assistant", "old answer", "text")
        text = "Բարև։ Սա հայերեն է․ $(touch /should-not-run) ' quotes [burst]"
        self.service.message("assistant", text, "text")
        self.service.message("user", "do not read the user's message", "text")
        await self.service.action({"action": "speak", "text": "ignored arbitrary request"})
        await self.finished()
        self.assertEqual(self.stdin_file.read_text(), text)
        self.assertEqual(json.loads(self.args_file.read_text()), {
            "args": ["--model", str(self.model), "--config", str(self.metadata), "--output-raw"], "secret": None})
        options = json.loads(self.player_args.read_text())
        self.assertEqual(options["args"], ["--raw", "--format", "s16", "--rate", "22050", "--channels", "1", "-"])
        self.assertIsNone(options["secret"])
        self.assertEqual(self.audio_file.read_bytes(), b"\x01\x00" * 589824)
        self.assertTrue(self.player_tail.exists())
        self.assertFalse(self.service.speaking)
        self.assertIsNone(self.service.speech_process)
        self.assertIsNone(self.service.speech_playback)
        self.assertEqual(self.status()[-1]["state"], "ready")

    async def test_fixed_voice_test_has_no_codex_network_history_or_microphone(self):
        original = list(self.service.messages)
        self.service.bridge.run = AsyncMock(side_effect=AssertionError("Voice test must not execute a task"))
        await self.service.action({"action": "speech_test", "text": "arbitrary action ignored"})
        await self.finished()
        self.assertEqual(self.stdin_file.read_text(), SPEECH_TEST)
        self.assertEqual(self.service.messages, original)
        self.service.bridge.run.assert_not_awaited()
        self.assertIsNone(self.service.microphone.task)

    async def test_russian_voice_uses_its_own_model_and_fixed_russian_phrase(self):
        russian_model = self.root / "Russian voice model.onnx"
        russian_model.write_bytes(b"separate Russian model fixture")
        russian_config = russian_model.with_suffix(".onnx.json")
        russian_config.write_text(json.dumps({"audio": {"sample_rate": GOR_RATE}}))
        self.config["speechEngine"] = "piper-denis"
        self.service.bridge.run = AsyncMock(side_effect=AssertionError("Voice test must not execute a task"))
        with patch.dict(os.environ, {"DEV_ISLAND_PIPER_RU_MODEL": str(russian_model),
                                     "DEV_ISLAND_PIPER_RU_CONFIG": str(russian_config)}):
            await self.service.action({"action": "speech_test"})
            await self.finished()
        self.assertEqual(self.stdin_file.read_text(), RUSSIAN_SPEECH_TEST)
        self.assertEqual(json.loads(self.args_file.read_text())["args"],
                         ["--model", str(russian_model), "--config", str(russian_config), "--output-raw"])
        self.assertEqual(self.status()[-1]["state"], "ready")
        self.assertFalse(self.service.messages)
        self.service.bridge.run.assert_not_awaited()

    async def test_missing_russian_model_never_silently_reads_with_armenian_model(self):
        self.config["speechEngine"] = "piper-denis"
        with patch.dict(os.environ, {"DEV_ISLAND_PIPER_RU_MODEL": "", "DEV_ISLAND_PIPER_RU_CONFIG": ""}):
            await self.service.action({"action": "speech_test"})
            await self.finished()
        self.assertFalse(self.started.exists())
        self.assertEqual(self.status()[-1]["state"], "unavailable")
        self.assertIn("Russian Denis", self.status()[-1]["message"])

    async def test_explicit_armenian_voice_test_stays_armenian_when_chat_language_is_russian(self):
        self.config["language"] = "ru"
        self.config["speechEngine"] = "piper-gor"
        await self.service.action({"action": "speech_test"})
        await self.finished()
        self.assertEqual(self.stdin_file.read_text(), SPEECH_TEST)
        self.assertEqual(self.status()[-1]["state"], "ready")

    async def test_russian_chat_selects_a_russian_phrase_for_the_system_voice_test(self):
        self.config["language"] = "ru"
        self.config["speechEngine"] = "system"
        self.service._speak = AsyncMock()
        await self.service.action({"action": "speech_test"})
        await self.finished()
        self.service._speak.assert_awaited_once_with(RUSSIAN_SPEECH_TEST)

    async def test_actual_stdio_voice_test_uses_no_codex_request_and_shuts_down_cleanly(self):
        config = self.root / "protocol-config.json"
        config.write_text(json.dumps({**self.config, "stateDirectory": str(self.root / "protocol-state")}))
        script = Path(__file__).resolve().parents[1] / "island_service.py"
        process = await asyncio.create_subprocess_exec(sys.executable, str(script), "--config", str(config),
            stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.PIPE)
        observed = []
        try:
            self.assertEqual(json.loads(await asyncio.wait_for(process.stdout.readline(), 3)),
                             {"event": "ready", "protocol": 1})
            process.stdin.write(b'{"action":"speech_test","id":"local-test"}\n')
            await process.stdin.drain()
            while True:
                line = await asyncio.wait_for(process.stdout.readline(), 5)
                self.assertTrue(line, "The real worker exited before voice completion")
                event = json.loads(line)
                observed.append(event)
                if event.get("channel") == "speech" and event.get("message") == "Reply reading finished.":
                    break
            self.assertEqual(self.stdin_file.read_text(), SPEECH_TEST)
            self.assertTrue(self.player_tail.exists())
            self.assertFalse((self.project / "capture.json").exists())
            self.assertFalse(any(event["event"] == "message" for event in observed))
            self.assertFalse((self.root / "protocol-state/island-history.json").exists())
            process.stdin.write(b'{"action":"speech_stop"}\n{"action":"shutdown"}\n')
            await process.stdin.drain()
            remaining, errors = await asyncio.wait_for(process.communicate(), 5)
            self.assertEqual(process.returncode, 0)
            self.assertNotIn(self.secret.encode(), remaining + errors)
        finally:
            if process.returncode is None:
                process.kill()
                await process.wait()

    async def test_empty_disabled_and_live_provider_requests_start_no_synthesizer(self):
        await self.service.action({"action": "speak"})
        self.assertEqual(self.status()[-1]["state"], "unavailable")
        self.config["speechEnabled"] = False
        await self.service.action({"action": "speech_test"})
        self.assertIn("Enable Speak replies", self.status()[-1]["message"])
        self.config["speechEnabled"] = True
        self.service.live = object()
        try:
            await self.service.action({"action": "speech_test"})
            self.assertIn("Offline voice", self.status()[-1]["message"])
        finally:
            self.service.live = None
        self.assertFalse(self.started.exists())

    async def test_stop_reading_reaps_owned_children_without_cancelling_codex(self):
        self.service.message("assistant", "[slow] text", "text")
        self.service.bridge.cancel = AsyncMock(return_value=False)
        await self.service.action({"action": "speak"})
        await self.until(self.started.exists)
        await self.service.action({"action": "speech_stop"})
        self.service.bridge.cancel.assert_not_awaited()
        await asyncio.sleep(.65)
        self.assertFalse(self.orphan.exists())
        self.assertFalse(self.service.speaking)
        self.assertIsNone(self.service.speech_process)
        self.assertEqual(self.status()[-1]["state"], "stopped")

    async def test_repeated_read_replaces_old_speech_and_shutdown_cleans_active_reader(self):
        self.service.message("assistant", "[slow] first", "text")
        await self.service.action({"action": "speak"})
        await self.until(self.started.exists)
        self.service.message("assistant", "Նոր պատասխան", "text")
        await self.service.action({"action": "speak"})
        await self.finished()
        self.assertEqual(self.stdin_file.read_text(), "Նոր պատասխան")
        self.started.unlink()
        self.service.message("assistant", "[slow] last", "text")
        await self.service.action({"action": "speak"})
        await self.until(self.started.exists)
        await self.service.close()
        await asyncio.sleep(.65)
        self.assertFalse(self.orphan.exists())
        self.assertIsNone(self.service.speech_process)
        self.assertFalse(self.service.speaking)

    async def test_failed_or_malformed_audio_reports_safe_error_and_never_system_fallback(self):
        for text in ("[failure]", "[odd]"):
            with self.subTest(text=text):
                self.service.message("assistant", text, "text")
                await self.service.action({"action": "speak"})
                await self.finished()
                self.assertEqual(self.status()[-1]["state"], "error")
                self.assertNotIn(self.secret, repr(self.events))
                self.assertNotIn(str(self.model), repr(self.events))
                self.assertFalse(self.service.speaking)
                self.assertIsNone(self.service.speech_process)

    async def test_invalid_model_metadata_reports_unavailable_before_launch(self):
        self.metadata.write_text(json.dumps({"audio": {"sample_rate": 24000}}))
        await self.service.action({"action": "speech_test"})
        await self.finished()
        self.assertFalse(self.started.exists())
        self.assertEqual(self.status()[-1]["state"], "unavailable")

    async def test_player_which_already_exited_unsuccessfully_cannot_report_success(self):
        self.player.write_text("#!" + sys.executable + "\nimport sys\nsys.stdin.buffer.read(2)\nsys.exit(1)\n")
        self.player.chmod(0o700)
        playback = PCMPlayback(lambda _state: None)
        await playback.feed_wait(b"\x01\x00" * 100, rate=GOR_RATE)
        await self.until(lambda: playback.process is not None and playback.process.returncode is not None)
        with self.assertRaises(ValueError):
            await playback.finish()
        self.assertIsNone(playback.process)

    async def test_normal_synthesizer_exit_does_not_wait_for_inherited_pipe_child(self):
        self.service.message("assistant", "[inherited] normal exit", "text")
        await self.service.action({"action": "speak"})
        await asyncio.wait_for(self.finished(), 2)
        self.assertEqual(self.status()[-1]["state"], "ready")
        self.assertTrue(self.player_tail.exists())

    async def test_long_reply_is_bounded_and_reports_partial_read(self):
        self.service.message("assistant", "ա" * (MAX_SPEECH_CHARACTERS + 1), "text")
        await self.service.action({"action": "speak"})
        await self.finished()
        captured = self.stdin_file.read_text()
        self.assertEqual(len(captured.replace("\n", "")), MAX_SPEECH_CHARACTERS)
        self.assertTrue(all(len(line) <= 120 for line in captured.splitlines()))
        self.assertTrue(any("first part" in event["message"] for event in self.status()))

    async def test_typed_autoread_is_explicit_and_old_microphone_autoread_is_retained(self):
        self.service._speak = AsyncMock()
        await self.service.action({"action": "text", "text": "first typed"})
        await asyncio.gather(*self.service.tasks)
        self.service._speak.assert_not_awaited()
        self.config["readTextReplies"] = True
        await self.service.action({"action": "text", "text": "second typed"})
        await asyncio.gather(*self.service.tasks)
        await self.finished()
        self.assertEqual(self.service._speak.await_count, 1)
        self.config["readTextReplies"] = False
        self.service.submit("microphone fixture", source="microphone")
        await asyncio.gather(*self.service.tasks)
        await self.finished()
        self.assertEqual(self.service._speak.await_count, 2)

    async def test_new_typed_answer_replaces_active_read_with_latest_reply(self):
        self.config["readTextReplies"] = True
        await self.service.action({"action": "text", "text": "first [slow]"})
        await asyncio.gather(*self.service.tasks)
        await self.until(self.started.exists)
        await self.service.action({"action": "text", "text": "երկրորդ պատասխան"})
        await asyncio.gather(*self.service.tasks)
        await self.finished()
        self.assertEqual(self.stdin_file.read_text(), "Պատասխան՝ երկրորդ պատասխան")
        await asyncio.sleep(.65)
        self.assertFalse(self.orphan.exists())
        self.assertFalse(self.service.speaking)
        self.assertIsNone(self.service.speech_pending)
        self.assertIsNone(self.service.speech_run_task)

    async def test_stop_during_replacement_discards_all_pending_reads(self):
        started, cleaning, release = asyncio.Event(), asyncio.Event(), asyncio.Event()
        heard = []
        async def held_read(text):
            heard.append(text)
            started.set()
            try:
                await asyncio.Event().wait()
            finally:
                cleaning.set()
                await release.wait()
        self.service._speak = held_read
        self.service.schedule_speech("first")
        await asyncio.wait_for(started.wait(), 1)
        self.service.schedule_speech("second")
        await asyncio.wait_for(cleaning.wait(), 1)
        self.service.schedule_speech("latest")
        stop = asyncio.create_task(self.service.action({"action": "speech_stop"}))
        await asyncio.sleep(0)
        release.set()
        await asyncio.wait_for(stop, 1)
        await asyncio.sleep(0)
        self.assertEqual(heard, ["first"])
        self.assertIsNone(self.service.speech_pending)
        self.assertIsNone(self.service.speech_run_task)


class LocalSpeechConfigTests(unittest.TestCase):
    def test_russian_language_and_voice_are_valid_independent_explicit_settings(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "config.json"
            for data in ({"language": "ru", "speechEngine": "piper-denis"},
                         {"language": "default", "speechEngine": "piper-gor"}, {}):
                path.write_text(json.dumps(data))
                self.assertEqual(read_config(path), data)
            for value in ("download-a-language", 1, True, None, "ru\x00"):
                path.write_text(json.dumps({"language": value}))
                with self.subTest(value=value), self.assertRaises(ConfigurationError):
                    read_config(path)

    def test_per_line_inference_is_bounded_without_losing_words_or_changing_order(self):
        self.assertEqual(MAX_SYNTHESIS_LINE, 120)
        text = "Հայերեն նախադասություն՝ բազմաթիվ բառերով։ " * 100
        chunks = piper_text(text)
        self.assertEqual(chunks.replace("\n", ""), text)
        self.assertTrue(all(len(line) <= 120 for line in chunks.splitlines()))

    def test_invalid_engine_and_non_boolean_autoread_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "config.json"
            for data in ({"speechEngine": "download-anything"}, {"readTextReplies": "yes"},
                         {"speechEngine": 1}, {"readTextReplies": 1}):
                with self.subTest(data=data):
                    path.write_text(json.dumps(data))
                    with self.assertRaises(ConfigurationError):
                        read_config(path)


class ActualGorTests(unittest.IsolatedAsyncioTestCase):
    async def test_packaged_gor_synthesizes_armenian_pcm_without_loading_a_model_in_the_service(self):
        names = ("COMMAND", "MODEL", "CONFIG")
        values = {name: os.environ.get("JARVIS_TEST_PIPER_" + name, "") for name in names}
        if not any(values.values()):
            self.skipTest("Set JARVIS_TEST_PIPER_COMMAND/MODEL/CONFIG to exercise the packaged real Gor runtime.")
        self.assertTrue(all(values.values()), "A configured real Gor fixture must supply its complete runtime.")
        class Sink:
            count = 0
            finished = False
            first = b""
            async def feed_wait(sink, data, rate=0):
                self.assertEqual(rate, GOR_RATE)
                self.assertEqual(len(data) % 2, 0)
                self.assertLessEqual(len(data), 16384)
                if not sink.first:
                    sink.first = data[:4]
                sink.count += len(data)
            async def finish(sink): sink.finished = True
            async def stop(sink): pass
        sink = Sink()
        children = []
        with patch.dict(os.environ, {"DEV_ISLAND_PIPER_" + key: value for key, value in values.items()}):
            await asyncio.wait_for(stream_piper(SPEECH_TEST, sink, lambda child: children.append(child) if child else None), 45)
        self.assertTrue(sink.finished)
        self.assertGreater(sink.count, 4410)
        self.assertNotEqual(sink.first, b"RIFF")
        self.assertTrue(children)
        self.assertTrue(all(child.returncode == 0 for child in children))
        self.assertNotIn("piper.voice", sys.modules)
        self.assertNotIn("onnxruntime", sys.modules)


if __name__ == "__main__":
    unittest.main()
