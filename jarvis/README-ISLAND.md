# Jarvis inside Dev Island

Version 0.29.1 adds an explicit Gemini Live conversation/voice provider. Offline/Codex remains the default. See `../GEMINI_JARVIS_HY.md` for unbilled Google AI Studio project setup, local hidden key entry, streaming voice and direct voice start without a local speech model. Gemini ordinary local conversation avoids a new Codex invocation; explicit computer tasks still use the existing Codex bridge.

This directory adapts the supplied JarvisYnger archive. Its Telegram command
handlers, Codex CLI session/resume support and optional OpenRouter/Ollama mode
remain available. Telegram keeps its selected `/ai auto`/`codex` mode across
worker restarts. In Offline mode, local Island text and microphone requests use Codex for the
requested computer-control access; the legacy automatic provider remains a
Telegram choice. The archive omitted `memory.py`; a private SQLite history and
facts implementation is now included.

Enable Jarvis in Island Settings. It is off by default and its Python worker,
microphone and bot are not started while disabled. Select the existing
`~/JarvisYnger/.env` to reuse your configuration; the original folder is not
overwritten. No credentials are bundled. The real command resolves in this
order: Island command setting, selected `.env`'s `CODEX_COMMAND`, then `codex` on
PATH. Sign into that CLI as the same Linux user before sending a request.

Text works independently of Telegram. Telegram additionally requires both
`BOT_TOKEN` and a positive `ALLOWED_USER_ID`. Only the owner's private chat is
accepted, including legacy commands, callbacks, uploads and voice messages.
Another running bot poller/webhook must be stopped before this worker can own
the same Telegram bot; Island reports that conflict and keeps local text alive.
No existing bot process or webhook is stopped automatically.

The three inputs share one Codex bridge/project/thread. An overlapping request
receives a busy response; it does not start a second computer-control process.
Telegram `/project` persists across worker restarts and Panel/Floating handoff.
An unchanged Settings/default project does not erase it. An explicit project
change in Settings, or a changed `CODEX_PROJECT_DIR` in the selected environment
file (including clearing an override back to the default), selects that new
project and starts a new thread. An initially blank
Settings/default Home value preserves an already saved project. Existing
standalone CodexBridge persistence remains unchanged. Full access means the current Linux user's permissions; it
does not grant root or configure passwordless sudo.

## Microphone and voice

The full Nix package supplies offline Vosk and a small English model. This
default recognizes **English**, including the wake word `Jarvis`. Armenian text
works, but the English speech model does not establish Armenian recognition.
An appropriate installed Vosk model can be selected instead; nothing is
downloaded at runtime.

When microphone listening is enabled, the worker prefers native PipeWire
`pw-record` and falls back to ALSA `arecord`. A name-only wake call arms the
following utterance for12seconds; a full recognized wake+request can be sent as
one utterance. Island receives the wake event separately for its summon view.
Only the wake/request transcript is sent to the Codex CLI; background speech
without a wake word is discarded. Audio is not written to disk for live capture.
The microphone is suppressed during spoken output to avoid self-triggering.
Disabling it closes the owned recorder and releases its model.

Owner-only Telegram voice messages are limited to60seconds/5MiB and decoded
locally with ffmpeg/Vosk. Their temporary audio is deleted afterwards. They do
not require opening the physical microphone. espeak-ng provides optional local
spoken replies to microphone requests; text/Telegram replies remain text. It is a simple local voice, not a cloned movie actor.

## Ownership and bounded storage

One advisory file lock in the shared private state directory prevents Panel
and Floating workers from simultaneously owning Telegram/microphone. Exit75
means another Island worker owns it. CLI commands and legacy owner shell
actions run in owned process groups behind a Linux parent-death guardian.
Normal shutdown, cancellation and parent process death stop their children.
Commands do not inherit the service's NDJSON control input. Known provider/bot
tokens are removed from the Codex subprocess environment.

UI history retains at most120messages of12000characters each in a0600 atomic
JSON file. The supplied legacy provider memory retains200messages per owner.
Codex's final message is limited to8MiB; child streams are drained continuously.
Explicit shell commands retain at most128KiB per output stream and have a30s
timeout. Their already completed file changes are not rolled back by cancel.

`island_service.py --config /absolute/private-config.json` speaks protocol1
NDJSON on stdin/stdout. Supported actions are `text`, `cancel`, `listen`,
`reset`, `shutdown`. Events are `ready`, `status`, `message`, `busy`, `wake`,
`transcript`, `speaking`, `error`, `cleared`. Input frames are limited to64KiB,
prompt text to32KiB. No network listener or unauthenticated local HTTP API is
opened.

## Actual checks

The offline unit suite uses a fake Codex CLI and fake Telegram transport. It
checks the original bridge/handlers, private owner isolation, actual stdio
lifecycle, file-lock exclusion, shared project changes, cancellation, bounded
storage/output and forced parent-death cleanup. A real Vosk/model decoder test
feeds synthetic espeak-generated PCM through fake recording tools into the
production adapter; it opens no microphone. Nix configures
`JARVIS_TEST_VOSK_MODEL` so that decoder test must run, and a missing configured
Vosk import/model is a failure. Without a configured model, that one optional
external-dependency case is skipped in ordinary source-only environments.

No live Telegram account, actual microphone hardware, actual Codex model request
or dangerous laptop command was used by these tests. Target audio-device and
account availability remain desktop checks.
