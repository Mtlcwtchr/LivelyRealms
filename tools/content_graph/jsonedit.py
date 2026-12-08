# -*- coding: utf-8 -*-
"""Точечная правка JSON-текста с сохранением форматирования (LR-264).

parse(text) -> Node: дерево значений со смещениями в тексте.
set_at(text, path, value) / delete_at(text, path) -> новый текст: переписывается только
изменённая часть; у оставшегося текста отступы, переносы, порядок ключей и запись чисел/строк
не меняются. Новые значения пишутся в стиле соседей (в строку или с отступами).
Только stdlib.
"""
import difflib
import json
import re

_WS = " \t\r\n"
_NUM = re.compile(r"-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?")


class Node:
    __slots__ = ("kind", "start", "end", "value", "items")

    def __init__(self, kind, start, end, value=None, items=None):
        self.kind = kind      # 'obj' | 'arr' | 'scalar'
        self.start = start    # смещение первого символа значения
        self.end = end        # смещение после последнего символа
        self.value = value    # python-значение
        self.items = items    # obj: [(key, kstart, kend, Node)], arr: [Node]

    def child(self, key):
        if self.kind == "obj":
            for k, _ks, _ke, n in reversed(self.items):   # дубли ключей: побеждает последний, как в json.loads
                if k == key:
                    return n
            return None
        if self.kind == "arr" and isinstance(key, int) and 0 <= key < len(self.items):
            return self.items[key]
        return None


class ParseError(ValueError):
    pass


def parse(text):
    p = _Parser(text)
    p.skip()
    if p.i < len(text) and text[p.i] == "﻿":
        p.i += 1
        p.skip()
    n = p.value()
    p.skip()
    if p.i != len(text):
        raise ParseError("лишний текст после JSON на %d" % p.i)
    return n


class _Parser:
    def __init__(self, text):
        self.t, self.i = text, 0
        self.dec = json.JSONDecoder()

    def skip(self):
        t, i = self.t, self.i
        while i < len(t) and t[i] in _WS:
            i += 1
        self.i = i

    def value(self):
        t, i = self.t, self.i
        if i >= len(t):
            raise ParseError("конец текста")
        c = t[i]
        if c == "{":
            return self.obj()
        if c == "[":
            return self.arr()
        if c == '"':
            s, j = json.decoder.scanstring(t, i + 1)
            self.i = j
            return Node("scalar", i, j, s)
        m = _NUM.match(t, i)
        if m and m.end() > i:
            self.i = m.end()
            return Node("scalar", i, m.end(), json.loads(m.group(0)))
        for lit, v in (("true", True), ("false", False), ("null", None)):
            if t.startswith(lit, i):
                self.i = i + len(lit)
                return Node("scalar", i, self.i, v)
        raise ParseError("неожиданный символ %r на %d" % (c, i))

    def obj(self):
        t, start = self.t, self.i
        self.i += 1
        items, val = [], {}
        self.skip()
        if t[self.i] == "}":
            self.i += 1
            return Node("obj", start, self.i, val, items)
        while True:
            self.skip()
            if t[self.i] != '"':
                raise ParseError("ожидался ключ на %d" % self.i)
            ks = self.i
            k, self.i = json.decoder.scanstring(t, ks + 1)
            ke = self.i
            self.skip()
            if t[self.i] != ":":
                raise ParseError("ожидалось ':' на %d" % self.i)
            self.i += 1
            self.skip()
            n = self.value()
            items.append((k, ks, ke, n))
            val[k] = n.value
            self.skip()
            c = t[self.i]
            self.i += 1
            if c == "}":
                return Node("obj", start, self.i, val, items)
            if c != ",":
                raise ParseError("ожидалось ',' или '}' на %d" % (self.i - 1))

    def arr(self):
        t, start = self.t, self.i
        self.i += 1
        items = []
        self.skip()
        if t[self.i] == "]":
            self.i += 1
            return Node("arr", start, self.i, [], items)
        while True:
            self.skip()
            items.append(self.value())
            self.skip()
            c = t[self.i]
            self.i += 1
            if c == "]":
                return Node("arr", start, self.i, [n.value for n in items], items)
            if c != ",":
                raise ParseError("ожидалось ',' или ']' на %d" % (self.i - 1))


def find(root, path):
    n = root
    for k in path:
        n = n.child(k) if n is not None else None
        if n is None:
            return None
    return n


def same(a, b):
    """Строгое равенство JSON-значений (True != 1, 1 == 1.0)."""
    if isinstance(a, bool) or isinstance(b, bool):
        return type(a) is type(b) and a == b
    if isinstance(a, (int, float)) and isinstance(b, (int, float)):
        return a == b
    if type(a) is not type(b):
        return False
    if isinstance(a, dict):
        return a.keys() == b.keys() and all(same(a[k], b[k]) for k in a)
    if isinstance(a, list):
        return len(a) == len(b) and all(same(x, y) for x, y in zip(a, b))
    return a == b


# ---------------------------------------------------------------- стиль текста

