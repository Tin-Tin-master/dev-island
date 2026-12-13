"""Owned, on-demand Piper synthesis. No model or third-party module is loaded here."""
import asyncio
import contextlib
import json
import os
from pathlib import Path
import shutil

from process_tools import owned_argv, terminate


GOR_RATE = 22050
MAX_SPEECH_CHARACTERS = 4000
MAX_SYNTHESIS_LINE = 120
MAX_AUDIO_BYTES = GOR_RATE * 2 * 120
SPEECH_TEST = "Բարև։ Ես Ջարվիսն եմ։ Պատրաստ եմ օգնել քեզ։"
RUSSIAN_SPEECH_TEST = "Добрый день. Я Джарвис. Слушаю вас и готов помочь."


class LocalSpeechError(Exception):
    """A fixed public explanation, never a subprocess error or path."""
    def __init__(self, state, message):
        self.state = state
        super().__init__(message)


def speech_environment():
    """Audio tools need desktop variables, never provider or bot credentials."""
    environment = os.environ.copy()
    for name in list(environment):
        if any(part in name.upper() for part in ("API_KEY", "TOKEN", "PASSWORD", "SECRET")):
            environment.pop(name)
    environment["OMP_NUM_THREADS"] = "2"
    environment["OPENBLAS_NUM_THREADS"] = "1"
    environment["MKL_NUM_THREADS"] = "1"
    return environment


def piper_command(engine="piper-gor"):
    if engine not in ("piper-gor", "piper-denis"):
        raise LocalSpeechError("unavailable", "Choose an installed Piper voice in Jarvis settings.")
    russian = engine == "piper-denis"
    label = "Russian Denis" if russian else "Armenian Gor"
    prefix = "DEV_ISLAND_PIPER_RU_" if russian else "DEV_ISLAND_PIPER_"
    program = os.environ.get("DEV_ISLAND_PIPER_COMMAND") or shutil.which("dev-island-piper-gor")
    model = os.environ.get(prefix + "MODEL", "")
    config = os.environ.get(prefix + "CONFIG") or (model + ".json" if model else "")
    if (not program or not Path(program).is_absolute() or not Path(program).is_file()
            or not os.access(program, os.X_OK)):
        raise LocalSpeechError("unavailable", "Piper is unavailable. Install the complete Dev Island package.")
    try:
        if (not model or not config or not Path(model).is_absolute() or not Path(config).is_absolute()
                or not Path(model).is_file() or not Path(config).is_file() or Path(config).stat().st_size > 65536):
            raise ValueError()
        metadata = json.loads(Path(config).read_text(encoding="utf-8"))
        if (not isinstance(metadata, dict) or not isinstance(metadata.get("audio"), dict)
                or type(metadata["audio"].get("sample_rate")) is not int
                or metadata["audio"]["sample_rate"] != GOR_RATE):
            raise ValueError()
    except (OSError, ValueError, UnicodeError):
        raise LocalSpeechError("unavailable", "The packaged " + label + " voice is unavailable or invalid. Reinstall the complete package.") from None
    return [program, "--model", model, "--config", config, "--output-raw"]


def piper_text(text):
    """Bound native per-line inference activations without reordering the reply."""
    chunks = []
    for line in text.splitlines():
        while len(line) > MAX_SYNTHESIS_LINE:
            boundary = line.rfind(" ", 0, MAX_SYNTHESIS_LINE)
            cut = boundary + 1 if boundary >= MAX_SYNTHESIS_LINE // 2 else MAX_SYNTHESIS_LINE
            chunks.append(line[:cut])
            line = line[cut:]
        chunks.append(line)
    return "\n".join(chunks)


