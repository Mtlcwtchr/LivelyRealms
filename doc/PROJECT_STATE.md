# Карта проекта LivelyRealms

Актуально на 07.12.2026. Направление: RPG-симулятор жизни за династию в мифологической античности, гибрид 2D+3D (подробнее `README.md`, дорожная карта `gdd/PLAYABLE_ROADMAP.md`).

## Слои

| Слой | Где | Заметки |
|---|---|---|
| Симуляция (headless, детерминированная) | `src/sim`, тесты `tests/test_lr_*` | только stdlib и nlohmann/json, собирается на Linux. Игрок = обычный Character с PlayerController |
| Судьба мира (LR-289) | `src/sim/fate.*`, `content/ai/fate.json`, `content/ai/catalog/evt_fate.json`, `gdd/FATE.md` | судьбоносные события из составляющих (давления → явления → угрозы, культы/ордена); одно ядро для предыстории (год) и края в игре (неделя) |
| Контент (data-driven) | `content/` | ИИ, виды, культуры, крафт, магия, бой; проверка `tools/validate_content.py`; 3D-граф и правка записей/связей `tools\content_graph.bat` (LR-264) |
| Ученичество и усыновление (LR-319) | `src/sim/apprentice.*`, `content/ai/apprentice.json` | мастер учит знаниям и навыку (с учителем быстрее), игрок проситься/брать учеников, NPC просятся сами; сироты к родне или в приют при святилище, усыновление в династию |
| Приручение зверей и посыльные (LR-337) | `src/sim/taming.*`, `src/sim/messengers.*`, `content/ai/taming.json`, `content/ai/messengers.json` | доверие зверя от заботы, детёныш из дикой группы или гнезда, команды уроками, работа (охрана, охота, вьюк); волчонок становится собакой. Письмо или устное слово как слух-объект с адресатом: несёт сам, человек, гонец, птица, караван; теряют, перехватывают, читают; NPC шлют весть родне |
| Живые диалоги, языковая модель (LR-298) | `src/sim/llm_dialogue.*`, `src/client2d/llm2d.*`, `tools/game_2d/llm_net.*`, `content/ai/llm_dialogue.json`, `tools/llm/`, `doc/design/LLM_DIALOGUE.md` | тогл в настройках (выкл.); модель только говорит и предлагает намерения из белого списка, сим их проверяет; локальный llama-server или сторонний API |
| 2D-клиент (основной) | `src/client2d`, `tools/game_2d`, цель `lr_game_2d` | спрайты LPC, UI из Claude Design (handoff в `gdd/ui/client_2d/`), рендер на SDL_GPU |
| ASCII-клиент для обкатки сима (LR-362) | `src/client2d/ascii2d.*`, `tools/game_2d/web/ascii.*`, страница `/ascii` у `lr_game_2d`, глифы `content/sprites_2d/map2d.json` (`glyph_ground`, `objects[].glyph`, `ascii`) | карта символами в духе первого DF + текстовые панели: персона, разум ИИ (цель, план, очередь, трасса «почему»), связи, журнал, хроника, люди, разговор, действия |
| 3D-слой | рельеф с высотами, процедурные строения (E9, LR-231) | в разработке, дизайн сначала макетом, апрув пользователя |
| Движок | `src/engine`, `src/game` | RealSimEngine, меняется редко |

## Удалено (LR-241)

- Старый 3D-клиент `src/game_view`, RTS Campfire, terrain lab и `src/terrain_core` (клипмап, биомы, мегалиты, PSX, DLSS), `tools/terrain_lab`, `tools/blender`, шейдеры и конфиги terrain_core.
- Остались: генератор высот `src/sim/terrain_gen` (рельеф мира для сима) и движок `src/engine`, `src/game`.
- Документы и код этого направления: в истории git (до PR LR-241) и в архиве общей папки `process/archive/altera_legacy/`.

## Процесс

Jira (ключ LR): задача → In Progress → ветка от `main` → узкий автотест → PR со ссылкой на задачу и «Как проверить» → плейтест владельца → squash merge по его «ок» → Done с комментарием. Правила кода и чек-лист перед PR: `Docs/CodingRules.md`. Без GitHub Actions, без force-push. Проверки математикой и автотестами, без скриншотов, если пользователь их не просит.
