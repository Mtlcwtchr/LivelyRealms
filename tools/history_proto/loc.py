"""Altera: эталонный рендер локализации (ключ + аргументы → строка).

Формат шаблона (общий для истории и диалогов, совместим с {l:м|ж} из dialogue_templates):
  {a}            имя/термин аргумента a в именительном
  {a.gen}        падеж (nom gen dat acc ins pre; в en есть poss)
  {a:м|ж}        форма по полу персонажа a
  {n#f1|f2|f3}   форма по числу n (ru: 1 / 2-4 / 5+, en: 1 / other)
Аргументы — ссылки, а не готовые строки:
  {"p": id} персонаж, {"s": id} поселение, {"d": id} дом (династия),
  {"t": "<домен>", "id": x} термин из ключа <домен>.<x>[.<падеж>], число — как есть.
"""
import json
import os
import re

from hashing import shash

SLOT = re.compile(r"\{([^{}]+)\}")
CASES = ("nom", "gen", "dat", "acc", "ins", "pre", "poss")
TERM_KEYS = {"culture": "culture.{id}.name"}


def plural_index(rule, n):
    n = abs(int(n))
    if rule == "ru":
        if n % 10 == 1 and n % 100 != 11:
            return 0
        if 2 <= n % 10 <= 4 and not 12 <= n % 100 <= 14:
            return 1
        return 2
    return 0 if n == 1 else 1


class Locale:
    def __init__(self, loc_dir, lang, chain=None):
        self.lang = lang
        self.grammar = json.load(open(os.path.join(loc_dir, lang, "_grammar.json"), encoding="utf-8"))
        self.strings = {}
        for fn in sorted(os.listdir(os.path.join(loc_dir, lang))):
            if fn.endswith(".json") and not fn.startswith("_"):
                d = json.load(open(os.path.join(loc_dir, lang, fn), encoding="utf-8"))
                self.strings.update({k: v for k, v in d.items() if k != "_doc"})
        fb = self.grammar.get("fallback")
        self.fallback = Locale(loc_dir, fb) if fb and fb != lang else None

    def raw(self, key):
        if key in self.strings:
            return self.strings[key]
        if self.fallback:
            return self.fallback.raw(key)
        return None

    # --- имена ---
    def decline(self, name, case):
        if case in (None, "nom"):
            return name
        if case == "poss":
            return name + self.grammar.get("poss", "")
        for r in self.grammar.get("name_cases", []):
            if name.lower().endswith(r["ends"]):
                base = name[:len(name) - r["cut"]] if r["cut"] else name
                return base + r.get(case, "")
        return name


class Renderer:
    """world: объект с методами name_of(ref, script) -> str и sex_of(ref) -> 'm'|'f'|None."""

    def __init__(self, locale, world):
        self.L = locale
        self.w = world
        self.script = locale.grammar["script"]

    def term(self, ref, case):
        t, i = ref["t"], ref["id"]
        base = TERM_KEYS.get(t, t + ".{id}").format(id=i)
        if case and case != "nom":
            v = self.L.raw(base + "." + case)
            if v is not None:
                return v
        v = self.L.raw(base)
        return v if v is not None else "⟦%s⟧" % base

    def arg(self, args, name, case=None):
        if name not in args:
            return "⟦%s⟧" % name
        v = args[name]
        if isinstance(v, (int, float)):
            return str(v)
        if isinstance(v, str):
            return v
        if "t" in v:
            return self.term(v, case)
        nm = self.w.name_of(v, self.script)
        if "p" in v:
            return self.L.decline(nm, case)
        return nm

    def slot(self, body, args):
        if "#" in body:
            name, forms = body.split("#", 1)
            forms = forms.split("|")
            n = args.get(name, 0)
            idx = plural_index(self.L.grammar["plural"], n if isinstance(n, (int, float)) else 0)
            return forms[min(idx, len(forms) - 1)]
        if ":" in body:
            name, forms = body.split(":", 1)
            forms = forms.split("|")
            sex = self.w.sex_of(args.get(name)) if isinstance(args.get(name), dict) else None
            return forms[1] if sex == "f" and len(forms) > 1 else forms[0]
        if "." in body:
            name, case = body.split(".", 1)
            return self.arg(args, name, case)
        return self.arg(args, body)

    def text(self, key, args, variant_seed=""):
        t = self.L.raw(key)
        if t is None:
            return "⟦%s⟧" % key
        if isinstance(t, list):
            t = t[shash(variant_seed, key) % len(t)]
        s = SLOT.sub(lambda m: self.slot(m.group(1), args), t)
        return s[:1].upper() + s[1:]


def slots_of(template):
    out = set()
    for t in (template if isinstance(template, list) else [template]):
        for m in SLOT.finditer(t):
            out.add(re.split(r"[.:#]", m.group(1), 1)[0])
    return out


def validate_locales(loc_dir, langs, used_keys=()):
    """Ключи во всех локалях, одинаковые слоты, использованные ключи существуют."""
    errs, warns = [], []
    tables = {l: Locale(loc_dir, l) for l in langs}
    base = tables[langs[0]]
    for l, L in tables.items():
        missing = sorted(set(base.strings) - set(L.strings))
        extra = sorted(set(L.strings) - set(base.strings))
        if missing:
            errs.append("loc %s: нет ключей %s" % (l, missing[:8]))
        if extra:
            warns.append("loc %s: лишние ключи %s" % (l, extra[:8]))
        for k, v in base.strings.items():
            if k in L.strings and slots_of(v) != slots_of(L.strings[k]):
                errs.append("loc %s: слоты %s %s != %s" % (l, k, sorted(slots_of(L.strings[k])), sorted(slots_of(v))))
    for k in sorted(set(used_keys)):
        for l, L in tables.items():
            if k not in L.strings:
                errs.append("loc %s: используется, но нет ключа %s" % (l, k))
    return errs, warns
