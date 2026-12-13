"""One short-lived account request, or interactive local account setup."""
import asyncio
import base64
import getpass
import json
import os
from pathlib import Path
import sys
import tempfile
import urllib.error
import urllib.parse
import urllib.request
from uuid import UUID

ROOT = Path(os.environ.get("XDG_DATA_HOME", Path.home() / ".local/share")) / "dev-island/accounts"


def save(service, values):
    with tempfile.NamedTemporaryFile(mode="w", dir=ROOT, delete=False) as output:
        json.dump(values, output)
    os.replace(output.name, ROOT / (service + ".json"))


class NoRedirect(urllib.request.HTTPRedirectHandler):
    def redirect_request(self, *args):
        return None


def notion_call(token, method, route, body=None):
    data = json.dumps(body).encode() if body is not None else None
    req = urllib.request.Request("https://api.notion.com/v1/" + route, data=data, method=method,
                                 headers={"Authorization": "Bearer " + token, "Content-Type": "application/json",
                                          "Notion-Version": "2025-09-03"})
    # Keep the integration credential on the API origin.
    opener = urllib.request.build_opener(NoRedirect())
    with opener.open(req, timeout=15) as response:
        return json.load(response)


def plain(parts):
    return "".join(part.get("plain_text", "") for part in parts)


def editable_paragraph(block):
    if block["type"] != "paragraph":
        return False
    parts = block["paragraph"].get("rich_text", [])
    for part in parts:
        if part.get("type") != "text" or part.get("text", {}).get("link"):
            return False
        annotations = part.get("annotations", {})
        if any(v for k, v in annotations.items() if k != "color") or annotations.get("color", "default") != "default":
            return False
    return len(plain(parts)) <= 2000


def notion(token, op, target, text, cursor, original=""):
    if op == "edit":
        route = f"blocks/{UUID(target)}"
        block = notion_call(token, "GET", route)
        if not editable_paragraph(block) or plain(block["paragraph"]["rich_text"]) != original:
            return {"error": "This paragraph changed. Refresh before editing."}
        notion_call(token, "PATCH", route, {"paragraph": {"rich_text": [{"type": "text", "text": {"content": text}}]}})
        return {"written": True}
    if op == "list":
        body = {"query": text, "filter": {"property": "object", "value": "page"}, "page_size": 50}
        if cursor:
            body["start_cursor"] = cursor
        data = notion_call(token, "POST", "search", body)
        rows = []
        for page in data["results"]:
            title = next((p["title"] for p in page["properties"].values() if p["type"] == "title"), [])
            rows.append({"id": page["id"], "label": plain(title) or "Untitled"})
    else:
        route = f"blocks/{UUID(target)}/children"
        if op == "send":
            block = {"type": "paragraph", "paragraph": {"rich_text": [{"type": "text", "text": {"content": text}}]}}
            notion_call(token, "PATCH", route, {"children": [block]})
            return {"written": True}
        params = {"page_size": 50}
        if cursor:
            params["start_cursor"] = cursor
        data = notion_call(token, "GET", route + "?" + urllib.parse.urlencode(params))
        rows = []
        for block in data["results"]:
            kind = block["type"]
            content = block.get(kind, {})
            label = plain(content.get("rich_text", [])) or content.get("title") or f"[{kind}]"
            row = {"id": block["id"] if block["has_children"] else "", "label": label}
            if editable_paragraph(block):
                row["editId"] = block["id"]
                row["original"] = plain(content.get("rich_text", []))
            if kind == "image":
                url = content.get(content.get("type"), {}).get("url", "")
                if url.startswith("https://"):
                    row["image"] = url
            rows.append(row)
    return {"rows": rows, "cursor": data.get("next_cursor") or ""}


