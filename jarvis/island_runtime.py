"""Optional in-process bridge injection; standalone bot.py keeps its old entry point."""
from contextvars import ContextVar

bridge = None
transcribe = None
# Each polled update carries its own callback from the active Island worker.
telegram_tools = ContextVar("jarvis_telegram_tools", default=None)
