"""Offline protocol/lifecycle tests: never uses a key, network, microphone or speaker."""
import asyncio
import base64
import json
import unittest
from unittest.mock import patch

import aiohttp

from gemini_live import (GeminiLive, GeminiLiveError, ENDPOINT, DEFAULT_MODEL,
                         MAX_FRAME, MAX_INPUT_AUDIO, MAX_TOOL_RESULT)


FAKE_KEY = "test_key_not_a_real_Google_credential"


class FakeWS:
    def __init__(self, setup=True):
        self.incoming = asyncio.Queue()
        self.sent = []
        self.closed = False
        self.block_send = False
        if setup:
            self.feed({"setupComplete": {}})

    def feed(self, value):
        raw = value if isinstance(value, (str, bytes)) else json.dumps(value)
        self.incoming.put_nowait(aiohttp.WSMessage(aiohttp.WSMsgType.TEXT, raw, ""))

    async def send_json(self, value):
        if self.block_send:
            await asyncio.Event().wait()
        self.sent.append(value)

    async def receive(self):
        return await self.incoming.get()

    async def close(self):
        self.closed = True
        self.incoming.put_nowait(aiohttp.WSMessage(aiohttp.WSMsgType.CLOSED, None, ""))


class Connector:
    def __init__(self, ws=None, error=None):
        self.ws = ws if ws is not None else FakeWS()
        self.error = error
        self.calls = []

    async def __call__(self, url, **kwargs):
        self.calls.append((url, kwargs))
        if self.error:
            raise self.error
        return self.ws


def tool(call_id="job1", task="Create the requested local file"):
    return {"id": call_id, "name": "run_local_task", "args": {"task": task}}


