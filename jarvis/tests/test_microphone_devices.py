import asyncio
import json
import os
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

import microphone_devices as devices


def node(target="alsa_input.pci-0000_00_1f.3.analog-stereo", name="Built-in microphone", **props):
    return {"type": "PipeWire:Interface:Node", "info": {"props": {
        "media.class": "Audio/Source", "node.name": target, "node.description": name, **props}}}


class DeviceParsingTests(unittest.TestCase):
    def test_only_real_selectable_input_nodes_are_listed_with_stable_ids(self):
        entries = [node(), node(), node("bluez_input.AA_BB", "Headset microphone"),
                   node("alsa_output.test", **{"media.class": "Audio/Sink"}),
                   node("output.monitor"), node("hidden", **{"node.disabled": True}),
                   node("off", **{"node.enabled": "false"}),
                   {"type": "PipeWire:Interface:Client", "info": {"props": {"node.name": "private-client"}}},
                   None, {"type": "PipeWire:Interface:Node", "info": None}]
        self.assertEqual(devices.parse_microphones(entries), [
            {"id": "alsa_input.pci-0000_00_1f.3.analog-stereo", "name": "Built-in microphone"},
            {"id": "bluez_input.AA_BB", "name": "Headset microphone"}])

    def test_ids_are_validated_and_labels_are_bounded_without_changing_ids(self):
        target = "input.local;$(do-not-run)"
        self.assertTrue(devices.valid_microphone_target(target))
        result = devices.parse_microphones([node(target, "Desk\nMicrophone" + "x" * 500),
                                            node("bad\x00id"), node("-option"), node(" leading")])
        self.assertEqual(len(result), 1)
        self.assertEqual(result[0]["id"], target)
        self.assertLessEqual(len(result[0]["name"]), 256)
        self.assertNotIn("\n", result[0]["name"])
        for value in (None, True, 3, "x" * 257, "bad\u202eid", "bad\n", "-x"):
            self.assertFalse(devices.valid_microphone_target(value), repr(value))
        self.assertTrue(devices.valid_microphone_target(""))

    def test_discovery_is_bounded_and_does_not_invent_devices(self):
        result = devices.parse_microphones([node("input." + str(i), "Microphone") for i in range(100)])
        self.assertEqual(len(result), 64)
        self.assertEqual(devices.parse_microphones([]), [])
        for value in ({}, [None] * 8193):
            with self.assertRaises(ValueError):
                devices.parse_microphones(value)


class DeviceDiscoveryTests(unittest.IsolatedAsyncioTestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.program = self.root / "pw-dump"
        self.audit = self.root / "audit.json"
        self.program.write_text("#!" + sys.executable + "\n" +
            "import json,os,pathlib,sys,time\n"
            "pathlib.Path(os.environ['MIC_DEVICE_AUDIT']).write_text(json.dumps({'pid':os.getpid(),'args':sys.argv[1:]}))\n"
            "mode=os.environ.get('MIC_DEVICE_FIXTURE','ok')\n"
            "if mode=='sleep':time.sleep(30)\n"
            "if mode=='failure':raise SystemExit(1)\n"
            "if mode=='large':print('x'*2097153)\n"
            "elif mode=='bad':print('not-json')\n"
            "else:print(json.dumps([{'type':'PipeWire:Interface:Node','info':{'props':{'media.class':'Audio/Source','node.name':'test.input','node.description':'Test microphone'}}}]))\n")
        self.program.chmod(0o700)

    async def test_explicit_query_uses_owned_finite_dump_without_recording(self):
        with patch.object(devices.shutil, "which", return_value=str(self.program)), \
                patch.dict(os.environ, {"MIC_DEVICE_AUDIT": str(self.audit)}):
            result = await devices.discover_microphones()
        self.assertEqual(result, {"devices": [{"id": "test.input", "name": "Test microphone"}], "error": ""})
        audit = json.loads(self.audit.read_text())
        self.assertEqual(audit["args"], ["--no-colors"])
        self.assertFalse(Path("/proc", str(audit["pid"])).exists())

    async def test_missing_daemon_invalid_and_oversized_json_report_bounded_errors(self):
        with patch.object(devices.shutil, "which", return_value=None):
            result = await devices.discover_microphones()
            self.assertEqual(result["devices"], [])
            self.assertIn("unavailable", result["error"])
        for mode in ("failure", "large", "bad"):
            with patch.object(devices.shutil, "which", return_value=str(self.program)), \
                    patch.dict(os.environ, {"MIC_DEVICE_AUDIT": str(self.audit), "MIC_DEVICE_FIXTURE": mode}):
                result = await devices.discover_microphones()
                self.assertEqual(result["devices"], [])
                self.assertTrue(result["error"])
                self.assertLess(len(result["error"]), 256)

    async def test_timeout_and_explicit_cancellation_reap_the_owned_query(self):
        with patch.object(devices.shutil, "which", return_value=str(self.program)), \
                patch.dict(os.environ, {"MIC_DEVICE_AUDIT": str(self.audit), "MIC_DEVICE_FIXTURE": "sleep"}):
            # Exercise the actual three-second production deadline. A much
            # shorter artificial deadline can expire during Python startup on
            # a busy or weak machine before the fixture writes its audit PID.
            result = await devices.discover_microphones()
            self.assertIn("timed out", result["error"])
            pid = json.loads(self.audit.read_text())["pid"]
            stat = Path("/proc", str(pid), "stat")
            if stat.exists():
                self.assertEqual(stat.read_text().rsplit(")", 1)[1].split()[0], "Z")
            self.audit.unlink()
            with patch.object(devices, "DISCOVERY_TIMEOUT", 30):
                task = asyncio.create_task(devices.discover_microphones())
                async with asyncio.timeout(3):
                    while not self.audit.exists():
                        await asyncio.sleep(.01)
                pid = json.loads(self.audit.read_text())["pid"]
                task.cancel()
                with self.assertRaises(asyncio.CancelledError):
                    await task
                stat = Path("/proc", str(pid), "stat")
                if stat.exists():
                    self.assertEqual(stat.read_text().rsplit(")", 1)[1].split()[0], "Z")
