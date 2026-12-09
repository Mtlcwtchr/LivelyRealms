# Смеси: блюда, напитки, зелья (LR-282, F6 эпика LR-275)

Дизайн: док LR-271 §8. Код: `src/sim/craft/mixture.{hpp,cpp}`, данные: `content/ai/craft/mixtures.json`,
loc: `content/loc/*/mixtures.json`, проверка: `python tools/validate_content.py mixtures` (`tools/mixture_check.py`),
тесты: `tests/test_lr_sim_mixture.cpp`.

## Модель
- **Смесь** = ингредиенты (материал, масса, свойства, эффекты, теги) + растворённое (`dissolved`: эффект → количество)
  + что отдало себя жидкости (`steeped`) + температура + журнал операций. У каждого ингредиента своя история
  (`history`: op, параметр, жар) и счётчики: `fineness`, `cook`, `soaked`, `fermented`, `dried`, `calcined`.
- **Операции** (как `parts.json mixture_ops`): `cut`/`grind` (мелкость), `heat(уровень 0..1, часы)` — непрерывно,
  интеграл по ингредиенту, стадии raw/done/over/burnt; в мокром котле не горит (кап `wet_cook_cap`), выше
  `boil_heat` жидкость выкипает, ароматы (летучесть ≥ `aroma_min`) улетают; `soak`/`infuse` — вытяжка в
  растворитель (быстрее мелкое и горячее); `ferment` — сахар → спирт (`ferment_to`); `dry`; `calcine`;
  `combine`; `strain` — слить жидкость; `distill(жар, доля)` — по летучести: свойство материала `volatility`
  и летучесть эффектов из `mixtures.json`; материал с `refine: distill` (вино, брага) отдаёт в конденсат
  свой `to` (spirit) с выходом `refine_yield`. Масса сохраняется.
- **Профиль**: масса, доля жидкости, текстура (liquid/thick/solid), питательность, токсичность (варка
  обеззараживает мясо/рыбу), стадия (по худшему куску), вкус по осям (`taste_axes`, бульон разбавляет
  вкус слабее: `taste_dilute`), эффекты как концентрации (доза), аспекты, сила (сильнейший аспект),
  устойчивость (противоположные аспекты), доля спирта, температура, теги.
- **Архетип** — первый `when` (craft-expr над профилем) из `archetypes`; не совпало — `slop` (бурда).
  Имя — ключи `mixture.form.<id>.name` + `mixture.taste.<ось>` + `mixture.eff.<эффект>`.
- **Мост**: `mixtureToItem()` даёт обычный `craft::Item`: shape liquid/lump, p, effects (оси вкуса тоже
  как eff:<ось> — их читает `taste.cpp`), теги (cooked/raw/hot/burnt/alcohol/категория), form (forms.json),
  `derivedStr.item` (items.json), `archetype`, `stage`. Резолвер шагов (craft.cpp) не тронут.

## Дальше
Вид сосуда с содержимым — F3; окна котла/ступки/куба — F4; NPC варят по рецептам и команды сима — F5;
выбор блюда по вкусу (`liking` с made) — тред вкусов LR-273.
