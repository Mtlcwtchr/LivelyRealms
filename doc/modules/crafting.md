# crafting — крафт без рецептов
Назначение: предметы собираются из материалов, процессов и форм по формулам свойств; книга рецептов — результат открытий, а не список. Направление (эпик LR-275): свободный крафт из частей — вещь = дерево частей с поверхностями и слоями, метрики → функции → архетип, процедурный вид.
Где: данные `content/ai/craft/` — materials, shapes, processes, functions, forms (архетипы), reacts, flaws, stations, designs, crafting_config; `parts.json` — абстрактные шаблоны крафта из частей (LR-276, схема и аудит: `doc/design/CRAFT_PARTS.md`). Код: `src/sim/craft/*` (резолвер шага, цепочки, данные, магия), `src/sim/craft_sim.*` (крафт в симе), `src/sim/alchemy.*` (зелья, руны), окно `src/client2d/craft2d.*`. Тексты: `content/loc/*/craft.json`, `craft_parts.json`.
Запуск/проверка: `python tools/validate_content.py parts` (шаблоны частей), `python tools/test_craft_parts.py`; C++ проверка данных крафта — `validateCraft` в `lr_sim_tests` (tests/test_lr_sim_craft.cpp).
Этапы LR-275: F0 схема и валидатор (LR-276) → F1 ядро сборки (LR-277) → F2 боевой профиль (LR-278) → F3 вид (LR-279) → F4 верстак (LR-280, после апрува макета) → F5 рецепты-шаблоны и NPC (LR-281) → F6 смеси (LR-282) → F7 разборка и «чужое» (LR-283).
Подводные камни:
- В parts.json только теги материалов, не id материалов/существ/архетипов: валидатор ругается.
- Новая форма в shapes.json требует строки в `parts.json legacy_shapes`.
- Новые материалы: ключ в `loc/*/craft.json` (существительное с падежами), иначе ERR.
- Станции — объекты в objects.json: id не менять без правки ссылок.
