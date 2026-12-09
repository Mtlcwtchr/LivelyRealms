# Крафт из частей: схема шаблонов и аудит (LR-276, F0 эпика LR-275)

Дизайн (одобрен 08.12, LR-271): https://claude.ai/artifact/2eznLtk7VpsKn2ZqPG33PM. Этот файл — контракт данных
для следующих этапов и итог сверки с кодом. Данные: `content/ai/craft/parts.json`. Проверка:
`python tools/validate_content.py parts`, тесты проверки: `python tools/test_craft_parts.py`.
Каталог шаблонов: `content/ai/catalog/tpl_craft.json` (tpl_craft_part_kind … tpl_craft_look).

## 1. Принцип

Вещь = дерево частей. Часть = `part_kind` + материал + роль + слои на поверхностях. В `parts.json` только
абстрактные шаблоны: фильтры по **тегам** материалов, видам частей, ролям, метрикам. Id материалов, существ и
архетипов в фильтрах запрещены (валидатор ловит). «Бочка», «кабан», «щит» появляются только в рантайме:
origin/owner партии, распознанный архетип, ключи локализации.

## 2. Разделы parts.json

| Раздел | Что | Кто читает |
|---|---|---|
| `limits` | max_parts 24, max_depth 3, max_layers_per_surface 4, max_pattern_count 32, max_surfaces 6 | F1 |
| `surfaces` (`facing` out/in/side/end), `attach_points`, `body_zones` (`combat` = зона брони боя) | словари мест | F1, F2, F3, F4 |
| `roles` (`group` structure/layer/attached/joint) | назначение части; функции читают части по роли | F1 |
| `part_kinds` | `shape`, `size` {параметр: [min, max, default] в м}, `surfaces`, `points`, `roles`, `mesh` (генератор вида), флаги `flexible`, `hollow`, `fit: owner.measure` | F1, F3 |
| `layer_kinds` | cover / plate / coat / inlay / fill: `role`, `tags`, `thick`, `gaps`, `shrinks_on`, `needs_hollow`, `cosmetic` | F1, F3 |
| `patterns` | center / ring / line / grid / edge / scatter: `count` [min, max], `on` поверхности | F1, F3, F4 |
| `metrics` | id, `scope` item/part/surface/zone, `unit`. Считает КОД общей формулой; данные только объявляют | F1 |
| `operations` (`class: assemble`) | cover, plate, attach, wrap, fill, inlay, paint, bind: `target` surface/part/pattern/point, `layer`, `inputs` [{slot, kinds, tags, count, optional}], `tools`, `skill`/`skill_by`, `time`, `diff`, `flaws`, `process` (старый процесс, если есть) | F1, F4 |
| `transforms` | reshape (`axis`, `dir`, инструмент, поверхность), condition (`pattern` событий, `requires_tags`, `delta` свойств, `after`), convert (`from_kinds` → `to_kind`, `derive`, `params`), divide (`pattern_from`, `pieces`, `waste`) | F1 |
| `condition_events` | heat, cool, wet, dry, smoke, hammer, soak, time — журнал событий части | F1 |
| `cut_patterns` | выкройки: куски с ролью, зоной и долей (сумма 1), по мерке | F1, F7 |
| `assembly_patterns` | «рецепт» без конкретики: слоты {id, role, kinds, tags, metric, count, optional, on: [слот, поверхность/точка, (узор)], op}. Первый слот — корень. Названы по строению, не по вещи | F1 (эталоны), F5 |
| `name_mods` | модификаторы имени по функциям/слоям (`when`, `with`, `order`) → ключ `name_mod.<id>` | F1 |
| `mixture_ops` | обработка ингредиента в смеси: `param`, `range`, `process`, `continuous`, `stages`, `by`, `gesture` | F6 |
| `looks`, `look_ramps`, `look_patterns`, `look_aging` | вид материала по тегам; `ramp: origin` — цвет из origin партии; ровно один вид без тегов | F3 |
| `reasons` | коды отказа операции → `craft.parts.reason.<код>` | F1, F4 |
| `legacy_shapes` | каждая форма shapes.json → part_kind: мост, чтобы старые вещи поднимались в дерево частей | F1 |

