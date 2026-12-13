"""Explicit, bounded PipeWire input discovery; never opens an audio stream."""
import asyncio
import json
import shutil
import unicodedata

from process_tools import owned_argv, terminate

DISCOVERY_TIMEOUT = 3
MAXIMUM_JSON = 2 * 1024 * 1024
MAXIMUM_DEVICES = 64


def valid_microphone_target(value):
    return (type(value) is str and len(value) <= 256 and value == value.strip()
            and not value.startswith("-")
            and not any(unicodedata.category(char).startswith("C") for char in value))


def _false(value):
    return value is False or (isinstance(value, str) and value.casefold() in ("false", "0", "no"))


def _true(value):
    return value is True or (isinstance(value, str) and value.casefold() in ("true", "1", "yes"))


def parse_microphones(data):
    """Read only input node identifiers/descriptions, not process metadata."""
    if not isinstance(data, list) or len(data) > 8192:
        raise ValueError("PipeWire returned an unsupported device list.")
    devices, seen = [], set()
    for node in data:
        if not isinstance(node, dict) or node.get("type") != "PipeWire:Interface:Node":
            continue
        info = node.get("info")
        props = info.get("props") if isinstance(info, dict) else None
        if not isinstance(props, dict) or props.get("media.class") != "Audio/Source":
            continue
        target = props.get("node.name")
        if not valid_microphone_target(target) or not target or target in seen:
            continue
        if (_true(props.get("node.disabled")) or _false(props.get("node.enabled"))
                or props.get("device.class") == "monitor" or target.endswith(".monitor")):
            continue
        label = next((props[key] for key in ("node.description", "node.nick", "device.description")
                      if isinstance(props.get(key), str) and props[key].strip()), target)
        label = " ".join("".join(char if not unicodedata.category(char).startswith("C") else " "
                                  for char in label[:1024]).split())[:256] or target
        devices.append({"id": target, "name": label})
        seen.add(target)
        if len(devices) == MAXIMUM_DEVICES:
            break
    return sorted(devices, key=lambda item: (item["name"].casefold(), item["id"]))


async def discover_microphones():
    """Query once on request, without recording or loading speech models."""
    command = shutil.which("pw-dump")
    if not command:
        return {"devices": [], "error": "PipeWire device discovery is unavailable in this runtime."}
    process = None
    try:
        async with asyncio.timeout(DISCOVERY_TIMEOUT):
            process = await asyncio.create_subprocess_exec(
                *owned_argv([command, "--no-colors"]), stdin=asyncio.subprocess.DEVNULL,
                stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL,
                start_new_session=True)
            output = bytearray()
            while chunk := await process.stdout.read(16384):
                if len(output) + len(chunk) > MAXIMUM_JSON:
                    raise ValueError("The PipeWire device list exceeded its size limit.")
                output.extend(chunk)
            if await process.wait():
                return {"devices": [], "error": "Cannot connect to PipeWire. Check that your desktop audio service is running."}
            devices = parse_microphones(json.loads(output.decode("utf-8")))
            return {"devices": devices,
                    "error": "" if devices else "No microphone inputs were found. Check your desktop audio settings."}
    except asyncio.TimeoutError:
        return {"devices": [], "error": "PipeWire device discovery timed out. Try refreshing again."}
    except (OSError, UnicodeError, json.JSONDecodeError, ValueError):
        return {"devices": [], "error": "The PipeWire microphone list could not be read."}
    finally:
        if process:
            await terminate(process)
