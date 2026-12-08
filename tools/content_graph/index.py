# -*- coding: utf-8 -*-
"""Граф контента (LR-264): записи с id и ссылки между ними, выведенные из конвенций без списков по файлам.

Запись (нода):
  * объект с "id" (строка) в списке, где у всех объектов есть id;
  * значение в карте id -> объект (объект, где >= 2 значений и все они объекты без "id", ключи не "_*"),
    не глубже 2 уровней от корня файла.
Вложенные коллекции внутри записи не отдельные ноды: их ссылки принадлежат внешней записи.
Файл без записей сам становится нодой (kind "file"), чтобы его ссылки тоже были видны.

Ссылка (ребро): строковое значение или ключ объекта внутри записи, равный id другой записи.
Если id есть в нескольких коллекциях, кандидат выбирается по имени поля (items/item_id ~ items),
префиксу "kind:" в строке, той же папке/файлу; ничья = неоднозначное ребро ко всем (до 4).

Локализация (content/loc/<lang>/*.json) не ноды: строки цепляются к записи по сегменту ключа = id.
"""
import json
import os
import re
from pathlib import Path

MAP_MAX_DEPTH = 2
# поля-ярлыки и тексты: значения в них не ссылки, если коллекция-цель не названа так же (tags -> *tags*)
LABEL_FIELDS = {"tag", "doc", "note", "desc", "description", "comment", "name", "title", "text", "label"}
AMBIG_CAP = 4
_SPLIT = re.compile(r"[^a-z0-9]+")
_WORD = re.compile(r"^[A-Za-z_][A-Za-z0-9_\-]*$")


def singular(w):
    w = w.lower()
    for suf, rep in (("ies", "y"), ("ses", "s"), ("xes", "x"), ("s", "")):
        if w.endswith(suf) and len(w) > len(suf) + 1:
            return w[: -len(suf)] + rep
    return w


def tokens(name):
    out = set()
    for t in _SPLIT.split(str(name).lower()):
        if t and not t.isdigit():
            out.add(singular(t))
    return out - {"id", "ids", "ref", "list", "def", "data", "doc"}


class Collection:
    __slots__ = ("idx", "file", "path", "kind", "dir", "label", "tok", "is_map", "count")

    def __init__(self, idx, file, path, is_map):
        self.idx, self.file, self.path, self.is_map = idx, file, list(path), is_map
        stem = Path(file).stem
        named = [p for p in path if isinstance(p, str)]
        self.kind = named[-1] if named else stem
        self.dir = str(Path(file).parent).replace("\\", "/")
        self.label = file + (" › " + ".".join(str(p) for p in path) if path else "")
        self.tok = tokens(self.kind) | ({singular(stem)} if not named else set())
        self.count = 0

    def to_json(self):
        return {"i": self.idx, "file": self.file, "path": self.path, "kind": self.kind, "dir": self.dir,
                "label": self.label, "map": self.is_map, "count": self.count}


class Record:
    __slots__ = ("idx", "id", "coll", "path", "value")

    def __init__(self, idx, rid, coll, path, value):
        self.idx, self.id, self.coll, self.path, self.value = idx, rid, coll, path, value


def _is_idlist(v):
    return isinstance(v, list) and v and all(isinstance(x, dict) and isinstance(x.get("id"), str) for x in v)


def _is_map(v):
    if not isinstance(v, dict):
        return False
    keys = [k for k in v if not k.startswith("_")]
    if len(keys) < 2:
        return False
    return all(isinstance(v[k], dict) and "id" not in v[k] for k in keys)


def _keys_are_refs(d):
    """Ключи объекта считаются ссылками, только если это карта: значения однородны (все числа/bool
    или все объекты/списки). Объект схемы ({"kind": "x", "n": 2}) и {"m": "boots"} — нет."""
    vals = [x for k, x in d.items() if not k.startswith("_")]
    if not vals:
        return False
    if all(isinstance(x, (int, float)) for x in vals):
        return True
    return all(isinstance(x, (dict, list)) for x in vals) and len(vals) >= 2


