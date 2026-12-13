"""Exercise persisted reminders across Island worker ownership and delivery failures."""
import asyncio
import json
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch

from island_reminders import Reminders, reminder_intent
from island_service import JarvisService


class ReminderTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        project = self.root / "project"
        project.mkdir()
        self.config = {"stateDirectory": temp.name, "project": str(project),
                       "accessMode": "danger-full-access", "speechEnabled": False}
        self.clock = 100.
        self.receipts = []
        self.errors = []
        self.manager = self.make()
        self.full = "danger-full-access"

    def make(self):
        manager = Reminders(self.root, lambda i, text: self.receipts.append((i, text)),
                            self.errors.append, clock=lambda: self.clock)
        self.addCleanup(manager.close)
        manager.start()
        return manager

    def test_spoken_and_typed_exact_relative_commands(self):
        self.assertEqual(reminder_intent("Напомни мне через пять минут выпить воды."),
                         ("add", True, 300, "выпить воды."))
        self.assertEqual(reminder_intent("Remind me in 1 hour to open C++ notes."),
                         ("add", False, 3600, "open C++ notes."))
        for text in ("tell me how to cancel reminder 1", "remind me inside this building",
                     "вот мои напоминания", "stop all tasks", "show reminders from Telegram"):
            self.assertIsNone(reminder_intent(text))
        for text in ("Remind me in two weeks to work", "Напомни через 0 минут пить",
                     "Remind me in 366 days to work", "Remind me in 1 hour to " + "x"*257,
                     "Remind me in 1 hour" + "," * 32000 + "\nx", "Cancel reminder " + "9" * 32000):
            self.assertEqual(reminder_intent(text)[0], "invalid")

    async def test_no_idle_timer_or_file_and_bound(self):
        self.assertIsNone(self.manager.timer)
        self.assertFalse(self.manager.path.exists())
        self.assertIn("No pending", self.manager.command("My reminders", self.full))
        self.assertIn("Full", self.manager.command("Напомни через 1 час открыть Telegram", "read-only"))
        self.assertFalse(self.manager.path.exists())
        for i in range(32):
            self.assertIn("#" + str(i+1), self.manager.command("Remind me in 2 days to stretch", self.full))
        self.assertIn("limit", self.manager.command("Remind me in 1 day to write", self.full))
        self.assertEqual(self.manager.path.stat().st_mode & 0o777, 0o600)

    async def test_handoff_overdue_once_and_cancel(self):
        self.manager.command("Remind me in two minutes to walk", self.full)
        self.manager.command("Напомни через секунду позвонить", self.full)
        self.assertIn("#2", self.manager.command("Мои напоминания", self.full))
        self.assertIn("Cancelled", self.manager.command("Cancel reminder one", self.full))
        handle = self.manager.timer
        self.manager.close()
        self.assertTrue(handle.cancelled())
        self.clock += 300
        replacement = self.make()
        await asyncio.sleep(.01)
        self.assertEqual(self.receipts, [(2, "Напоминание #2: позвонить")])
        self.assertIsNone(replacement.timer)
        replacement.close()
        self.make()
        await asyncio.sleep(.01)
        self.assertEqual(len(self.receipts), 1)

    def test_symlink_and_invalid_state_dont_overwrite_data(self):
        self.manager.close()
        target = self.root / "other"
        target.write_text("unrelated")
        self.manager.path.symlink_to(target)
        bad = self.make()
        self.assertFalse(bad.active)
        self.assertEqual(target.read_text(), "unrelated")
        self.assertFalse(bad.timer)
        self.assertTrue(self.errors)
        self.manager.path.unlink()
        self.manager.path.write_text('{"next":1,"items":[[1,1,false,"bad"]]}')
        self.manager.path.chmod(0o600)
        self.assertFalse(self.make().active)

    async def test_receipt_recovered_if_worker_stops_between_history_and_dequeue(self):
        self.manager.close()
        events = []
        first = JarvisService(self.config, events.append)
        self.addAsyncCleanup(first.close)
        self.assertTrue(await first.start())
        first.message("user", "private note body", "text", persist=False)
        first.reminders.clock = lambda: self.clock
        await first.action({"action": "text", "id": "schedule", "text": "Remind me in 1 second to stretch"})
        await asyncio.gather(*list(first.tasks))
        self.assertTrue(first.reminders.items)
        self.clock += 2
        with patch.object(first.reminders, "_save", side_effect=OSError("read-only")):
            first.reminders._arm()
            await asyncio.sleep(.01)
        active_receipts = [e for e in events if e.get("reminderId") and e["event"] == "message"]
        self.assertEqual(len(active_receipts), 1)
        self.assertFalse(active_receipts[0].get("history"))
        self.assertTrue(first.reminders.items)
        await first.close()
        events.clear()
        second = JarvisService(self.config, events.append)
        self.addAsyncCleanup(second.close)
        second.reminders.clock = lambda: self.clock
        self.assertTrue(await second.start())
        await asyncio.sleep(.01)
        replayed = [e for e in events if e.get("reminderId") and e["event"] == "message"]
        self.assertEqual(len(replayed), 1)
        self.assertTrue(replayed[0]["history"])
        self.assertFalse(second.reminders.items)
        saved = json.loads((self.root / "island-history.json").read_text())
        self.assertEqual([m["reminderId"] for m in saved if "reminderId" in m], [1])
        self.assertNotIn("private note body", str(saved))

    async def test_history_failure_leaves_pending_without_emitting(self):
        events = []
        service = JarvisService(self.config, events.append)
        self.addAsyncCleanup(service.close)
        await service.start()
        service.reminders.clock = lambda: self.clock
        service.reminders.command("Remind me in 1 second to rest", self.full)
        self.clock += 1
        with patch("island_service.atomic_json", side_effect=OSError("disk full")):
            service.reminders._arm()
            await asyncio.sleep(.01)
        self.assertTrue(service.reminders.items)
        self.assertFalse(any(e.get("reminderId") for e in events))
        self.assertTrue(any("retry" in e.get("message", "") for e in events))
        service.reminders._arm()
        await asyncio.sleep(.01)
        self.assertEqual(len([e for e in events if e.get("reminderId")]), 1)
        self.assertFalse(service.reminders.items)

    async def test_pending_receipt_survives_chat_reset_without_reposting(self):
        events = []
        service = JarvisService(self.config, events.append)
        self.addAsyncCleanup(service.close)
        await service.start()
        service.reminders.clock = lambda: self.clock
        service.reminders.command("Remind me in 1 second to rest", self.full)
        self.clock += 2
        with patch.object(service.reminders, "_save", side_effect=OSError("read-only")):
            service.reminders._arm()
            await asyncio.sleep(.01)
        await service.action({"action": "reset"})
        path = self.root / "island-history.json"
        self.assertEqual(json.loads(path.read_text()), [{"postedReminderIds": [1]}])
        service.reminders._arm()
        await asyncio.sleep(.01)
        self.assertEqual(len([e for e in events if e.get("reminderId")]), 1)
        self.assertFalse(service.reminders.items)
        service.message("user", "hello", "text")
        self.assertNotIn("postedReminderIds", path.read_text())
