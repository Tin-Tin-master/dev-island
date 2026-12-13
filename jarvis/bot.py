import os
import time
import asyncio
import psutil
import aiohttp
import logging
import tempfile
import shutil

from process_tools import capture
from pathlib import Path

from codex_bridge import CodexBridge
from codex_handlers import register_codex_handlers
from dotenv import load_dotenv
from aiogram import Bot, Dispatcher, types, F
from aiogram.filters import CommandStart, Command
from aiogram.types import BotCommand, BotCommandScopeDefault, InlineKeyboardMarkup, InlineKeyboardButton, CallbackQuery

import memory  # SQLite memory module
import island_runtime

# Ճշգրիտ բեռնում ենք .env ֆայլը
SOURCE_DIR = Path(__file__).resolve().parent
BASE_DIR = Path(os.environ.get("JARVIS_STATE_DIR", str(SOURCE_DIR))).expanduser()
BASE_DIR.mkdir(parents=True, exist_ok=True)
BASE_DIR.chmod(0o700)
load_dotenv(dotenv_path=os.environ.get("JARVIS_ENV_FILE", str(SOURCE_DIR / ".env")))
memory.configure(BASE_DIR / "memory.sqlite3")

# --- LOGGING SETUP ---
logging.basicConfig(
    level=logging.INFO,
    format="%(asctime)s [%(levelname)s] %(name)s: %(message)s",
    handlers=[logging.StreamHandler()]
)
logger = logging.getLogger("JarvisBot")

BOT_TOKEN = os.getenv("BOT_TOKEN")
ALLOWED_USER_ID = int(os.getenv("ALLOWED_USER_ID", 0))
LOCAL_MODEL = os.getenv("LOCAL_MODEL", "gemma2:2b")

OPENROUTER_API_KEY = os.getenv("OPENROUTER_API_KEY", "")

# --- API ENDPOINTS & MODELS ---
OLLAMA_URL = "http://localhost:11434/api/generate"
OPENROUTER_URL = "https://openrouter.ai/api/v1/chat/completions"

OPENROUTER_FREE_MODELS = [
    "deepseek/deepseek-chat"
]

DOWNLOAD_DIR = str(BASE_DIR / "downloads")
os.makedirs(DOWNLOAD_DIR, exist_ok=True)

bot = Bot(token=BOT_TOKEN)
dp = Dispatcher()

codex_bridge = island_runtime.bridge or CodexBridge(
    state_path=BASE_DIR / "codex_state.sqlite3",
    command=os.getenv("CODEX_COMMAND", "codex"),
    project=os.getenv("CODEX_PROJECT_DIR", ""),
    timeout=os.getenv("CODEX_TIMEOUT", "900"),
    model=os.getenv("CODEX_MODEL", ""),
    sandbox=os.getenv("CODEX_SANDBOX", "workspace-write"),
)

active_sessions = {}
SESSION_TIMEOUT = 30 * 60  
last_found_path = {}

def is_owner(message: types.Message) -> bool:
    return (ALLOWED_USER_ID > 0 and message.from_user is not None
            and message.from_user.id == ALLOWED_USER_ID and message.chat.type == "private"
            and message.chat.id == ALLOWED_USER_ID)

def _system_status_base() -> str:
    cpu_usage = psutil.cpu_percent(interval=1)
    ram = psutil.virtual_memory()
    disk = psutil.disk_usage('/')
    battery = psutil.sensors_battery()
    
    bat_str = f"{battery.percent}% ({'Լիցքավորվում է' if battery.power_plugged else 'Մարտկոցով'})" if battery else "N/A"

    status_text = (
        "💻 **NixOS System Status**\n\n"
        f"⚙️ CPU: {cpu_usage}%\n"
        f"🧠 RAM: {ram.percent}% ({ram.used // (1024**2)}MB / {ram.total // (1024**2)}MB)\n"
        f"💾 NVMe Disk: {disk.percent}% ({disk.free // (1024**3)}GB ազատ)\n"
        f"🔋 Մարտկոց: {bat_str}\n"
    )
    
    return status_text

