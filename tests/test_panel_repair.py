import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest import mock

SCRIPT = Path(__file__).resolve().parent.parent / "scripts/repair_panel_0160.py"
spec = importlib.util.spec_from_file_location("panel_repair", SCRIPT)
module = importlib.util.module_from_spec(spec)
spec.loader.exec_module(module)


class RepairTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        root = Path(self.temp.name)
        self.data, self.config, self.source = root / "data", root / "config", root / "source"
        self.package = self.data / "plasma/plasmoids" / module.PLUGIN
        self.ui = self.package / "contents/ui"
        self.ui.mkdir(parents=True)
        self.source.mkdir()
        self.metadata = self.package / "metadata.json"
        self.metadata.write_text(json.dumps({"KPlugin": {"Id": module.PLUGIN, "Version": "0.16.0"}}))
        for name in module.FILES:
            (self.ui / name).write_text("previous " + name)
            (self.source / name).write_text("repaired " + name)
        (self.ui / "backend").mkdir()
        (self.ui / "backend/qmldir").write_text("old backend module")
        (self.ui / "backend/native.so").write_bytes(b"retained native library")

    def test_cli_patches_only_named_ui_files_and_saves_originals(self):
        before = self.metadata.read_bytes()
        env = dict(os.environ, XDG_DATA_HOME=str(self.data), XDG_CONFIG_HOME=str(self.config))
        result = subprocess.run([sys.executable, str(SCRIPT), "--source-ui", str(self.source)], env=env, capture_output=True, text=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        backup = Path(next(line.removeprefix("Backup: ") for line in result.stdout.splitlines() if line.startswith("Backup: ")))
        for name in module.FILES:
            self.assertEqual((self.ui / name).read_bytes(), (self.source / name).read_bytes())
            self.assertEqual((backup / name).read_text(), "previous " + name)
        self.assertEqual(self.metadata.read_bytes(), before)
        self.assertEqual((self.ui / "backend/native.so").read_bytes(), b"retained native library")
        self.assertEqual((self.ui / "backend/qmldir").read_text(), "old backend module")

    def test_repeated_repair_does_not_rewrite_or_create_more_backups(self):
        module.repair(self.source, self.data, self.config)
        previous = (self.ui / "main.qml").stat().st_mtime_ns
        self.assertIsNone(module.repair(self.source, self.data, self.config))
        self.assertEqual((self.ui / "main.qml").stat().st_mtime_ns, previous)
        self.assertEqual(len(list((self.config / "dev-island/panel-hotfix-backups").iterdir())), 1)

    def test_new_native_api_cannot_be_patched_over_old_backend(self):
        real_source = SCRIPT.parent.parent / "panel/full/package/contents/ui"
        with self.assertRaisesRegex(RuntimeError, "native backend"):
            module.repair(real_source, self.data, self.config)
        self.assertEqual((self.ui / "main.qml").read_text(), "previous main.qml")

    def test_other_versions_are_preserved(self):
        self.metadata.write_text(json.dumps({"KPlugin": {"Id": module.PLUGIN, "Version": "0.15.1"}}))
        with self.assertRaises(RuntimeError):
            module.repair(self.source, self.data, self.config)
        self.assertEqual((self.ui / "main.qml").read_text(), "previous main.qml")

    def test_linked_target_file_is_refused(self):
        victim = self.source / "untouched.qml"
        victim.write_text("untouched")
        (self.ui / "main.qml").unlink()
        (self.ui / "main.qml").symlink_to(victim)
        with self.assertRaises(RuntimeError):
            module.repair(self.source, self.data, self.config)
        self.assertEqual(victim.read_text(), "untouched")

    def test_linked_package_is_refused(self):
        original = self.package.with_name("managed-package")
        self.package.rename(original)
        self.package.symlink_to(original, target_is_directory=True)
        with self.assertRaises(RuntimeError):
            module.repair(self.source, self.data, self.config)
        self.assertEqual((original / "contents/ui/main.qml").read_text(), "previous main.qml")

    def test_malformed_metadata_is_refused_before_writes(self):
        self.metadata.write_text('{"KPlugin": []}')
        with self.assertRaises(RuntimeError):
            module.repair(self.source, self.data, self.config)
        self.assertEqual((self.ui / "main.qml").read_text(), "previous main.qml")

    def test_partial_write_failure_restores_the_already_written_file(self):
        replace = module.os.replace
        failed = False
        def fail_second(source, destination):
            nonlocal failed
            if Path(destination) == self.ui / "PanelHost.qml" and not failed:
                failed = True
                raise OSError("fixture write failure")
            return replace(source, destination)
        with mock.patch.object(module.os, "replace", side_effect=fail_second):
            with self.assertRaises(RuntimeError):
                module.repair(self.source, self.data, self.config)
        for name in module.FILES:
            self.assertEqual((self.ui / name).read_text(), "previous " + name)

    def test_patch_files_keep_the_existing_native_feature_import(self):
        # The historical repair adapts the shared drawer's old feature import.
        # Current sources require a new native type and are refused as a whole
        # by test_new_native_api_cannot_be_patched_over_old_backend above.
        source = b"import DevIslandFeaturesV0163 1.0\nControl {}\n"
        data = module.compatible_source("ShortcutDrawer.qml", source)
        self.assertIn(b"import DevIslandFeaturesV0160 1.0", data)
        self.assertNotIn(b"DevIslandFeaturesV0163", data)

    def test_new_qml_component_is_added_and_repair_is_idempotent(self):
        (self.ui / "PanelVisibilityLease.qml").unlink()
        backup = module.repair(self.source, self.data, self.config)
        self.assertEqual((self.ui / "PanelVisibilityLease.qml").read_bytes(), (self.source / "PanelVisibilityLease.qml").read_bytes())
        self.assertIsNone(json.loads((backup / "repair.json").read_text())["before"]["PanelVisibilityLease.qml"])
        self.assertIsNone(module.repair(self.source, self.data, self.config))

    def test_rollback_removes_a_component_created_by_this_attempt(self):
        (self.ui / "PanelVisibilityLease.qml").unlink()
        replace = module.os.replace
        failed = False
        def fail_host(source, destination):
            nonlocal failed
            if Path(destination) == self.ui / "PanelHost.qml" and not failed:
                failed = True
                raise OSError("fixture write failure")
            return replace(source, destination)
        with mock.patch.object(module.os, "replace", side_effect=fail_host):
            with self.assertRaises(RuntimeError):
                module.repair(self.source, self.data, self.config)
        self.assertFalse((self.ui / "PanelVisibilityLease.qml").exists())
        self.assertEqual((self.ui / "main.qml").read_text(), "previous main.qml")



if __name__ == "__main__":
    unittest.main()
