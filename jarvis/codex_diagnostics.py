"""Public Codex diagnostics. Only fixed text from this module reaches the UI."""
import re


AUTH = "Codex rejected the login. Check codex login status for this Linux user."
ACCESS = "Codex denied access to this request. Check the selected account, project and model."
LIMIT = "Codex reported an account or rate limit. Check your Codex usage and retry when available."
MODEL = "Codex could not use the selected model. Check the model in Jarvis settings."
NETWORK = "The connection to the Codex provider failed. Check the connection before retrying."
SERVER = "The Codex provider is unavailable. Try again later."
SANDBOX = "Codex rejected or could not start the sandbox. Check the access mode in Jarvis settings."
CONTEXT = "This Codex conversation exceeded its context window."


_ERROR_INFO = {
    "unauthorized": AUTH,
    "sessionBudgetExceeded": LIMIT, "usageLimitExceeded": LIMIT, "rateLimitExceeded": LIMIT,
    "apiKeySpendLimitExceeded": LIMIT, "projectSpendLimitExceeded": LIMIT,
    "organizationSpendLimitExceeded": LIMIT,
    "modelNotFound": MODEL, "sandboxError": SANDBOX, "contextWindowExceeded": CONTEXT,
    "serverOverloaded": SERVER, "internalServerError": SERVER, "flexUnavailable": SERVER,
}
_CONNECTION_ERRORS = (
    "httpConnectionFailed", "responseStreamConnectionFailed",
    "responseStreamDisconnected", "responseTooManyFailedAttempts",
)


def _http_failure(status):
    if type(status) is not int:
        return ""
    if 500 <= status <= 599:
        return SERVER
    return {401: AUTH, 403: ACCESS, 429: LIMIT}.get(status, "")


def provider_failure(error):
    """Classify a Codex protocol error field. Never include its original text."""
    if isinstance(error, dict):
        info = error.get("codexErrorInfo")
        if isinstance(info, str) and info in _ERROR_INFO:
            return _ERROR_INFO[info]
        if isinstance(info, dict):
            for kind in _CONNECTION_ERRORS:
                detail = info.get(kind)
                if isinstance(detail, dict):
                    return _http_failure(detail.get("httpStatusCode")) or NETWORK
        error = error.get("message")
    if not isinstance(error, str):
        return ""
    # Older exec versions provide only a message. Inspect its leading diagnostic,
    # never the appended response body, log context, paths or user-supplied data.
    first = error[:512].strip().lower()
    for method in ("thread/start", "thread/resume"):
        first = first.removeprefix(f"{method}: {method} failed: ")
    first = first.removeprefix("error creating thread: ")
    if first.startswith("failed to load agents.md instructions for environment") and "fs sandbox helper failed" in first:
        return SANDBOX
    match = re.match(r"(?:unexpected (?:http )?status(?: code)?[: ]+|http )(\d{3})\b", first)
    if match:
        return _http_failure(int(match[1]))
    if first.startswith(("unauthorized", "not logged in", "your authentication token", "failed to refresh token")):
        return AUTH
    if first.startswith(("you've hit your usage limit", "you have exceeded your current quota",
                         "rate limit reached", "rate limit exceeded", "usage limit exceeded")):
        return LIMIT
    if first.startswith(("model not found", "the requested model does not exist")):
        return MODEL
    if first.startswith(("stream disconnected before completion", "error sending request for url",
                         "failed to connect to the responses", "network connection failed")):
        return NETWORK
    if first.startswith(("sandbox error", "failed to initialize sandbox", "failed to start sandbox")):
        return SANDBOX
    return ""


def startup_failure(stderr_bytes):
    """Only classify startup diagnostics; the caller retains at most 8 KiB."""
    for line in stderr_bytes[:8192].decode("utf-8", "replace").splitlines():
        if not line.startswith("Error: "):
            continue
        reason = line[7:].lower()
        if (reason.startswith(('`approval_policy =', 'invalid constrained value'))
                and "sandbox_mode" in reason and "requirements" in reason):
            return SANDBOX
        result = provider_failure(reason)
        if result:
            return result
    return ""