async def get_system_status() -> str:
    status_text = await asyncio.to_thread(_system_status_base)
    try:
        code, gpu_out, _ = await capture(
            ["nvidia-smi", "--query-gpu=utilization.gpu,memory.used,memory.total", "--format=csv,noheader,nounits"],
            timeout=3, maximum=1024)
        if code:
            raise ValueError("GPU diagnostic unavailable")
        gpu_util, gpu_mem_used, gpu_mem_total = gpu_out.strip().split(',')
        status_text += f"🎮 GPU: {gpu_util.strip()}% (VRAM: {gpu_mem_used.strip()}MB / {gpu_mem_total.strip()}MB)\n"
    except Exception:
        status_text += "🎮 GPU: Integrated / Off\n"
    return status_text

def get_top_processes() -> str:
    processes = sorted(psutil.process_iter(['pid', 'name', 'cpu_percent', 'memory_percent']),
                       key=lambda p: p.info['cpu_percent'], reverse=True)[:5]
    res = "🔥 **Top 5 Ծանր Պրոցեսները (CPU):**\n\n"
    for p in processes:
        res += f"• `{p.info['name']}` (PID: {p.info['pid']}) — CPU: {p.info['cpu_percent']}% | RAM: {p.info['memory_percent']:.1f}%\n"
    return res

async def check_service_status(service_name: str) -> str:
    try:
        _, status, _ = await capture(["systemctl", "is-active", "--", service_name], timeout=10, maximum=16384)
        _, details, error = await capture(["systemctl", "status", "--no-pager", "-n", "5", "--", service_name], timeout=10, maximum=16384)
        return f"Service: {service_name}\nStatus: {status.strip()}\n\n{(details or error)[:3500]}"
    except Exception:
        return "Սերվիսի վիճակը հնարավոր չեղավ ստանալ։"

async def get_service_logs(service_name: str, lines: int = 20) -> str:
    try:
        _, logs, error = await capture(["journalctl", "-u", service_name, "-n", str(max(1,min(lines,100))), "--no-pager"], timeout=10, maximum=16384)
        return (logs or error or "Լոգեր չեն հայտնաբերվել։")[-3800:]
    except Exception:
        return "Լոգերը հնարավոր չեղավ ստանալ։"

async def run_bash_command(cmd: str) -> str:
    try:
        code, output, error = await capture(cmd, shell=True)
        sections = []
        if output:
            sections.append("STDOUT:\n" + output)
        if error:
            sections.append("STDERR:\n" + error)
        sections.append(f"Exit code: {code}")
        return "\n\n".join(sections)
    except asyncio.TimeoutError:
        return "Հրամանի կատարման 30 վայրկյանը սպառվեց. պատկանող գործընթացները կանգնեցված են։"
    except Exception:
        return "Հրամանը հնարավոր չեղավ գործարկել։"

# --- MULTI-AI CASCADE ENGINES ---

async def ask_openrouter_auto(full_prompt: str) -> tuple[str, str]:
    headers = {
        "Authorization": f"Bearer {OPENROUTER_API_KEY}",
        "Content-Type": "application/json",
        "HTTP-Referer": "https://github.com/jarvis-bot",
        "X-Title": "Jarvis Bot"
    }
    for model_name in OPENROUTER_FREE_MODELS:
        payload = {
            "model": model_name,
            "messages": [{"role": "user", "content": full_prompt}]
        }
        try:
            async with aiohttp.ClientSession() as session:
                async with session.post(OPENROUTER_URL, json=payload, headers=headers, timeout=15) as resp:
                    if resp.status == 200:
                        data = await resp.json()
                        used_model = data.get("model", model_name)
                        return data["choices"][0]["message"]["content"], used_model
                    else:
                        logger.warning(f"OpenRouter [{model_name}] status: {resp.status}")
        except Exception as e:
            logger.warning(f"OpenRouter [{model_name}] error: {e}")
            continue
    raise Exception("OpenRouter-ի բոլոր մոդելներն անհասանելի են:")

async def ask_ollama_local(full_prompt: str) -> str:
    payload = {
        "model": LOCAL_MODEL,
        "prompt": full_prompt,
        "stream": False,
        "keep_alive": -1,
        "options": {"num_predict": 300, "temperature": 0.6}
    }
    async with aiohttp.ClientSession() as session:
        async with session.post(OLLAMA_URL, json=payload, timeout=60) as resp:
            if resp.status == 200:
                data = await resp.json()
                return data.get("response", "Սխալ Local Ollama պատասխանում։")
            else:
                raise Exception(f"Ollama status code: {resp.status}")

