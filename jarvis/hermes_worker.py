"""Run the installed Hermes AIAgent in its own Python environment and process group."""
import json
import os
import sys


def failure_kind(error):
    status = getattr(error, "status_code", None)
    if status in (401, 403):
        return "auth"
    if status == 429:
        return "limit"
    if status == 404:
        return "model"
    description = str(error).lower()[:2048]
    if any(word in description for word in ("unauthorized", "authentication", "not logged in",
            "no codex", "login", "log in", "codex credentials", "refresh token", "401")):
        return "auth"
    if any(word in description for word in ("rate limit", "usage limit", "quota", "429")):
        return "limit"
    if "model" in description and any(word in description for word in ("not found", "not supported", "unavailable")):
        return "model"
    if any(word in description for word in ("connection", "timed out", "timeout", "network")):
        return "network"
    return "provider"


def selected_model(requested):
    if requested:
        return requested
    from hermes_cli.config import load_config_readonly
    config = load_config_readonly().get("model", {})
    if isinstance(config, dict) and config.get("provider") == "openai-codex":
        configured = config.get("default")
        if isinstance(configured, str) and configured.strip():
            return configured.strip()
    # The upstream no-token catalog starts with the user's Codex configuration
    # and locally available model hints, without a network discovery round-trip.
    from hermes_cli.codex_models import get_codex_model_ids
    models = get_codex_model_ids()
    return models[0] if models else ""


def chat_agent(request, emit):
    from hermes_cli.runtime_provider import resolve_runtime_provider
    from run_agent import AIAgent

    model = selected_model(request["model"])
    if not model:
        raise ValueError("model unavailable")
    emit("progress", stage="auth")
    runtime = resolve_runtime_provider(requested="openai-codex", target_model=model)
    if runtime.get("provider") != "openai-codex":
        raise ValueError("unsupported Hermes provider")

    full = request["access"] == "danger-full-access"
    agent = AIAgent(
        provider="openai-codex", requested_provider="openai-codex",
        api_mode="codex_responses", base_url=runtime["base_url"], api_key=runtime["api_key"],
        model=model, reasoning_config={"effort": "low", "enabled": True},
        session_id=request["session"], cwd=os.getcwd(),
        enabled_toolsets=["file", "terminal"] if full else [],
        max_iterations=16, run_budget_seconds=request["budget"],
        quiet_mode=True, skip_context_files=True, load_soul_identity=False,
        skip_memory=True, skip_background_review=True, fallback_model={},
    )
    if (agent.provider != "openai-codex" or agent.api_mode != "codex_responses"
            or (not full and agent.tools)):
        agent.close()
        raise ValueError("unsupported Hermes runtime policy")
    return agent


def main():
    # Only our JSON protocol writes to the parent's stdout. Upstream libraries
    # and any inherited child-process diagnostics cannot corrupt its framing.
    pipe = os.fdopen(os.dup(1), "w", encoding="utf-8", buffering=1)
    requests = os.fdopen(os.dup(0), "rb")
    with open(os.devnull, "rb") as empty:
        os.dup2(empty.fileno(), 0)
    os.dup2(2, 1)
    agent = None
    try:
        for line in requests:
            request = json.loads(line)
            turn = request["turn"]
            def emit(event, **fields):
                print(json.dumps({"event": event, "turn": turn, **fields}, ensure_ascii=False),
                      file=pipe, flush=True)
            try:
                if agent is None:
                    agent = chat_agent(request, emit)
                def text_delta(text):
                    if isinstance(text, str) and text:
                        emit("delta", text=text)
                def tool_event(event_type, *args, **kwargs):
                    if event_type == "tool.started":
                        emit("progress", stage="tool")
                agent.stream_delta_callback = text_delta
                agent.tool_progress_callback = tool_event
                emit("progress", stage="waiting")
                result = agent.run_conversation(user_message=request["prompt"],
                                                conversation_history=request["history"])
                if (not isinstance(result, dict) or result.get("failed") or result.get("interrupted")
                        or result.get("completed") is False or result.get("partial")):
                    detail = result.get("error") if isinstance(result, dict) else None
                    emit("error", code=failure_kind(detail) if detail else "incomplete")
                    return
                answer = result.get("final_response")
                if not isinstance(answer, str) or not answer.strip():
                    emit("error", code="incomplete")
                    return
                if len(answer) > 16000:
                    emit("error", code="size")
                    return
                emit("result", text=answer)
            except (ImportError, ModuleNotFoundError):
                emit("error", code="runtime")
                return
            except Exception as e:
                code = "unsupported" if str(e).startswith("unsupported Hermes") else failure_kind(e)
                emit("error", code=code)
                return
    finally:
        if agent is not None:
            agent.close()
        requests.close()
        pipe.close()


if __name__ == "__main__":
    main()
