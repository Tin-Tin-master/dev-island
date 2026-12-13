"""A bilingual, local arithmetic tool inspired by OpenJarvis's calculator.

The speech grammar and exact rational evaluator are specific to Dev Island.
Upstream reference: https://open-jarvis.github.io/OpenJarvis/api-reference/openjarvis/tools/calculator/
"""
import operator
import re


_MAX_QUERY_CHARS = 384
_MAX_TOKENS = 64
_MAX_DEPTH = 12
_MAX_LITERAL_DIGITS = 18
_MAX_RESULT_BITS = 192

_REQUEST = re.compile(r"(?:(?P<ru>сколько будет|посчитай|вычисли)|"
                      r"what is|what's|what’s|how much is|calculate)\s*[:,]?\s+")
_SCIENCE = re.compile(r"(?:(?P<ru>научный калькулятор)|scientific calculate|/math)(?=$|[ :])")
_ROOT_QUESTION = re.compile(r"(?:(?P<ru>(?:посчитай|вычисли),? (?:квадратный )?корень из)|"
                            r"calculate (?:the )?square root of)(?=$|[ :])")
_ROOT_NUMBERS = dict(zip("нуля одного двух трёх четырех четырёх пяти шести семи восьми девяти десяти".split(),
                         "0 1 2 3 4 4 5 6 7 8 9 10".split()))
_WORDS = {
    "плюс": "+", "plus": "+", "минус": "-", "minus": "-",
    "умножить на": "*", "умножь на": "*", "multiplied by": "*", "times": "*",
    "разделить на": "/", "раздели на": "/", "делить на": "/", "divided by": "/",
}
for number, (russian, english) in enumerate(zip(
        "ноль один два три четыре пять шесть семь восемь девять десять".split(),
        "zero one two three four five six seven eight nine ten".split())):
    _WORDS[russian] = _WORDS[english] = str(number)
_WORDS.update({"нуль": "0", "одна": "1", "одно": "1", "две": "2"})

_SPOKEN = re.compile(r"(?<!\w)(?:" + "|".join(map(re.escape, _WORDS)) + r")(?!\w)")
_SYMBOLS = str.maketrans({"×": "*", "÷": "/", "−": "-"})
_TOKEN = re.compile(r"[0-9]+(?:[.,][0-9]+)?|[.,][0-9]+|\S")
_OPERATIONS = {"+": (1, operator.add), "-": (1, operator.sub),
               "*": (2, operator.mul), "/": (2, operator.truediv)}


class _TooLarge(ValueError):
    pass


def _calculate(tokens):
    from fractions import Fraction

    position = 0

    def expression(minimum_precedence, depth):
        nonlocal position
        if depth > _MAX_DEPTH:
            raise _TooLarge
        if position == len(tokens):
            raise ValueError
        token = tokens[position]
        position += 1
        if token == "(":
            value = expression(0, depth + 1)
            if position == len(tokens) or tokens[position] != ")":
                raise ValueError
            position += 1
        elif token in ("+", "-"):
            value = expression(3, depth + 1)
            if token == "-":
                value = -value
        else:
            if sum(char.isdigit() for char in token) > _MAX_LITERAL_DIGITS:
                raise _TooLarge
            value = Fraction(token)

        while position < len(tokens):
            entry = _OPERATIONS.get(tokens[position])
            if entry is None or entry[0] < minimum_precedence:
                break
            precedence, apply = entry
            position += 1
            right = expression(precedence + 1, depth + 1)
            value = apply(value, right)
            if max(value.numerator.bit_length(), value.denominator.bit_length()) > _MAX_RESULT_BITS:
                raise _TooLarge
        return value

    result = expression(0, 0)
    if position != len(tokens):
        raise ValueError
    return result


def _format_exact(value, russian):
    # Speak terminating decimals naturally. Keep a fraction for recurring or
    # very long expansions, so the spoken and displayed answers stay exact.
    if value.denominator == 1:
        return str(value.numerator)
    whole, remainder = divmod(abs(value.numerator), value.denominator)
    digits = []
    for _ in range(_MAX_LITERAL_DIGITS):
        digit, remainder = divmod(10 * remainder, value.denominator)
        digits.append(str(digit))
        if remainder == 0:
            sign = "-" if value < 0 else ""
            separator = "," if russian else "."
            return sign + str(whole) + separator + "".join(digits)
    return str(value)


def calculator_reply(text):
    """Answer a complete RU/EN arithmetic request, or defer other text to chat."""
    if not isinstance(text, str) or not text:
        return None
    if len(text) > _MAX_QUERY_CHARS:
        prefix = _SCIENCE.match(text[:64].strip().casefold())
        if prefix:
            return ("Выражение превышает предел научного калькулятора." if prefix.group("ru")
                    else "This expression exceeds the scientific calculator's size limit.")
        return None
    text = " ".join(text.casefold().split())
    for grammar in (_SCIENCE, _ROOT_QUESTION):
        request = grammar.match(text)
        if not request:
            continue
        russian = request.group("ru") is not None
        body = text[request.end():].lstrip(' :').rstrip('?!').removesuffix('.').strip()
        if grammar is _ROOT_QUESTION:
            body = _ROOT_NUMBERS.get(body, _WORDS.get(body, body))
            if not re.fullmatch(r"[-+]?(?:[0-9]+(?:[.,][0-9]+)?|[.,][0-9]+)", body):
                return None
            body = "sqrt(" + body + ")"
        from scientific_math import scientific_reply
        return scientific_reply(body.translate(_SYMBOLS), russian=russian)
    prefix = _REQUEST.match(text)
    if prefix is None:
        return None
    russian = prefix.group("ru") is not None
    body = text[prefix.end():].rstrip("?!").removesuffix(".").rstrip()
    body = _SPOKEN.sub(lambda match: " " + _WORDS[match[0]] + " ", body).translate(_SYMBOLS)
    # Any prose, names or compound requests belong to the conversational path.
    if not re.fullmatch(r"[0-9+*/().,%^\s-]+", body) or not re.search(r"[0-9]", body):
        return None
    if prefix[0].startswith(("what", "how", "сколько")):
        # "What is 404?" and numeric identifiers can ask for an explanation.
        # In a generic question, claim only a visible arithmetic operation.
        if not re.search(r"[0-9)]\s*[-+*/%^]", body):
            return None
        if re.fullmatch(r"[0-9]{4}-[0-9]{2}-[0-9]{2}|[0-9]{1,2}/[0-9]{1,2}/[0-9]{4}", body.strip()):
            return None
    if russian:
        body = body.replace(",", ".")
    tokens = _TOKEN.findall(body)
    try:
        if len(tokens) > _MAX_TOKENS:
            raise _TooLarge
        value = _calculate(tokens)
    except ZeroDivisionError:
        return "На ноль делить нельзя." if russian else "Division by zero is undefined."
    except _TooLarge:
        return ("Слишком большое выражение для локального калькулятора." if russian else
                "This expression exceeds the local calculator’s size limit.")
    except ValueError:
        return ("Проверь выражение. Я понимаю сложение, вычитание, умножение, деление и скобки."
                if russian else "Check the expression. I can add, subtract, multiply and divide, with parentheses.")
    return _format_exact(value, russian) + "."