Ключи локализации (ru и en обязательны, `content/loc/*/craft_parts.json`): `part_kind.<id>.name`,
`part_role.<id>.name`, `surface.<id>.name`, `attach_point.<id>.name`, `zone.<id>.name`, `layer.<id>.name`,
`pattern.<id>.name`, `metric.<id>.name`, `craft_op.<id>.name|hint`, `transform.<id>.name|done`,
`cut_pattern.<id>.name`, `assembly_pattern.<id>.name`, `name_mod.<id>` (прилагательное по роду `{form}`,
материал `{mat:ins}`), `mixture_op.<id>.name`, `craft.parts.reason.<код>`. Список строит `parts_loc_keys()`.

## 3. Аудит src/sim/craft/* и alchemy.* против дизайна

| Есть в коде | Расхождение с дизайном | Этап |
|---|---|---|
| `Item` — один кусок или плоский список `parts` {role, item}; `len`/`thick` целые 1..5 | Нет геометрии в метрах, поверхностей, точек крепления, слоёв, узоров. `Item::part(role)` берёт первую часть роли: несколько шипов одной роли не различаются | F1: `Part` с `kind`, `size`, `surfaces→layers`, `on` (родитель, поверхность, узор) |
| `ProcOp::Join` раскрывает вложенную сборку в части нового целого | Вещь-как-часть (крышка бочки, чужой щит) теряет свои метрики и границу; глубина вложения не считается | F1 (вложение ≤ 3), F7 (разборка) |
| `cfg.maxPartsPerItem = 8` (crafting_config.limits) | Решение пользователя: 24 части | F1 переключает на `parts.json limits.max_parts` |
| Функции (`functions.json`) — формулы по ролям (`blade.edge`, `has(handle)`), `shape.v` (cover, capacity, grip) | Нет метрик из геометрии: area, flatness, coverage[zone], gap, point, com, wrap. `cover` — число формы, не проекция на зоны тела | F1: метрики → функции (block, cover[zone], gap, point, intimidate) |
| Архетипы `forms.json`: `needs` + `derive`, `improvised_*` по главной функции; `form_match.tau` | Совпадает с §6 (предикат, самоделка). Нужны новые архетипы shield, body_armor по метрикам; модификаторы имени — `name_mods` | F1 |
| `shapes.json` — 69 форм, многие конкретны (`spoon_raw`, `doll_raw`) | Сведены к 14 part_kind в `legacy_shapes`; новые вещи форм не добавляют | F1 |
| Изъяны — на вещи целиком (`Item.flaws`) | Нужны локальные изъяны части/слоя (оторвалась обтяжка) | F1, F2 |
| Состояния материала (`MatStateDef.when`), `HeatReactDef` по уровню жара | Нет журнала событий части; закалка = процесс `quench`, не узор heat→cool | F1: журнал + `transforms` class condition |
| `ProcessDef.shapeMap`, `assemble` | reshape/convert/divide как общие классы с осями | F1 |
| `wear` одно число на вещь | Износ по частям/слоям | F2 |
| Боёвка читает `derive` архетипа (`weapon_id`, `damage_mult`, `pen`) | Профиль из функций (combat_map), зоны брони = `body_zones.combat` | F2 |
| Нет origin/owner у партии и части | Трофеи, расцветка, «чужое» | F1 (поле), F3 (цвет), F7 |
| `blendItems` сливает входы в один кусок: свойства по массе, эффекты stack/dominant/cancel, `extracted` | История обработки каждого ингредиента теряется; жар — уровни 0..4, не непрерывный; перегонка без летучести | F6: ингредиенты в смеси с журналом `mixture_ops` |
| Алхимия (craft_magic, alchemy.cpp): аспекты, концентрация, руны, нестабильность, `drinkPotion` | Совместимо: профиль смеси = эффекты + аспекты; F6 добавляет оси вкуса, cook-стадии, вид сосуда | F6 |
| `craftLocKeys` (C++) проверяет ключи старого крафта | Ключи частей проверяет `craft_parts_check.parts_loc_keys`; при загрузке parts.json в C++ (F1) добавить их в `craftLocKeys` | F1 |
| Вид вещей — иконки `craft2d.json` | Процедурный вид из дерева частей | F3 |

## 4. Что знать следующим этапам

