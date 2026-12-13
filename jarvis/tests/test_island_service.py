import asyncio
import json
import os
from pathlib import Path
import shlex
import sys
import tempfile
import unittest
from unittest.mock import patch
from types import SimpleNamespace

from island_service import JarvisService, ServiceLock, read_config, ConfigurationError, owner_update
from voice import WakeRecognizer, Microphone
import memory


class ServiceTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        # Nix deliberately supplies a nonexistent /homeless-shelter HOME.
        # Auto-project cases need a real private home, independent of the
        # developer's machine; restore the inherited environment afterwards.
        self.home = self.root / "home"
        self.home.mkdir(mode=0o700)
        environment = patch.dict(os.environ, {"HOME": str(self.home)})
        environment.start()
        self.addCleanup(environment.stop)
        self.project = self.root / "project space"
        self.project.mkdir()
        self.events = []
        self.config = {"command": shlex.join([sys.executable, str(Path(__file__).with_name("fake_codex.py"))]),
                       "project": str(self.project), "stateDirectory": str(self.root / "state"),
                       "accessMode": "danger-full-access", "telegramEnabled": False,
                       "microphoneEnabled": False}
        self.service = JarvisService(self.config, self.events.append)
        self.assertTrue(await self.service.start())

    async def asyncTearDown(self):
        await self.service.close()

    async def finish_requests(self):
        await asyncio.gather(*self.service.tasks)

    async def test_hermes_prefers_the_installed_runtime_and_isolates_old_threads(self):
        from hermes_bridge import HermesBridge
        data = self.root / "user data"
        pinned = data / "dev-island/hermes-agent/bin/hermes"
        system = self.root / "path" / "hermes"
        for path in (pinned, system):
            path.parent.mkdir(parents=True)
            path.symlink_to(sys.executable)
        previous = self.service.core
        previous._save(0, thread_id="previous-codex-thread")
        await self.service.close()
        env = {"XDG_DATA_HOME": str(data), "PATH": str(system.parent), "DEV_ISLAND_HERMES_COMMAND": ""}
        config = {**self.config, "assistantEngine": "hermes", "model": "codex-only-override"}
        with patch.dict(os.environ, env):
            self.service = JarvisService(config, self.events.append)
            self.assertTrue(await self.service.start())
            self.assertIsInstance(self.service.core, HermesBridge)
            self.assertEqual(self.service.core.command, [str(pinned)])
            self.assertNotEqual(self.service.core.model, config["model"])
            self.assertEqual(self.service.core.state(0)["backend"], "hermes")
            self.assertIsNone(self.service.core.state(0)["thread_id"])
            self.assertEqual(previous.state(0)["thread_id"], "previous-codex-thread")
            self.assertFalse(self.service.fast_conversation)

    async def test_desktop_finds_the_private_cli_and_preserves_explicit_commands(self):
        default_data = self.home / ".local/share"
        xdg_data = self.root / "xdg with spaces"
        bin_dir = self.root / "bin"
        bin_dir.mkdir()
        async def launcher(command="", env_command="", fast=False):
            env_file = self.root / "launcher.env"
            env_file.write_text("CODEX_COMMAND=" + json.dumps(env_command) + "\n")
            config = {**self.config, "stateDirectory": str(self.root / "launcher-state"),
                      "command": command, "envFile": str(env_file), "fastConversation": fast}
            service = JarvisService(config, self.events.append)
            try:
                self.assertTrue(await service.start())
                return service.core.command
            finally:
                await service.close()

        with patch.dict(os.environ, {"PATH": str(bin_dir), "XDG_DATA_HOME": str(xdg_data)}):
            relative = Path("dev-island/codex-cli/bin/codex")
            conventional = default_data / relative
            conventional.parent.mkdir(parents=True)
            conventional.symlink_to(sys.executable)
            self.assertEqual(await launcher(), [str(conventional)])
            xdg_launcher = xdg_data / relative
            xdg_launcher.parent.mkdir(parents=True)
            xdg_launcher.symlink_to(sys.executable)
            self.assertEqual(await launcher(fast=True), [str(xdg_launcher)])
            explicit = "'$HOME/CLI with spaces' -c 'a=$HOME' '$(id)'"
            self.assertEqual(await launcher(env_command=explicit),
                             [str(self.home / "CLI with spaces"), "-c", "a=$HOME", "$(id)"])
            self.assertEqual(await launcher("~/bin/missing", explicit), [str(self.home / "bin/missing")])
            self.assertEqual(await launcher("codex"), ["codex"])
            (bin_dir / "codex").symlink_to(sys.executable)
            self.assertEqual(await launcher(), ["codex"])

    async def test_only_active_offline_turns_forward_provider_progress(self):
        async def run(chat_id, prompt):
            async with self.service.core._lock:
                self.service.core.on_progress("Waiting for the Codex reply.")
            return "answer"
        with patch.object(self.service.core, "run", run):
            await self.service._text("hello", "text", "greeting")
        progress = [event for event in self.events if event.get("state") == "progress"]
        self.assertEqual(len(progress), 1)
        self.assertEqual((progress[0]["channel"], progress[0]["message"]),
                         ("engine", "Waiting for the Codex reply."))
        self.service.core.on_progress("Late message")
        self.assertEqual([e for e in self.events if e.get("state") == "progress"], progress)

    async def test_russian_conversation_preference_reaches_each_resumed_turn_without_changing_user_history(self):
        self.config["language"] = "ru"
        for text in ("Привет, Джарвис", "О чём мы говорили?"):
            await self.service.action({"action": "text", "text": text})
            await self.finish_requests()
            capture = json.loads((self.project / "capture.json").read_text())
            self.assertIn("respond in natural contemporary Russian", capture["prompt"])
            self.assertTrue(capture["prompt"].endswith("User message:\n" + text))
            self.assertNotIn(capture["prompt"], capture["argv"])
            self.assertEqual([m for m in self.service.messages if m["role"] == "user"][-1]["text"], text)
        self.assertIn("resume", capture["argv"])

    async def test_russian_model_fallback_preserves_an_explicit_custom_model_and_stays_lazy(self):
        with patch.dict(os.environ, {"DEV_ISLAND_VOSK_RU_MODEL": "/packaged/russian/model"}):
            russian = Microphone({"language": "ru"}, self.service.emit, self.service.submit)
            self.assertEqual(russian.model_path(), "/packaged/russian/model")
            self.assertEqual(json.loads(russian.wake_vocabulary()), ["джарвис", "[unk]"])
            self.assertIsNone(russian.model)
            self.assertIsNone(russian.task)
            self.assertEqual(russian.wake.consume("джарвис открой заметки", now=5), (True, "открой заметки"))
            custom = Microphone({"language": "ru", "voskModelPath": "/custom/model", "wakeWord": "компьютер"},
                                self.service.emit, self.service.submit)
            self.assertEqual(custom.model_path(), "/custom/model")
            self.assertEqual(json.loads(custom.wake_vocabulary()), ["компьютер", "[unk]"])
            original = Microphone({}, self.service.emit, self.service.submit)
            self.assertEqual(original.model_path(), "")
            self.assertEqual(json.loads(original.wake_vocabulary()), ["jarvis", "[unk]"])

    async def test_owned_lock_excludes_a_second_service_and_releases(self):
        other = JarvisService(self.config, self.events.append)
        self.assertFalse(await other.start())
        await other.close()
        await self.service.close()
        third = JarvisService(self.config, self.events.append)
        self.assertTrue(await third.start())
        await third.close()

    async def test_selected_settings_project_replaces_a_saved_other_project(self):
        await self.service.action({"action": "text", "text": "first"})
        await self.finish_requests()
        await self.service.close()
        other = self.root / "other-project"
        other.mkdir()
        service = JarvisService({**self.config, "project": str(other)}, self.events.append)
        self.assertTrue(await service.start())
        self.assertEqual(service.bridge.project(0), other)
        self.assertIsNone(service.bridge.state(0)["thread_id"])
        await service.close()

    async def test_telegram_project_and_thread_survive_unchanged_restart_or_mode_handoff(self):
        other = self.root / "telegram-project"
        other.mkdir()
        self.service.bridge.set_project(0, str(other))
        await self.service.bridge.run(0, "keep this project")
        thread = self.service.bridge.state(0)["thread_id"]
        await self.service.close()
        service = JarvisService(self.config, self.events.append)
        self.assertTrue(await service.start())
        self.assertEqual(service.bridge.project(0), other)
        self.assertEqual(service.bridge.state(0)["thread_id"], thread)
        await service.close()

    async def test_telegram_auto_backend_choice_survives_worker_restart(self):
        self.assertEqual(self.service.bridge.state(0)["backend"], "codex")
        self.service.bridge.set_backend(0, "auto")
        await self.service.close()
        service = JarvisService(self.config, self.events.append)
        self.assertTrue(await service.start())
        self.assertEqual(service.bridge.state(0)["backend"], "auto")
        await service.close()

    async def test_initial_auto_project_preserves_an_existing_saved_project(self):
        from codex_bridge import CodexBridge
        state = self.root / "existing-state"
        state.mkdir()
        core = CodexBridge(state / "codex_state.sqlite3", self.config["command"], project=str(self.project))
        core.set_backend(0, "codex")
        await core.run(0, "existing thread")
        thread = core.state(0)["thread_id"]
        service = JarvisService({**self.config, "project": "", "stateDirectory": str(state)}, self.events.append)
        self.assertTrue(await service.start())
        self.assertEqual(service.bridge.project(0), self.project)
        self.assertEqual(service.bridge.state(0)["thread_id"], thread)
        await service.close()

    async def test_changed_environment_project_intentionally_selects_a_new_thread(self):
        env = self.root / "project.env"
        env.write_text("CODEX_PROJECT_DIR=" + str(self.project) + "\n")
        config = {**self.config, "project": "", "envFile": str(env), "stateDirectory": str(self.root / "env-state")}
        service = JarvisService(config, self.events.append)
        self.assertTrue(await service.start())
        await service.bridge.run(0, "first env project")
        await service.close()
        other = self.root / "new-env-project"
        other.mkdir()
        env.write_text("CODEX_PROJECT_DIR=" + str(other) + "\n")
        service = JarvisService(config, self.events.append)
        self.assertTrue(await service.start())
        self.assertEqual(service.bridge.project(0), other)
        self.assertIsNone(service.bridge.state(0)["thread_id"])
        await service.close()

    async def test_clearing_an_explicit_setting_selects_home_and_resets_the_thread(self):
        await self.service.bridge.run(0, "old explicit project")
        self.assertIsNotNone(self.service.bridge.state(0)["thread_id"])
        await self.service.close()
        service = JarvisService({**self.config, "project": ""}, self.events.append)
        self.assertTrue(await service.start())
        self.assertEqual(service.bridge.project(0), Path.home().resolve())
        self.assertIsNone(service.bridge.state(0)["thread_id"])
        await service.close()

    async def test_text_without_bot_or_microphone_and_private_history_restart(self):
        await self.service.action({"action": "text", "text": "Հայերեն $(not a shell)", "id": "request-1"})
        await self.finish_requests()
        responses = [e for e in self.events if e["event"] == "message" and e["role"] == "assistant"]
        self.assertEqual(responses[-1]["id"], "request-1")
        self.assertIn("Հայերեն $(not a shell)", responses[-1]["text"])
        self.assertTrue(any(e["event"] == "busy" and e["value"] for e in self.events))
        self.assertFalse(self.events[-1]["value"])
        history = self.root / "state/island-history.json"
        self.assertEqual(history.stat().st_mode & 0o777, 0o600)
        await self.service.close()
        restored = []
        service = JarvisService(self.config, restored.append)
        self.assertTrue(await service.start())
        self.assertTrue(any(e["event"] == "message" and e.get("history") for e in restored))
        await service.close()

    async def test_cancel_owns_its_process_and_does_not_leave_children(self):
        await self.service.action({"action": "text", "text": "slow", "id": "long"})
        for _ in range(100):
            if (self.project / "started").exists():
                break
            await asyncio.sleep(0.01)
        self.assertTrue((self.project / "started").exists())
        await self.service.action({"action": "cancel"})
        await self.finish_requests()
        await asyncio.sleep(1)
        self.assertFalse((self.project / "orphan.txt").exists())
        self.assertTrue(any(e["event"] == "error" and e.get("id") == "long" for e in self.events))

    async def test_cancelled_speech_terminates_its_owned_child_tree(self):
        started, orphan = self.root / "speech-started", self.root / "speech-orphan"
        program = self.root / "espeak-ng"
        child = "import time,pathlib;time.sleep(.7);pathlib.Path(" + repr(str(orphan)) + ").touch()"
        program.write_text("#!" + sys.executable + "\nimport pathlib,subprocess,sys,time\n"
                           "subprocess.Popen([sys.executable,'-c'," + repr(child) + "])\n"
                           "pathlib.Path(" + repr(str(started)) + ").touch()\n"
                           "time.sleep(30)\n")
        program.chmod(0o700)
        with patch.dict(os.environ, {"PATH": str(self.root) + os.pathsep + os.environ.get("PATH", "")}):
            task = asyncio.create_task(self.service._speak("offline speech fixture"))
            for _ in range(200):
                if started.exists():
                    break
                await asyncio.sleep(.01)
            self.assertTrue(started.exists())
            self.service.speech_task = task
            await self.service.action({"action": "cancel"})
        await asyncio.sleep(.8)
        self.assertFalse(orphan.exists())
        self.assertFalse(self.service.speaking)
        self.assertIsNone(self.service.speech_process)

    async def test_invalid_protocol_and_bounded_history(self):
        for value in ([], {"action": "unknown"}, {"action": "listen", "enabled": "yes"}, {"action": "text", "text": "a" * 40000}):
            await self.service.action(value)
        await self.finish_requests()
        self.assertEqual(len([e for e in self.events if e["event"] == "error"]), 4)
        for i in range(125):
            self.service.message("user", str(i), "text")
        self.assertEqual(len(self.service.messages), 120)
        self.assertEqual(self.service.messages[0]["text"], "5")

    async def test_missing_microphone_model_has_actionable_status_and_no_capture(self):
        voice = Microphone({"voskModelPath": str(self.root / "missing")}, self.service.emit, self.service.submit)
        with patch("asyncio.create_subprocess_exec") as spawn:
            await voice.start()
            await voice.task
            spawn.assert_not_called()
        self.assertTrue(any(e.get("channel") == "microphone" and e.get("state") == "unavailable" for e in self.events))


