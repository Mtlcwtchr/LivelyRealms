# Сценарии отыгрышей (LR-330)

Сценарий = роль игрока + его ходы командами + ожидаемый ответ мира проверками. Так отыгрыши из дока
«Свобода игрока: отыгрыши, пробелы, задачи» стали регрессионными тестами. Код: `src/sim/scenario.{hpp,cpp}`.

```
lr_sim_runner --scenario content/scenarios                  # все (так же ctest lr_scenarios, слой fast)
lr_sim_runner --scenario content/scenarios --scenario-only thief_seen --scenario-verbose
lr_sim_runner --scenario path/to/file.json --scenario-out result.json
```

Итог по каждому: `PASS`, `FAIL` (с первым упавшим шагом), `XFAIL` (известный провал), `XPASS`
(известный провал прошёл: снять метку), `ERROR` (сломан сам сценарий). Выход 1 при FAIL, XPASS или ERROR.

## Файл

Один сценарий на файл (или `{"scenarios": [...]}`), имена `NN_роль.json`. Мир каждый раз новый.

```json
{
 "id": "thief_seen",
 "_doc": "что отыгрываем и какой ответ мира ждём",
 "roleplay": 6,
 "seed": 7,
 "world": "content/sim/test_world.json",
 "start": {"backstory": "vagrant"},
 "bind": {"mark": {"pick": "adult", "not_of": "$me"}},
 "setup": [{"give": {"who": "$mark", "items": {"berries": 3}}}, {"put": {"near": "$mark", "m": 1.2}}],
 "steps": [
  {"do": "perform", "args": {"interaction": "pickpocket", "params": {"item": "berries"}, "target": "$mark"}, "result": "ok"},
  {"until": [{"fact": "theft", "doer": "$me"}], "within_hours": 1}
 ],
 "known_failure": {"jira": "LR-339", "why": "почему сейчас не выходит"}
}
```

- `start`: `{"backstory": id, "sex": "m|f"}` (как новая игра) или `{"take": <выбор человека>}` (взять под управление).
  Ведомый игрока — `$me`. `world_cfg` правит конфиг мира поверх файла, `warmup_hours` прогоняет мир до старта.
- `bind`: имена для людей и вещей. Человек: `pick` (`adult` по умолчанию, `child`, `person`, `animal`),
  `of`/`not_of` (двор того же человека), `not` (список имён), `near` (ближайший к), `sex`, `spouse`, `children`,
  `species`, `occupation`, `skill` (лучший в навыке), `nth`. Вещь: `{"object": "hearth", "of": "$me", "near": "$me"}`.
- Ссылки в аргументах: `$имя`, `$имя.home|family|settlement|spouse|storage|x|y`. `id` и игрок подставляются сами.
- `setup` выполняется до базовой линии, `steps` после: `rise`, `fall`, `delta>=` сравнивают с базовой линией,
  а `tally`, `chronicle`, `fact`, `cmd`, `memory` считают только то, что случилось после неё.

## Шаги

| Шаг | Что делает |
|-----|-----------|
| `{"do": "<команда>", "args": {...}, "result": "ok"}` | команда игрока (`perform`, `trade`, `pray`, `gov_propose`, `craft_attempt`, `order_place`...); `result` — ожидаемое начало ответа |
| `{"until": [проверки], "within_hours": 6, "every": 1, "each": [шаги]}` | крутит мир, пока все проверки не выполнятся; `each` делается перед каждым ожиданием (ответить на просьбу, стоять рядом) |
| `{"expect": [проверки]}` | проверки сейчас |
| `{"run_ticks": N}`, `{"run_hours": H}` | просто время (тик = 10 минут) |
| `give`, `put`, `rel`, `set_need`, `set_body`, `set_skill`, `set_trait`, `die`, `bind` | подготовка: вещи, поставить рядом, отношения, нужды, здоровье, навыки, черта, смерть, новые имена |
| `{"dump": "/json/pointer", "who": "$x" | "module": "rites" | "world": true}`, `{"dump_tally": "префикс"}` | взгляд автора сценария в лог; в готовых сценариях не оставлять |

## Проверки

По умолчанию проверка значит `>= 1`; операторы `>=`, `<=`, `>`, `<`, `==`, `!=`, `rise`, `fall`, `delta>=`, `delta<=`.

| Проверка | Значение |
|----------|----------|
| `{"inv": "coin", "who": "$x"}` | число вещей у человека или в запасе вещи (`$me.storage`) |
| `{"tally": "pickpocket*"}` | сколько раз действие сделано в мире (`*` — префикс) |
| `{"chronicle": "chronicle.gov.passed", "about": "$me"}` | записи хроники по префиксу кода |
| `{"fact": "theft", "doer": "$me", "victim": "$x", "witnessed": true, "settled": false}` | факты реестра правды |
| `{"memory": "rumor_crime", "who": "$x" или "any", "about": "$me", "source": "rumor"}` | новые воспоминания |
| `{"rel": "trust", "from": "$x", "to": "$me"}` | отношение |
| `{"skill": "spinning"}`, `{"need": "hunger"}`, `{"health": "$x"}`, `{"alive": "$x"}` | состояние человека |
| `{"cmd": "trade", "result": "ok"}` | команды с таким ответом |
| `{"json": "/controller/playerId", "who": "$x"}`, `{"module": "rites", "json": "/active"}` | любое поле состояния человека или модуля: число, размер списка, `equals` |
| `{"any": [проверки]}` | сколько из вложенных выполнено (по умолчанию хоть одна) |

## Правила

- Падающий сегодня отыгрыш не удаляем: ставим `known_failure` с задачей Jira. Починивший снимает метку в том же PR
  (иначе XPASS роняет ctest).
- Сценарий короткий: весь набор крутится в слое fast (сейчас ~25 с). Долгое ожидание — `every` побольше.
- Тест отыгрыша новой задачи эпика LR-324 кладём сюда же.
- Старые черновики `content/ai/scenarios` (AL-эпоха, проверки по трассе ИИ) к этому харнесу не относятся.

## Отыгрыши с архетипами (LR-345)

Файлы 15..32 — по одному на длинный РП-отыгрыш (док «20 длинных РП-отыгрышей»). Доп. поля: `playthrough` (1–20), `setting`, `archetype{name,style}`. Сценарий проверяет первую ступень отыгрыша; недостающая механика — шаг с `known_failure` и ключом Jira. Фэнтези-сценарии (19, 20) лежат в `content/scenarios_fantasy/` и запускаются с `LR_SETTING=fantasy lr_sim_runner --scenario content/scenarios_fantasy`. Средневековье идёт на mythic (отдельного слоя нет).
