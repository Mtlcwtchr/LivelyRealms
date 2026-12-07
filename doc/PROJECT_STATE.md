# Карта проекта LivelyRealms

Актуально на 07.12.2026. Направление: RPG-симулятор жизни за династию в мифологической античности, гибрид 2D+3D (подробнее `README.md`, дорожная карта `gdd/PLAYABLE_ROADMAP.md`).

## Слои

| Слой | Где | Заметки |
|---|---|---|
| Симуляция (headless, детерминированная) | `src/sim`, тесты `tests/test_lr_*` | только stdlib и nlohmann/json, собирается на Linux. Игрок = обычный Character с PlayerController |
| Контент (data-driven) | `content/` | ИИ, виды, культуры, крафт, магия, бой; проверка `tools/validate_content.py` |
| 2D-клиент (основной) | `src/client2d`, `tools/game_2d`, цель `lr_game_2d` | спрайты LPC, UI из Claude Design (handoff в `gdd/ui/client_2d/`), рендер на SDL_GPU |
| 3D-слой | рельеф с высотами, процедурные строения (E9, LR-231) | в разработке, дизайн сначала макетом, апрув пользователя |
| Движок | `src/engine`, `src/game` | RealSimEngine, меняется редко |

## Не развиваем (устарело)

- Старый 3D-клиент `src/game_view` (см. `src/game_view/OBSOLETE.md`), RTS Campfire.
- Terrain lab и генерация природных мегалитов/клифов/шпилей/биомов Altera (`src/terrain_core`, `tools/terrain_lab`, `tools/blender` и т.п.): код пока лежит в дереве, но не растёт; решение об удалении кода принимается отдельной задачей.
- Документы этого направления вынесены в историю git и в архив общей папки `process/archive/altera_legacy/`.

## Процесс

Jira (ключ LR): задача → In Progress → ветка от `main` → PR со ссылкой на задачу → самомёрдж → Done с комментарием. Без GitHub Actions, без force-push. Проверки математикой и автотестами, без скриншотов, если пользователь их не просит.
