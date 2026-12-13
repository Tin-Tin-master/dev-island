import importlib.util
import contextlib
import errno
import getpass
import io
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
import warnings
from unittest.mock import patch

spec = importlib.util.spec_from_file_location(
    "jarvis_key_setup", Path(__file__).resolve().parents[2] / "scripts/configure-jarvis-gemini.py")
setup = importlib.util.module_from_spec(spec)
spec.loader.exec_module(setup)


class GeminiKeySetupTests(unittest.TestCase):
    def run_main(self, *, key="synthetic-key-" + "x" * 24, failure=None, prompt=None):
        output = io.StringIO()
        save = patch.object(setup, "save_key", side_effect=failure) if failure else contextlib.nullcontext()
        with tempfile.TemporaryDirectory() as directory:
            argv = [spec.origin, "--env-file", str(Path(directory) / ".env")]
            with patch.object(sys, "argv", argv), patch.object(sys.stdin, "isatty", return_value=True), \
                    patch.object(setup.getpass, "getpass", return_value=key, side_effect=prompt), \
                    save, contextlib.redirect_stdout(output):
                result = setup.main()
        self.assertNotIn(key, output.getvalue())
        return result, output.getvalue()

    def test_authorization_key_with_period_is_saved_exactly_and_preserves_bot(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / ".env"
            path.write_text("BOT_TOKEN=preserve\nALLOWED_USER_ID=7\n")
            key = "AQ." + "synthetic_not_a_google_credential_" + "x" * 18
            self.assertEqual(setup.save_key(path, key), path)
            self.assertEqual(path.read_text(), "BOT_TOKEN=preserve\nALLOWED_USER_ID=7\n"
                             'GEMINI_API_KEY="' + key + '"\n')
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertEqual(list(path.parent.glob(".jarvis-key-*")), [])

    def test_cli_explains_invalid_key_without_echoing_it(self):
        result, message = self.run_main(key="GEMINI_API_KEY=\"synthetic_secret_value\"")
        self.assertEqual(result, 1)
        self.assertIn("without quotes", message)
        self.assertIn("AQ.", message)

    def test_cli_explains_permission_and_symlink_errors_without_printing_paths(self):
        key = "synthetic-key-" + "x" * 24
        for number, reason in [(errno.EACCES, "Permission denied"), (errno.ELOOP, "symbolic link")]:
            with self.subTest(errno=number):
                result, message = self.run_main(key=key, failure=OSError(number, key, "/private/" + key))
                self.assertEqual(result, 1)
                self.assertIn(reason, message)
                self.assertNotIn("/private/", message)

    def test_cli_explains_non_utf8_env_without_printing_its_bytes(self):
        value = b"synthetic_credential_\xff"
        result, message = self.run_main(failure=UnicodeDecodeError("utf8", value, 0, len(value), "invalid"))
        self.assertEqual(result, 1)
        self.assertIn("UTF-8", message)
        self.assertNotIn("synthetic_credential", message)

    def test_cli_refuses_insecure_getpass_fallback_with_specific_message(self):
        def insecure_prompt(_):
            warnings.warn("synthetic warning", getpass.GetPassWarning)
        result, message = self.run_main(prompt=insecure_prompt)
        self.assertEqual(result, 1)
        self.assertIn("hidden", message)
        self.assertNotIn("synthetic warning", message)

    def test_noninteractive_input_does_not_echo_or_save_a_key(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / ".env"
            key = "synthetic-no-echo-" + "w" * 24
            result = subprocess.run([sys.executable, spec.origin, "--env-file", str(path)],
                                    input=key + "\n", text=True, capture_output=True, timeout=5)
            self.assertEqual(result.returncode, 2)
            self.assertNotIn(key, result.stdout + result.stderr)
            self.assertFalse(path.exists())

    def test_replaces_duplicate_key_without_changing_other_bot_values(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / ".env"
            path.write_text('# kept\nBOT_TOKEN="test-not-real"\nGEMINI_API_KEY=old\n'
                            'export GEMINI_API_KEY="duplicate"\nALLOWED_USER_ID=7')
            key = "synthetic-key-" + "x" * 24
            self.assertEqual(setup.save_key(path, key), path)
            self.assertEqual(path.read_text(), '# kept\nBOT_TOKEN="test-not-real"\n'
                             'ALLOWED_USER_ID=7\nGEMINI_API_KEY="' + key + '"\n')
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)
            self.assertEqual(list(Path(directory).glob(".jarvis-key-*")), [])

    def test_new_configuration_uses_private_file_and_directory(self):
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "private/.env"
            setup.save_key(path, "synthetic-" + "y" * 24)
            self.assertEqual(path.parent.stat().st_mode & 0o777, 0o700)
            self.assertEqual(path.stat().st_mode & 0o777, 0o600)

    def test_invalid_input_and_links_preserve_original_file(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            original = root / "original"
            original.write_text("BOT_TOKEN=preserve\n")
            for key in ["", "short", "x" * 300, "x" * 24 + "\nBAD=1"]:
                with self.subTest(key_length=len(key)), self.assertRaises(ValueError):
                    setup.save_key(original, key)
            link = root / ".env"
            link.symlink_to(original)
            with self.assertRaises(OSError):
                setup.save_key(link, "synthetic-" + "z" * 24)
            link.unlink()
            os.link(original, link)
            with self.assertRaises(ValueError):
                setup.save_key(link, "synthetic-" + "z" * 24)
            self.assertEqual(original.read_text(), "BOT_TOKEN=preserve\n")