async def get_smart_ai_response(user_id: int, prompt: str, chat_id: int) -> str:
    history = memory.get_recent_history(user_id, limit=6)
    facts = memory.get_all_user_facts(user_id)
    facts_str = f"\nՀիշվող փաստեր օգտատիրոջ մասին: {facts}\n" if facts else ""
    
    system_instruction = (
        "Դու Jarvis-ն ես՝ Տիգրանի անձնական AI ասիստենտը NixOS համակարգում։ "
        f"{facts_str}"
        "Պատասխանիր այն լեզվով, որով գրել է օգտատերը (հայերեն, ռուսերեն կամ անգլերեն)։ "
        "Խոսիր ընկերական, հակիճ, իսկ կոդ գրելիս տուր բարձրորակ C/C++/Python/Nix կոդ։"
    )
    
    context_text = ""
    for item in history:
        role_label = "User" if item["role"] == "user" else "Jarvis"
        context_text += f"{role_label}: {item['content']}\n"
        
    full_prompt = f"{system_instruction}\n{context_text}User: {prompt}\nJarvis:"

    # 1. 🌐 Tier 1: OpenRouter API (DeepSeek Online)
    if OPENROUTER_API_KEY:
        try:
            logger.info("Փորձում եմ OpenRouter...")
            ans, used_model = await ask_openrouter_auto(full_prompt)
            memory.add_message(user_id, "user", prompt)
            memory.add_message(user_id, "assistant", ans)
            return f"🌐 (Online — OpenRouter: {used_model})\n\n{ans}"
        except Exception as e:
            logger.warning(f"OpenRouter ձախողվեց, անցնում եմ Ollama-ին: {e}")

    # 2. 💻 Tier 2: Offline Local (Ollama Gemma2)
    try:
        logger.info(f"Օգտագործում եմ Local Ollama ({LOCAL_MODEL})...")
        ans = await ask_ollama_local(full_prompt)
        memory.add_message(user_id, "user", prompt)
        memory.add_message(user_id, "assistant", ans)
        return f"💻 (Offline Local — {LOCAL_MODEL})\n\n{ans}"
    except Exception as e:
        logger.error(f"Both AI engines failed: {e}")
        return f"❌ Սխալ և՛ Online, և՛ Local AI-ների հետ: {e}"

# --- COMMAND HANDLERS & CALLBACKS ---

@dp.message(CommandStart())
async def start_handler(message: types.Message):
    if not is_owner(message):
        return
    await message.answer("Բարև, Տիգրան։ Jarvis Multi-AI Cascade Engine-ը պատրաստ է։")

@dp.message(Command("menu"))
async def menu_cmd(message: types.Message):
    if not is_owner(message):
        return
    keyboard = InlineKeyboardMarkup(inline_keyboard=[
        [
            InlineKeyboardButton(text="💤 Hibernate", callback_data="cmd_hibernate"),
            InlineKeyboardButton(text="🔄 Reboot", callback_data="cmd_reboot"),
            InlineKeyboardButton(text="🔌 Shutdown", callback_data="cmd_shutdown")
        ],
        [
            InlineKeyboardButton(text="💻 Status", callback_data="cmd_status"),
            InlineKeyboardButton(text="🔥 Top Processes", callback_data="cmd_top")
        ]
    ])
    await message.answer("🛠 **Ընտրիր հրամանը մենյուից (կկատարվի միանգամից):**", reply_markup=keyboard, parse_mode="Markdown")

@dp.callback_query()
async def callback_handler(query: CallbackQuery):
    if (ALLOWED_USER_ID <= 0 or query.from_user.id != ALLOWED_USER_ID
            or query.message is None or query.message.chat.type != "private"
            or query.message.chat.id != ALLOWED_USER_ID):
        await query.answer("❌ Թույլտվություն չկա:", show_alert=True)
        return

    data = query.data
    await query.answer()

    if data == "cmd_hibernate":
        await query.message.answer("💤 Անցնում եմ Hibernate ռեժիմի...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl hibernate")
    elif data == "cmd_reboot":
        await query.message.answer("🔄 Վերագործարկվում է...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl reboot")
    elif data == "cmd_shutdown":
        await query.message.answer("🔌 Անջատվում է...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl poweroff")
    elif data == "cmd_status":
        await query.message.answer(await get_system_status(), parse_mode=None)
    elif data == "cmd_top":
        await query.message.answer(await asyncio.to_thread(get_top_processes), parse_mode=None)