- **F1 (ядро, LR-277)**: загрузчик `parts.json` в `CraftData` (новые структуры рядом с `ShapeDef`, без
  ломки старого API); `legacy_shapes` поднимает старые `Item` в дерево частей. Метрики из раздела `metrics`
  реализуются кодом по id, неизвестный id — ошибка загрузки. Операции и преобразования проходят тем же
  резолвером шага (`checkStep/runStep/previewStep`): допустимость → сложность → исход; отказ — код из `reasons`.
  Эталоны тестов: 4 `assembly_patterns` (+ щит и доспех из дизайна §5). Условия `transforms` читают журнал
  событий части по `condition_events`; сравнения `at`/`rate` — строки `>=3`, `1..2`, `<0.5`. Имя:
  `name_mods` по порядку `order`, материал слоя в `{mat:ins}` (у материалов пока только `nom`: добавить `ins`
  или выбрать форму без падежа). Подключить `parts.json limits` вместо `max_parts_per_item`.
- **F3 (вид, LR-279)**: `part_kinds[].mesh` — id генератора меша (disc, box, rod, shell, band, sphere, cone,
  torus, sheet, tube, lathe, blob, none); размеры — `size` части; слои по `layer_kinds`, накладки по
  `patterns` (count). Цвет: `looks` по тегам материала, `ramp: origin` — из origin партии (вид существа).
  Ключ кэша = хэш дерева частей + look + origin.
  **Сделано (LR-279)**: `src/client2d/craft3d` (генераторы, размещение по точкам/узорам, слои, шейдер look, кэш LRU +
  фоновый `Baker`, `hang` на сокет 3D-пешки, оболочка по мерке тела), данные `content/sprites_2d/craft3d.json`
  (рампы, origin-цвета, узоры, износ, сокеты), тесты `lr_sim_tests lr_craft3d`, примеры `tests/data/craft3d_items.json`,
  лист `LR_CRAFT3D_SHEET=out.pam`. Склейка с F1: собрать `craft3d::Item` из дерева частей ядра (поля совпадают по смыслу:
  kind, role, mat, origin, size, on{part, point|surface, pattern, count}, layers) и подключить `Baker` в window2d.
- **F6 (смеси, LR-282)**: `mixture_ops` с параметром и диапазоном; `heat` непрерывный со стадиями
  raw/done/over/burnt; `distill` по летучести (свойства `volatility` у материалов ещё нет: добавить в
  materials.json и `propNames`). Каждая операция ссылается на существующий процесс (`process`), чтобы старые
  рецепты и проверки не ломались.
- Валидатор: новые разделы и поля добавлять в `tools/craft_parts_check.py` и тест `tools/test_craft_parts.py`.

## 5. F1: ядро сборки (LR-277)

Код: `src/sim/craft/parts_data.*` (загрузка parts.json в `CraftData::parts`), `src/sim/craft/assembly.*` (дерево
частей, операции, метрики, распознавание), `src/sim/craft_parts_name.*` (имя вещи). Тесты:
`tests/test_lr_sim_craft_parts.cpp` (`lr_sim_tests lr_parts`): 20 эталонных сборок, отказы, детерминизм, фазз,
подъём старых вещей, ключи loc, имена.

- **Assembly** — `parts[0]` корень; `Part` = kind, role, material, size (м), `count` (узор из 8 клыков — один
  узел, count 8), `parent`/`onSurface`/`onPoint`/`pattern`, `joint`, `layers` (слои на поверхностях), локальные
  `flaws`, журнал `log` (для F1b), `origin`/`owner`, `thing`/`depth` (вещь, вставленная целиком: ≤ max_depth).
- **Операции**: `checkOp` (код отказа из `reasons`) → `runOp` (тот же расчёт сложности/компетентности/исхода, что
  `runStep`; изъян садится на новый слой или часть) / `previewOp`; `applyOp` — детерминированная часть.
  bind/attach принимают и целую вещь (`OpInput::things`).
- **Метрики** считает код по id (`codeMetrics()`); константы формул — `metric_params` (плотность по тегам,
  размеры зон тела, пороги). Зональные метрики: `coverage.<зона>`, `gap.<зона>`, поверхностные: `area.<пов.>`.
  `point` — шипы на поверхностях, `tip_point` — остриё на конце.
- **Функции** — `part_functions` (выражения над метриками, `layer.<вид>`, `<роль>.<свойство>`, `has(роль)`).
- **Архетипы** — `part_forms` (предикаты, оценка = произведение близостей, победитель ≥ `form_match.tau`),
  `form` — ссылка на архетип forms.json для F2; иначе самоделка `part_improvised` по главной функции.
  Имя: `part_form.<id>.name`, `material.<id>.made`, `name_mods` (материал слоя в творительном падеже `ins`).
