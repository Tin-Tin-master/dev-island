"""Exercise the setup script with fake Nix and login commands and an isolated HOME."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


SCRIPT = Path(__file__).resolve().parents[2] / "scripts/install-hermes.sh"
REVISION = "a6d60eda2aa6d0bf59189a79647ca8e35600a141"
FLAKE = f"github:NousResearch/hermes-agent/{REVISION}#minimal.hermesVenv"


class HermesInstallerTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.home = Path(directory.name)
        self.bin = self.home / "bin"
        self.bin.mkdir()
        self.package = self.home / "package"
        (self.package / "bin").mkdir(parents=True)
        self.link = self.home / ".local/share/dev-island/hermes-agent"
        self.log = self.home / "calls"
        self.env = {"PATH": str(self.bin) + os.pathsep + os.environ["PATH"],
                    "HOME": str(self.home), "FIXTURE_LOG": str(self.log),
                    "FIXTURE_PACKAGE": str(self.package), "FIXTURE_FLAKE": FLAKE}
        self.make_command(self.bin / "nix", """
test "$1" = --extra-experimental-features && test "$2" = 'nix-command flakes'
shift 2
case "$1" in
    eval) test "$2" = --offline && test "$3" = --raw && test "$4" = "${FIXTURE_FLAKE}.outPath"
          echo eval >> "$FIXTURE_LOG"
          test -z "${FIXTURE_CACHE_MISS:-}" && echo "$FIXTURE_PACKAGE" ;;
    build) test "$2" = "$FIXTURE_FLAKE" && test "$3" = --out-link
           ln -sfn "$FIXTURE_PACKAGE" "$4"
           echo build >> "$FIXTURE_LOG" ;;
    *) exit 2 ;;
esac
""")
        self.make_command(self.package / "bin/python3", """
case "$2" in
    *get_codex_auth_status*) echo "${FIXTURE_STATUS:-missing}" ;;
    *'from run_agent import AIAgent'*) echo import >> "$FIXTURE_LOG" ;;
    *) exit 2 ;;
esac
""")
        self.make_command(self.package / "bin/hermes", 'echo "$*" >> "$FIXTURE_LOG"')

    def make_command(self, path, body):
        # Use the current shell path, also in pure Nix build sandboxes.
        path.write_text(f"#!{shutil.which('bash')}\nset -eu\n" + body + "\n")
        path.chmod(0o700)

    def invoke(self, *args, extra=None, stdin=None):
        self.log.write_text("")
        result = subprocess.run([shutil.which("bash"), str(SCRIPT), *args],
                                stdin=stdin or subprocess.DEVNULL, capture_output=True,
                                text=True, env={**self.env, **(extra or {})})
        self.assertEqual(result.returncode, 0, result.stderr)
        return self.log.read_text().splitlines()

    def test_pinned_runtime_is_reused_without_rebuild_or_login(self):
        self.assertEqual(self.invoke(), ["build", "import"])
        self.assertEqual(self.invoke("--connect", extra={"FIXTURE_STATUS": "connected"}),
                         ["eval", "import"])
        self.assertEqual(self.invoke(extra={"FIXTURE_CACHE_MISS": "1"}), ["eval", "build", "import"])

    def test_explicit_browser_and_upstream_default(self):
        self.assertEqual(self.invoke("--connect=browser"), ["build", "import", "auth add openai-codex --browser"])
        self.assertEqual(self.invoke("--connect=default", extra={"DISPLAY": ":0"}),
                         ["eval", "import", "auth add openai-codex"])
        self.assertEqual(self.invoke("--connect", extra={"SSH_CONNECTION": "test", "DISPLAY": ":0"}),
                         ["eval", "import", "auth add openai-codex"])
