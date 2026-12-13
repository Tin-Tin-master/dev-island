"""Bounded, owned whisper.cpp CPU transcription. Never downloads models."""
import asyncio
import json
import os
from pathlib import Path
import shutil
import stat
import tempfile
import wave
from process_tools import owned_argv, terminate

SAMPLE_RATE = 16000
MAXIMUM_SECONDS = 60
MAXIMUM_PCM = SAMPLE_RATE * 2 * MAXIMUM_SECONDS
MAXIMUM_JSON = 128 * 1024
# A fixed vocabulary hint, never a command or a replacement for recognized text.
VOCABULARY_HINT = "Джарвис, YouTube, Notion, Spotify, Firefox, Telegram, GitHub, NixOS, git status."


class WhisperDecoder:
    def __init__(self, *, command=None, model=None, timeout=30, language="auto"):
        self.command = command or os.environ.get("DEV_ISLAND_WHISPER_COMMAND", "whisper-cli")
        self.model = model or os.environ.get("DEV_ISLAND_WHISPER_MODEL", "")
        self.timeout = timeout
        self.language = language if language in ("ru", "en", "auto") else "auto"
        self._lock = asyncio.Lock()

    def _command(self):
        command = shutil.which(self.command)
        if not command or not self.model or not Path(self.model).expanduser().is_file():
            raise ValueError("The installed multilingual speech engine is unavailable.")
        return command

    async def decode_pcm(self, pcm):
        if not pcm or len(pcm) % 2 or len(pcm) > MAXIMUM_PCM:
            raise ValueError("The voice recording is empty or exceeds the local speech limit.")
        command = self._command()
        async with self._lock:
            with tempfile.TemporaryDirectory(prefix="dev-island-speech-") as directory:
                directory = Path(directory)
                audio, output = directory / "utterance.wav", directory / "result"
                with wave.open(str(audio), "wb") as target:
                    target.setnchannels(1)
                    target.setsampwidth(2)
                    target.setframerate(SAMPLE_RATE)
                    target.writeframes(pcm)
                audio.chmod(0o600)
                args = [command, "-m", str(Path(self.model).expanduser()), "-f", str(audio),
                        "-t", "2", "-l", self.language, "-oj", "-of", str(output), "-np", "-nt",
                        "-ng", "-bo", "1", "-bs", "1",
                        "--prompt", VOCABULARY_HINT]
                process = await asyncio.create_subprocess_exec(
                    *owned_argv(args), stdin=asyncio.subprocess.DEVNULL,
                    stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL,
                    start_new_session=True)
                try:
                    if await asyncio.wait_for(process.wait(), self.timeout):
                        raise ValueError("The local speech recording could not be transcribed.")
                    result = output.with_suffix(".json")
                    info = result.lstat()
                    if not stat.S_ISREG(info.st_mode) or not 0 < info.st_size <= MAXIMUM_JSON:
                        raise ValueError("The local speech result exceeds its limit.")
                    data = json.loads(result.read_text(encoding="utf-8"))
                    segments = data.get("transcription") if isinstance(data, dict) else None
                    if not isinstance(segments, list) or len(segments) > 2048:
                        raise ValueError("The local speech result is invalid.")
                    words = []
                    for segment in segments:
                        if not isinstance(segment, dict) or not isinstance(segment.get("text"), str):
                            raise ValueError("The local speech result is invalid.")
                        words.append(segment["text"])
                    text = " ".join(words).strip()
                    if len(text) > 8192:
                        raise ValueError("The local speech result exceeds its limit.")
                    return text
                except asyncio.TimeoutError as error:
                    raise ValueError("Local speech transcription reached its time limit.") from error
                except (OSError, UnicodeError, json.JSONDecodeError) as error:
                    raise ValueError("The local speech result could not be read.") from error
                finally:
                    await terminate(process)

    async def transcribe_file(self, path):
        """Decode a bounded owner-sent recording without opening a microphone."""
        source = Path(path)
        if not source.is_file() or not 0 < source.stat().st_size <= 25 * 1024 * 1024:
            raise ValueError("The voice recording is empty or exceeds its file limit.")
        ffmpeg = shutil.which("ffmpeg")
        if not ffmpeg:
            raise ValueError("ffmpeg is unavailable for Telegram voice.")
        process = await asyncio.create_subprocess_exec(
            *owned_argv([ffmpeg, "-v", "error", "-nostdin", "-i", str(source), "-t", str(MAXIMUM_SECONDS),
                         "-f", "s16le", "-ar", str(SAMPLE_RATE), "-ac", "1", "pipe:1"]),
            stdin=asyncio.subprocess.DEVNULL, stdout=asyncio.subprocess.PIPE,
            stderr=asyncio.subprocess.DEVNULL, start_new_session=True)
        async def convert():
            pcm = bytearray()
            while chunk := await process.stdout.read(16384):
                if len(pcm) + len(chunk) > MAXIMUM_PCM:
                    raise ValueError("The decoded voice recording exceeds its limit.")
                pcm.extend(chunk)
            if await process.wait():
                raise ValueError("The voice recording could not be decoded.")
            return bytes(pcm)
        try:
            pcm = await asyncio.wait_for(convert(), 30)
        except asyncio.TimeoutError as error:
            raise ValueError("Voice conversion reached its time limit.") from error
        finally:
            await terminate(process)
        return await self.decode_pcm(pcm)