class VoiceAndMemoryTests(unittest.TestCase):
    def test_telegram_owner_gate_rejects_groups_missing_actors_and_other_users(self):
        def update(user=7, kind="private", chat_id=7):
            return SimpleNamespace(message=SimpleNamespace(from_user=SimpleNamespace(id=user), chat=SimpleNamespace(type=kind, id=chat_id)))
        self.assertTrue(owner_update(update(), 7))
        self.assertFalse(owner_update(update(), 0))
        self.assertFalse(owner_update(update(user=8), 7))
        self.assertFalse(owner_update(update(kind="group"), 7))
        self.assertFalse(owner_update(update(chat_id=8), 7))
        self.assertFalse(owner_update(SimpleNamespace(), 7))
        callback = SimpleNamespace(callback_query=SimpleNamespace(from_user=SimpleNamespace(id=7), message=SimpleNamespace(chat=SimpleNamespace(type="private", id=7))))
        self.assertTrue(owner_update(callback, 7))

    def test_wake_word_and_followup_window_do_not_submit_background_speech(self):
        wake = WakeRecognizer()
        self.assertEqual(wake.consume("background chat", 10), (False, ""))
        self.assertEqual(wake.consume("Jarvis", 10), (True, ""))
        self.assertEqual(wake.consume("open my notes", 11), (False, "open my notes"))
        self.assertEqual(wake.consume("do not act", 12), (False, ""))
        self.assertEqual(wake.consume("Ջարվիս բացիր նշումներս", 15), (True, "բացիր նշումներս"))
        self.assertEqual(wake.consume("jarvis", 20), (True, ""))
        self.assertEqual(wake.consume("too late", 33), (False, ""))
        self.assertEqual(wake.consume("notajarvisword", 40), (False, ""))

    def test_supplied_archive_missing_memory_module_is_restored_and_scoped(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "memory.sqlite3"
            memory.configure(path)
            memory.add_message(1, "user", "hi")
            memory.add_message(1, "assistant", "hello")
            memory.add_message(2, "user", "private")
            memory.set_user_fact(1, "name", "Tigran")
            self.assertEqual(memory.get_all_user_facts(1), {"name": "Tigran"})
            self.assertEqual([r["content"] for r in memory.get_recent_history(1)], ["hi", "hello"])
            memory.clear_history(1)
            self.assertEqual(memory.get_recent_history(1), [])
            self.assertEqual(memory.get_recent_history(2)[0]["content"], "private")
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)

    def test_config_rejects_non_boolean_channel_and_invalid_access(self):
        with tempfile.TemporaryDirectory() as root:
            path = Path(root) / "config.json"
            for data in ({"microphoneEnabled": "true"}, {"accessMode": "anything"}, []):
                path.write_text(json.dumps(data))
                with self.assertRaises(ConfigurationError):
                    read_config(path)


if __name__ == "__main__":
    unittest.main()
