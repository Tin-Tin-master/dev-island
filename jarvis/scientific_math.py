"""Bounded local scientific expressions. Angles are in radians."""
import ast
import math
import operator
import re


class _SizeLimit(ValueError):
    pass


class _Syntax(ValueError):
    pass


_OPERATORS = {
    ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul,
    ast.Div: operator.truediv, ast.FloorDiv: operator.floordiv, ast.Mod: operator.mod,
}
_CONSTANTS = {'pi': math.pi, 'e': math.e}
_FUNCTIONS = {
    'sqrt': (math.sqrt, 1, 1), 'abs': (abs, 1, 1),
    'sin': (math.sin, 1, 1), 'cos': (math.cos, 1, 1), 'tan': (math.tan, 1, 1),
    'log': (math.log, 1, 2), 'ln': (math.log, 1, 1),
    'log2': (math.log2, 1, 1), 'log10': (math.log10, 1, 1),
    'ceil': (math.ceil, 1, 1), 'floor': (math.floor, 1, 1),
    'min': (min, 2, 8), 'max': (max, 2, 8), 'round': (round, 1, 2),
    'radians': (math.radians, 1, 1), 'degrees': (math.degrees, 1, 1),
}


def _bounded(value):
    if type(value) is int and value.bit_length() <= 256:
        return value
    if type(value) is float and math.isfinite(value) and abs(value) <= 2**256:
        return value
    raise _SizeLimit


def _node_value(node, depth=0):
    if depth > 14:
        raise _SizeLimit
    if isinstance(node, ast.Constant) and type(node.value) in (int, float):
        return _bounded(node.value)
    if isinstance(node, ast.Name) and node.id in _CONSTANTS:
        return _CONSTANTS[node.id]
    if isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.UAdd, ast.USub)):
        value = _node_value(node.operand, depth + 1)
        return value if isinstance(node.op, ast.UAdd) else -value
    if isinstance(node, ast.BinOp):
        left = _node_value(node.left, depth + 1)
        right = _node_value(node.right, depth + 1)
        if isinstance(node.op, ast.Pow):
            if abs(right) > 256:
                raise _SizeLimit
            if type(left) is int and type(right) is int:
                return _bounded(pow(left, right))
            return _bounded(math.pow(left, right))
        function = _OPERATORS.get(type(node.op))
        if function:
            return _bounded(function(left, right))
    if isinstance(node, ast.Call) and isinstance(node.func, ast.Name) and not node.keywords:
        definition = _FUNCTIONS.get(node.func.id)
        if definition and definition[1] <= len(node.args) <= definition[2]:
            args = [_node_value(arg, depth + 1) for arg in node.args]
            if node.func.id == 'round' and len(args) == 2:
                if type(args[1]) is not int or abs(args[1]) > 15:
                    raise _Syntax
            return _bounded(definition[0](*args))
    raise _Syntax


def scientific_reply(body, *, russian):
    if not body:
        return ("Например: научный калькулятор sqrt(81). Углы в радианах, несколько аргументов разделяй точкой с запятой."
                if russian else "Try /math sqrt(81) or /math sin(pi/2). Angles are in radians.")
    try:
        if len(body) > 384:
            raise _SizeLimit
        if russian:
            body = body.replace(',', '.').replace(';', ',')
        body = body.replace('^', '**').replace('π', 'pi')
        if not re.fullmatch(r'[a-z0-9.,+*/%() -]+', body):
            raise _Syntax
        nesting = 0
        for character in body:
            if character == '(':
                nesting += 1
                if nesting > 14:
                    raise _SizeLimit
            elif character == ')':
                nesting -= 1
                if nesting < 0:
                    raise _Syntax
        tree = ast.parse(body, mode='eval')
        if sum(1 for _ in ast.walk(tree)) > 96:
            raise _SizeLimit
        result = _node_value(tree.body)
    except ZeroDivisionError:
        return "На ноль делить нельзя." if russian else "Division by zero is undefined."
    except (_SizeLimit, OverflowError):
        return ("Выражение превышает предел научного калькулятора." if russian else
                "This expression exceeds the scientific calculator's size limit.")
    except (SyntaxError, _Syntax):
        return ("Проверь запись выражения. Например: научный калькулятор sqrt(81)." if russian else
                "Check the scientific expression. For example: /math sqrt(81).")
    except ValueError:
        return "Выражение не определено в действительных числах." if russian else "This expression is undefined over the real numbers."
    answer = str(result) if type(result) is int else format(result, '.15g')
    if answer == '-0':
        answer = '0'
    return (answer.replace('.', ',') if russian else answer) + '.'
