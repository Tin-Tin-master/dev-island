import unittest

from island_calculator import calculator_reply
from scientific_math import scientific_reply


class ScientificMathTests(unittest.TestCase):
    def test_explicit_namespaces_and_real_functions(self):
        cases = {
            '/math sqrt(81)': '9.', 'Scientific calculate sin(pi/2)': '1.',
            '/math cos(0)+tan(0)': '1.', '/math log(e)': '1.',
            '/math ln(e) + log2(8) + log10(100)': '6.', '/math log(8, 2)': '3.',
            '/math round(degrees(pi/2))': '90.', '/math sin(radians(90))': '1.',
            '/math abs(-8)+floor(3.9)-ceil(.1)': '10.', '/math max(1,2,3) - min(3,7)': '0.',
            '/math 7//3 + 9%4': '3.', '/math -2^2': '-4.', '/math 2^3^2': '512.',
            '/math 9007199254740993 + 2': '9007199254740995.', '/math (1 + 2)×3': '9.',
            'Научный калькулятор: round(1,567; 2)': '1,57.', 'Научный калькулятор log(8; 2)': '3.',
        }
        for query, answer in cases.items():
            with self.subTest(query=query):
                self.assertEqual(calculator_reply(query), answer)
        self.assertIn('radians', calculator_reply('/math'))
        self.assertIn('радианах', calculator_reply('научный калькулятор'))

    def test_spoken_roots_only_claim_complete_real_operand(self):
        for phrase, answer in (
                ('Посчитай корень из 81.', '9.'), ('Посчитай корень из девяти', '3.'),
                ('Вычисли квадратный корень из 6,25', '2,5.'),
                ('Calculate the square root of nine?', '3.'),
                ('Calculate square root of .25', '0.5.')):
            self.assertEqual(calculator_reply(phrase), answer)
        for unrelated in ('What is sqrt(9)?', 'Calculate sqrt(9)', 'What is an exponent?',
                          'Calculate the square root of the salary estimate',
                          'Посчитай корень из 9 и открой Telegram', '/mathematics 9',
                          'scientific calculates 7', 'научный калькуляторный режим'):
            self.assertIsNone(calculator_reply(unrelated), unrelated)
        self.assertIn('Check the expression', calculator_reply('Calculate 2^3'))
        self.assertEqual(calculator_reply('Calculate 1/3'), '1/3.')

    def test_invalid_functions_domains_and_nonfinite_values(self):
        for malformed in ('/math sqrt(9,3)', '/math min(1)', '/math pow(2,3)', '/math (1,2)',
                          '/math floor', '/math round(2.2, 0.5)', '/math round(2.2, 500)',
                          '/math __import__("os")', '/math f(x=1)', '/math x.y()', '/math 2 << 30',
                          '/math sum([1,2])', '/math 1;2', '/math 2 if 1 else 3', '/math sqrt(True)'):
            with self.subTest(malformed=malformed):
                self.assertIn('Check the scientific expression', calculator_reply(malformed))
        for invalid in ('/math sqrt(-1)', '/math log(0)', '/math (-1)^0.5'):
            self.assertIn('real numbers', calculator_reply(invalid))
        self.assertIn('zero', calculator_reply('/math 1/0'))
        self.assertIn('действительных', calculator_reply('Посчитай корень из -4'))

    def test_limits_before_and_after_every_operation(self):
        for oversized in ('sqrt(81)' * 200, '1e999', '9' * 350,
                          '(' * 20 + '1' + ')' * 20, '2^257', '2^2^32',
                          '1+1+' * 30 + '1', '2^200 * 2^200', '1e40^2', '2^(-257)'):
            self.assertIn('size limit', calculator_reply('/math ' + oversized), oversized[:12])
        self.assertIn('size limit', scientific_reply('1' * 5000, russian=False))
        self.assertIn('предел', calculator_reply('научный калькулятор ' + '9' * 600))
        self.assertEqual(calculator_reply('/math 2^-5'), '0.03125.')
        self.assertIsNone(calculator_reply('Calculate ' + '9'*600))


if __name__ == '__main__':
    unittest.main()
