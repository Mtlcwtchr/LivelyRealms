#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""LR-276 (F0 эпика LR-275): проверка абстрактных шаблонов крафта из частей, content/ai/craft/parts.json.

Вызывается из tools/validate_content.py (подкоманда parts) и из tools/test_craft_parts.py.
Только stdlib. Схема: doc/design/CRAFT_PARTS.md.

Что проверяется:
  - разделы и уникальность id; limits — положительные целые;
  - part_kinds: размеры [min, max, default] с min <= default <= max, поверхности/точки/роли известны, не больше max_surfaces;
  - layer_kinds, operations, transforms, cut_patterns, assembly_patterns, mixture_ops, looks, name_mods:
    ссылки на роли, виды частей, поверхности, узоры, метрики, теги материалов, инструменты, станции,
    процессы, изъяны, умения (knowledge.json), события условий, зоны тела;
  - абстрактность: в фильтрах только ТЕГИ материалов (не id материалов, не id существ и не id архетипов);
  - legacy_shapes: каждая форма shapes.json сведена к part_kind (мост для F1), лишних нет;
  - body_zones покрывают зоны брони боя (content/combat/armor.json cover);
  - ключи локализации ru и en для каждого шаблона (parts_loc_keys).
"""
import json
import re
from pathlib import Path

SECTIONS = ["limits", "surfaces", "attach_points", "body_zones", "roles", "part_kinds", "layer_kinds", "patterns",
            "metrics", "operations", "transforms", "condition_events", "cut_patterns", "assembly_patterns",
            "name_mods", "mixture_ops", "looks", "look_ramps", "look_patterns", "look_aging", "reasons",
            "legacy_shapes"]
SCOPES = {"item", "part", "surface", "zone"}
TARGETS = {"surface", "part", "pattern", "point"}
CLASSES = {"reshape", "condition", "convert", "divide", "join"}
AXES = {"extent", "taper", "edge_angle", "roughness", "hollow", "profile", "curve"}
ROLE_GROUPS = {"structure", "layer", "attached", "joint"}
FACINGS = {"out", "in", "side", "end"}
CMP = re.compile(r"^(>=|<=|>|<|=)?\s*-?\d+(\.\d+)?$|^-?\d+(\.\d+)?\.\.-?\d+(\.\d+)?$")
# id существ и архетипов в шаблонах запрещены (конкретика только в рантайме); теги — можно
MAX_EXPR = 300


def _load(p):
    return json.loads(Path(p).read_text(encoding="utf-8"))


def _list_ids(v):
    return [x.get("id") for x in v if isinstance(x, dict)] if isinstance(v, list) else []


def parts_loc_keys(d):
    """Ключи локализации, которые обязаны быть в ru и en (F4 показывает их в окне, F1 в имени вещи)."""
    k = []
    for x in d.get("part_kinds", []): k.append(f"part_kind.{x['id']}.name")
    for x in d.get("roles", []): k.append(f"part_role.{x['id']}.name")
    for x in d.get("surfaces", []): k.append(f"surface.{x['id']}.name")
    for x in d.get("attach_points", []): k.append(f"attach_point.{x['id']}.name")
    for x in d.get("body_zones", []): k.append(f"zone.{x['id']}.name")
    for x in d.get("layer_kinds", []): k.append(f"layer.{x['id']}.name")
    for x in d.get("patterns", []): k.append(f"pattern.{x['id']}.name")
    for x in d.get("metrics", []): k.append(f"metric.{x['id']}.name")
    for x in d.get("operations", []): k += [f"craft_op.{x['id']}.name", f"craft_op.{x['id']}.hint"]
    for x in d.get("transforms", []): k += [f"transform.{x['id']}.name", f"transform.{x['id']}.done"]
    for x in d.get("cut_patterns", []): k.append(f"cut_pattern.{x['id']}.name")
    for x in d.get("assembly_patterns", []): k.append(f"assembly_pattern.{x['id']}.name")
    for x in d.get("name_mods", []): k.append(f"name_mod.{x['id']}")
    for x in d.get("mixture_ops", []): k.append(f"mixture_op.{x['id']}.name")
    for r in d.get("reasons", []): k.append(f"craft.parts.reason.{r}")
    for x in d.get("part_forms", []) + d.get("part_improvised", []): k.append(f"part_form.{x['id']}.name")
    return k


def _flat(d, pre=""):
    out = {}
    for kk, v in d.items():
        if kk == "_doc": continue
        key = f"{pre}.{kk}" if pre else kk
        if isinstance(v, dict) and "nom" not in v: out.update(_flat(v, key))
        else: out[key] = v
    return out


def _lang_keys(d):
    keys = set()
    if d.is_dir():
        for p in sorted(d.glob("*.json")):
            if p.name.startswith("_"): continue
            try: keys |= set(_flat(_load(p)))
            except Exception: pass
    return keys


def check(content: Path):
    """Возвращает (errs, warns, info). content — каталог content/ репозитория."""
    E, W = [], []
    craft = content / "ai" / "craft"
    pf = craft / "parts.json"
    if not pf.exists():
        return [], ["нет ai/craft/parts.json, пропуск"], ""
    try:
        d = _load(pf)
    except Exception as e:
        return [f"parts.json не парсится: {e}"], [], ""

    # --- окружение: что известно в остальном контенте
    mats = _load(craft / "materials.json").get("materials", []) if (craft / "materials.json").exists() else []
    mat_ids = {m["id"] for m in mats}
    mat_tags = {t for m in mats for t in m.get("tags", [])}
    props = {k for m in mats for k in m.get("p", {})} | {"strength", "warmth", "waterproof", "cover"}
    shapes = {s["id"] for s in _load(craft / "shapes.json").get("shapes", [])} if (craft / "shapes.json").exists() else set()
    procs = _load(craft / "processes.json").get("processes", []) if (craft / "processes.json").exists() else []
    proc_ids = {p["id"] for p in procs}
    tool_tags = {t for p in procs for t in (p.get("requires", {}).get("tool") or [])}
    stations = _load(craft / "stations.json").get("stations", []) if (craft / "stations.json").exists() else []
    station_tags = {t for s in stations for t in s.get("tags", [])} | {s["id"] for s in stations}
    flaws = {f["id"] for f in _load(craft / "flaws.json").get("flaws", [])} if (craft / "flaws.json").exists() else set()
    forms_doc = _load(craft / "forms.json") if (craft / "forms.json").exists() else {}
    form_ids = {f["id"] for f in forms_doc.get("forms", []) + forms_doc.get("improvised", [])}
    kn = content / "ai" / "knowledge.json"
    skills = {x["id"] for x in _load(kn).get("knowledge", [])} if kn.exists() else set()
    species = {p.stem for p in (content / "species").glob("*.json")} if (content / "species").is_dir() else set()
    armor = content / "combat" / "armor.json"
    combat_zones = set()
    if armor.exists():
        for v in _load(armor).values():
            if isinstance(v, dict): combat_zones |= set(v.get("cover", []))

    for s in SECTIONS:
        if s not in d: E.append(f"нет раздела {s}")

    def ids(sec):
        v = d.get(sec, [])
        out = _list_ids(v) if isinstance(v, list) and v and isinstance(v[0], dict) else list(v) if isinstance(v, list) else []
        seen = set()
        for i in out:
            if not i or not isinstance(i, str): E.append(f"{sec}: пустой id")
            elif i in seen: E.append(f"{sec}: дубль id {i}")
            seen.add(i)
        return set(out)

    surfaces, points, zones, roles = ids("surfaces"), ids("attach_points"), ids("body_zones"), ids("roles")
    kinds, layers, patterns, metrics = ids("part_kinds"), ids("layer_kinds"), ids("patterns"), ids("metrics")
    ops, trs, cuts, asm = ids("operations"), ids("transforms"), ids("cut_patterns"), ids("assembly_patterns")
    mods, mixes, looks, reasons = ids("name_mods"), ids("mixture_ops"), ids("looks"), ids("reasons")
    events = ids("condition_events")
    ramps, lpat, aging = set(d.get("look_ramps", [])), set(d.get("look_patterns", [])), set(d.get("look_aging", []))

    lim = d.get("limits", {})
    for k in ("max_parts", "max_depth", "max_layers_per_surface", "max_pattern_count", "max_surfaces"):
        v = lim.get(k)
        if not isinstance(v, int) or v <= 0: E.append(f"limits.{k}: нужно целое > 0")
    max_surf = lim.get("max_surfaces", 6) if isinstance(lim.get("max_surfaces"), int) else 6
    max_pat = lim.get("max_pattern_count", 32) if isinstance(lim.get("max_pattern_count"), int) else 32

    def tags_ok(at, tags):
        for t in tags or []:
            if t in mat_tags: continue
            if t in mat_ids: E.append(f"{at}: «{t}» — id материала, а не тег (в шаблонах только теги)")
            elif t in species: E.append(f"{at}: «{t}» — id существа (конкретика только в origin рантайма)")
            else: E.append(f"{at}: неизвестный тег материала {t}")

    def sub(at, vals, known, what):
        for v in vals or []:
            if v not in known: E.append(f"{at}: неизвестн. {what} {v}")

    def rng(at, v, lo=None):
        if not (isinstance(v, list) and len(v) in (2, 3) and all(isinstance(x, (int, float)) for x in v)):
            E.append(f"{at}: нужен [min, max] или [min, max, default]"); return
        if v[0] > v[1]: E.append(f"{at}: min > max")
        if len(v) == 3 and not v[0] <= v[2] <= v[1]: E.append(f"{at}: default вне [min, max]")
        if lo is not None and v[0] < lo: E.append(f"{at}: min < {lo}")

    def skill_ok(at, x):
        if skills and x.get("skill") and x["skill"] not in skills: E.append(f"{at}: неизвестное умение {x['skill']}")
        for sb in x.get("skill_by", []):
            tags_ok(at + " skill_by", [sb.get("tag")])
            if skills and sb.get("skill") not in skills: E.append(f"{at}: неизвестное умение {sb.get('skill')}")

    def flaws_ok(at, fl):
        for f in fl or []:
            fid = f.get("id") if isinstance(f, dict) else f
            if flaws and fid not in flaws: E.append(f"{at}: неизвестный изъян {fid}")
            if isinstance(f, dict) and len(str(f.get("p", ""))) > MAX_EXPR: E.append(f"{at}: слишком длинная формула")

    for x in d.get("surfaces", []):
        if x.get("facing") not in FACINGS: E.append(f"surface {x.get('id')}: facing не из {sorted(FACINGS)}")
    for x in d.get("roles", []):
        if x.get("group") not in ROLE_GROUPS: E.append(f"role {x.get('id')}: group не из {sorted(ROLE_GROUPS)}")
    for x in d.get("body_zones", []):
        if x.get("combat") and x["combat"] not in combat_zones and combat_zones:
            E.append(f"zone {x['id']}: зоны боя {x['combat']} нет в combat/armor.json")
    miss_z = combat_zones - {x.get("combat") for x in d.get("body_zones", [])}
    if miss_z: E.append(f"body_zones: не сведены зоны брони боя {sorted(miss_z)} (поле combat)")

    kind_surf = {}
    for x in d.get("part_kinds", []):
        at = f"part_kind {x.get('id')}"
        if not x.get("shape"): E.append(f"{at}: нет shape")
        if not x.get("mesh"): E.append(f"{at}: нет mesh (генератор вида F3)")
        size = x.get("size", {})
        if not size: E.append(f"{at}: нет size")
        for k, v in size.items(): rng(f"{at} size.{k}", v, 0)
        sub(at, x.get("surfaces"), surfaces, "поверхность")
        sub(at, x.get("points"), points, "точка крепления")
        sub(at, x.get("roles"), roles, "роль")
        if len(x.get("surfaces", [])) > max_surf: E.append(f"{at}: поверхностей больше {max_surf}")
        if not x.get("roles"): E.append(f"{at}: нет допустимых ролей")
        kind_surf[x.get("id")] = set(x.get("surfaces", [])) | set(x.get("points", []))

    for x in d.get("layer_kinds", []):
        at = f"layer {x.get('id')}"
        if x.get("role") not in roles: E.append(f"{at}: неизвестная роль {x.get('role')}")
        tags_ok(at, x.get("tags"))
        if "thick" in x: rng(f"{at} thick", x["thick"], 0)
        sub(at, x.get("shrinks_on"), events, "событие")

    for x in d.get("patterns", []):
        at = f"pattern {x.get('id')}"
        rng(f"{at} count", x.get("count"), 1)
        if isinstance(x.get("count"), list) and x["count"] and x["count"][-1] > max_pat:
            E.append(f"{at}: count больше limits.max_pattern_count {max_pat}")
        sub(at, x.get("on"), surfaces, "поверхность")

    for x in d.get("metrics", []):
        at = f"metric {x.get('id')}"
        if x.get("scope") not in SCOPES: E.append(f"{at}: scope не из {sorted(SCOPES)}")
        if not x.get("unit"): E.append(f"{at}: нет unit")

    def inputs_ok(at, inputs):
        if not inputs: E.append(f"{at}: нет входов")
        slots = set()
        for s in inputs or []:
            a2 = f"{at} slot {s.get('slot')}"
            if not s.get("slot") or s["slot"] in slots: E.append(f"{a2}: пустой или повторный слот")
            slots.add(s.get("slot"))
            sub(a2, [k for k in s.get("kinds", []) if k != "any"], kinds, "вид части")
            tags_ok(a2, s.get("tags"))
            if "count" in s: rng(f"{a2} count", s["count"], 1)

    for x in d.get("operations", []):
        at = f"operation {x.get('id')}"
        if x.get("class") != "assemble": E.append(f"{at}: class должен быть assemble (преобразования — в transforms)")
        if x.get("target") not in TARGETS: E.append(f"{at}: target не из {sorted(TARGETS)}")
        if x.get("layer") and x["layer"] not in layers: E.append(f"{at}: неизвестный слой {x['layer']}")
        if x.get("target") in ("surface", "part") and not x.get("layer"): E.append(f"{at}: операция над поверхностью/частью без layer")
        inputs_ok(at, x.get("inputs"))
        sub(at, x.get("tools"), tool_tags, "инструмент")
        if x.get("process") and x["process"] not in proc_ids: E.append(f"{at}: неизвестный процесс {x['process']}")
        skill_ok(at, x); flaws_ok(at, x.get("flaws"))
        if not isinstance(x.get("time"), (int, float)) or x["time"] <= 0: E.append(f"{at}: time > 0")
        if not 0 <= x.get("diff", -1) <= 1: E.append(f"{at}: diff вне 0..1")

    for x in d.get("transforms", []):
        at = f"transform {x.get('id')}"
        c = x.get("class")
        if c not in CLASSES: E.append(f"{at}: class не из {sorted(CLASSES)}"); continue
        sub(at, x.get("tools"), tool_tags, "инструмент")
        sub(at, x.get("stations"), station_tags, "станция")
        sub(at, x.get("on"), surfaces, "поверхность")
        tags_ok(at, x.get("requires_tags")); tags_ok(at, x.get("requires_not"))
        if x.get("process") and x["process"] not in proc_ids: E.append(f"{at}: неизвестный процесс {x['process']}")
        skill_ok(at, x); flaws_ok(at, x.get("flaws"))
        if c == "reshape":
            if x.get("axis") not in AXES: E.append(f"{at}: ось {x.get('axis')} не из {sorted(AXES)}")
            if x.get("dir") not in (-1, 1): E.append(f"{at}: dir -1 или 1")
            if not x.get("tools"): E.append(f"{at}: reshape без инструмента")
        if c == "condition":
            pat = x.get("pattern")
            if not pat: E.append(f"{at}: нет pattern событий")
            for ev in pat or []:
                if ev.get("event") not in events: E.append(f"{at}: событие {ev.get('event')} не из condition_events")
                for k in ("at", "rate"):
                    if k in ev and not CMP.match(str(ev[k])): E.append(f"{at}: {k}={ev[k]} не сравнение")
            if not x.get("requires_tags"): E.append(f"{at}: condition без requires_tags (что угодно закалится)")
            for k in x.get("delta", {}):
                if k not in props: E.append(f"{at}: delta по неизвестному свойству {k}")
            if not x.get("delta"): E.append(f"{at}: нет delta")
            if x.get("after") and x["after"] not in trs: E.append(f"{at}: after {x['after']} — нет такого преобразования")
        if c == "reshape" and "min" in x and "max" in x and not x["min"] <= x.get("rest", x["min"]) <= x["max"]:
            E.append(f"{at}: rest вне min..max")
        if c == "join":
            if not x.get("from_kinds"): E.append(f"{at}: нет from_kinds")
            sub(at, x.get("from_kinds"), kinds, "вид части")
            if not x.get("binder_tags"): E.append(f"{at}: шов без binder_tags")
            tags_ok(at, x.get("binder_tags"))
        if c in ("convert", "divide"):
            sub(at, x.get("from_kinds"), kinds, "вид части")
            if not x.get("from_kinds"): E.append(f"{at}: нет from_kinds")
        if c == "convert" and x.get("to_kind") not in kinds: E.append(f"{at}: to_kind {x.get('to_kind')} не part_kind")
        if c == "divide":
            if x.get("pattern_from") and x["pattern_from"] not in d: E.append(f"{at}: нет раздела {x['pattern_from']}")
            if "pieces" in x: rng(f"{at} pieces", x["pieces"], 2)
        for k, v in (x.get("params") or {}).items(): rng(f"{at} params.{k}", v)

    for x in d.get("cut_patterns", []):
        at = f"cut_pattern {x.get('id')}"
        tot = 0.0
        for pc in x.get("pieces", []):
            if pc.get("role") not in roles: E.append(f"{at}: неизвестная роль {pc.get('role')}")
            if pc.get("zone") and pc["zone"] not in zones: E.append(f"{at}: неизвестная зона {pc['zone']}")
            tot += pc.get("share", 0)
        if abs(tot - 1.0) > 1e-6: E.append(f"{at}: сумма share {tot:g} != 1")

    allowed_ops = ops | trs
    for x in d.get("assembly_patterns", []):
        at = f"assembly_pattern {x.get('id')}"
        if x.get("id") in form_ids: E.append(f"{at}: id совпадает с архетипом — шаблон называется по строению, не по вещи")
        seen = {}
        if not x.get("slots"): E.append(f"{at}: нет slots")
        if x.get("slots") and x["slots"][0].get("on"): E.append(f"{at}: первый слот — корень, без on")
        if x.get("slots") and x["slots"][0].get("optional"): E.append(f"{at}: корень не может быть optional")
        for s in x.get("slots", []):
            a2 = f"{at} {s.get('id')}"
            if not s.get("id") or s["id"] in seen: E.append(f"{a2}: пустой или повторный id слота")
            if s.get("role") not in roles: E.append(f"{a2}: неизвестная роль {s.get('role')}")
            sub(a2, s.get("kinds"), kinds, "вид части")
            tags_ok(a2, s.get("tags"))
            for mk, mv in (s.get("metric") or {}).items():
                if mk not in metrics: E.append(f"{a2}: неизвестная метрика {mk}")
                if not CMP.match(str(mv)): E.append(f"{a2}: {mk}={mv} не сравнение")
            if "count" in s: rng(f"{a2} count", s["count"], 1)
            if s.get("from") and s["from"] not in d: E.append(f"{a2}: нет раздела {s['from']}")
            on = s.get("on")
            if on:
                if s.get("op") not in allowed_ops: E.append(f"{a2}: op {s.get('op')} не операция и не преобразование")
                if not isinstance(on, list) or len(on) < 2: E.append(f"{a2}: on = [слот, поверхность|точка, (узор)]"); continue
                if on[0] not in seen: E.append(f"{a2}: on ссылается на слот {on[0]}, которого нет выше")
                else:
                    can = set().union(*[kind_surf.get(k, set()) for k in seen[on[0]]]) if seen[on[0]] else surfaces | points
                    if on[1] not in can: E.append(f"{a2}: у {on[0]} нет поверхности/точки {on[1]}")
                for extra in on[2:]:
                    if extra not in patterns and extra not in points: E.append(f"{a2}: {extra} не узор и не точка")
            seen[s.get("id")] = s.get("kinds", [])

    for x in d.get("name_mods", []):
        if not x.get("when") or len(x["when"]) > MAX_EXPR: E.append(f"name_mod {x.get('id')}: пустое или длинное when")

    for x in d.get("mixture_ops", []):
        at = f"mixture_op {x.get('id')}"
        if x.get("process") not in proc_ids: E.append(f"{at}: неизвестный процесс {x.get('process')}")
        sub(at, x.get("stations"), station_tags, "станция")
        tags_ok(at, x.get("needs_tags"))
        rng(f"{at} range", x.get("range"))
        if not x.get("param"): E.append(f"{at}: нет param")

    default = [x for x in d.get("looks", []) if not x.get("tags")]
    if len(default) != 1: E.append(f"looks: нужен ровно один вид без тегов (по умолчанию), есть {len(default)}")
    for x in d.get("looks", []):
        at = f"look {x.get('id')}"
        tags_ok(at, x.get("tags"))
        if x.get("ramp") not in ramps: E.append(f"{at}: рампа {x.get('ramp')} не из look_ramps")
        if x.get("pattern") not in lpat: E.append(f"{at}: узор {x.get('pattern')} не из look_patterns")
        if x.get("aging") not in aging: E.append(f"{at}: старение {x.get('aging')} не из look_aging")
        if not 0 <= x.get("sheen", -1) <= 1: E.append(f"{at}: sheen вне 0..1")
    look_tags = {t for x in d.get("looks", []) for t in x.get("tags", [])}
    plain = sorted(m["id"] for m in mats if not set(m.get("tags", [])) & look_tags and not set(m.get("tags", [])) & {"food", "liquid", "herb", "reagent"})
    if plain: W.append(f"looks: {len(plain)} твёрдых материалов рисуются видом по умолчанию (напр. {plain[0]})")

    leg = {k: v for k, v in d.get("legacy_shapes", {}).items() if k != "_doc"}
    for s in sorted(shapes - set(leg)): E.append(f"legacy_shapes: форма {s} из shapes.json не сведена к part_kind")
    for s, k in sorted(leg.items()):
        if s not in shapes: E.append(f"legacy_shapes: {s} нет в shapes.json")
        if k not in kinds: E.append(f"legacy_shapes {s}: {k} не part_kind")

    # абстрактность: id шаблонов не повторяют id существ и материалов
    for sec in ("part_kinds", "roles", "layer_kinds", "operations", "transforms", "assembly_patterns", "cut_patterns"):
        for i in _list_ids(d.get(sec, [])):
            if i in species: E.append(f"{sec} {i}: id существа в шаблоне")
            if i in mat_ids and sec not in ("part_kinds", "layer_kinds", "transforms", "operations"):
                E.append(f"{sec} {i}: id материала в шаблоне")

    # LR-277 (F1): функции, архетипы, самоделки, константы метрик
    fn_ids = ids("part_functions")
    names_ok = metrics | fn_ids | {"q", "parts", "form_score"}
    ident = re.compile(r"[a-z_][a-z0-9_]*(?:\.[a-z0-9_]+)*")
    def expr_ok(at, src, known_fns):
        if not isinstance(src, str) or not src.strip():
            E.append(f"{at}: пустое выражение"); return
        if len(src) > MAX_EXPR: E.append(f"{at}: выражение длиннее {MAX_EXPR}")
        for m in re.finditer(r"(has|count|mass|role)\(\s*([a-z_]*)\s*\)", src):
            if m.group(2) and m.group(2) not in roles: E.append(f"{at}: {m.group(1)}({m.group(2)}) — неизвестная роль")
        src = re.sub(r"(has|count|mass|role|tag|flaw|layer)\(\s*[a-z_]*\s*\)", "0", src)
        bare = re.sub(r"(clamp|min|max|abs|floor|ceil|round|pow|sqrt|exp|log|lerp|sign|step)\s*\(", "(", src)
        for m in ident.finditer(bare):
            n = m.group(0)
            if n in ("and", "or", "not"): continue
            head, _, rest = n.partition(".")
            if n in names_ok or n in known_fns: continue
            if head in ("coverage", "gap") and rest in zones: continue
            if head == "area" and rest in surfaces: continue
            if head == "layer" and rest in layers: continue
            if head in ("mat", "root") and (rest in props or rest == "count"): continue
            if head in roles and (rest in props or rest in ("mass", "q", "count", "len")): continue
            E.append(f"{at}: неизвестное имя {n}")
    seen_fn = set()
    for x in d.get("part_functions", []):
        expr_ok(f"part_function {x.get('id')}", x.get("f"), seen_fn)
        seen_fn.add(x.get("id"))
    pforms = ids("part_forms")
    for x in d.get("part_forms", []):
        at = f"part_form {x.get('id')}"
        if x.get("form") and x["form"] not in form_ids: E.append(f"{at}: form {x['form']} нет в forms.json")
        if not x.get("needs"): E.append(f"{at}: нет needs")
        for k, v in (x.get("needs") or {}).items():
            expr_ok(at, k, fn_ids)
            if not isinstance(v, str) or not CMP.match(v.strip()): E.append(f"{at}: условие {k}: {v!r} не сравнение")
    imp = ids("part_improvised")
    if not any(x.get("fn") == "any" for x in d.get("part_improvised", [])): E.append("part_improvised: нет запасной (fn any)")
    for x in d.get("part_improvised", []):
        if x.get("fn") != "any" and x.get("fn") not in fn_ids: E.append(f"part_improvised {x.get('id')}: нет функции {x.get('fn')}")
        if x.get("id") in pforms: E.append(f"part_improvised {x.get('id')}: id совпадает с part_form")
    mp = d.get("metric_params", {})
    for k, v in mp.items():
        if k in ("_doc", "density_by_tag", "zone_size"): continue
        if not isinstance(v, (int, float)): E.append(f"metric_params {k}: не число")
    for e in mp.get("density_by_tag", []):
        if not (isinstance(e, list) and len(e) == 2 and isinstance(e[1], (int, float)) and e[1] > 0):
            E.append(f"metric_params density_by_tag: плохая запись {e}")
        elif e[0] not in mat_tags: W.append(f"metric_params density_by_tag: тег {e[0]} не встречается у материалов")
    for z in mp.get("zone_size", {}):
        if z not in zones: E.append(f"metric_params zone_size: нет зоны {z}")

    # локализация
    need = parts_loc_keys(d)
    for lang in ("ru", "en"):
        have = _lang_keys(content / "loc" / lang)
        miss = [k for k in need if k not in have]
        for k in miss[:40]: E.append(f"loc/{lang}: нет ключа {k}")
        if len(miss) > 40: E.append(f"loc/{lang}: и ещё {len(miss) - 40} ключей")

    info = (f"видов частей {len(kinds)}, ролей {len(roles)}, операций {len(ops)}, преобразований {len(trs)}, "
            f"шаблонов сборки {len(asm)}, метрик {len(metrics)}, ключей loc {len(need)}")
    return E, W, info