- **Старые вещи**: `liftItem` поднимает `Item` (кусок или плоскую сборку) через `legacy_shapes`; корень — несущая
  роль (shaft/stave/body/blade/handle), остальные на tip/butt, binder — слой coat.
- Не сделано в F1 (дальше): исполнение `transforms` (F1b, см. §7), боевой профиль (F2), вид (F3), мерка владельца (F4),
  перевод `runStep`/join на дерево частей (F5, вместе с рецептами). Лимит старого join уже берётся из
  `parts.json limits.max_parts` (24 вместо 8).

## 6. F2: боевой профиль (LR-278)

Код: `src/sim/craft/combat_profile.*`, данные: `content/ai/craft/combat_map.json` (отдельный файл, горячая перезагрузка
как у остального content). Тесты: `tests/test_lr_sim_craft_combat.cpp` (`lr_sim_tests lr_cmap`), `LR_CMAP_DUMP=1` печатает
профили эталонов.

- **Профиль** (`combatProfile(craft, combat_map, combatData, assembly)`) — фиксированная структура, которую читает бой:
  оружие (reach 0..3, вес, урон по типам lo..hi, направления, stamina, speed, durability, balance, pen), защита (слой
  «оболочка+обтяжки» и слой «пластины» с зазором `gap.<зона>`: pen/trans в терминах armor.json, stamina_pen, шум),
  блок/щит (площадь, прочность, guard, окно парирования, bash от шипов и массы) и теги планировщика (`can_block`,
  `can_pierce`, `can_throw`, `heavy`, `two_handed`, `scary`). Все числа — формулы `combat_map.json` над метриками и
  функциями сборки плюс входы профиля: `striker.*` (бьющие части по `striker_roles`, `aspect` = ширина/толщина),
  `lever`, `swing`. Архетип не нужен: самоделка получает профиль из тех же функций.
- **Сверка**: эталоны из частей (бронзовое копьё, каменная и дубовая дубины, бронзовый топор, кремнёвый нож, круглый
  щит, кожаный и обшитый бронзой доспех) ложатся на spear / stone_club / cudgel / axe / dagger / round / bronze_plate с
  верхом урона в допуске 25–35 % от weapons.json.
- **Связка с боем без сдвига баланса**: `applyWeapon/applyArmor/applyShield` кладут в `FighterSpec` ближайшую запись
  (`base` списки в данных) с множителями (`damageMult` по общим типам урона, `durabilityMult`, `armorEff`, `armorGap`).
  Слой брони ложится на запись с теми же зонами (бой защищает по cover записи). Боевое ядро, `sim_bridge` и golden не
  тронуты; вызывающего кода в симе пока нет (вещи-сборки в инвентаре появятся с F4/F5), боевой GOAP — отдельно.
- **Износ по частям**: `Part::cond`, `PartLayer::cond` (1..0) и `Part::joint`. `wearAssembly(event, amount)` раздаёт
  событие боя (strike, parry, block, armor_hit; стоимость как wear.json) по правилам `wear.events`: части ролей, крепления
  (`joints`, ниже `joint_lost` часть отваливается вместе с тем, что на ней), слои видов на поверхностях. Профиль
  считается по `wornAssembly`: сломанные/отвалившиеся части убраны, слои тоньше, у узора остаётся ceil(count·cond)
  (клыки отпадают — падает `point`), изношенная бьющая часть тупит урон до `dull_min`. Ремонт `repairPart` поднимает cond
  по `repair.restore`. Кэш: `profileKey` (хэш сборки + износ), `ProfileCache`.
- Не сделано: ремонт как операция верстака (F4), профиль вещей в инвентаре и износ из боя (`wearMadeWeapon` пока по
  старым Item; подключать вместе с F5), собственная WeaponDef без ближайшей записи (вместе с боевым GOAP).

## 7. F1b: преобразования частей (LR-290)

Код: `src/sim/craft/transform.*`; `checkOp/runOp/previewOp/applyOp` уходят туда, если `in.op` — id из `transforms`.
Тесты: `tests/test_lr_sim_craft_transform.cpp` (`lr_sim_tests lr_transform`).

