#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""LR-276: тесты проверки шаблонов крафта из частей (tools/craft_parts_check.py).

  python tools/test_craft_parts.py

Настоящий контент проходит; каждая порча шаблона ловится своей ошибкой.
"""
import copy
import json
import shutil
import sys
import tempfile
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import craft_parts_check as cpc  # noqa: E402

CONTENT = HERE.parent / "content"


class PartsCheck(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp(prefix="lr_parts_"))
        c = cls.tmp / "content"
        shutil.copytree(CONTENT / "ai" / "craft", c / "ai" / "craft")
        shutil.copy(CONTENT / "ai" / "knowledge.json", c / "ai" / "knowledge.json")
        (c / "combat").mkdir(parents=True)
        shutil.copy(CONTENT / "combat" / "armor.json", c / "combat" / "armor.json")
        (c / "species").mkdir()
        for p in (CONTENT / "species").glob("*.json"):
            (c / "species" / p.name).write_text("{}", encoding="utf-8")
        for lang in ("ru", "en"):
            (c / "loc" / lang).mkdir(parents=True)
            shutil.copy(CONTENT / "loc" / lang / "craft_parts.json", c / "loc" / lang / "craft_parts.json")
        cls.content = c
        cls.base = json.loads((c / "ai" / "craft" / "parts.json").read_text(encoding="utf-8"))

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def run_with(self, mutate):
        d = copy.deepcopy(self.base)
        mutate(d)
        (self.content / "ai" / "craft" / "parts.json").write_text(json.dumps(d, ensure_ascii=False), encoding="utf-8")
        try:
            return cpc.check(self.content)
        finally:
            (self.content / "ai" / "craft" / "parts.json").write_text(json.dumps(self.base, ensure_ascii=False), encoding="utf-8")

    def assertErr(self, mutate, needle):
        errs, _, _ = self.run_with(mutate)
        self.assertTrue(any(needle in e for e in errs), f"ждали ошибку с «{needle}», есть: {errs[:5]}")

    def by_id(self, d, sec, i):
        return next(x for x in d[sec] if x.get("id") == i)

    def test_real_content_clean(self):
        errs, warns, info = cpc.check(CONTENT)
        self.assertEqual(errs, [])
        self.assertIn("видов частей", info)

    def test_copy_clean(self):
        errs, _, _ = self.run_with(lambda d: None)
        self.assertEqual(errs, [])

    def test_material_id_not_tag(self):
        self.assertErr(lambda d: self.by_id(d, "layer_kinds", "cover")["tags"].append("oak_wood"), "id материала, а не тег")

    def test_unknown_tag(self):
        self.assertErr(lambda d: self.by_id(d, "operations", "cover")["inputs"][0]["tags"].append("boar"), "неизвестный тег")

    def test_legacy_shape_missing(self):
        self.assertErr(lambda d: d["legacy_shapes"].pop("lump"), "не сведена к part_kind")

    def test_legacy_shape_bad_kind(self):
        self.assertErr(lambda d: d["legacy_shapes"].__setitem__("lump", "boar_tusk"), "не part_kind")

    def test_size_default_out_of_range(self):
        self.assertErr(lambda d: self.by_id(d, "part_kinds", "disc")["size"].__setitem__("radius", [0.1, 0.5, 0.9]), "default вне")

    def test_unknown_surface_on_kind(self):
        self.assertErr(lambda d: self.by_id(d, "part_kinds", "rod")["surfaces"].append("lid"), "поверхность lid")

    def test_condition_unknown_event(self):
        self.assertErr(lambda d: self.by_id(d, "transforms", "harden")["pattern"].append({"event": "pray"}), "событие pray")

    def test_condition_without_tags(self):
        self.assertErr(lambda d: self.by_id(d, "transforms", "harden").pop("requires_tags"), "без requires_tags")

    def test_condition_unknown_prop(self):
        self.assertErr(lambda d: self.by_id(d, "transforms", "harden")["delta"].__setitem__("shininess", 1), "неизвестному свойству")

    def test_reshape_needs_tool(self):
        self.assertErr(lambda d: self.by_id(d, "transforms", "sharpen").__setitem__("tools", []), "без инструмента")

    def test_unknown_tool(self):
        self.assertErr(lambda d: self.by_id(d, "operations", "plate")["tools"].append("laser"), "инструмент laser")

    def test_unknown_skill(self):
        self.assertErr(lambda d: self.by_id(d, "operations", "cover").__setitem__("skill", "boar_taming"), "умение")

    def test_cut_pattern_share(self):
        self.assertErr(lambda d: self.by_id(d, "cut_patterns", "strips")["pieces"].pop(), "сумма share")

    def test_assembly_surface_of_slot(self):
        def m(d):
            self.by_id(d, "assembly_patterns", "plate_with_grip")["slots"][2]["on"] = ["s1", "inner"]
        self.assertErr(m, "нет поверхности/точки inner")

    def test_assembly_forward_ref(self):
        def m(d):
            self.by_id(d, "assembly_patterns", "plate_with_grip")["slots"][1]["on"] = ["s9", "front"]
        self.assertErr(m, "которого нет выше")

    def test_assembly_named_after_archetype(self):
        self.assertErr(lambda d: d["assembly_patterns"].append({"id": "knife", "slots": [{"id": "s1", "role": "body", "kinds": ["plate"]}]}),
                       "совпадает с архетипом")

    def test_assembly_unknown_metric(self):
        def m(d):
            self.by_id(d, "assembly_patterns", "plate_with_grip")["slots"][0]["metric"] = {"shininess": ">=1"}
        self.assertErr(m, "неизвестная метрика")

    def test_layer_unknown_role(self):
        self.assertErr(lambda d: self.by_id(d, "layer_kinds", "plate").__setitem__("role", "armorplate"), "неизвестная роль")

    def test_operation_must_be_assemble(self):
        self.assertErr(lambda d: self.by_id(d, "operations", "wrap").__setitem__("class", "reshape"), "class должен быть assemble")

    def test_combat_zone_unmapped(self):
        def m(d):
            for z in d["body_zones"]:
                if z["id"] == "torso": z.pop("combat")
        self.assertErr(m, "не сведены зоны брони")

    def test_one_default_look(self):
        self.assertErr(lambda d: self.by_id(d, "looks", "wood").__setitem__("tags", []), "ровно один вид без тегов")

    def test_missing_loc(self):
        self.assertErr(lambda d: d["part_kinds"].append(dict(self.by_id(d, "part_kinds", "disc"), id="lid")), "нет ключа part_kind.lid.name")

    def test_limits(self):
        self.assertErr(lambda d: d["limits"].__setitem__("max_parts", 0), "limits.max_parts")

    def test_pattern_cap(self):
        self.assertErr(lambda d: self.by_id(d, "patterns", "grid").__setitem__("count", [4, 99]), "max_pattern_count")

    def test_mixture_unknown_process(self):
        self.assertErr(lambda d: self.by_id(d, "mixture_ops", "grind").__setitem__("process", "blend_magic"), "неизвестный процесс")

    # LR-277 (F1): функции, архетипы, самоделки
    def test_part_function_unknown_name(self):
        self.assertErr(lambda d: d["part_functions"].append({"id": "x", "f": "sharpness * 2"}), "неизвестное имя sharpness")

    def test_part_form_unknown_role(self):
        self.assertErr(lambda d: self.by_id(d, "part_forms", "helm")["needs"].__setitem__("has(visor)", "1"), "неизвестная роль")

    def test_part_form_bad_constraint(self):
        self.assertErr(lambda d: self.by_id(d, "part_forms", "shield")["needs"].__setitem__("block", "big"), "не сравнение")

    def test_part_form_unknown_legacy_form(self):
        self.assertErr(lambda d: self.by_id(d, "part_forms", "spear").__setitem__("form", "pike_x"), "нет в forms.json")

    def test_improvised_needs_fallback(self):
        self.assertErr(lambda d: d.__setitem__("part_improvised", [x for x in d["part_improvised"] if x["fn"] != "any"]), "fn any")

    def test_improvised_unknown_fn(self):
        self.assertErr(lambda d: d["part_improvised"].append({"id": "improvised_q", "fn": "nope"}), "нет функции nope")

    def test_zone_size_unknown_zone(self):
        self.assertErr(lambda d: d["metric_params"]["zone_size"].__setitem__("tail", {"girth": 0.2}), "нет зоны tail")

    def test_loc_keys_cover_all_ids(self):
        keys = cpc.parts_loc_keys(self.base)
        self.assertEqual(len(keys), len(set(keys)))
        for k in self.base["part_kinds"]: self.assertIn(f"part_kind.{k['id']}.name", keys)
        for k in self.base["operations"]: self.assertIn(f"craft_op.{k['id']}.hint", keys)
        for k in self.base["part_forms"]: self.assertIn(f"part_form.{k['id']}.name", keys)


if __name__ == "__main__":
    unittest.main(verbosity=1)
