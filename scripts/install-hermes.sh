#!/usr/bin/env bash
# Install the upstream Python runtime that Dev Island uses for Hermes chat.
set -euo pipefail

usage() {
    echo 'Usage: bash scripts/install-hermes.sh [--connect|--connect=browser|--connect=default]'
    echo '  --connect          Use browser sign-in on a local graphical desktop.'
    echo '  --connect=browser  Request browser sign-in explicitly.'
    echo '  --connect=default  Use the Hermes login preference (device code by default).'
}

if [[ $# -gt 1 ]]; then usage >&2; exit 2; fi
mode=${1-}
case "$mode" in
    ''|--connect|--connect=browser|--connect=default) ;;
    --help|-h) usage; exit 0 ;;
    *) usage >&2; exit 2 ;;
esac

data_home=${XDG_DATA_HOME:-"$HOME/.local/share"}
if [[ "$data_home" != /* ]]; then
    data_home="$HOME/.local/share"
fi
install_dir="$data_home/dev-island"
runtime="$install_dir/hermes-agent"
revision=a6d60eda2aa6d0bf59189a79647ca8e35600a141
flake="github:NousResearch/hermes-agent/${revision}#minimal.hermesVenv"
nix_cmd=(nix --extra-experimental-features 'nix-command flakes')

mkdir -p "$install_dir"
if [[ -e "$runtime" && ! -L "$runtime" ]]; then
    echo "The installation path already contains a file or directory: $runtime" >&2
    exit 1
fi

# A previous release may already link the same pinned Nix output. Resolve its
# identity from the local flake cache before falling back to a regular build.
reuse=false
if [[ -L "$runtime" && -x "$runtime/bin/hermes" && -x "$runtime/bin/python3" ]]; then
    if expected=$("${nix_cmd[@]}" eval --offline --raw "${flake}.outPath" 2>/dev/null) &&
            [[ -n "$expected" && "$runtime" -ef "$expected" ]]; then
        reuse=true
    fi
fi
if [[ "$reuse" == false ]]; then
    "${nix_cmd[@]}" build "$flake" --out-link "$runtime" --option cores 2
fi
test -x "$runtime/bin/hermes"
"$runtime/bin/python3" -c 'from run_agent import AIAgent'
printf 'Hermes Agent v0.23.6 is ready at %s\n' "$runtime"

if [[ -z "$mode" ]]; then exit 0; fi
status=$("$runtime/bin/python3" -c 'from hermes_cli.auth import get_codex_auth_status; print("connected" if get_codex_auth_status().get("logged_in") else "missing")')
if [[ "$status" == connected ]]; then
    echo "Hermes already has a ChatGPT login."
    exit 0
fi

login=(auth add openai-codex)
if [[ "$mode" == --connect=browser ]] ||
        [[ "$mode" == --connect && -t 0 && -n "${WAYLAND_DISPLAY:-}${DISPLAY:-}" &&
           -z "${SSH_CONNECTION:-}${SSH_TTY:-}${SSH_CLIENT:-}" ]]; then
    login+=(--browser)
fi
exec "$runtime/bin/hermes" "${login[@]}"