class Graph:
    def __init__(self, root):
        self.root = Path(root).resolve()
        self.cache = {}         # rel -> (mtime, size, value | None, err)
        self.loc_cache = {}
        self.build()

    # ------------------------------------------------------------ чтение файлов
    def rel(self, p):
        return Path(p).resolve().relative_to(self.root).as_posix()

    def abspath(self, rel):
        p = (self.root / rel).resolve()
        if self.root != p and self.root not in p.parents:
            raise ValueError("путь вне content/: %s" % rel)
        return p

    def _files(self):
        out = []
        for dp, dns, fns in os.walk(self.root):
            dns[:] = sorted(d for d in dns if not d.startswith(".") and d != "__pycache__")
            for fn in sorted(fns):
                if fn.endswith(".json"):
                    out.append(Path(dp) / fn)
        return out

    def _load(self, p):
        rel = self.rel(p)
        stt = p.stat()
        c = self.cache.get(rel)
        if c and c[0] == stt.st_mtime_ns and c[1] == stt.st_size:
            return c[2], c[3]
        try:
            v = json.loads(p.read_text(encoding="utf-8-sig"))
            err = None
        except Exception as e:     # битый файл видно в списке ошибок, граф строится дальше
            v, err = None, str(e)
        self.cache[rel] = (stt.st_mtime_ns, stt.st_size, v, err)
        return v, err

    # ------------------------------------------------------------ построение
    def build(self):
        self.colls, self.recs, self.errors, self.loc = [], [], [], []
        self.files = []
        by_id = {}
        files = self._files()
        seen = set()
        for p in files:
            rel = self.rel(p)
            seen.add(rel)
            v, err = self._load(p)
            self.files.append(rel)
            if err:
                self.errors.append({"file": rel, "error": err})
                continue
            if rel.startswith("loc/"):
                self._index_loc(rel, v)
                continue
            n0 = len(self.recs)
            self._scan(rel, v, [], 0)
            if len(self.recs) == n0:                       # файл без записей = нода-файл
                c = self._coll(rel, [], False)
                c.kind = "file"
                c.tok = tokens(Path(rel).stem)
                self._rec(c, Path(rel).stem, [], v)
        for k in list(self.cache):
            if k not in seen:
                del self.cache[k]
        for r in self.recs:
            by_id.setdefault(r.id, []).append(r)
        self.by_id = by_id
        self.edges = []
        for r in self.recs:
            self._refs(r)
        self._loc_index()

    def _coll(self, rel, path, is_map):
        c = Collection(len(self.colls), rel, path, is_map)
        self.colls.append(c)
        return c

    def _rec(self, coll, rid, path, value):
        r = Record(len(self.recs), rid, coll, list(path), value)
        self.recs.append(r)
        coll.count += 1
        return r

    def _scan(self, rel, v, path, depth):
        if _is_idlist(v):
            c = self._coll(rel, path, False)
            for i, x in enumerate(v):
                self._rec(c, x["id"], path + [i], x)
            return
        if depth <= MAP_MAX_DEPTH and path and _is_map(v):
            c = self._coll(rel, path, True)
            for k, x in v.items():
                if not k.startswith("_"):
                    self._rec(c, k, path + [k], x)
            return
        if isinstance(v, dict):
            for k, x in v.items():
                if isinstance(x, (dict, list)):
                    self._scan(rel, x, path + [k], depth + 1)
        elif isinstance(v, list):
            for i, x in enumerate(v):
                if isinstance(x, (dict, list)):
                    self._scan(rel, x, path + [i], depth + 1)

    # ------------------------------------------------------------ ссылки
    def _refs(self, r):
        own = r.id
        out = {}

        def cand(s, field):
            if s == own or len(s) < 2:
                return
            hint = None
            if ":" in s and s not in self.by_id:               # "item:berries", "need:hunger<0.15"
                pre, _, rest = s.partition(":")
                m = re.match(r"[A-Za-z0-9_\-]+", rest)
                if not m:
                    return
                hint, s = pre, m.group(0)
            cs = self.by_id.get(s)
            if not cs:
                return
            ftok = tokens(field) | (tokens(hint) if hint else set())
            # запись из карты id -> объект (ключи бывают общими словами: item, default, culture)
            # считается целью только при совпадении имени поля с коллекцией или в том же файле
            strict = bool(ftok & LABEL_FIELDS)
            cs = [c for c in cs if c is not r and
                  ((ftok & c.coll.tok) or (not strict and (not c.coll.is_map or c.coll.file == r.coll.file)))]
            if not cs:
                return
            if len(cs) == 1:
                picks, amb = cs, False
            else:
                best, picks = -99, []
                for c in cs:
                    sc = 0
                    if ftok & c.coll.tok:
                        sc += 4
                    if c.coll.file == r.coll.file:
                        sc += 2
                    elif c.coll.dir == r.coll.dir:
                        sc += 1
                    if c.coll.kind == "file":
                        sc -= 3
                    if sc > best:
                        best, picks = sc, [c]
                    elif sc == best:
                        picks.append(c)
                amb = len(picks) > 1
                picks = picks[:AMBIG_CAP]
            for c in picks:
                key = c.idx
                if key not in out:
                    out[key] = (field, amb)

        def walk(v, field, sub):
            if isinstance(v, str):
                if _WORD.match(v) or ":" in v:
                    cand(v, field)
            elif isinstance(v, dict):
                keymap = _keys_are_refs(v)
                for k, x in v.items():
                    if k == "id" and not sub:
                        continue
                    if k.startswith("_"):
                        continue
                    if keymap and _WORD.match(k):
                        cand(k, field or k)
                    walk(x, k, True)
            elif isinstance(v, list):
                for x in v:
                    walk(x, field, True)

        walk(r.value, "", False)
        for dst, (field, amb) in out.items():
            self.edges.append((r.idx, dst, field, amb))

    # ------------------------------------------------------------ локализация
    def _index_loc(self, rel, v):
        parts = rel.split("/")
        lang = parts[1] if len(parts) > 2 else ""
        if not isinstance(v, dict):
            return

        def flat(d, pre, path):
            for k, x in d.items():
                if k.startswith("_"):
                    continue
                key = pre + k if not pre else pre + "." + k
                if isinstance(x, dict) and not any(isinstance(y, str) for y in x.values()):
                    flat(x, key, path + [k])
                else:
                    self.loc.append((lang, rel, key, path + [k], x))
        flat(v, "", [])

    def _loc_index(self):
        seg = {}
        for i, (_lang, _rel, key, _p, _v) in enumerate(self.loc):
            for s in set(key.split(".")):
                seg.setdefault(s, []).append(i)
        self.loc_seg = seg

    def loc_for(self, r):
        hits = self.loc_seg.get(r.id, [])
        if not hits:
            return []
        tok = r.coll.tok
        rows = []
        for i in hits:
            lang, rel, key, path, val = self.loc[i]
            pre = key.split(".")[0]
            rows.append({"lang": lang, "file": rel, "key": key, "path": path, "value": val,
                         "match": bool(tokens(pre) & tok)})
        if any(x["match"] for x in rows):
            rows = [x for x in rows if x["match"]]
        rows.sort(key=lambda x: (x["key"], x["lang"]))
        return rows[:200]

    # ------------------------------------------------------------ выдача
    def to_json(self):
        return {
            "root": str(self.root),
            "colls": [c.to_json() for c in self.colls],
            "nodes": [[r.id, r.coll.idx, r.path] for r in self.recs],
            "edges": [list(e) for e in self.edges],
            "errors": self.errors,
            "files": self.files,
        }
