"""Bounded public-message speech for one verified/streaming assistant turn.

Callbacks only update small buffers and enqueue text. Audio never blocks the
provider reader, and explicit stop fences all callbacks belonging to this turn.
"""
import asyncio
import contextlib
import re
import time
from collections import deque

from local_speech import MAX_SPEECH_CHARACTERS, MAX_SYNTHESIS_LINE


class TurnSpeech:
    MAX_ITEMS = 32
    BURST_IDLE_SECONDS = 1.5

    def __init__(self, service, *, speak=True, confirmed=True):
        self.service = service
        self.speak = speak
        self.confirmed = confirmed
        self.deferred_answer = None
        self.active = True
        self.done = False
        self.success = False
        self.items = {}
        self.queue = deque()
        self.available = asyncio.Event()
        self.used = 0
        self.clipped = False
        self.audio_bytes = 0
        self.system_seconds = 0.0
        self.task = None
        self.first_text_at = None
        self.first_synthesis_at = None
        self.first_audio_at = None
        self.started_at = time.monotonic()
        self.generation = None

    def _item(self, event):
        if not self.active or self.done or not self.confirmed or self.service.closed or not isinstance(event, dict):
            return None
        generation = event.get("generation")
        if self.generation is None:
            self.generation = generation
        elif generation != self.generation:
            return None
        item_id = event.get("itemId")
        text = event.get("text")
        if not isinstance(item_id, str) or not item_id or len(item_id) > 256 or not isinstance(text, str):
            return None
        if item_id not in self.items:
            if len(self.items) >= self.MAX_ITEMS:
                self.clipped = True
                return None
            self.items[item_id] = {"text": "", "spoken": 0, "phase": None, "complete": False}
        item = self.items[item_id]
        phase = event.get("phase")
        if phase in ("commentary", "partial_answer", "final_answer"):
            item["phase"] = phase
        return item

    def delta(self, event):
        item = self._item(event)
        if item is None or item["complete"]:
            return
        text = item["text"] + event["text"]
        if len(text) > MAX_SPEECH_CHARACTERS:
            self.clipped = True
        item["text"] = text[:MAX_SPEECH_CHARACTERS]
        self._release(item, complete=False)

    def message(self, event):
        item = self._item(event)
        if item is None or item["complete"]:
            return
        if len(event["text"]) > MAX_SPEECH_CHARACTERS:
            self.clipped = True
        text = event["text"][:MAX_SPEECH_CHARACTERS]
        # Completed text is authoritative. Do not duplicate a prefix already
        # spoken from deltas; divergent corrections are deferred to final text.
        if not item["text"] or text.startswith(item["text"][:item["spoken"]]):
            item["text"] = text
        item["complete"] = True
        if item["phase"] in ("commentary", "partial_answer", "final_answer"):
            self.service.emit("status", channel="engine", state="working", message=item["text"])
        self._release(item, complete=True)

    def _release(self, item, *, complete):
        if item["phase"] not in ("commentary", "partial_answer", "final_answer"):
            return  # Unknown-phase text waits for verified completion.
        pending = item["text"][item["spoken"]:]
        while pending:
            match = re.search(r'[.!?։…](?:["»”)]*)\s+', pending)
            if match:
                cut = match.end()
            elif len(pending) >= MAX_SYNTHESIS_LINE:
                boundary = pending.rfind(" ", 0, MAX_SYNTHESIS_LINE)
                cut = boundary + 1 if boundary >= MAX_SYNTHESIS_LINE // 2 else MAX_SYNTHESIS_LINE
            elif complete:
                cut = len(pending)
            else:
                break
            self._enqueue(pending[:cut])
            item["spoken"] += cut
            pending = pending[cut:]

    def _enqueue(self, text):
        if not self.active or not self.speak or self.service.closed:
            return
        remaining = MAX_SPEECH_CHARACTERS - self.used
        if remaining <= 0:
            self.clipped = True
            return
        if len(str(text)) > remaining:
            self.clipped = True
        text = str(text)[:remaining]
        if not text.strip():
            return
        self.used += len(text)
        self.queue.append(text)
        if self.first_text_at is None:
            self.first_text_at = time.monotonic()
            self.service.emit("timing", stage="first_public_sentence",
                              elapsedMs=max(0, int((self.first_text_at - self.started_at) * 1000)))
        self.available.set()
        if self.task is None:
            self.task = asyncio.create_task(self._run())

    def finish(self, answer):
        if not self.active or self.service.closed:
            return
        if not self.confirmed:
            self.deferred_answer = str(answer)[:MAX_SPEECH_CHARACTERS + 1]
            return
        # Public answer sentences can already have played provisionally.
        # Verified completion must not read that prefix again. Commentary is
        # a separate message and must not mask the actual final answer.
        answer = str(answer)
        public_answers = [item["text"][:item["spoken"]] for item in self.items.values()
                          if item["phase"] in ("partial_answer", "final_answer") and item["spoken"]]
        prefixes = public_answers + ["".join(public_answers)]
        remainder = answer
        for prefix in sorted(prefixes, key=len, reverse=True):
            if prefix and answer.startswith(prefix):
                remainder = answer[len(prefix):]
                break
            if prefix and answer.rstrip() == prefix.rstrip():
                remainder = ""
                break
        self._enqueue(remainder)
        self.success = True
        self.done = True
        self.available.set()
        if self.task is None:
            self.service.finish_fast_speech(self)

    def confirm(self):
        if not self.active or self.service.closed:
            return
        self.confirmed = True
        answer, self.deferred_answer = self.deferred_answer, None
        if answer is not None:
            self.finish(answer)

    async def _chunks(self, first):
        yield first
        while self.active:
            if self.queue:
                yield self.queue.popleft()
                continue
            if self.done:
                return
            self.available.clear()
            if self.queue or self.done:
                continue
            try:
                await asyncio.wait_for(self.available.wait(), self.BURST_IDLE_SECONDS)
            except asyncio.TimeoutError:
                return  # Release the idle model while a long tool task runs.

    async def _run(self):
        try:
            while self.active and not self.service.closed:
                if not self.queue:
                    if self.done:
                        break
                    self.available.clear()
                    if self.queue or self.done:
                        continue
                    await self.available.wait()
                    continue
                first = self.queue.popleft()
                if self.first_synthesis_at is None:
                    self.first_synthesis_at = time.monotonic()
                await self.service.speak_fast_burst(self, self._chunks(first))
            if self.active and self.success and not self.service.closed:
                self.service.finish_fast_speech(self)
        except asyncio.CancelledError:
            raise
        except Exception:
            self.service.speech_status("error", "Local streamed speech could not finish. Text remains available.")
            self.active = False
            self.queue.clear()
        finally:
            self.available.set()

    async def cancel(self):
        self.active = False
        self.done = True
        self.queue.clear()
        self.deferred_answer = None
        self.available.set()
        task = self.task
        if task and task is not asyncio.current_task():
            if not task.done() and not task.cancelling():
                task.cancel()
            await asyncio.shield(asyncio.gather(task, return_exceptions=True))
