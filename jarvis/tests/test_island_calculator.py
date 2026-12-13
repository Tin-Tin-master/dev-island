"""Checks for offline Russian/English calculator routing and exact arithmetic."""
import unittest

from island_calculator import calculator_reply


class CalculatorTests(unittest.TestCase):
    def test_spoken_russian_english_and_mixed_terms(self):
        cases = {
            "Сколько будет семь умножить на восемь?": "56.",
            "Сколько будет 12 умножить на 7?": "84.",
            "  Посчитай, ДВЕ плюс восемь. ": "10.",
            "Вычисли: девять разделить на три": "3.",
            "What is seven times eight?": "56.",
            "How much is zero minus ten?": "-10.",
            "What's eight divided by two?": "4.",
            "Сколько будет two multiplied by шесть?": "12.",
            "What is 7 plus 5?": "12.",
        }
        for phrase, expected in cases.items():
            with self.subTest(phrase=phrase):
                self.assertEqual(calculator_reply(phrase), expected)

    def test_precedence_associativity_parentheses_and_signed_values(self):
        for expression, expected in (("(2 + 3) * 4", "20."), ("2+3×4", "14."),
                                     ("7-3-2", "2."), ("24÷3/2", "4."),
                                     ("-(3 + 5) * −2", "16."), ("1+-2", "-1.")):
            with self.subTest(expression=expression):
                self.assertEqual(calculator_reply("Calculate " + expression), expected)

    def test_rational_results_are_exact_and_localized(self):
        self.assertEqual(calculator_reply("What is .1 + .2?"), "0.3.")
        self.assertEqual(calculator_reply("Сколько будет 0,1 плюс 0,2?"), "0,3.")
        self.assertEqual(calculator_reply("Calculate -1/8"), "-0.125.")
        self.assertEqual(calculator_reply("Calculate 1/3"), "1/3.")
        self.assertEqual(calculator_reply("Calculate 1/3 * 3 - 1"), "0.")
        self.assertEqual(calculator_reply("Calculate 999999999999999999 + 1"), "1000000000000000000.")

    def test_division_by_zero_reports_reason_in_question_language(self):
        self.assertEqual(calculator_reply("Сколько будет 8 разделить на ноль?"), "На ноль делить нельзя.")
        self.assertEqual(calculator_reply("Calculate 5 / (3 - 3)"), "Division by zero is undefined.")

    def test_partial_invalid_and_unsupported_numeric_expressions_never_run(self):
        for expression in ("1+", "(1+2", "2) + 3", "1 2", "2**99", "3^6", "2//3",
                           "30%", "1.2.3", "2(3 + 1)", "(4)2", "1,2 + 3"):
            with self.subTest(expression=expression):
                self.assertIn("Check the expression", calculator_reply("Calculate " + expression))
        self.assertIn("Проверь выражение", calculator_reply("Посчитай два плюс"))

    def test_limits_bound_input_tokens_recursion_and_intermediate_rationals(self):
        expressions = ["9" * 19, "1+" * 40 + "1", "(" * 16 + "2" + ")" * 16,
                       "-" * 15 + "2", "*".join(["9" * 18] * 4),
                       "1/" + "/".join(["9" * 18] * 4)]
        for expression in expressions:
            with self.subTest(expression=expression):
                self.assertIn("size limit", calculator_reply("Calculate " + expression))
        self.assertIsNone(calculator_reply("Calculate " + "9" * 10000))

    def test_general_conversation_compound_requests_and_code_keep_their_route(self):
        for phrase in (None, 30, "", "7 plus 5", "please explain how to calculate 2+2",
                       "what is love?", "What is 404?", "What's 127.0.0.1?", "What is 2026-12-04?",
                       "What is 1/1/2026?", "Calculate my electricity bill", "what is two factor authentication",
                       "Сколько будет стоить билет?", "посчитай среднюю зарплату",
                       "Сколько будет 1 плюс 2 и открой музыку?", "Calculate 2+2; open Notion",
                       "What is sqrt(9)?", "Calculate file.read(2)", "Calculate 2e10 * 3",
                       '"Сколько будет 3 плюс 4?"', "What is section 5?", "Сколько будет None?"):
            with self.subTest(phrase=phrase):
                self.assertIsNone(calculator_reply(phrase))


if __name__ == "__main__":
    unittest.main()