@dp.message(Command("exec"))
async def exec_cmd(message: types.Message):
    if not is_owner(message):
        return
    parts = message.text.strip().split(maxsplit=1)
    if len(parts) < 2:
        await message.answer("⚠️ Նշիր հրամանը: `/exec ls -la`", parse_mode="Markdown")
        return
    command_text = parts[1].strip()
    res = await run_bash_command(command_text)
    if len(res) > 4000:
        res = res[:3900] + "\n...\n⚠️ [Ելքային տեքստը կտրվել է]"
    await message.answer(res, parse_mode=None)

@dp.message(Command("fact"))
async def fact_cmd(message: types.Message):
    if not is_owner(message):
        return
    parts = message.text.split(maxsplit=2)
    if len(parts) < 3:
        await message.answer("⚠️ Օգտագործումը: `/fact [բանալի] [արժեք]`", parse_mode="Markdown")
        return
    fact_key = parts[1].strip()
    fact_value = parts[2].strip()
    memory.set_user_fact(message.from_user.id, fact_key, fact_value)
    await message.answer(f"💾 Հիշեցի փաստը:\n🔑 **{fact_key}** = `{fact_value}`", parse_mode="Markdown")

@dp.message(Command("backup"))
async def backup_cmd(message: types.Message):
    if not is_owner(message):
        return
    await message.answer("📦 Ստեղծում եմ նախագծի բեքափը...")
    res = await run_bash_command("tar -czf /home/tigran/backup_jarvis.tar.gz /home/tigran/JarvisYnger")
    await message.answer(f"✅ Բեքափը պատրաստ է:\n{res}", parse_mode="Markdown")

@dp.message(Command("status"))
async def status_cmd(message: types.Message):
    if is_owner(message):
        await message.answer(await get_system_status(), parse_mode=None)

@dp.message(Command("top"))
async def top_cmd(message: types.Message):
    if is_owner(message):
        await message.answer(await asyncio.to_thread(get_top_processes), parse_mode=None)

@dp.message(Command("service"))
async def service_cmd(message: types.Message):
    if not is_owner(message):
        return
    parts = message.text.strip().split(maxsplit=1)
    if len(parts) < 2:
        await message.answer("⚠️ Նշիր սերվիսի անունը: `/service ollama`", parse_mode="Markdown")
        return
    await bot.send_chat_action(chat_id=message.chat.id, action="typing")
    response = await check_service_status(parts[1].strip())
    await message.answer(response, parse_mode=None)

@dp.message(Command("logs"))
async def logs_cmd(message: types.Message):
    if not is_owner(message):
        return
    parts = message.text.strip().split()
    if len(parts) < 2:
        await message.answer("⚠️ Նշիր սերվիսի անունը: `/logs ollama`", parse_mode="Markdown")
        return
    service_name = parts[1].strip()
    lines = int(parts[2]) if len(parts) > 2 and parts[2].isdigit() else 20
    await bot.send_chat_action(chat_id=message.chat.id, action="typing")
    response = await get_service_logs(service_name, lines)
    await message.answer(response, parse_mode=None)

@dp.message(Command("clear"))
async def clear_cmd(message: types.Message):
    if is_owner(message):
        memory.clear_history(message.from_user.id)
        await message.answer("🧹 Զրույցների պատմությունը մաքրվեց SQLite բազայից։")

@dp.message(Command("hibernate"))
async def hibernate_cmd(message: types.Message):
    if is_owner(message):
        await message.answer("💤 Անցնում եմ Hibernate ռեժիմի...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl hibernate")

@dp.message(Command("reboot"))
async def reboot_cmd(message: types.Message):
    if is_owner(message):
        await message.answer("🔄 Վերագործարկվում է...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl reboot")

@dp.message(Command("shutdown"))
async def shutdown_cmd(message: types.Message):
    if is_owner(message):
        await message.answer("🔌 Անջատվում է...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl poweroff")