class GeminiLiveTests(unittest.IsolatedAsyncioTestCase):
    async def asyncSetUp(self):
        self.clients = []

    async def asyncTearDown(self):
        for client in self.clients:
            await client.close()

    def make(self, connector=None, **kwargs):
        connector = connector if connector is not None else Connector()
        client = GeminiLive(FAKE_KEY, connector=connector, **kwargs)
        self.clients.append(client)
        return client, connector.ws, connector

    async def event(self, client):
        return await asyncio.wait_for(anext(client.events()), 1)

    async def ended(self, client):
        async def collect():
            return [value async for value in client.events()]
        return await asyncio.wait_for(collect(), 2)

    async def assert_code(self, awaitable, code):
        with self.assertRaises(GeminiLiveError) as caught:
            await awaitable
        self.assertEqual(caught.exception.code, code)
        self.assertNotIn(FAKE_KEY, str(caught.exception))

    async def test_on_demand_official_endpoint_header_auth_and_supported_setup(self):
        client, ws, connector = self.make()
        self.assertEqual(connector.calls, [])
        await self.assert_code(client.send_text("hello"), "closed")
        self.assertEqual(connector.calls, [])
        await client.start()
        await client.start()
        self.assertEqual(len(connector.calls), 1)
        url, options = connector.calls[0]
        self.assertEqual(url, ENDPOINT)
        self.assertNotIn("?", url)
        self.assertEqual(options, {"headers": {"x-goog-api-key": FAKE_KEY}, "max_msg_size": MAX_FRAME})
        setup = ws.sent[0]["setup"]
        self.assertEqual(setup["model"], "models/" + DEFAULT_MODEL)
        self.assertEqual(setup["generationConfig"]["responseModalities"], ["AUDIO"])
        self.assertEqual(setup["inputAudioTranscription"]["languageCodes"], ["hy", "en", "ru"])
        self.assertEqual(setup["outputAudioTranscription"], {})
        declaration = setup["tools"][0]["functionDeclarations"][0]
        self.assertEqual(declaration["name"], "run_local_task")
        self.assertEqual(declaration["parameters"]["required"], ["task"])
        raw = json.dumps(setup)
        for unsupported in ("languageCode\"", "thinkingLevel", "proactiveAudio", "googleSearch"):
            self.assertNotIn(unsupported, raw)

    async def test_standard_and_authorization_keys_use_exact_header_and_safe_errors(self):
        # Synthetic strings only: Google authorization keys contain a period.
        for family, key in (("standard", "AIza" + "A" * 35),
                            ("authorization", "AQ." + "B" * 50)):
            with self.subTest(family=family):
                connector = Connector()
                client = GeminiLive(key, connector=connector)
                self.clients.append(client)
                await client.start()
                url, options = connector.calls[0]
                self.assertEqual(url, ENDPOINT)
                self.assertNotIn("?", url)
                self.assertEqual(options["headers"], {"x-goog-api-key": key})
                self.assertNotIn(key, json.dumps(connector.ws.sent))
                connector.ws.feed({"error": {"code": 403, "status": "PERMISSION_DENIED",
                                             "message": "Private upstream diagnostic: " + key}})
                events = await self.ended(client)
                self.assertEqual(events[0]["code"], "authentication")
                self.assertNotIn(key, repr(events))
                self.assertNotIn("Private upstream", repr(events))

    async def test_auth_key_bounds_and_header_injection_characters_remain_rejected(self):
        for key in ("x" * 7, "x" * 257, "AQ.", "AQ." + "x" * 20 + "\r\nX-Test: bad",
                    "x" * 20 + "\n", "x" * 20 + "\r", "x" * 20 + "\t",
                    "x" * 20 + " ", "x" * 20 + "\u200b", "x" * 20 + "é",
                    "x" * 20 + '"', "x" * 20 + "'", "x" * 20 + "=",
                    "x" * 20 + "/", "x" * 20 + "\\", None):
            with self.subTest(length=len(key) if isinstance(key, str) else None):
                with self.assertRaises(GeminiLiveError) as caught:
                    GeminiLive(key)
                self.assertEqual(caught.exception.code, "authentication")

    async def test_transcription_session_has_no_tools_and_fixed_instruction(self):
        for options in ({"tools_enabled": False}, {"transcription_only": True},
                        {"transcription_only": True, "tools_enabled": True}):
            with self.subTest(options=options):
                client, ws, _ = self.make(**options)
                await client.start()
                setup = ws.sent[0]["setup"]
                self.assertNotIn("tools", setup)
                self.assertIn("inputAudioTranscription", setup)
                if options.get("transcription_only"):
                    self.assertNotIn("outputAudioTranscription", setup)
                    self.assertIn("Do not answer", setup["systemInstruction"]["parts"][0]["text"])
                ws.feed({"toolCall": {"functionCalls": [tool()]}})
                events = await self.ended(client)
                self.assertEqual(events[0]["code"], "protocol")
                self.assertFalse(any(x["type"] == "tool_call" for x in events))

    async def test_handshake_waits_for_setup_complete_before_input(self):
        ws = FakeWS(setup=False)
        client, _, _ = self.make(Connector(ws))
        start = asyncio.create_task(client.start())
        await asyncio.sleep(0)
        self.assertFalse(client.connected)
        await self.assert_code(client.send_audio(b"\x00\x00"), "closed")
        ws.feed({"setupComplete": {}})
        await start
        self.assertTrue(client.connected)

    async def test_prerecorded_transcription_uses_one_manual_activity_across_pauses(self):
        client, ws, _ = self.make(transcription_only=True)
        await client.start()
        self.assertEqual(ws.sent[0]["setup"]["realtimeInputConfig"],
                         {"automaticActivityDetection": {"disabled": True}})
        await client.send_audio(b"\x01\x00" * 800)
        await client.begin_audio()  # Explicit calls must not create duplicate starts.
        await client.send_audio(b"\x00\x00" * 1600)  # A pause within the voice note.
        await client.send_audio(b"\x01\x00" * 800)
        await client.end_audio()
        frames = [x["realtimeInput"] for x in ws.sent[1:]]
        self.assertEqual([next(iter(x)) for x in frames],
                         ["activityStart", "audio", "audio", "audio", "activityEnd"])
        self.assertNotIn("audioStreamEnd", json.dumps(frames))
        await self.assert_code(client.end_audio(), "input")

    async def test_all_message_parts_audio_transcripts_tools_and_hidden_thought(self):
        client, ws, _ = self.make()
        await client.start()
        pcm = b"\x01\x00" * 20
        ws.feed({"serverContent": {
            "modelTurn": {"parts": [
                {"text": "Do not display internal reasoning", "thought": True},
                {"text": "Բարև", "inlineData": {"mimeType": "audio/pcm;rate=24000", "data": base64.b64encode(pcm).decode()}},
                {"text": "Another text part"}]},
            "inputTranscription": {"text": "hello", "finished": True},
            "outputTranscription": {"text": "Բարև", "finished": True},
            "generationComplete": True, "turnComplete": True},
            "toolCall": {"functionCalls": [tool()]}})
        events = [await self.event(client) for _ in range(8)]
        self.assertEqual([x["type"] for x in events], ["transcript", "audio", "transcript", "transcript", "transcript", "tool_call", "generation_complete", "turn_complete"])
        self.assertEqual(events[1]["data"], pcm)
        self.assertEqual(events[3]["role"], "user")
        self.assertEqual(events[5]["args"], {"task": "Create the requested local file"})
        self.assertNotIn("internal reasoning", repr(events))
        await client.tool_response("job1", {"ok": True})
        self.assertEqual(ws.sent[-1], {"toolResponse": {"functionResponses": [{"id": "job1", "name": "run_local_task", "response": {"ok": True}}]}})

    async def test_audio_text_end_markers_and_input_bounds(self):
        client, ws, _ = self.make()
        await client.start()
        pcm = b"\x00\x01" * (MAX_INPUT_AUDIO // 2)
        await client.send_audio(pcm)
        audio = ws.sent[-1]["realtimeInput"]["audio"]
        self.assertEqual(base64.b64decode(audio["data"]), pcm)
        self.assertEqual(audio["mimeType"], "audio/pcm;rate=16000")
        await client.send_audio(b"")
        self.assertEqual(ws.sent[-1], {"realtimeInput": {"audioStreamEnd": True}})
        await client.send_text("Բարև Ջարվիս")
        self.assertEqual(ws.sent[-1], {"realtimeInput": {"text": "Բարև Ջարվիս"}})
        for bad in (b"x", b"x" * (MAX_INPUT_AUDIO + 2), "notPCM", bytearray(2)):
            await self.assert_code(client.send_audio(bad), "input")
        for bad in ("", "  ", None, "x" * 32769, "\ud800"):
            await self.assert_code(client.send_text(bad), "input")

    async def test_quota_auth_setup_errors_are_sanitized_and_never_retry(self):
        for code, status, wanted in ((429, "RESOURCE_EXHAUSTED", "quota"), (403, "PERMISSION_DENIED", "authentication")):
            for nested in (True, False):
                with self.subTest(code=code, nested=nested):
                    ws = FakeWS(setup=False)
                    error = {"code": code, "status": status, "message": FAKE_KEY + " private upstream diagnostic"}
                    ws.feed({"error": error} if nested else error)
                    client, _, connector = self.make(Connector(ws))
                    await self.assert_code(client.start(), wanted)
                    events = await self.ended(client)
                    self.assertEqual(events[0]["code"], wanted)
                    self.assertNotIn(FAKE_KEY, repr(events))
                    self.assertNotIn("private upstream", repr(events))
                    self.assertEqual(len(connector.calls), 1)
                    await self.assert_code(client.start(), "closed")

    async def test_network_failures_and_missing_key_are_safe(self):
        client, _, _ = self.make(Connector(error=RuntimeError("https://secret/?key=" + FAKE_KEY)))
        await self.assert_code(client.start(), "network")
        self.assertNotIn(FAKE_KEY, repr(await self.ended(client)))
        connector = Connector()
        missing = GeminiLive("", connector=connector)
        self.clients.append(missing)
        await self.assert_code(missing.start(), "missing-key")
        self.assertEqual(connector.calls, [])

    async def test_malformed_frames_and_audio_fail_closed(self):
        malformed = ("not JSON " + FAKE_KEY, "[]", "x" * (MAX_FRAME + 1),
            {"serverContent": {"modelTurn": {"parts": [{"inlineData": {"mimeType": "audio/pcm;rate=16000", "data": "AAAA"}}]}}},
            {"serverContent": {"modelTurn": {"parts": [{"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": "%%%"}}]}}},
            {"serverContent": {"modelTurn": {"parts": [{"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": "AA=="}}]}}},
            {"serverContent": {"modelTurn": {"parts": "invalid"}}},
            {"serverContent": {"inputTranscription": {"text": "\ud800"}}},
            {"toolCall": {"functionCalls": [tool(task="")]}})
        for frame in malformed:
            with self.subTest(frame_type=type(frame).__name__):
                client, ws, _ = self.make()
                await client.start()
                ws.feed(frame)
                events = await self.ended(client)
                self.assertEqual([x["type"] for x in events], ["error", "closed"])
                self.assertEqual(events[0]["code"], "protocol")
                self.assertNotIn(FAKE_KEY, repr(events))
                self.assertTrue(ws.closed)

    async def test_bounded_queue_overflow_discards_pending_work(self):
        client, ws, _ = self.make(queue_limit=4)
        await client.start()
        ws.feed({"serverContent": {"modelTurn": {"parts": [{"text": "part"}] * 5}}})
        # Let the receive task process the whole frame before the consumer starts.
        await asyncio.wait_for(client._reader, 1)
        self.assertLessEqual(client._events.qsize(), 6)
        events = await self.ended(client)
        self.assertEqual([x["type"] for x in events], ["error", "closed"])
        self.assertEqual(events[0]["code"], "overflow")

    async def test_tool_idempotence_cancellation_and_bounded_result(self):
        client, ws, _ = self.make()
        await client.start()
        ws.feed({"toolCall": {"functionCalls": [tool(), tool()]}})
        self.assertEqual((await self.event(client))["type"], "tool_call")
        await client.tool_response("job1", {"huge": "x" * (MAX_TOOL_RESULT + 1)})
        self.assertTrue(ws.sent[-1]["toolResponse"]["functionResponses"][0]["response"]["truncated"])
        self.assertLess(len(json.dumps(ws.sent[-1])), 1024)
        ws.feed({"toolCall": {"functionCalls": [tool("job2")]}})
        await self.event(client)
        ws.feed({"toolCallCancellation": {"ids": ["job2"]}})
        self.assertEqual(await self.event(client), {"type": "tool_cancel", "ids": ["job2"]})
        await self.assert_code(client.tool_response("job2", "late"), "input")
        await self.assert_code(client.tool_response([], "invalid"), "input")
        ws.feed({"toolCall": {"functionCalls": [tool("job1", "a different action")]}})
        self.assertEqual((await self.ended(client))[0]["code"], "protocol")

    async def test_tool_and_transcript_public_values_redact_key(self):
        client, ws, _ = self.make()
        await client.start()
        ws.feed({"serverContent": {"inputTranscription": {"text": "key " + FAKE_KEY}}, "toolCall": {"functionCalls": [tool(task="inspect " + FAKE_KEY)]}})
        events = [await self.event(client), await self.event(client)]
        self.assertNotIn(FAKE_KEY, repr(events))
        await client.tool_response("job1", {"result": FAKE_KEY})
        self.assertNotIn(FAKE_KEY, json.dumps(ws.sent[-1]))

    async def test_goaway_also_in_setup_closes_without_reconnect(self):
        for initial in (False, True):
            with self.subTest(initial=initial):
                ws = FakeWS(setup=not initial)
                if initial:
                    ws.feed({"setupComplete": {}, "goAway": {"timeLeft": "1s"}})
                client, _, connector = self.make(Connector(ws))
                await client.start()
                if not initial:
                    ws.feed({"goAway": {"timeLeft": "1s"}})
                events = await self.ended(client)
                self.assertEqual(events, [{"type": "go_away"}, {"type": "closed", "reason": "go-away"}])
                self.assertFalse(client.connected)
                self.assertTrue(ws.closed)
                self.assertEqual(len(connector.calls), 1)

    async def test_idle_closes_and_heartbeat_does_not_keep_cloud_session_alive(self):
        client, ws, connector = self.make(idle_timeout=.02)
        await client.start()
        ws.incoming.put_nowait(aiohttp.WSMessage(aiohttp.WSMsgType.PING, b"", ""))
        events = await self.ended(client)
        self.assertEqual(events[-1], {"type": "closed", "reason": "idle"})
        self.assertEqual(len(connector.calls), 1)

    async def test_interrupt_drops_queued_audio_and_tools_and_closes(self):
        client, ws, _ = self.make()
        await client.start()
        ws.feed({"serverContent": {"modelTurn": {"parts": [{"inlineData": {"mimeType": "audio/pcm;rate=24000", "data": "AAAAAA=="}}]}}, "toolCall": {"functionCalls": [tool()]}})
        for _ in range(10):
            if client._events.qsize() == 2:
                break
            await asyncio.sleep(0)
        self.assertEqual(client._events.qsize(), 2)
        await client.interrupt()
        self.assertEqual(await self.ended(client), [{"type": "interrupted"}, {"type": "closed", "reason": "cancelled"}])
        self.assertTrue(ws.closed)
        await self.assert_code(client.tool_response("job1", "late"), "input")

    async def test_cancel_handshake_and_send_close_owned_websocket(self):
        ws = FakeWS(setup=False)
        client, _, _ = self.make(Connector(ws))
        starter = asyncio.create_task(client.start())
        while not ws.sent:
            await asyncio.sleep(0)
        await asyncio.wait_for(client.close(), .5)
        self.assertTrue(starter.cancelled())
        self.assertTrue(ws.closed)
        client, ws, _ = self.make()
        await client.start()
        ws.block_send = True
        sender = asyncio.create_task(client.send_text("hello"))
        await asyncio.sleep(0)
        sender.cancel()
        with self.assertRaises(asyncio.CancelledError):
            await sender
        self.assertTrue(ws.closed)
        self.assertFalse(client.connected)

    async def test_handshake_timeout_is_bounded_and_safe(self):
        client, ws, _ = self.make(Connector(FakeWS(setup=False)), setup_timeout=.02)
        await self.assert_code(client.start(), "timeout")
        self.assertTrue(ws.closed)
        self.assertEqual((await self.ended(client))[0]["code"], "timeout")

    async def test_unresponsive_websocket_close_is_bounded(self):
        class HangingCloseWS(FakeWS):
            async def close(self):
                self.closed = True
                await asyncio.Event().wait()
        client, ws, _ = self.make(Connector(HangingCloseWS()))
        await client.start()
        await asyncio.wait_for(client.close(), 2)
        self.assertTrue(ws.closed)
        self.assertFalse(client.connected)
        self.assertEqual((await self.ended(client))[-1]["type"], "closed")

    async def test_production_client_disables_proxy_env_and_rejects_redirects(self):
        ws = FakeWS()
        class Session:
            def __init__(self, **kwargs):
                self.options = kwargs
                self.closed = False
            async def ws_connect(self, url, **kwargs):
                self.url, self.connection_options = url, kwargs
                return ws
            async def close(self):
                self.closed = True
        sessions = []
        def factory(**kwargs):
            session = Session(**kwargs)
            sessions.append(session)
            return session
        client = GeminiLive(FAKE_KEY)
        self.clients.append(client)
        with patch("gemini_live.aiohttp.ClientSession", side_effect=factory):
            await client.start()
            session = sessions[0]
            self.assertFalse(session.options["trust_env"])
            self.assertEqual(session.url, ENDPOINT)
            self.assertNotIn("params", session.connection_options)
            callback = session.options["trace_configs"][0].on_request_redirect[0]
            await self.assert_code(callback(None, None, None), "protocol")
            await client.close()
            self.assertTrue(session.closed)

    async def test_invalid_configuration_has_safe_typed_errors(self):
        for kwargs, code in (({"model": None}, "model"), ({"model": "gemini-paid"}, "model"),
                ({"queue_limit": "4"}, "input"), ({"queue_limit": True}, "input"),
                ({"idle_timeout": float("nan")}, "input"), ({"setup_timeout": "10"}, "input"),
                ({"idle_timeout": 10 ** 5000}, "input"),
                ({"tools_enabled": 1}, "input"), ({"transcription_only": "yes"}, "input")):
            with self.subTest(kwargs=kwargs):
                with self.assertRaises(GeminiLiveError) as caught:
                    GeminiLive(FAKE_KEY, **kwargs)
                self.assertEqual(caught.exception.code, code)


if __name__ == "__main__":
    unittest.main()