- **reshape** — одна ось части в `Part::size`: `extent` (параметр по поверхности: tip/butt → length, side у прута →
  radius, edge → width, rim → radius, top → height), `taper` (только rod; остриё кола `tip_point`), `edge_angle`
  (1 = как сделано, ниже = острее; множитель кромки `1 + edge_keen_k·(1 − угол)`), `roughness` (0.5 = как сделано;
  метрика `smoothness`, чуть помогает кромке), `hollow` (доля выдолбленного у block/rod → `hollow_volume`, можно
  набивать `fill`). Шаг = `step·(0.5 + q)`, пределы `min/max`, нетронутое значение `rest`. Какая это операция,
  решает жест: `guessReshape(инструменты, поверхность)` — первая по порядку данных, что проходит проверку.
- **condition** — журнал `Part::log`: `exposePart/exposeAll` пишут событие (одинаковые подряд сливаются), и
  срабатывает каждое преобразование, чьим узором журнал теперь кончается (`at`/`rate` на `PartEvent::at`, `hold`
  минут, `within` — минут от конца предыдущего шага). Теги материала части (или слоя: `cure_hide` на шкуре поверх
  дерева метит слой `PartLayer::treated`). Сработавшее пишет метку `@id` (узор читает только после неё и после
  метки `after`), `delta` в `Part::p`, id в `Part::treated`, изъяны с шансом `p(q)`. Как шаг `runOp` записывает
  канонический узор (кузнец «закаливает» одним действием); время = сумма `hold`.
- **convert** — вид части меняется, масса сохраняется: свободный параметр (length) растёт под объём, лишнее идёт в
  `count` (мотки нити). `derive`: `thick` — относительная толщина результата, остальное в `Part::p`; `params` из
  `OpInput::params` с зажимом в диапазон данных.
- **divide** — `cut_pattern` по `cut_patterns`: куски по мерке зоны (`zone_size`, + `seam_allowance`), без зоны —
  доля ткани (ремни → band), остаток — лоскут; отходы `waste(skill = q)`. `saw_up` режет по длине на `count`.
  Куски — отдельные вещи в `OpResult::pieces` (`out` = первый). `butcher` ждёт тел существ (F7).
- **join** (`sew`) — куски одной зоны + нить (`binder_tags`) → оболочка `shell` по обхвату зоны, вся ткань в ней,
  `joint` по прочности нити.

## 8. F5: рецепты как шаблоны сборки (LR-281)

Код: `src/sim/craft/part_recipe.*` (ядро без World), `src/sim/craft_parts_sim.*` (верстак, книга у персонажа, NPC).
Данные: `content/ai/craft/part_recipes.json`, тексты `content/loc/*/part_recipes.json`. Тесты:
`tests/test_lr_sim_part_recipe.cpp` (`lr_sim_tests lr_part_recipe`).

- **Рецепт** (`PartRecipe`) = слоты в формате `assembly_patterns`: роль, виды частей, теги материала (any-of), размеры
  (выученный слот: значение ± `size_tolerance`), число, операция крепления к более раннему слоту (`on`, поверхности,
  точка, узор), теги связки. Id = хэш строения (роли, виды, крепления), без материалов: щит из дуба и из сосны —
  один рецепт, теги слота при повторе расширяются.
- **Учёба**: `PartWork` — ручная сборка (база + шаги OpInput). `learnPartRecipe` по §17: первый успех — последний
  шаг и треть остальных, дальше по обрывку; целиком при мастерстве или после `recipe_book.hand_repeats` ручных
  сборок. Fast-craft (`canFast`): игрок — только руками (LR-191), NPC — по мастерству.
- **Повтор**: `fillRecipe` берёт куски «как есть», иначе формует сырьё в вид слота (`shape_from_raw`: время,
  множитель качества, `kind_tags`, `yield`) — упрощение до F1b, затем `runPartRecipe` катит каждый шаг через `runOp`.
  `planPartRecipe` — то же без бросков (прогноз и проверка ИИ), отдаёт будущий архетип и функции.
- **Варианты**: слот с несколькими видами (голова: lump | spike | plate) даёт разные вещи; `kindVariants` /
  `withVariant`, id вида `pr_head_on_shaft#s2=spike`.
