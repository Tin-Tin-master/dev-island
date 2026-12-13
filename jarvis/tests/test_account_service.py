import json
import tempfile
import unittest
from pathlib import Path
from unittest.mock import AsyncMock, patch
from uuid import UUID

import account_service as service


class NotionAccountTests(unittest.TestCase):
    def test_search_uses_shared_page_titles_and_cursor(self):
        page = {"id": "id", "properties": {"Name": {"type": "title", "title": [{"plain_text": "Meeting"}]}}}
        with patch.object(service, "notion_call", return_value={"results": [page], "next_cursor": "next"}) as call:
            result = service.notion("token", "list", "", "Meet", "previous")
        self.assertEqual(result["rows"], [{"id": "id", "label": "Meeting"}])
        self.assertEqual(result["cursor"], "next")
        self.assertEqual(call.call_args.args[3]["start_cursor"], "previous")

    def test_append_is_one_write_and_followup_read_is_independent(self):
        with patch.object(service, "notion_call", return_value={}) as call:
            result = service.notion("token", "send", str(UUID(int=1)), "draft", "")
        call.assert_called_once()
        self.assertEqual(result, {"written": True})
        self.assertEqual(call.call_args.args[1], "PATCH")
        self.assertEqual(call.call_args.args[3]["children"][0]["paragraph"]["rich_text"][0]["text"]["content"], "draft")

    def test_blocks_keep_nested_targets_and_disclose_unsupported_media(self):
        blocks = [{"id": "1", "type": "toggle", "has_children": True, "toggle": {"rich_text": [{"plain_text": "Details"}]}},
                  {"id": "2", "type": "video", "has_children": False, "video": {}}]
        with patch.object(service, "notion_call", return_value={"results": blocks}):
            result = service.notion("token", "read", str(UUID(int=1)), "", "")
        self.assertEqual(result["rows"], [{"id": "1", "label": "Details"}, {"id": "", "label": "[video]"}])

    def test_edit_rechecks_plain_paragraph_and_preserves_concurrent_change(self):
        block = {"type": "paragraph", "paragraph": {"rich_text": [{"type": "text", "plain_text": "before"}]}}
        with patch.object(service, "notion_call", return_value=block) as call:
            self.assertIn("error", service.notion("token", "edit", str(UUID(int=1)), "after", "", "stale"))
            call.assert_called_once()
            call.reset_mock()
            self.assertEqual(service.notion("token", "edit", str(UUID(int=1)), "after", "", "before"), {"written": True})
            self.assertEqual(call.call_args.args[1], "PATCH")
        block["paragraph"]["rich_text"][0]["annotations"] = {"bold": True}
        self.assertFalse(service.editable_paragraph(block))

    def test_saved_account_is_private_and_reopens(self):
        with tempfile.TemporaryDirectory() as tmp, patch.object(service, "ROOT", Path(tmp)):
            service.save("notion", {"token": "fixture"})
            path = Path(tmp) / "notion.json"
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertEqual(json.loads(path.read_text()), {"token": "fixture"})

class TelegramAccountTests(unittest.IsolatedAsyncioTestCase):
    async def test_message_search_is_scoped_to_the_selected_chat_and_keeps_pagination(self):
        client = AsyncMock()
        client.is_user_authorized.return_value = True
        client.get_messages.return_value = []
        with patch("telethon.TelegramClient", return_value=client):
            for text, cursor, kwargs in [("needle", "92", {"search": "needle"}), ("", "", {})]:
                result = await service.telegram({"id": 1, "hash": "fixture"}, "read", "-123", text, cursor)
                client.get_messages.assert_awaited_with(-123, limit=50, offset_id=int(cursor or 0), **kwargs)
                self.assertEqual(result, {"rows": [], "cursor": ""})
        self.assertEqual(client.disconnect.await_count, 2)