async def stream_piper(text, playback, set_process, engine="piper-gor"):
    """Stream bounded22050HzPCM to the existing bounded player; reap the whole producer group."""
    command = piper_command(engine)
    process = None
    reader = exited = None
    try:
        process = await asyncio.create_subprocess_exec(
            *owned_argv(command), stdin=asyncio.subprocess.PIPE, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL, start_new_session=True, env=speech_environment())
        set_process(process)

        async def audio():
            total = 0
            pending = b""
            while chunk := await process.stdout.read(16384):
                total += len(chunk)
                if total > MAX_AUDIO_BYTES:
                    raise LocalSpeechError("error", "The generated reply audio is too long. Read a shorter reply.")
                pending += chunk
                even = len(pending) & ~1
                if even:
                    await playback.feed_wait(pending[:even], rate=GOR_RATE)
                    pending = pending[even:]
            if pending or not total:
                raise LocalSpeechError("error", "Piper did not produce valid reply audio.")

        async def actual_exit():
            # Process.wait can wait for inherited pipe EOF. Observe actual exit
            # before removing descendants which might still hold stdout open.
            while process.returncode is None:
                await asyncio.sleep(.01)

        reader = asyncio.create_task(audio())
        exited = asyncio.create_task(actual_exit())
        process.stdin.write(piper_text(text).encode("utf-8"))
        await process.stdin.drain()
        process.stdin.close()
        done, _ = await asyncio.wait((reader, exited), return_when=asyncio.FIRST_COMPLETED)
        if reader in done:
            await reader
        await exited
        await terminate(process)
        await reader
        if process.returncode:
            raise LocalSpeechError("error", "Piper could not synthesize this reply. Check the installed voice runtime.")
        await playback.finish()
    except asyncio.CancelledError:
        raise
    except LocalSpeechError:
        raise
    except (OSError, ValueError, asyncio.QueueFull, ConnectionError):
        raise LocalSpeechError("error", "Local speech playback failed. Check the selected voice and audio output.") from None
    finally:
        for task in (reader, exited):
            if task:
                task.cancel()
        if process:
            await terminate(process)
        await asyncio.gather(*(task for task in (reader, exited) if task), return_exceptions=True)
        set_process(None)
        await playback.stop()


async def stream_piper_chunks(chunks, playback, set_process, *, engine="piper-gor",
                              audio_budget=MAX_AUDIO_BYTES, account_audio=None):
    """Reuse one owned CPU engine for a bounded burst of public text fragments.

    The producer and PCM consumer run independently. A model is released when
    this finite burst ends; the caller never leaves it waiting for a tool task.
    """
    if type(audio_budget) is not int or not 0 < audio_budget <= MAX_AUDIO_BYTES:
        raise LocalSpeechError("error", "The streamed reply audio limit was reached.")
    process = None
    reader = sender = exited = None
    try:
        process = await asyncio.create_subprocess_exec(
            *owned_argv(piper_command(engine)), stdin=asyncio.subprocess.PIPE,
            stdout=asyncio.subprocess.PIPE, stderr=asyncio.subprocess.DEVNULL,
            start_new_session=True, env=speech_environment())
        set_process(process)

        async def feed():
            total = 0
            async for fragment in chunks:
                if not isinstance(fragment, str):
                    raise LocalSpeechError("error", "The streamed reply text is invalid.")
                total += len(fragment)
                if total > MAX_SPEECH_CHARACTERS:
                    raise LocalSpeechError("error", "The streamed reply text limit was reached.")
                process.stdin.write((piper_text(fragment) + "\n").encode("utf-8"))
                await process.stdin.drain()
            process.stdin.close()

        async def audio():
            total = 0
            pending = b""
            while chunk := await process.stdout.read(16384):
                total += len(chunk)
                if total > audio_budget:
                    raise LocalSpeechError("error", "The streamed reply audio limit was reached.")
                pending += chunk
                even = len(pending) & ~1
                if even:
                    await playback.feed_wait(pending[:even], rate=GOR_RATE)
                    if account_audio:
                        account_audio(even)
                    pending = pending[even:]
            if pending or not total:
                raise LocalSpeechError("error", "Piper did not produce valid reply audio.")

        async def actual_exit():
            while process.returncode is None:
                await asyncio.sleep(.01)

        sender = asyncio.create_task(feed())
        reader = asyncio.create_task(audio())
        exited = asyncio.create_task(actual_exit())
        pending_tasks = {reader, sender, exited}
        while exited not in (finished := {task for task in pending_tasks if task.done()}):
            for task in finished:
                await task
            pending_tasks -= finished
            await asyncio.wait(pending_tasks, return_when=asyncio.FIRST_COMPLETED)
        # Actual exit can precede pipe EOF if a descendant retained stdout.
        # Reap the whole owned producer group before waiting for the consumer.
        await exited
        await terminate(process)
        if not sender.done():
            sender.cancel()
            await asyncio.gather(sender, return_exceptions=True)
            raise LocalSpeechError("error", "The local voice ended before its input was complete.")
        await sender
        await reader
        if process.returncode:
            raise LocalSpeechError("error", "Piper could not synthesize this reply. Check the installed voice runtime.")
        await playback.finish()
    except asyncio.CancelledError:
        raise
    except LocalSpeechError:
        raise
    except (OSError, ValueError, asyncio.QueueFull, ConnectionError):
        raise LocalSpeechError("error", "Local streamed playback failed. Check the selected voice and audio output.") from None
    finally:
        for task in (reader, sender, exited):
            if task:
                task.cancel()
        if process:
            await terminate(process)
        await asyncio.gather(*(task for task in (reader, sender, exited) if task), return_exceptions=True)
        set_process(None)
        await playback.stop()