- **NPC**: стартовые шаблоны ремесла по навыку (`npc.skill_patterns`, мастерство = навык) видны без записи в книгу,
  в книгу попадают при первом использовании. Акты: `craftp:<part form>` (GOAP, `has:<item>+1`, если архетип — вещь
  сима; заказы находят его как производителя) и `craftp_fn:<fn>` (цель по функции, не GOAP: для HTN и задач).
  Факторы `part_recipe:<form>` / `part_recipe:fn.<fn>` и `part_fn:<fn>`. Ответ кэшируется на тик.
- **Котёл**: `MixRecipe` — слоты ингредиентов по тегам + шаги смеси (cut/grind/heat/soak/infuse/ferment/dry/calcine/
  rest/strain/distill), `runMixRecipe` повторяет блюдо из подходящих материалов; команда `pot_fast`.
- **Сим**: `CraftState.things` (вещи из частей, сохраняются), `parts`, `mixes`; верстак `work` не сохраняется.
  Команды: `parts_begin {piece, role}`, `parts_step {op}`, `parts_finish`, `parts_cancel`, `parts_fast {recipe, count}`,
  `parts_rename`, `pot_fast`. Куски: `inv:<item>`, `made:<n>`, `thing:<n>` (+ `kind`, `size`, `count`).
- Не сделано: окно верстака (F4), настоящие преобразования вместо `shape_from_raw` (F1b), цель Utility «нужен block»
  в goals.json (механизм есть, контент — отдельным решением, чтобы не менять поведение деревни).

## 9. F7: разборка, «чужое», трофеи (LR-283)

Код: `src/sim/craft/salvage.*` (ядро без World), `salvage_rules.hpp` (данные), сим в `src/sim/craft_parts_sim.*`
и хук в `ai_eval.cpp` (applyEffectList). Данные: `content/ai/craft/salvage.json` (грузится в `CraftData::salvage`).

- **Разборка** (`checkSalvage/applySalvage/runSalvage`): снять часть со всем, что на ней (`part`), содрать слой
  (`layer`) или разобрать всё (`all`). Вложенная вещь снимается целой, её вложенность и `thing/depth` восстанавливаются.
  Слой выходит куском своего материала (`salvage.layers.<вид>.kind`: обтяжка → sheet, пластины → plate, намотка → cord,
  инкрустация → bead, набивка → loose) с долей `keep × (q_floor + (1-q_floor)·q)`; связка, клей, краска теряются
  (`SalvageResult::lost`). Счётные детали теряют часть штук (`count_keep`), часть с крепкого соединения у неумелого
  получает `chip_flaw`. Инвариант: масса на выходе ≤ массе на входе; цикл «разобрал → собрал» её только уменьшает.
  Голый кусок (`isBarePiece`) снова кусок для верстака (`pieceOfPart`, ref `thing:<n>` и в пуле fast-craft).
- **«Чужое»**: `Part::owner` сохраняется через разборку и сборку; `claimParts` (keepThing) отдаёт мастеру только
  части без владельца. `foreignMarks(a, who)` — части чужого владельца, пока не `reworked` (класс преобразования из
  `foreign.erased_by` или `reshape_steps` перековок). Ничего не запрещаем: пометка для тех, кто видит.
- **Трофеи**: у части и слоя есть `story` (kind, piece, by, at, culture). `trophyMarks/trophyScore`: вес = `trophy.parts[piece]`
  × `creatures.<вид>.trophy` × штук × заметность (поверхность внутрь `hidden`); сумма — метрика `trophy` (без правил — как
  в F1, 1 за штуку). `trophyRegard(a, culture, faith)` — правила `regard` (гордость +, табу −), только данные.
- **Партии с историей** (`CraftState::lots`): единицы инвентаря, добытые с существа (цель-животное акта), получают
  lot с видом, охотником и временем; сделанное в том же акте из единиц с lot наследует его (туша кабана → шкура);
  разделка туши (`carcass_items`) в животное сырьё даёт целыми `creatures.<вид>.features` (клыки). Lot держат только
  трофейные вещи (`trophy.items`) и туши. На верстаке lot идёт в `Piece::origin/story`.
- Команда `parts_salvage {id, thing, part|layer|all}`; `thingForeign`, `thingRegard` для UI и реакций.
- Тесты: `lr_sim_tests lr_salvage`, `lr_foreign`, `lr_trophy`.
- Не сделано: реакции NPC на увиденный трофей/чужую вещь (функции есть, сцепка с impressions отдельно); окно
  разборки (F4); преобразование `butcher` из parts.json не исполняется (разделку ведёт действие `butcher_carcass`).
