import os
from pathlib import Path
import tempfile
import unittest

from island_skills import UserSkills, available_skills, skill_intent


class UserSkillTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.folder = Path(temp.name) / "skills"
        self.user = UserSkills(self.folder)

    def manage(self, text, mode="danger-full-access", source="text", user=None):
        return (user or self.user).manage(text, access_mode=mode, source=source, russian=False)

    def test_create_reopen_invoke_capability_filter_and_remove(self):
        self.assertIsNone(skill_intent("Study time", user=self.user))
        self.assertFalse(self.folder.exists())
        text = self.manage("/skill add Study time = Open Notion; Play music")
        self.assertIn("Saved", text)
        other = UserSkills(self.folder)
        skill = skill_intent("Please STUDY TIME.", user=other)
        self.assertEqual([(step.action, step.target) for step in skill.steps],
                         [("open_section", "notion"), ("media_control", "play")])
        self.assertNotIn(skill, available_skills({"open_section"}, user=other))
        self.assertIn(skill, available_skills({"open_section", "media_control"}, user=other))
        self.assertIn("Study time", self.manage("/skill list"))
        self.assertIn("Removed", self.manage("/skill remove Study time"))
        self.assertIsNone(skill_intent("Study time", user=self.user))
        self.manage("/skill reload", user=other)
        self.assertIsNone(skill_intent("Study time", user=other))

    def test_restricted_modes_and_voice_do_not_edit_or_create_files(self):
        for mode, source in (("read-only", "text"), ("workspace-write", "text"),
                             ("danger-full-access", "microphone"), ("danger-full-access", "telegram")):
            self.manage("/skill add My scene = Open Telegram", mode=mode, source=source)
        self.assertFalse(self.folder.exists())

    def test_existing_commands_duplicate_prose_and_invalid_steps(self):
        for text in ("open telegram", "музыкальный режим", "Не открывай Telegram",
                     "Что ты умеешь", "What can you do", "Please study", "study?",
                     "мои заметки", "my notes", "list reminders", "посчитай семь плюс пять"):
            self.manage("/skill add " + text + " = open notion")
        for action in ("run /bin/sh", "pause; ; next", "open youtube; pause; next; play; next"):
            self.manage("/skill add Study time = " + action)
        self.assertEqual(self.user.skills, ())
        self.manage("/skill add Study time = Open Notion")
        self.manage("/skill add STUDY TIME = play")
        self.assertEqual(skill_intent("Study time", user=self.user).steps[0].target, "notion")
        for phrase in ("Don't use Study time", "study time?", "say Study time", "'study time'"):
            self.assertIsNone(skill_intent(phrase, user=self.user))

    def test_created_phrase_always_has_a_valid_label(self):
        for length in (72, 73, 96):
            phrase = "s" * length
            reply = self.manage("/skill add " + phrase + " = Open Notion")
            self.user.reload()
            if length == 72:
                self.assertIn("Saved", reply)
                self.assertIsNotNone(skill_intent(phrase, user=self.user))
                self.assertIn("Removed", self.manage("/skill remove " + phrase))
            else:
                self.assertNotIn("Saved", reply)
                self.assertIsNone(skill_intent(phrase, user=self.user))

    def test_symlinks_invalid_manifest_and_fifo_are_isolated(self):
        self.manage("/skill add Время учиться = открой Notion")
        valid = next(self.folder.glob("*.toml"))
        self.assertEqual(valid.stat().st_mode & 0o777, 0o600)
        (self.folder / "broken.toml").write_text("not=toml")
        (self.folder / "other.toml").symlink_to(valid)
        os.mkfifo(self.folder / "pipe.toml")
        self.assertIn("Skipped definitions: 3.", self.manage("/skill reload"))
        self.assertEqual(len(self.user.skills), 1)
        linked = self.folder.parent / "linked"
        linked.symlink_to(self.folder, target_is_directory=True)
        second = UserSkills(linked)
        self.assertEqual(second.skills, ())
        self.assertNotIn("Saved", self.manage("/skill add Test = Open Telegram", user=second))
        self.assertEqual(len(list(self.folder.glob("*.toml"))), 4)

    def test_manually_authored_flat_manifest_and_catalog_limit(self):
        for word in "one two three four five six seven eight nine ten eleven twelve thirteen fourteen fifteen sixteen".split():
            self.assertIn("Saved", self.manage("/skill add Scene " + word + " = Open YouTube"))
        self.assertNotIn("Saved", self.manage("/skill add Scene seventeen = Open Telegram"))
        self.assertEqual(len(self.user.skills), 16)
        skill = skill_intent("Scene one", user=self.user)
        file = self.folder / (skill.name + ".toml")
        text = file.read_text().replace(skill.name, "user-edited").replace("Scene one", "Время обеда")
        self.manage("/skill remove Scene one")
        (self.folder / "user-edited.toml").write_text(text)
        self.user.reload()
        self.assertEqual(skill_intent("Время обеда", user=self.user).name, "user-edited")


if __name__ == "__main__":
    unittest.main()