@dp.message(Command("scan"))
async def scan_files_cmd(message: types.Message):
    if not is_owner(message):
        return
    parts = message.text.strip().split(maxsplit=1)
    query = parts[1].strip() if len(parts) > 1 else "Documents"
    target_dir = query if query.startswith('/') else os.path.join(str(Path.home()), query)
    if not os.path.exists(target_dir):
        await message.answer(f"❌ Պանակը գոյություն չունի: `{query}`", parse_mode="Markdown")
        return
    try:
        def collect():
            found = []
            deadline = time.monotonic() + 10
            for root, dirs, files in os.walk(target_dir):
                if time.monotonic() > deadline:
                    break
                for file in files:
                    if file.endswith(('.c', '.h', '.cpp', '.py', '.asm', '.txt')):
                        found.append(f"📄 `{os.path.relpath(os.path.join(root, file), target_dir)}`")
                        if len(found) >= 40:
                            return found
            return found
        c_files = await asyncio.to_thread(collect)
        if not c_files:
            await message.answer(f"⚠️ Ֆայլեր չեն հայտնաբերվել։", parse_mode="Markdown")
            return
        res = f"🔍 **Ֆայլեր `{target_dir}` պանակում:**\n\n" + "\n".join(c_files[:40])
        await message.answer(res, parse_mode=None)
    except Exception as e:
        await message.answer(f"❌ Սխալ: {e}")

@dp.message(Command("find"))
async def find_command(message: types.Message):
    if not is_owner(message):
        return
    parts = message.text.strip().split(maxsplit=1)
    if len(parts) < 2:
        await message.answer("⚠️ Գրիր որոնման բառը: `/find .asm`", parse_mode="Markdown")
        return
    query = parts[1].strip()
    user_id = message.from_user.id
    try:
        output = ""
        locate = shutil.which("locate")
        if locate:
            _, output, _ = await capture([locate, "-i", "--", query], timeout=5, maximum=16384)
        if not output:
            _, output, _ = await capture(["find", str(Path.home()), "-iname", "*" + query + "*", "-print"], timeout=8, maximum=16384)
        output = "\n".join(output.splitlines()[:35])
        if not output:
            await message.answer(f"❌ Ոչինչ չգտնվեց: `{query}`", parse_mode="Markdown")
            return
        found_paths = [p for p in output.split('\n') if p]
        if len(found_paths) == 1:
            last_found_path[user_id] = found_paths[0]
            await message.answer(f"🎯 **Գտնվեց:**\n📍 `{found_paths[0]}`\nՈւղարկելու համար գրիր՝ `/send`", parse_mode="Markdown")
        else:
            res = f"🔍 **Արդյունքներ (`{query}`):**\n\n"
            for i, p in enumerate(found_paths[:25], 1):
                res += f"{i}. `{p}`\n"
            last_found_path[user_id] = found_paths[0]
            await message.answer(res, parse_mode=None)
    except Exception as e:
        await message.answer(f"❌ Սխալ որոնման ժամանակ: {e}")

@dp.message(Command("send"))
async def send_command(message: types.Message):
    if not is_owner(message):
        return
    user_id = message.from_user.id
    parts = message.text.strip().split(maxsplit=1)
    target_path = parts[1].strip() if len(parts) > 1 else last_found_path.get(user_id)
    if not target_path or not os.path.exists(target_path):
        await message.answer("⚠️ Ուղին գոյություն չունի կամ որոնում չես արել։", parse_mode="Markdown")
        return
    try:
        with tempfile.TemporaryDirectory(prefix="jarvis-send-", dir=BASE_DIR) as temporary:
            send_path = target_path
            if os.path.isdir(target_path):
                folder = Path(target_path).resolve()
                archive_path = Path(temporary) / "folder.tar.gz"
                code, _, _ = await capture(["tar", "-czf", str(archive_path), "-C", str(folder.parent), "--", folder.name])
                if code:
                    await message.answer("Պանակի արխիվը հնարավոր չեղավ պատրաստել։", parse_mode=None)
                    return
                send_path = str(archive_path)
            input_file = types.FSInputFile(send_path)
            await message.answer_document(document=input_file, caption=os.path.basename(send_path), parse_mode=None)
    except Exception:
        await message.answer("Ֆայլը հնարավոր չեղավ ուղարկել։", parse_mode=None)

