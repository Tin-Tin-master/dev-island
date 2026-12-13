"""Gated provider and audio boundaries, without account, network or hardware."""
import asyncio
import json
from pathlib import Path
import tempfile
import unittest
from types import SimpleNamespace
from unittest.mock import AsyncMock, patch
from codex_bridge import CodexError
from island_service import JarvisService, ObservedBridge, read_config, ConfigurationError, _request_context
from local_speech import MAX_SPEECH_CHARACTERS


def event(text, phase="commentary", item="one", generation=1):
    return dict(text=text, phase=phase, itemId=item, generation=generation,
                threadId="thread", turnId="turn")


class GatedCore:
    def __init__(self):
        self.busy = False
        self.started, self.release = asyncio.Event(), asyncio.Event()
        self.fail, self.callbacks, self.steered = False, None, []
        self.phase = "commentary"
    async def run(self, chat_id, prompt, *, on_delta=None, on_message=None):
        self.busy = True
        self.callbacks = on_delta, on_message
        try:
            on_delta(event("Проверяю настройки. ", self.phase))
            on_message(event("Проверяю настройки. ", self.phase))
            self.started.set()
            await self.release.wait()
            on_message(event("Готово.", "final_answer", "final"))
            if self.fail:
                raise CodexError("The fixture task failed.")
            return "Готово."
        finally:
            self.busy = False
    async def steer(self, chat_id, prompt):
        self.steered.append(prompt)
        return True
    async def cancel(self):
        self.fail = True
        self.release.set()
        return self.busy
    async def close(self):
        await self.cancel()


class TurnSpeechTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.events, self.spoken = [], []
        self.audio_started = asyncio.Event()
        self.config = dict(fastConversation=True, speechEnabled=True, readTextReplies=True,
                           stateDirectory=str(Path(self.temp.name)/"state"))
        self.service = JarvisService(self.config, self.events.append)
        self.service.directory.mkdir(mode=0o700)
        self.core = GatedCore()
        self.service.core = self.core
        self.service.bridge = ObservedBridge(self.service, self.core, 7)
        async def burst(speech, chunks):
            async for text in chunks:
                self.spoken.append(text)
                self.audio_started.set()
        self.service.speak_fast_burst = burst
    async def asyncTearDown(self):
        self.core.release.set()
        await self.service.close()
    async def request(self):
        await self.service.action(dict(action="text", text="Проверь настройки", id="first"))
        await asyncio.wait_for(self.core.started.wait(), 2)
        await asyncio.wait_for(self.audio_started.wait(), 2)
    async def completed(self):
        self.core.release.set()
        await asyncio.gather(*self.service.tasks)
        speech = self.service.turn_speech
        if speech and speech.task:
            await asyncio.wait_for(asyncio.gather(speech.task, return_exceptions=True), 2)
        await asyncio.sleep(0)
    async def test_speech_precedes_tool_completion_but_final_history_waits_for_success(self):
        await self.request()
        self.assertFalse(self.core.release.is_set())
        self.assertEqual("".join(self.spoken), "Проверяю настройки. ")
        self.assertFalse(any(m["role"] == "assistant" for m in self.service.messages))
        await self.completed()
        self.assertEqual("".join(self.spoken), "Проверяю настройки. Готово.")
        self.assertEqual([m["text"] for m in self.service.messages if m["role"]=="assistant"], ["Готово."])
    async def test_public_final_answer_sentence_speaks_before_turn_and_failure_is_incomplete(self):
        self.core.phase = "final_answer"
        await self.request()
        self.assertFalse(self.core.release.is_set())
        self.assertEqual("".join(self.spoken), "Проверяю настройки. ")
        self.assertFalse(any(m["role"]=="assistant" for m in self.service.messages))
        self.core.fail = True
        await self.completed()
        self.assertFalse(any(m["role"]=="assistant" for m in self.service.messages))
        self.assertTrue(any(e.get("state")=="incomplete" for e in self.events))
        self.assertNotIn("Готово.", "".join(self.spoken))
        self.core.callbacks[0](event("Late words. ", "final_answer", "late"))
        await asyncio.sleep(0)
        self.assertNotIn("Late", "".join(self.spoken))

    async def test_failed_turn_never_voices_final_and_late_callbacks_are_fenced(self):
        self.core.fail = True
        await self.request()
        await self.completed()
        self.assertNotIn("Готово.", "".join(self.spoken))
        self.assertFalse(any(m["role"] == "assistant" for m in self.service.messages))
        for callback in self.core.callbacks:
            callback(event("Late words. ", item="late"))
        await asyncio.sleep(0)
        self.assertNotIn("Late", "".join(self.spoken))
        self.assertTrue(any(e["event"] == "error" for e in self.events))
    async def test_stop_reading_mutes_remaining_turn_without_cancelling_task(self):
        await self.request()
        await self.service.action(dict(action="speech_stop"))
        self.assertTrue(self.core.busy)
        self.core.callbacks[0](event("Late words. ", item="late"))
        await self.completed()
        self.assertEqual("".join(self.spoken), "Проверяю настройки. ")
        self.assertEqual(self.service.messages[-1]["text"], "Готово.")
    async def test_busy_telegram_race_preserves_error_reply_instead_of_steering_silently(self):
        await self.request()
        before = list(self.service.messages)
        self.assertEqual(_request_context.get(), ("telegram", None))
        with self.assertRaisesRegex(CodexError, "Jarvis is working"):
            await self.service.bridge.run(7, "Telegram task after a stale idle precheck")
        self.assertEqual(self.core.steered, [])
        self.assertEqual(self.service.messages, before)
        self.assertTrue(self.core.busy)
        await self.completed()
        self.assertEqual(self.service.messages[-1]["text"], "Готово.")

    async def test_actual_telegram_dispatch_sets_and_restores_explicit_source_context(self):
        contexts = []
        async def feed_update(_bot, _update):
            contexts.append(_request_context.get())
        module = SimpleNamespace(dp=SimpleNamespace(feed_update=feed_update), bot=object())
        token = _request_context.set(("text", "outer-local-request"))
        try:
            await self.service._feed_update(module, object())
            self.assertEqual(contexts, [("telegram", None)])
            self.assertEqual(_request_context.get(), ("text", "outer-local-request"))
        finally:
            _request_context.reset(token)

    async def test_steering_preserves_busy_and_resumes_only_new_verified_final(self):
        await self.request()
        await self.service.action(dict(action="speech_stop"))
        old = self.service.turn_speech
        await self.service._text("И проверь звук", "text", "steer")
        self.assertEqual(len(self.core.steered), 1)
        self.assertTrue(self.core.steered[0].endswith("И проверь звук"))
        self.assertIn("brief public commentary", self.core.steered[0])
        self.assertIsNot(self.service.turn_speech, old)
        self.assertFalse(any(e["event"] == "busy" and not e["value"] for e in self.events))
        self.core.callbacks[0](event("Late old words. ", item="late"))
        await self.completed()
        self.assertEqual("".join(self.spoken), "Проверяю настройки. Готово.")
        self.assertEqual([m["text"] for m in self.service.messages if m["role"]=="user"], ["Проверь настройки", "И проверь звук"])
    async def test_final_unknown_phase_waits_and_partial_answer_is_deduplicated(self):
        speech = self.service.begin_fast_speech("text")
        speech.delta(event("Unverified. ", None))
        speech.message(event("Unverified. ", None))
        await asyncio.sleep(0)
        self.assertEqual(self.spoken, [])
        speech.finish("Validated.")
        await speech.task
        self.assertEqual("".join(self.spoken), "Validated.")
        self.spoken.clear()
        speech = self.service.begin_fast_speech("text")
        speech.delta(event("First. ", "partial_answer"))
        speech.message(event("First. ", "partial_answer"))
        speech.finish("First. Second.")
        await speech.task
        self.assertEqual("".join(self.spoken), "First. Second.")
    async def test_verified_final_does_not_repeat_provisional_final_with_trimmed_tail(self):
        speech = self.service.begin_fast_speech("text")
        speech.delta(event("First sentence. ", "final_answer"))
        speech.message(event("First sentence. Second sentence. ", "final_answer"))
        speech.finish("First sentence. Second sentence.")
        await speech.task
        self.assertEqual("".join(self.spoken), "First sentence. Second sentence. ")

    async def test_item_generation_and_text_queue_limits_are_bounded(self):
        speech = self.service.begin_fast_speech("text")
        for n in range(100):
            speech.message(event("x"*1000, item=str(n)))
        speech.delta(event("Wrong generation. ", item="wrong", generation=2))
        self.assertLessEqual(len(speech.items), speech.MAX_ITEMS)
        self.assertLessEqual(sum(map(len, speech.queue)), MAX_SPEECH_CHARACTERS)
        speech.finish("overflow")
        await speech.task
        self.assertEqual(len("".join(self.spoken)), MAX_SPEECH_CHARACTERS)
        self.assertTrue(speech.clipped)
    async def test_reading_opt_ins_and_idle_microphone_are_preserved(self):
        self.config["readTextReplies"] = False
        speech = self.service.begin_fast_speech("text")
        speech.message(event("Never play. "))
        speech.finish("Final.")
        await asyncio.sleep(0)
        self.assertIsNone(speech.task)
        self.assertEqual(self.spoken, [])
        self.assertIsNone(self.service.microphone.task)
        self.config["speechEnabled"] = False
        speech = self.service.begin_fast_speech("microphone")
        speech.finish("Never play either.")
        self.assertIsNone(speech.task)
    async def test_explicit_talk_is_one_shot_and_does_not_change_listen_preference(self):
        mic = self.service.microphone
        mic.start, mic.stop = AsyncMock(), AsyncMock()
        mic.arm_utterance = lambda seconds: setattr(mic, "armed", seconds)
        self.config["fastConversation"] = False
        await self.service.action(dict(action="talk"))
        mic.start.assert_not_awaited()
        self.config["fastConversation"] = True
        await self.service.action(dict(action="talk"))
        mic.start.assert_awaited_once()
        self.assertTrue(self.service.talk_once)
        self.assertFalse(self.service.wake_enabled)
        self.assertEqual(mic.armed, 20)
        await self.service.finish_talk_once()
        mic.stop.assert_awaited_once()
        self.assertIsNone(self.service.talk_timer)
    async def test_one_shot_expiry_stops_capture_but_never_stops_enabled_listener(self):
        mic = self.service.microphone
        mic.start, mic.stop = AsyncMock(), AsyncMock()
        mic.arm_utterance = lambda seconds: None
        await self.service.action(dict(action="talk"))
        await self.service.clear_talk_timer()
        with patch("island_service.asyncio.sleep", new=AsyncMock()):
            await self.service.expire_talk_once()
        mic.stop.assert_awaited_once()
        self.assertFalse(self.service.talk_once)
        self.service.wake_enabled = True
        await self.service.action(dict(action="talk"))
        self.assertFalse(self.service.talk_once)
        self.assertIsNone(self.service.talk_timer)
        self.assertEqual(mic.stop.await_count, 1)

    async def test_followup_only_arms_existing_enabled_listener(self):
        mic = self.service.microphone
        mic.start = AsyncMock()
        mic.arm_utterance = lambda seconds: setattr(mic, "armed", seconds)
        speech = self.service.begin_fast_speech("text");speech.finish("Answer.")
        await speech.task;await asyncio.sleep(0)
        self.assertFalse(hasattr(mic, "armed"))
        mic.task = asyncio.create_task(asyncio.sleep(30))
        self.service.wake_enabled = True
        speech = self.service.begin_fast_speech("text");speech.finish("Answer2.")
        await speech.task;await asyncio.sleep(0)
        self.assertEqual(mic.armed, 20)
        mic.start.assert_not_awaited()
    async def test_final_before_steer_ack_waits_then_speaks_after_acceptance(self):
        await self.request()
        entered, accepted = asyncio.Event(), asyncio.Event()
        async def steer(*_args):
            entered.set();await accepted.wait();return True
        self.core.steer = steer
        task = asyncio.create_task(self.service._text("Уточнение", "text", "steer"))
        await entered.wait()
        self.core.release.set()
        await asyncio.gather(*self.service.tasks)
        staged = self.service.turn_speech
        self.assertFalse(staged.confirmed)
        self.assertEqual(staged.deferred_answer, "Готово.")
        self.assertNotIn("Готово.", "".join(self.spoken))
        accepted.set();await task
        await staged.task
        self.assertEqual("".join(self.spoken), "Проверяю настройки. Готово.")

    async def test_stop_during_pending_steer_ack_cannot_resurrect_audio(self):
        await self.request()
        entered, accepted = asyncio.Event(), asyncio.Event()
        async def steer(*_args):
            entered.set();await accepted.wait();return True
        self.core.steer = steer
        task = asyncio.create_task(self.service._text("Уточнение", "text", "steer"))
        await entered.wait()
        staged = self.service.turn_speech
        await self.service.action(dict(action="speech_stop"))
        self.core.release.set()
        await asyncio.gather(*self.service.tasks)
        accepted.set();await task;await asyncio.sleep(0)
        self.assertFalse(staged.active)
        self.assertIsNone(staged.task)
        self.assertEqual("".join(self.spoken), "Проверяю настройки. ")

    async def test_old_one_shot_stop_finishes_before_new_talk_can_arm_capture(self):
        mic = self.service.microphone
        stopping, release = asyncio.Event(), asyncio.Event()
        mic.active_test = False
        async def start():mic.active_test = True
        async def stop():
            stopping.set();await release.wait();mic.active_test = False
        mic.start, mic.stop = start, stop
        mic.arm_utterance = lambda seconds: None
        await self.service.action(dict(action="talk"))
        old_generation = self.service.talk_generation
        expiry = asyncio.create_task(self.service.finish_talk_once(old_generation))
        await stopping.wait()
        newer = asyncio.create_task(self.service.action(dict(action="talk")))
        await asyncio.sleep(0)
        self.assertFalse(newer.done())
        release.set();await expiry;await newer
        self.assertTrue(mic.active_test)
        self.assertTrue(self.service.talk_once)
        self.assertGreater(self.service.talk_generation, old_generation)
        await self.service.finish_talk_once(old_generation)
        self.assertTrue(mic.active_test)  # Stale expiry cannot stop the new request.

    async def test_recognized_one_shot_utterance_stops_capture_without_starting_background_listener(self):
        mic = self.service.microphone
        mic.start, mic.stop = AsyncMock(), AsyncMock()
        mic.arm_utterance = lambda seconds: None
        await self.service.action(dict(action="talk"))
        self.service.submit("Вопрос", "microphone")
        await self.core.started.wait()
        await asyncio.sleep(0)
        self.assertFalse(self.service.talk_once)
        self.assertFalse(self.service.wake_enabled)
        mic.stop.assert_awaited_once()
        await self.completed()
        mic.start.assert_awaited_once()

    async def test_long_final_reports_actual_truncation_and_system_failure_is_not_overwritten(self):
        speech = self.service.begin_fast_speech("text")
        speech.finish("x"*(MAX_SPEECH_CHARACTERS+100))
        await speech.task
        self.assertTrue(speech.clipped)
        self.assertIn("first part", [e for e in self.events if e.get("channel")=="speech"][-1]["message"])
        self.service.speak_fast_burst = JarvisService.speak_fast_burst.__get__(self.service)
        self.config["speechEngine"] = "system"
        speech = self.service.begin_fast_speech("text")
        with patch("island_service.shutil.which", return_value=None):
            speech.finish("Audio unavailable.")
            await speech.task
        last = [e for e in self.events if e.get("channel")=="speech"][-1]
        self.assertEqual(last["state"], "error")
        self.assertFalse(speech.active)

    def test_fast_mode_is_strict_boolean_and_optional(self):
        path = Path(self.temp.name)/"config.json"
        path.write_text("{}");self.assertNotIn("fastConversation", read_config(path))
        for value in (True, False):
            path.write_text(json.dumps(dict(fastConversation=value)))
            self.assertIs(read_config(path)["fastConversation"], value)
        for value in ("true", 1, None):
            path.write_text(json.dumps(dict(fastConversation=value)))
            with self.assertRaises(ConfigurationError):read_config(path)
