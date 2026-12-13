"""Owner-only Telegram commands for the selected assistant."""
import asyncio
import contextlib
import logging

from aiogram import F, types
from aiogram.filters import Command

from codex_bridge import CodexError

logger = logging.getLogger(__name__)


def register_codex_handlers(dp, bot, owner_id, bridge):
    engine = getattr(bridge, "engine", "codex")
    name = "Hermes" if engine == "hermes" else "Codex"

    def allowed(message):
        return (owner_id > 0 and message.from_user is not None and message.from_user.id == owner_id
                and message.chat.type == "private" and message.chat.id == owner_id)

    async def answer_codex(message, prompt):
        if not allowed(message):
            return
        try:
            project = bridge.project(message.chat.id)
            if bridge.busy:
                raise CodexError(f"{name}-ն արդեն աշխատում է։ Սպասիր կամ գրիր /{engine}_cancel։")
            async def progress():
                # Progress delivery must not add a Telegram network roundtrip
                # before the actual request, or delay its completed answer.
                try:
                    await message.answer(f"🛠 {name} · {project}", parse_mode=None)
                except Exception:
                    pass
                while True:
                    try:
                        await bot.send_chat_action(chat_id=message.chat.id, action="typing")
                    except Exception:
                        pass
                    await asyncio.sleep(4)

            pulse = asyncio.create_task(progress())
            try:
                answer = await bridge.run(message.chat.id, prompt)
            finally:
                pulse.cancel()
                with contextlib.suppress(asyncio.CancelledError):
                    await pulse
            if len(answer) > 12000:
                await message.answer_document(
                    types.BufferedInputFile(answer.encode("utf-8"), filename=f"{engine}-answer.txt"),
                    caption=f"{name} · ամբողջ պատասխանը", parse_mode=None,
                )
            else:
                for start in range(0, len(answer), 3000):
                    await message.answer(answer[start:start + 3000], parse_mode=None)
        except CodexError as exc:
            await message.answer(f"⚠️ {exc}", parse_mode=None)
        except Exception:
            logger.error("%s bridge error", name)
            await message.answer(f"❌ {name} · կապի սխալ։ Ստուգիր Island-ի կարգավիճակը։", parse_mode=None)

    @dp.message(Command("project"))
    async def project_cmd(message):
        if not allowed(message):
            return
        try:
            parts = message.text.split(maxsplit=1)
            path = bridge.set_project(message.chat.id, parts[1]) if len(parts) == 2 else bridge.project(message.chat.id)
            await message.answer(f"📂 {name} · {path}\n/{engine} առաջադրանք՝ սկսելու համար։", parse_mode=None)
        except CodexError as exc:
            await message.answer(str(exc), parse_mode=None)

    @dp.message(Command(engine))
    async def codex_cmd(message):
        if not allowed(message):
            return
        parts = message.text.split(maxsplit=1)
        if len(parts) < 2:
            state = bridge.state(message.chat.id)
            backend_help = ("/ai hermes — Hermes Agent" if engine == "hermes" else
                            "/ai codex — Codex\n/ai auto — OpenRouter/Ollama")
            await message.answer(
                f"Օգտագործում՝ /{engine} առաջադրանք\n"
                "/project /ամբողջական/ուղի — ընտրել նախագիծը\n"
                f"{backend_help}\n"
                f"/{engine}_reset — սկսել նոր զրույց\n"
                f"/{engine}_cancel — դադարեցնել ընթացիկ առաջադրանքը\n"
                f"Նախագիծ՝ {state['project'] or 'ընտրված չէ'}\n"
                f"Ռեժիմ՝ {state['backend']}\nSandbox՝ {bridge.sandbox}",
                parse_mode=None,
            )
            return
        await answer_codex(message, parts[1])

    @dp.message(Command("ai"))
    async def ai_cmd(message):
        if not allowed(message):
            return
        try:
            parts = message.text.split(maxsplit=1)
            if len(parts) > 1:
                requested = parts[1].strip().lower()
                if engine == "hermes" and requested != engine:
                    raise CodexError("Օգնականը փոխիր Island-ի Settings → Jarvis բաժնում։")
                bridge.set_backend(message.chat.id, requested)
            await message.answer(f"🧠 AI ռեժիմ՝ {bridge.state(message.chat.id)['backend']}", parse_mode=None)
        except CodexError as exc:
            await message.answer(str(exc), parse_mode=None)

    @dp.message(Command(engine + "_reset"))
    async def reset_cmd(message):
        if not allowed(message):
            return
        try:
            bridge.reset(message.chat.id)
            await message.answer(f"🧹 {name} · հաջորդ առաջադրանքը կսկսի նոր զրույց։", parse_mode=None)
        except CodexError as exc:
            await message.answer(str(exc), parse_mode=None)

    @dp.message(Command(engine + "_cancel"))
    async def cancel_cmd(message):
        if not allowed(message):
            return
        cancelled = await bridge.cancel()
        await message.answer("⏹ Դադարեցման հարցումն ուղարկվեց։" if cancelled else f"{name} · ընթացիկ հարցում չկա։", parse_mode=None)

    # In Codex mode, intercept plain text before legacy keyword actions (shutdown,
    # rebuild, status...). Explicit legacy slash commands remain available.
    @dp.message(F.text)
    async def codex_text(message):
        from aiogram.dispatcher.event.bases import SkipHandler
        if not allowed(message) or (engine != "hermes" and bridge.state(message.chat.id)["backend"] != engine):
            raise SkipHandler()
        if message.text.startswith("/"):
            await message.answer(f"Անհայտ հրաման։ Օգնություն՝ /{engine}", parse_mode=None)
            return
        await answer_codex(message, message.text)

    return answer_codex
