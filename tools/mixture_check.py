#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""LR-282 (F6 эпика LR-275): проверка правил смесей, content/ai/craft/mixtures.json.

Вызывается из tools/validate_content.py (подкоманда mixtures). Только stdlib. Модель: src/sim/craft/mixture.hpp.

Что проверяется:
  - config — числа; cook.stages по возрастанию, последняя стадия покрывает 1.0; rate_by_tag — теги материалов;
  - effects: volatility 0..1, soluble — из solvents; solvents — теги материалов;
  - ferment_to — материал; у жидкостей (тег liquid) есть свойство volatility 0..1;
  - archetypes: уникальные id, непустое when, item есть в items.json, form есть в forms.json;
  - локализация ru и en: mixture.form.<id>.name (и fallback), mixture.taste.<ось>, mixture.eff.<эффект>,
    item.<id>.name для вещей архетипов.
"""
import json
from pathlib import Path


def _load(p):
    return json.loads(Path(p).read_text(encoding="utf-8"))


def _items(ai: Path):
    ids = set()
    for f in ai.rglob("items*.json"):
        try:
            d = _load(f)
        except Exception:
            continue
        xs = d.get("items", []) if isinstance(d, dict) else d
        if isinstance(xs, dict):
            ids |= set(xs)
        elif isinstance(xs, list):
            ids |= {x.get("id") for x in xs if isinstance(x, dict)}
    return ids


def _loc(content: Path, lang: str):
    out = {}
    d = content / "loc" / lang
    if d.is_dir():
        for f in sorted(d.glob("*.json")):
            try:
                out.update(_load(f))
            except Exception:
                pass
    return out


def mixture_loc_keys(d):
    k = [f"mixture.form.{d.get('fallback', 'slop')}.name"]
    for a in d.get("archetypes", []):
        k.append(f"mixture.form.{a['id']}.name")
        if a.get("item"):
            k.append(f"item.{a['item']}.name")
    for ax in d.get("taste_axes", []):
        k.append(f"mixture.taste.{ax}")
    for e in d.get("medicinal", []):
        k.append(f"mixture.eff.{e}")
    k.append("mixture.name")
    return sorted(set(k))


def check(content: Path):
    """Возвращает (errs, warns, info). content — каталог content/ репозитория."""
    E, W = [], []
    craft = content / "ai" / "craft"
    mf = craft / "mixtures.json"
    if not mf.exists():
        return [], ["нет ai/craft/mixtures.json, пропуск"], ""
    try:
        d = _load(mf)
    except Exception as e:
        return [f"mixtures.json не парсится: {e}"], [], ""
    mats = _load(craft / "materials.json").get("materials", []) if (craft / "materials.json").exists() else []
    mat_ids = {m["id"] for m in mats}
    mat_tags = {t for m in mats for t in m.get("tags", [])}
    forms = _load(craft / "forms.json") if (craft / "forms.json").exists() else []
    forms = forms.get("forms", []) if isinstance(forms, dict) else forms
    form_ids = {f.get("id") for f in forms if isinstance(f, dict)}
    items = _items(content / "ai")

    for k, v in d.get("config", {}).items():
        if not isinstance(v, (int, float)):
            E.append(f"config.{k}: не число")
    st = d.get("cook", {}).get("stages", [])
    tos = [s.get("to", 0) for s in st]
    if not st or tos != sorted(tos) or tos[-1] < 1.0:
        E.append("cook.stages: нужны по возрастанию 'to', последняя >= 1.0")
    for t in d.get("cook", {}).get("rate_by_tag", {}):
        if t not in mat_tags:
            E.append(f"cook.rate_by_tag: тег {t} не встречается у материалов")
    solvents = d.get("solvents", {})
    for s, tags in solvents.items():
        for t in tags:
            if t not in mat_tags:
                W.append(f"solvents.{s}: тег {t} не встречается у материалов")
    for e, x in d.get("effects", {}).items():
        v = x.get("volatility")
        if v is not None and not 0 <= v <= 1:
            E.append(f"effects.{e}: volatility вне 0..1")
        for s in x.get("soluble", []):
            if s not in solvents:
                E.append(f"effects.{e}: растворитель {s} не из solvents")
    if d.get("ferment_to") and d["ferment_to"] not in mat_ids:
        E.append(f"ferment_to: нет материала {d['ferment_to']}")
    for m in mats:
        v = m.get("p", {}).get("volatility")
        if v is not None and not 0 <= v <= 1:
            E.append(f"материал {m['id']}: volatility вне 0..1")
        if "liquid" in m.get("tags", []) and v is None:
            W.append(f"материал {m['id']}: жидкость без volatility (не перегоняется)")

    seen = set()
    for a in d.get("archetypes", []):
        i = a.get("id")
        if not i or i in seen:
            E.append(f"archetype {i}: пустой или повторный id")
        seen.add(i)
        if not a.get("when"):
            E.append(f"archetype {i}: пустое when")
        if a.get("item") and a["item"] not in items:
            E.append(f"archetype {i}: нет вещи {a['item']} в items.json")
        if a.get("form") and a["form"] not in form_ids:
            E.append(f"archetype {i}: нет формы {a['form']} в forms.json")

    for lang in ("ru", "en"):
        loc = _loc(content, lang)
        miss = [k for k in mixture_loc_keys(d) if k not in loc]
        for k in miss:
            E.append(f"loc {lang}: нет ключа {k}")
    info = f"{len(d.get('archetypes', []))} архетипов, {len(d.get('taste_axes', []))} осей вкуса"
    return E, W, info


if __name__ == "__main__":
    import sys
    root = Path(__file__).resolve().parent.parent / "content"
    e, w, i = check(root)
    for x in e: print("ERR ", x)
    for x in w: print("WARN", x)
    print(i)
    sys.exit(1 if e else 0)