@dp.message(F.document)
async def download_document_handler(message: types.Message):
    if not is_owner(message):
        return
    doc = message.document
    name = Path(doc.file_name or "file").name
    file_path = os.path.join(DOWNLOAD_DIR, "file" if name in ("", ".", "..") else name)
    tg_file = await bot.get_file(doc.file_id)
    await bot.download_file(tg_file.file_path, destination=file_path)
    await message.answer(f"✅ Պահպանվեց:\n📁 `{file_path}`", parse_mode="Markdown")

@dp.message(F.photo)
async def download_photo_handler(message: types.Message):
    if not is_owner(message):
        return
    photo = message.photo[-1]
    file_path = os.path.join(DOWNLOAD_DIR, f"photo_{int(time.time())}.jpg")
    tg_file = await bot.get_file(photo.file_id)
    await bot.download_file(tg_file.file_path, destination=file_path)
    await message.answer(f"🖼️ Նկարը պահպանվեց:\n📁 `{file_path}`", parse_mode="Markdown")

async def answer_island_tool(message, text, *, voice=False):
    handler = island_runtime.telegram_tools.get()
    if handler is None:
        return False
    if not is_owner(message):
        return True
    try:
        answer = handler(message, text, voice=voice)
    except PermissionError:
        return True
    if answer is None:
        return False
    for start in range(0, len(answer), 2000):
        await message.answer(answer[start:start + 2000], parse_mode=None)
    return True


# Island tools precede both backend choices. Explicit bot commands retain
# their normal handlers, including /codex when its argument resembles a tool.
@dp.message(F.text)
async def island_tool_text(message):
    from aiogram.dispatcher.event.bases import SkipHandler
    if message.text.startswith("/") and message.text.split(maxsplit=1)[0] not in ("/help", "/math"):
        raise SkipHandler()
    if not await answer_island_tool(message, message.text):
        raise SkipHandler()


# Register before the legacy text/keyword handler.
answer_codex = register_codex_handlers(dp, bot, ALLOWED_USER_ID, codex_bridge)

@dp.message(F.voice)
async def voice_message_handler(message: types.Message):
    if not is_owner(message):
        return
    voice = message.voice
    if voice.duration > 60 or (voice.file_size or 0) > 5 * 1024 * 1024:
        await message.answer("Ուղարկիր մինչև60վայրկյան և5MiB ձայնային հաղորդագրություն։", parse_mode=None)
        return
    if island_runtime.transcribe is None:
        await message.answer("Ձայնային մուտքը միացրու Island-ի Jarvis կարգավորումներից։", parse_mode=None)
        return
    try:
        with tempfile.TemporaryDirectory(prefix="jarvis-voice-", dir=BASE_DIR) as temporary:
            path = Path(temporary) / "voice.ogg"
            await bot.download(voice, destination=path)
            if path.stat().st_size > 5 * 1024 * 1024:
                await message.answer("Ձայնային ֆայլը չափազանց մեծ է։", parse_mode=None)
                return
            text = await island_runtime.transcribe(path)
        if not text:
            await message.answer("Խոսքը չճանաչվեց։ Ստուգիր մոդելի լեզուն կամ ուղարկիր տեքստ։", parse_mode=None)
            return
        await message.answer("🎙 " + text, parse_mode=None)
        if not await answer_island_tool(message, text, voice=True):
            await answer_codex(message, text)
    except asyncio.CancelledError:
        raise
    except Exception:
        await message.answer("Ձայնային հաղորդագրությունը չստացվեց մշակել։ Ստուգիր ընտրված ձայնային ծառայությունը, դրա կարգավորումները և ffmpeg-ը, կամ ուղարկիր տեքստ։", parse_mode=None)

