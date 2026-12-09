# -*- coding: utf-8 -*-
"""Тесты граф-редактора контента (LR-264): python -m unittest discover -s tools/content_graph -p "test_*.py"

Точечная запись: значение после правки = ожидаемое, нетронутый текст файла байт в байт тот же,
стиль новых значений как у соседей. Индекс: записи из списков с id и карт id -> объект, ссылки,
неоднозначности, локализация. Прогон по всему content/: разбор = json.loads, тождественная запись ничего не меняет.
"""
import json
import random
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import index      # noqa: E402
import jsonedit   # noqa: E402

CONTENT = HERE.parent.parent / "content"

EXPANDED = """{
 "_doc": "тест",
 "items": [
  {
   "id": "berries",
   "tags": [
    "food",
    "raw"
   ],
   "stack": 20
  },
  {
   "id": "log",
   "stack": 5
  }
 ]
}
"""

COMPACT = """{
  "goals": [
    {"id": "eat", "needs": ["hunger"], "w": [0.5, 1.0]},
    {"id": "sleep", "needs": ["rest"], "w": [1, 2]}
  ],
  "needs": {
    "hunger": {"decay": 0.5},
    "rest": {"decay": 0.2}
  }
}
"""


class JsonEditTest(unittest.TestCase):
    def check(self, text, out, expect):
        self.assertTrue(jsonedit.same(json.loads(out), expect), out)

    def test_parse_matches_json(self):
        for t in (EXPANDED, COMPACT, '[1, -2.5e3, true, null, "a\\"b\\u00e9"]', "﻿{}"):
            self.assertTrue(jsonedit.same(jsonedit.parse(t).value, json.loads(t.lstrip("﻿"))))

    def test_scalar_change_touches_only_value(self):
        out = jsonedit.set_at(EXPANDED, ["items", 0, "stack"], 33)
        self.assertEqual(out, EXPANDED.replace('"stack": 20', '"stack": 33'))

    def test_same_value_is_noop(self):
        v = json.loads(EXPANDED)
        self.assertEqual(jsonedit.set_at(EXPANDED, [], v), EXPANDED)
        self.assertEqual(jsonedit.set_at(COMPACT, ["goals", 0], json.loads(COMPACT)["goals"][0]), COMPACT)

    def test_float_text_kept(self):
        v = json.loads(COMPACT)
        v["goals"][0]["needs"].append("thirst")
        out = jsonedit.set_at(COMPACT, [], v)
        self.assertIn('"w": [0.5, 1.0]', out)      # 1.0 не превратился в 1
        self.assertIn('"needs": ["hunger", "thirst"]', out)

    def test_append_record_expanded_style(self):
        out = jsonedit.set_at(EXPANDED, ["items", "-"], {"id": "nut", "tags": ["food"]})
        self.assertIn('  {\n   "id": "nut",\n   "tags": [\n    "food"\n   ]\n  }\n ]', out)
        self.assertTrue(out.startswith(EXPANDED[:EXPANDED.index('   "stack": 5')]))

    def test_append_record_compact_style(self):
        out = jsonedit.set_at(COMPACT, ["goals", "-"], {"id": "pray", "needs": [], "w": [1]})
        self.assertIn('    {"id": "sleep", "needs": ["rest"], "w": [1, 2]},\n    {"id": "pray", "needs": [], "w": [1]}\n  ]', out)

    def test_add_map_record(self):
        out = jsonedit.set_at(COMPACT, ["needs", "thirst"], {"decay": 0.7})
        self.assertIn('    "rest": {"decay": 0.2},\n    "thirst": {"decay": 0.7}\n  }', out)

    def test_delete_middle_and_last(self):
        out = jsonedit.delete_at(EXPANDED, ["items", 0])
        self.check(EXPANDED, out, {"_doc": "тест", "items": [{"id": "log", "stack": 5}]})
        out = jsonedit.delete_at(EXPANDED, ["items", 1])
        self.assertTrue(out.endswith('   "stack": 20\n  }\n ]\n}\n'), out)
        out = jsonedit.delete_at(COMPACT, ["needs", "rest"])
        self.assertIn('    "hunger": {"decay": 0.5}\n  }', out)

    def test_edit_record_keeps_neighbours(self):
        v = json.loads(COMPACT)["goals"][1]
        v["needs"] = ["rest", "safety"]
        del v["w"]
        v["new"] = True
        out = jsonedit.set_at(COMPACT, ["goals", 1], v)
        self.assertIn('{"id": "eat", "needs": ["hunger"], "w": [0.5, 1.0]},', out)
        self.check(COMPACT, out, {**json.loads(COMPACT), "goals": [json.loads(COMPACT)["goals"][0], v]})

    def test_crlf_kept(self):
        t = EXPANDED.replace("\n", "\r\n")
        out = jsonedit.set_at(t, ["items", "-"], {"id": "nut", "tags": ["a", "b"]})
        self.assertNotIn("\n", out.replace("\r\n", ""))

    def test_random_edits_on_content(self):
        rnd = random.Random(7)
        files = sorted(CONTENT.rglob("*.json"))
        for f in rnd.sample(files, min(60, len(files))):
            text = f.read_text(encoding="utf-8")
            root = jsonedit.parse(text)
            self.assertTrue(jsonedit.same(root.value, json.loads(text.lstrip("﻿"))), f)
            self.assertEqual(jsonedit.set_at(text, [], root.value), text, f)
            nodes = []

            def walk(n, p):
                nodes.append((p, n))
                for k, c in ((k, c) for k, _a, _b, c in (n.items if n.kind == "obj" else [])):
                    walk(c, p + [k])
                for i, c in enumerate(n.items if n.kind == "arr" else []):
                    walk(c, p + [i])
            walk(root, [])
            for _ in range(4):
                p, n = rnd.choice(nodes[1:] or nodes)
                new = json.loads(json.dumps(n.value))
                if isinstance(new, dict):
                    new["zz"] = [1, {"a": "b"}]
                elif isinstance(new, list):
                    new = new[1:] + ["zz"]
                else:
                    new = "zz"
                out = jsonedit.set_at(text, p, new)
                got = jsonedit.find(jsonedit.parse(out), p).value
                self.assertTrue(jsonedit.same(got, new), (f, p))
                # всё до правимого значения не тронуто
                self.assertEqual(out[:n.start], text[:n.start], (f, p))


