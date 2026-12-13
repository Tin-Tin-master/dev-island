import unittest
from desktop_actions import desktop_intent
from island_skills import skill_intent


class OrderedCommandTests(unittest.TestCase):
    def test_explicit_order_and_all_targets(self):
        for text in ("Сначала открой Music, затем следующий трек!",
                     "First open music and then next track"):
            self.assertEqual([(s.action, s.target) for s in skill_intent(text).steps],
                             [("open_section", "music"), ("media_control", "next")])
        self.assertEqual(len(skill_intent("First open music then play then next then pause").steps), 4)
        for text in ("first open music", "first open music then run a shell",
                     "first open music then pause then play then next then previous",
                     "first open music then don't play", "first open music then pause?",
                     "if I say first open music then pause", "сначала открой Music, потом расскажи почему"):
            self.assertIsNone(skill_intent(text), text)

    def test_polite_openers_and_nicknames_match_only_direct_requests(self):
        for text in ("Открой, пожалуйста, телегу!", "Можешь открыть Telegram?",
                     "Пожалуйста, открой Telegram Desktop.", "Could you please open Telegram?",
                     "Can you launch Telegram Desktop?", "Можете запустить Телеграм Десктоп?"):
            self.assertEqual(desktop_intent(text).target, "telegram", text)
        for text in ("Ты уверен, что можешь открыть Telegram?", "можешь не открывать Telegram",
                     "How could you open Telegram?", "Can you explain how to open Telegram?",
                     "Что значит «открой телегу»?", "Можешь открыть Telegram, а потом написать ему?"):
            self.assertIsNone(desktop_intent(text), text)