@dp.message(F.text)
async def message_handler(message: types.Message):
    if not is_owner(message):
        return
    text = message.text.lower()
    user_id = message.from_user.id
    current_time = time.time()
    
    command = " ".join(text.split()).rstrip(".!։")
    if command in ("nixos-rebuild", "nixos-rebuild switch", "թարմացրու նոութբուքս", "թարմացրu նոութբուքս"):
        await message.answer("🔄 Գործարկում եմ nixos-rebuild switch...")
        res = await run_bash_command("sudo nixos-rebuild switch --flake /etc/nixos/#nixos")
        await message.answer(res, parse_mode=None)
        return

    if command in ("hibernate", "հիբեռնեյթ", "քնեցրու", "քնեցրա", "քնի", "քնեցրու նոութբուքս"):
        await message.answer("💤 Անցնում եմ Hibernate ռեժիմի...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl hibernate")
        return

    if command in ("shutdown", "անջատի", "անջատիր", "անջատա", "անջատիր նոութբուքս"):
        await message.answer("🔌 Անջատում եմ նոութբուքը...")
        await run_bash_command("sudo /run/current-system/sw/bin/systemctl poweroff")
        return

    if any(k in text for k in ["status", "ստատուս", "վիճակ", "nout", "նոութ", "ram", "cpu", "gpu"]):
        await message.answer(await get_system_status(), parse_mode=None)
        return

    if any(k in text for k in ["top", "պրոցես", "ծանր", "ինչ ա աշխատում"]):
        await message.answer(await asyncio.to_thread(get_top_processes), parse_mode=None)
        return

    is_reply = (message.reply_to_message and message.reply_to_message.from_user
                and message.reply_to_message.from_user.id == bot.id)
    is_named = "jarvis" in text or "ջարվիս" in text
    is_session_active = current_time < active_sessions.get(user_id, 0)

    if is_named or is_reply:
        active_sessions[user_id] = current_time + SESSION_TIMEOUT
    elif not is_session_active:
        return
    else:
        active_sessions[user_id] = current_time + SESSION_TIMEOUT

    await bot.send_chat_action(chat_id=message.chat.id, action="typing")
    answer = await get_smart_ai_response(user_id, message.text, message.chat.id)
    
    # Փորձում ենք ուղարկել Markdown-ով, սխալի դեպքում՝ պարզ տեքստով
    try:
        await message.answer(answer, parse_mode="Markdown")
    except Exception:
        await message.answer(answer)

async def set_main_menu(bot: Bot):
    engine = getattr(codex_bridge, "engine", "codex")
    name = "Hermes" if engine == "hermes" else "Codex"
    main_menu_commands = [
        BotCommand(command=engine, description=f"🛠 {name} · առաջադրանք կամ օգնություն"),
        BotCommand(command="project", description="📂 Ընտրել նախագիծը"),
        BotCommand(command="ai", description="🧠 Տեսնել AI ռեժիմը"),
        BotCommand(command=engine + "_reset", description=f"🧹 Նոր զրույց · {name}"),
        BotCommand(command=engine + "_cancel", description="⏹ Դադարեցնել ընթացիկ հարցումը"),
        BotCommand(command="menu", description="🛠 Բացել ինտերակտիվ inline մենյուն"),
        BotCommand(command="exec", description="⚡ Կատարել Bash հրաման"),
        BotCommand(command="fact", description="💾 Հիշել փաստ"),
        BotCommand(command="backup", description="📦 Ստեղծել նախագծի բեքափ"),
        BotCommand(command="scan", description="📂 Սկանավորել պանակը"),
        BotCommand(command="find", description="🔎 Գտնել ֆայլը"),
        BotCommand(command="send", description="📤 Ուղարկել ֆայլը/պանակը"),
        BotCommand(command="status", description="💻 Համակարգի վիճակը"),
        BotCommand(command="top", description="🔥 Top 5 պրոցեսները"),
        BotCommand(command="service", description="⚙️ Ստուգել սերվիսը"),
        BotCommand(command="logs", description="📜 Նայել լոգերը"),
        BotCommand(command="clear", description="🧹 Մաքրել պատմությունը"),
        BotCommand(command="hibernate", description="💤 Hibernate"),
        BotCommand(command="reboot", description="🔄 Reboot"),
        BotCommand(command="shutdown", description="🔌 Shutdown"),
    ]
    await bot.set_my_commands(main_menu_commands, scope=BotCommandScopeDefault())

async def main():
    await set_main_menu(bot)
    logger.info("Jarvis Clean Engine Ready...")
    try:
        await dp.start_polling(bot)
    finally:
        await codex_bridge.cancel()
        await bot.session.close()

if __name__ == "__main__":
    asyncio.run(main())
