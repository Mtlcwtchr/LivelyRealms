## Jira
LR-NN: https://antonovtarz.atlassian.net/browse/LR-NN

## Что сделано
- 

## Автотест
- Сборка: `cmake --preset sim-linux && cmake --build --preset sim-linux --target <цели>` (ПК: `tools\check_fast.bat build`)
- Тест задачи: `ctest --preset sim-linux-fast -R <тест>` (ПК: `tools\check_fast.bat -R <тест>`) — результат:
- Контент (если трогал `content/`): `python tools/validate_content.py` — результат:
- Отчёт-артефакт: <ссылка>

## Как проверить
1. 

## Чек-лист (Docs/CodingRules.md §9)
- [ ] `src/sim` без новых зависимостей; клиент меняет мир только командами
- [ ] Решения по тегам и данным, без `if` по виду/типу/игроку
- [ ] Числа баланса и тексты в `content/`, тексты ключами loc (ru есть)
- [ ] Выключаемая механика — модулем мира
- [ ] Случайность только `World::rng`; новое состояние в сейве
- [ ] LOD и `StepProf::Scope` у новых проходов; кадр не ждёт сим
- [ ] Шапки `// LR-NN:` у новых файлов, `graphify update .`, карточка модуля
- [ ] Узкий тест задачи прошёл