class Style:
    def __init__(self, text):
        self.text = text
        self.nl = "\r\n" if "\r\n" in text else "\n"
        m = re.search(r"\n([ \t]+)\S", text)
        self.unit = "  "
        if m:
            ind = m.group(1)
            if ind.startswith("\t"):
                self.unit = "\t"
            else:
                # самый мелкий ненулевой отступ = шаг
                steps = [len(x) for x in re.findall(r"\n( +)\S", text[:200000])]
                self.unit = " " * (min(steps) if steps else 2)
        # разделители в строку: ", " или ","; ": " или ":"
        self.comma = ", " if text.count(", ") >= text.count(",") / 2 else ","
        self.colon = ": " if text.count('": ') >= text.count('":') / 2 else ":"
        # файл развёрнут целиком (json.dump(indent)) или короткие списки/объекты пишутся в строку
        expanded = len(re.findall(r'\[[ \t]*\r?\n[ \t]*[-\d"tfn]', text))
        compact = len(re.findall(r'\[[-\d"tfn][^\[\]{}\n]*\]', text))
        self.expanded = expanded > compact
        self.width = 100

    def line_indent(self, pos):
        ls = self.text.rfind("\n", 0, pos) + 1
        m = re.match(r"[ \t]*", self.text[ls:])
        return m.group(0)

    def inline(self, v):
        return json.dumps(v, ensure_ascii=False, separators=(self.comma, self.colon))

    def block(self, v, indent):
        if self.expanded:
            s = json.dumps(v, ensure_ascii=False, indent=self.unit)
            return s.replace("\n", self.nl + indent)
        return self._smart(v, indent)

    def _smart(self, v, indent):
        """Короткое в строку, длинное с отступами (стиль файлов, где [0.6, 0.9] пишут в строку)."""
        one = self.inline(v)
        if not isinstance(v, (dict, list)) or not v or len(indent) + len(one) <= self.width:
            return one
        ci = indent + self.unit
        if isinstance(v, dict):
            parts = [json.dumps(k, ensure_ascii=False) + self.colon + self._smart(x, ci) for k, x in v.items()]
            o, c = "{", "}"
        else:
            parts = [self._smart(x, ci) for x in v]
            o, c = "[", "]"
        return o + self.nl + ci + ("," + self.nl + ci).join(parts) + self.nl + indent + c

    def dump(self, v, indent, prefer_inline):
        one = self.inline(v)
        if not isinstance(v, (dict, list)) or not v:
            return one
        if prefer_inline and len(one) <= 160:
            return one
        if not prefer_inline and self.expanded:
            return self.block(v, indent)
        return self._smart(v, indent)


# ---------------------------------------------------------------- рендер изменённого значения

def _render(st, node, new, indent):
    """Новый текст на место node.start:node.end так, чтобы новое значение = new."""
    t = st.text
    if same(node.value, new):
        return t[node.start:node.end]
    if node.kind == "obj" and isinstance(new, dict):
        return _render_obj(st, node, new, indent)
    if node.kind == "arr" and isinstance(new, list):
        return _render_arr(st, node, new, indent)
    multiline = "\n" in t[node.start:node.end]
    return st.dump(new, indent, prefer_inline=not multiline)


def _gaps(st, node, positions):
    """lead (после скобки до 1-го), seps (между соседями), trail (после последнего до скобки)."""
    t = st.text
    lead = t[node.start + 1:positions[0][0]]
    trail = t[positions[-1][1]:node.end - 1]
    seps = [t[positions[k][1]:positions[k + 1][0]] for k in range(len(positions) - 1)]
    return lead, seps, trail


def _container_layout(st, node, indent, sample_inline):
    """Отступ детей и разделители для пустого/нового контейнера."""
    t = st.text
    if node.items:
        if node.kind == "obj":
            pos = [(ks, n.end) for _k, ks, _ke, n in node.items]
        else:
            pos = [(n.start, n.end) for n in node.items]
        lead, seps, trail = _gaps(st, node, pos)
        child_indent = st.line_indent(pos[0][0]) if "\n" in lead else indent
        sep = seps[0] if seps else ("," + lead if "\n" in lead else st.comma)
        return lead, sep, trail, child_indent, "\n" not in t[node.start:node.end]
    # пустой контейнер
    if sample_inline:
        return "", st.comma, "", indent, True
    ci = indent + st.unit
    return st.nl + ci, "," + st.nl + ci, st.nl + indent, ci, False


def _render_obj(st, node, new, indent):
    t = st.text
    open_c, close_c = "{", "}"
    kept = [(k, ks, ke, n) for k, ks, ke, n in node.items if k in new]
    added = [k for k in new if k not in {k for k, *_ in node.items}]
    if not kept and not added:
        return "{}"
    sample_inline = st.dump(new, indent, prefer_inline=False).find("\n") < 0
    lead, sep, trail, ci, was_inline = _container_layout(st, node, indent, sample_inline)
    if not node.items and not sample_inline:
        pass
    parts = []      # (текст члена, исходный индекс или None)
    for k, ks, ke, n in kept:
        colon_txt = t[ke:n.start]
        parts.append((t[ks:ke] + colon_txt + _render(st, n, new[k], st.line_indent(ks)), node.items.index((k, ks, ke, n))))
    child_inline = was_inline
    for k in added:
        parts.append((json.dumps(k, ensure_ascii=False) + st.colon + st.dump(new[k], ci, prefer_inline=child_inline), None))
    return open_c + _join(st, node, parts, lead, sep, trail, key_pos=True) + close_c