async def telegram(credentials, op, target, text, cursor):
    from telethon import TelegramClient
    client = TelegramClient(str(ROOT / "telegram"), credentials["id"], credentials["hash"],
                            request_retries=0, connection_retries=0, flood_sleep_threshold=0)
    try:
        if op == "connect":
            await client.start()
            return {}
        await client.connect()
        if not await client.is_user_authorized():
            return {"error": "Connect your Telegram account from the local terminal.", "requiresSetup": True}
        if op == "list":
            kwargs = {"offset_id": 0}
            if cursor:
                peer, message, date = cursor.split(":")
                from datetime import datetime, timezone
                kwargs = {"ignore_pinned": True, "offset_peer": int(peer), "offset_id": int(message),
                          "offset_date": datetime.fromtimestamp(int(date), timezone.utc)}
            dialogs = await client.get_dialogs(limit=50, **kwargs)
            last = dialogs[-1] if dialogs else None
            more = f"{last.id}:{last.message.id}:{int(last.date.timestamp())}" if len(dialogs) == 50 and last.message else ""
            return {"rows": [{"id": str(d.id), "label": d.name or "Chat"} for d in dialogs], "cursor": more}
        peer = int(target)
        if op == "photo":
            message = await client.get_messages(peer, ids=int(text))
            if not message or not message.photo:
                return {"error": "Photo is no longer available."}
            image = await client.download_media(message, file=bytes, thumb=-1)
            if not image or len(image) > 4 * 1024 * 1024:
                return {"error": "Preview unavailable."}
            return {"image": "data:image/jpeg;base64," + base64.b64encode(image).decode("ascii")}
        if op == "send":
            await client.send_message(peer, text, parse_mode=None)
            return {"written": True}
        messages = await client.get_messages(peer, limit=50, offset_id=int(cursor or 0), **({"search": text} if text else {}))
        return {"rows": [{"id": "", "photo": str(m.id) if m.photo else "", "label": ("You · " if m.out else "") + (m.raw_text or "[Attachment]")}
                         for m in reversed(messages)], "cursor": str(messages[-1].id) if len(messages) == 50 else ""}
    finally:
        await client.disconnect()


def main():
    os.umask(0o077)
    ROOT.mkdir(parents=True, exist_ok=True, mode=0o700)
    if len(sys.argv) == 3 and sys.argv[1] == "--connect":
        if sys.argv[2] == "telegram":
            credentials = {"id": int(input("Telegram API ID: ")), "hash": getpass.getpass("Telegram API hash: ")}
            asyncio.run(telegram(credentials, "connect", "", "", ""))
        elif sys.argv[2] == "notion":
            credentials = {"token": getpass.getpass("Notion integration token: ").strip()}
            notion(credentials["token"], "list", "", "", "")
        else:
            raise ValueError
        save(sys.argv[2], credentials)
        print("Connected. Reopen the Island account page.")
        return
    req = json.load(sys.stdin)
    service, op = req["service"], req["op"]
    if service not in ("telegram", "notion") or op not in ("list", "read", "send", "photo", "edit") or (op == "photo" and service != "telegram") or (op == "edit" and service != "notion"):
        raise ValueError
    path = ROOT / (service + ".json")
    if not path.exists():
        return {"error": "Connect locally with scripts/connect-account " + service, "requiresSetup": True}
    credentials = json.loads(path.read_text())
    args = (op, req["target"], req["text"], req["cursor"])
    if service == "notion":
        return notion(credentials["token"], *args, original=req.get("original", ""))
    return asyncio.run(asyncio.wait_for(telegram(credentials, *args), 30))


if __name__ == "__main__":
    try:
        result = main()
    except urllib.error.HTTPError as exc:
        result = {"error": {401: "Integration token rejected.", 403: "Check the integration’s Read, Insert or Update content permission.",
                            404: "Share this page with your integration.", 429: "Rate limited. Try again later."}.get(exc.code, f"Notion HTTP {exc.code}")}
        if exc.code == 401:
            result["requiresSetup"] = True
    except Exception as exc:
        result = {"error": "Account request failed (" + type(exc).__name__ + "). Check your connection and account."}
    if result is not None:
        print(json.dumps(result))
        if len(sys.argv) > 1 and "error" in result:
            sys.exit(1)
