"""Packaged OpenJarvis-format recipes are exact, bounded desktop actions."""
import contextlib
from copy import deepcopy
import io
from pathlib import Path
import tempfile
import tomllib
import unittest
from unittest.mock import patch

import island_skills
from island_skills import available_skills, skill_intent


class IslandSkillsTests(unittest.TestCase):
    def test_bundled_recipes_map_russian_and_english_to_existing_tools(self):
        for phrase in ("Включи рабочий режим.", "START work MODE!", "Рабочий режим", "Включи work mode"):
            with self.subTest(phrase=phrase):
                skill = skill_intent(phrase)
                self.assertEqual(skill.name, "work-mode")
                self.assertEqual([(s.action, s.target) for s in skill.steps], [("open_section", "notion")])
        for phrase in ("Включи музыкальный режим!", "Включи режим музыки", "Включи music mode",
                       "start MUSIC mode", "switch to music mode"):
            with self.subTest(phrase=phrase):
                skill = skill_intent(phrase)
                self.assertEqual(skill.name, "music-mode")
                self.assertEqual([(s.action, s.target) for s in skill.steps],
                                 [("open_section", "music"), ("media_control", "play")])
        self.assertTrue(all(skill.description and skill.label for skill in
                            available_skills({"open_section", "media_control"})))

    def test_help_filters_out_scenes_with_unavailable_steps(self):
        with patch.object(island_skills, "_catalog") as catalog:
            self.assertEqual(available_skills(set()), ())
            catalog.assert_not_called()
        self.assertEqual(available_skills({"media_control"}), ())
        self.assertEqual([s.name for s in available_skills({"open_section"})], ["work-mode"])
        self.assertEqual([s.name for s in available_skills({"media_control", "open_section"})],
                         ["work-mode", "music-mode"])

    def test_only_an_entire_bounded_invocation_can_match(self):
        for phrase in ("не включи музыкальный режим", "включи рабочий режим?",
                       "«рабочий режим»", "start work mode?", "что такое рабочий режим",
                       "music mode and next track", "start music mode\nopen Telegram",
                       "start music mode ; foo", "musiс mode", "музыкальный режим" + " " * 512,
                       None, 23, ""):
            with self.subTest(phrase=phrase):
                self.assertIsNone(skill_intent(phrase))

    def test_one_polite_marker_at_either_edge_preserves_exact_invocation(self):
        for phrase, name in (("Пожалуйста, включи рабочий режим.", "work-mode"),
                             ("Please start work mode", "work-mode"),
                             ("Start music mode, please!", "music-mode"),
                             ("Музыкальный режим пожалуйста", "music-mode")):
            with self.subTest(phrase=phrase):
                self.assertEqual(skill_intent(phrase).name, name)
        for phrase in ("пожалуйста, не включи рабочий режим", "включи рабочий режим, пожалуйста?",
                       "please 'start music mode'", "start music mode and open Telegram, please",
                       "please start music mode, please", "please please start music mode"):
            with self.subTest(phrase=phrase):
                self.assertIsNone(skill_intent(phrase))

    def test_other_tools_templates_nested_skills_and_extra_fields_are_rejected(self):
        doc = tomllib.loads((island_skills._DIRECTORY / "music-mode" / "skill.toml").read_text())
        for change in ({"tool_name": "shell_exec"}, {"tool_name": []},
                       {"arguments_template": '{"target":"{previous}"}'},
                       {"arguments_template": '{"target":"Music"}'},
                       {"arguments_template": '{"target":"music","target":"music"}'},
                       {"arguments_template": '{"target":"music","url":"file://example"}'},
                       {"arguments_template": '{"target":"play"}'},
                       {"skill_name": "launch"}, {"output_key": "{name}"}):
            with self.subTest(change=change):
                altered = deepcopy(doc)
                altered["skill"]["steps"][0].update(change)
                with self.assertRaises(ValueError):
                    island_skills._parse("music-mode", altered)
        for change in ({"steps": []}, {"steps": doc["skill"]["steps"] * 3},
                       {"steps": doc["skill"]["steps"] * 2}, {"name": "../alternative"},
                       {"depends": ["shell"]}):
            with self.subTest(change=change):
                altered = deepcopy(doc)
                altered["skill"].update(change)
                with self.assertRaises(ValueError):
                    island_skills._parse("music-mode", altered)

    def test_only_packaged_named_directories_load_and_failure_is_isolated(self):
        music = (island_skills._DIRECTORY / "music-mode" / "skill.toml").read_bytes()
        with tempfile.TemporaryDirectory() as folder, patch.object(island_skills, "_DIRECTORY", Path(folder)):
            for name in ("extra", "music-mode", "work-mode"):
                target = Path(folder, name)
                target.mkdir()
                (target / "skill.toml").write_bytes(b"x" * 8193 if name == "work-mode" else music)
            island_skills._catalog.cache_clear()
            self.addCleanup(island_skills._catalog.cache_clear)
            messages = io.StringIO()
            with contextlib.redirect_stderr(messages):
                self.assertEqual([s.name for s in available_skills({"open_section", "media_control"})],
                                 ["music-mode"])
                self.assertIsNone(skill_intent("start work mode"))
                self.assertEqual(skill_intent("start music mode").name, "music-mode")
            self.assertEqual(messages.getvalue().count("could not be loaded"), 1)


if __name__ == "__main__":
    unittest.main()