class IndexTest(unittest.TestCase):
    def make(self, files):
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        root = Path(d.name) / "content"
        for rel, v in files.items():
            p = root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text(v if isinstance(v, str) else json.dumps(v, ensure_ascii=False, indent=1), encoding="utf-8")
        return index.Graph(root)

    def edges(self, g):
        return {(g.recs[s].id, g.recs[d].coll.kind, d_id, f, amb)
                for s, d, f, amb in g.edges for d_id in [g.recs[d].id]}

    def test_records_and_refs(self):
        g = self.make({
            "ai/items.json": {"items": [{"id": "berries", "tags": ["food"]}, {"id": "log"}]},
            "ai/needs.json": {"needs": [{"id": "hunger"}, {"id": "food"}]},
            "ai/goals.json": {"goals": [{"id": "eat", "need": "hunger", "uses": ["berries"],
                                         "weights": {"hunger": 1.0}, "pre": "has:item:berries"}]},
            "craft/stations.json": {"stations": {"hearth": {"input": "log"}, "oven": {"input": "berries"}}},
            "loc/ru/ai.json": {"item.berries.name": "ягоды", "need.hunger.name": "голод"},
        })
        kinds = sorted((c.kind, c.count, c.is_map) for c in g.colls)
        self.assertEqual(kinds, [("goals", 1, False), ("items", 2, False), ("needs", 2, False), ("stations", 2, True)])
        e = {(s, k, d) for s, k, d, _f, _a in self.edges(g)}
        self.assertIn(("eat", "needs", "hunger"), e)
        self.assertIn(("eat", "items", "berries"), e)
        self.assertIn(("hearth", "items", "log"), e)
        self.assertNotIn(("berries", "needs", "food"), e)      # tags — ярлык, не ссылка
        r = next(r for r in g.recs if r.id == "berries")
        self.assertEqual([x["key"] for x in g.loc_for(r)], ["item.berries.name"])

    def test_ambiguous_and_hints(self):
        g = self.make({
            "a/items.json": {"items": [{"id": "water"}]},
            "b/needs.json": {"needs": [{"id": "water"}]},
            "c/x.json": {"rules": [{"id": "r1", "item": "water"}, {"id": "r2", "what": "water"}]},
        })
        e = self.edges(g)
        self.assertIn(("r1", "items", "water", "item", False), e)
        self.assertEqual({x for x in e if x[0] == "r2"},
                         {("r2", "items", "water", "what", True), ("r2", "needs", "water", "what", True)})

    def test_file_without_records_is_node(self):
        g = self.make({"ui/hud.json": {"icon": "log"}, "ai/items.json": {"items": [{"id": "log"}, {"id": "x"}]}})
        self.assertIn(("hud", "items", "log"), {(s, k, d) for s, k, d, _f, _a in self.edges(g)})

    def test_broken_file_reported(self):
        g = self.make({"a.json": "{oops", "b.json": {"xs": [{"id": "a"}]}})
        self.assertEqual([x["file"] for x in g.errors], ["a.json"])

    def test_root_id_files_and_name_lists(self):
        g = self.make({
            "laws/oath.json": {"id": "oath", "watchers": ["fate"]},
            "pantheon/powers.json": {"powers": [{"id": "fate"}, {"id": "sky"}]},
            "items/food.json": [{"name": "grain", "label": "Grain"}, {"name": "bread", "inputs": ["grain"]}],
        })
        kinds = {(r.id, r.coll.kind) for r in g.recs}
        self.assertIn(("oath", "laws"), kinds)
        self.assertIn(("grain", "food"), kinds)
        e = {(s, k, d) for s, k, d, _f, _a in self.edges(g)}
        self.assertIn(("oath", "powers", "fate"), e)
        self.assertIn(("bread", "food", "grain"), e)
        self.assertNotIn(("grain", "food", "grain"), e)     # name самой записи не ссылка на себя

    def test_systems_catalog(self):
        g = index.Graph(CONTENT)
        by = {s["id"]: s for s in g.systems}
        sys_of = lambda file, kind: g.systems[next(c.system for c in g.colls if c.file == file and c.kind == kind)]["id"]
        self.assertEqual(sys_of("ai/interactions.json", "interactions"), "actions")
        self.assertEqual(sys_of("ai/dialogue_rules/talk.json", "rules"), "dialogue")
        self.assertEqual(sys_of("laws/oath.json", "laws"), "laws")
        self.assertEqual(sys_of("ai/expansion/traits.json", "traits"), "traits")
        self.assertTrue(by["tech"]["hidden"])
        self.assertLess(by["other"]["count"], 50)               # почти всё разложено по системам
        self.assertEqual(sum(s["count"] for s in g.systems), len(g.recs))

    def test_real_content_builds(self):
        g = index.Graph(CONTENT)
        self.assertGreater(len(g.recs), 1000)
        self.assertGreater(len(g.edges), 1000)
        self.assertEqual(g.errors, [])
        json.dumps(g.to_json())