def _render_arr(st, node, new, indent):
    old = node.items
    if not new:
        return "[]"
    kold = [_key(n.value) for n in old]
    knew = [_key(v) for v in new]
    sm = difflib.SequenceMatcher(a=kold, b=knew, autojunk=False)
    sample_inline = all("\n" not in st.dump(v, indent, prefer_inline=False) for v in new)
    lead, sep, trail, ci, was_inline = _container_layout(st, node, indent, sample_inline)
    sib_inline = was_inline or (old and all("\n" not in st.text[n.start:n.end] for n in old))
    parts = []
    for op, a0, a1, b0, b1 in sm.get_opcodes():
        if op == "equal" or op == "replace":
            m = min(a1 - a0, b1 - b0) if op == "replace" else a1 - a0
            for d in range(m):
                n = old[a0 + d]
                parts.append((_render(st, n, new[b0 + d], st.line_indent(n.start)), a0 + d))
            if op == "replace":
                for d in range(b0 + m, b1):
                    parts.append((st.dump(new[d], ci, prefer_inline=bool(sib_inline)), None))
        elif op == "insert":
            for d in range(b0, b1):
                parts.append((st.dump(new[d], ci, prefer_inline=bool(sib_inline)), None))
        # delete: просто не берём
    return "[" + _join(st, node, parts, lead, sep, trail, key_pos=False) + "]"


def _join(st, node, parts, lead, sep, trail, key_pos):
    """Склеить части, по возможности оставив исходные промежутки между соседями."""
    t = st.text
    if node.items:
        if key_pos:
            pos = [(ks, n.end) for _k, ks, _ke, n in node.items]
        else:
            pos = [(n.start, n.end) for n in node.items]
        _l, seps, _tr = _gaps(st, node, pos)
    else:
        seps = []
    out = [lead]
    for idx, (txt, src) in enumerate(parts):
        if idx > 0:
            prev = parts[idx - 1][1]
            if prev is not None and src is not None and src == prev + 1:
                out.append(seps[prev])
            else:
                out.append(sep)
        out.append(txt)
    out.append(trail)
    return "".join(out)


def _key(v):
    if isinstance(v, dict) and isinstance(v.get("id"), str):
        return "id:" + v["id"]
    return json.dumps(v, sort_keys=True, ensure_ascii=False)


# ---------------------------------------------------------------- API

def _apply(text, node, new, st):
    indent = st.line_indent(node.start)
    return text[:node.start] + _render(st, node, new, indent) + text[node.end:]


def set_at(text, path, value):
    """Поставить value по пути path (ключи/индексы). Последний ключ объекта может быть новым,
    индекс '-' или len(list) у массива = добавить в конец."""
    root = parse(text)
    st = Style(text)
    if not path:
        return _apply(text, root, value, st)
    parent = find(root, path[:-1])
    if parent is None:
        raise KeyError("нет пути %r" % (path[:-1],))
    last = path[-1]
    pv = parent.value
    if parent.kind == "obj":
        newp = dict(pv)
        newp[last] = value
    elif parent.kind == "arr":
        newp = list(pv)
        if last == "-" or last == len(newp):
            newp.append(value)
        elif isinstance(last, int) and 0 <= last < len(newp):
            newp[last] = value
        else:
            raise KeyError("индекс %r вне массива" % (last,))
    else:
        raise KeyError("родитель %r не контейнер" % (path[:-1],))
    target = parent.child(last)
    if target is not None:                       # заменить на месте: не трогаем соседей
        return _apply(text, target, value, st)
    return _apply(text, parent, newp, st)


def delete_at(text, path):
    root = parse(text)
    st = Style(text)
    if not path:
        raise KeyError("нельзя удалить корень")
    parent = find(root, path[:-1])
    if parent is None or parent.child(path[-1]) is None:
        raise KeyError("нет пути %r" % (path,))
    last = path[-1]
    if parent.kind == "obj":
        newp = {k: v for k, v in parent.value.items() if k != last}
    else:
        newp = [v for i, v in enumerate(parent.value) if i != last]
    if parent.kind == "arr":
        # удаление по индексу: SequenceMatcher мог бы спутать одинаковые элементы — режем вручную
        return _delete_arr_elem(text, parent, last, st)
    return _apply(text, parent, newp, st)


def _delete_arr_elem(text, arr, i, st):
    items = arr.items
    if len(items) == 1:
        return text[:arr.start] + "[]" + text[arr.end:]
    if i < len(items) - 1:
        return text[:items[i].start] + text[items[i + 1].start:]
    return text[:items[i - 1].end] + text[items[i].end:]


def slice_of(text, path):
    root = parse(text)
    n = find(root, path)
    if n is None:
        raise KeyError("нет пути %r" % (path,))
    return text[n.start:n.end], n.value