class ServerTest(unittest.TestCase):
    def test_set_conflict_undo(self):
        import server
        d = tempfile.TemporaryDirectory()
        self.addCleanup(d.cleanup)
        root = Path(d.name) / "content"
        root.mkdir()
        (root / "items.json").write_text(EXPANDED, encoding="utf-8")
        app = server.App(root, validate=False)
        n = next(r.idx for r in app.graph.recs if r.id == "log")
        rec = app.api_record(n)
        self.assertEqual(rec["text"], '{\n "id": "log",\n "stack": 5\n}')
        r = app.api_set({"file": "items.json", "path": rec["path"], "value": {"id": "log", "stack": 7},
                         "mtime": rec["mtime"]})
        self.assertTrue(r["changed"])
        self.assertIn('"stack": 7', (root / "items.json").read_text(encoding="utf-8"))
        with self.assertRaises(server.Conflict):        # старый mtime: файл уже другой
            app.api_set({"file": "items.json", "path": rec["path"], "value": {"id": "log"}, "mtime": rec["mtime"]})
        with self.assertRaises(ValueError):             # вне content/
            app.read("../x.json")
        app.api_undo()
        self.assertEqual((root / "items.json").read_text(encoding="utf-8"), EXPANDED)


class CatalogTest(unittest.TestCase):
    """LR-270: content/ai/catalog/<система>.json — абстрактные шаблоны, каждый файл попадает в свою систему графа."""

    def test_catalog_in_systems(self):
        g = index.Graph(CONTENT)
        g.build()
        sysid = {s["i"]: s["id"] for s in g.systems}
        files = sorted((CONTENT / "ai" / "catalog").glob("tpl_*.json"))  # evt_*.json - ноды событий (LR-289), не шаблоны
        self.assertGreaterEqual(len(files), 14)
        seen = set()
        for f in files:
            doc = json.loads(f.read_text(encoding="utf-8"))
            ids = [t["id"] for t in doc["templates"]]
            self.assertEqual(len(ids), len(set(ids)), f.name)
            self.assertFalse(seen & set(ids), f.name)
            seen |= set(ids)
            for t in doc["templates"]:
                self.assertTrue(t["id"].startswith("tpl_%s_" % doc["system"]), t["id"])
            colls = [c for c in g.colls if "catalog/" + f.name in c.file.replace("\\", "/")]
            self.assertTrue(colls, f.name)
            self.assertEqual({sysid[c.system] for c in colls}, {doc["system"]}, f.name)


if __name__ == "__main__":
    unittest.main()
