# Lively Realms - working rules for Claude

LivelyRealms: an RPG life simulator about a dynasty, deep simulation and realism, mythic antiquity
setting, hybrid 2D+3D (LPC sprites on 3D relief, procedural 3D buildings). Sim: src/sim on RealSimEngine
(src/engine); main client: 2D (src/client2d, lr_game_2d). No storyteller: stories are not hardcoded,
they are decomposed into possibilities that the sandbox uses itself (gdd/PLAYABLE_ROADMAP.md, README.md,
doc/PROJECT_STATE.md). The old 3D client (game_view), Campfire RTS, terrain lab/terrain_core and the Altera
megalith/cliff/biome work are REMOVED (LR-241): they live only in git history and the shared
folder archive process/archive/altera_legacy/. The height generator stayed: src/sim/terrain_gen.
No git worktrees (owner 11.12): every build in a worktree is a long fresh build. Threads work on branches in the
normal working copy and keep in sync (commit, push, switch branches; never leave another thread's edits broken).

## Check layers (cheapest first; stop at the first one that answers the question)

Test kinds, their scope and what to run when: Docs/TestingRules.md (mechanics tests never use ids or counts from
content/; content tests check only the current content/; scenarios only when the task needs one).

1. **Compile only what you touched**: `tools\check_fast.bat build` (sim-only tree).
2. **Fast layer, default**: `tools\check_fast.bat` - builds cmake-build-sim and runs the
   ctest label `fast` (the sim's quick tests, combat, combat golden). About a minute.
3. **One test by name**: `tools\check_fast.bat -R lr_sim` or the test exe with a
   name substring: `cmake-build-sim\lr_sim_tests.exe farm_ripen`.
   `--exclude=<substring>` skips tests. `tools\check_fast.bat rerun` reruns only the failed ones.
4. **Full layer, only on request**: `tools\check_fast.bat full` (sim incl. multi-year worlds,
   label `full`), and `ctest --test-dir cmake-build-windows` for the whole engine.
5. **Frames/screenshots, only on request**: check by math and automated tests instead (margins,
   fit, bounds, sizes, numbers), especially UI. Don't open/analyse screenshots unless asked.

check_fast prints only the outcome and the first 20 errors; full logs are in
`cmake-build-sim\check_build.log` and `check_test.log`. Read the log by grep, not whole.

## Build trees

| Dir | What | How |
|-----|------|-----|
| `cmake-build-sim` | sim only (`LR_SIM_ONLY=ON`): lr_sim, lr_combat, lr_sim_runner, lr_combat_tables, lr_sim_tests, lr_combat_tests, lr_sim_view. No fetches, engine, D3D12, shaders, assets. | `cmake --preset sim`, `cmake --build --preset sim`, `ctest --preset sim-fast` |
| `cmake-build-windows` | full client/editor (CLion, preset `windows` in CMakeUserPresets.json). Shared, heavy: one build at a time. | `cmake --build cmake-build-windows --target <target>`; the player's build (LivelyRealms-main): `tools\build_player.bat` (close game, pull main, build lr_game_2d; deps in `..\_deps`) |
| Linux/cloud | the same sim-only build | `cmake --preset sim-linux && cmake --build --preset sim-linux && ctest --preset sim-linux-fast` |

- Build only the targets you need (`--target`), never the whole full tree without a reason.
- **Close running game exes before building** cmake-build-windows, or the link fails with
  permission denied on the exe and DLLs.
- Outside CLion the shell needs the MSVC env for clang-cl (check_fast.bat calls VsDevCmd
  itself); cmake/ninja/ctest come from `C:\Program Files\JetBrains\CLion*\bin\`.
- A new sim .cpp goes into `lr_sim` in CMakeLists.txt; a new sim test file into
  `lr_sim_tests`. A slow sim test (> ~5 s) goes into `LR_SIM_SLOW_TESTS` in
  `cmake/test_labels.cmake` so it moves to the full layer.
- src/sim includes only the standard library and nlohmann/json: keep it that way
  (no windows.h, no engine headers) so it builds on Linux.

## Directory ownership

| Area | Owner / thread | Notes |
|------|----------------|-------|
| `src/sim`, `content/ai`, `content/*` sim data, `tests/test_lr_*` | sim / AI / crafting threads | headless, deterministic |
| `src/sim/combat`, `content/combat` | combat | golden: tests/data/combat |
| `src/client2d`, `tools/game_2d` | 2D game client | built in the sim tree too |
| `src/engine`, `src/game` | engine (RealSimEngine) | rarely touched |
| `CMakeLists.txt`, `CMakePresets.json`, `cmake/`, `tools/check_fast.bat`, `CLAUDE.md` | build setup | keep edits small, own hunks only |
| `doc/`, `assets/source` | project | doc/PROJECT_STATE.md is the map; keep docs about the current direction only |

## Пайплайн: задача → ветка → автотест → PR → плейтест владельца

В `main` напрямую не коммитим. Задача LR-NN (Jira) → In Progress → ветка `LR-NN-short-name` от `main` (без
worktree, владелец 11.12: только ветки в обычной рабочей копии) → код по [Docs/CodingRules.md](Docs/CodingRules.md) (коммит и push в свою ветку без
спроса) → быстрый автотест: компиляция + только узкий тест задачи, без сборки плеера, полного набора тестов и
отдельных прогонов ради скриншотов; звук в тестах выключен → PR «LR-NN: ...» по `.github/pull_request_template.md`
с «Как проверить» → лёгкий отчёт-артефакт, ссылка в задачу Jira → владелец сам тестирует и даёт правки → по его
«ок» squash merge, задача Done с комментарием (итог, номер PR). Код-ревью отдельным Claude не делаем — вместо него
чек-лист Docs/CodingRules.md.

## Rules

- **Pipeline (user, 11.12)**: see the block below and Docs/CodingRules.md. No GitHub Actions.
  Never force-push or rewrite others' history; never `reset --hard`, `clean -fd`, `rm -rf`, `del /s`.
- **Don't touch others' uncommitted edits**: `git status` shows many modified files from
  parallel threads. Stage only your own files/hunks (`git add <file>`, or `git apply --cached`
  of your own patch when a file also carries someone else's edit). Never revert, stash or
  reformat what isn't yours.
- **Don't read files over ~500 lines whole**: find the spot (`grep -n`, graphify) and read
  that range. Bound shell output (`| head`, `| tail`); long logs go to a file.
- Full test suite, full-tree builds and frames/screenshots only when the user asks.
- Answer in Russian; times in UTC+2 or none.
- Main branch is `main`: branch from it, PRs into it. Jira key LR: task -> In Progress -> PR link -> Done + comment.
- User's build is the working copy `LivelyRealms-main` beside the main repo folder; the main repo folder has others' uncommitted edits, don't touch.

## graphify (required, user 09.12)

**Use graphify whenever a question is about the code.** Don't read code blind with grep when the graph can answer.
graphify-out/ is gitignored, so a fresh clone has no graph: build it first with `graphify update .`
(AST-only, no API cost; if the command is missing: `pip install --user graphifyy`, the binary is `graphify`).

This project has a knowledge graph at graphify-out/ with god nodes, community structure, and cross-file relationships.

- For codebase questions, first run `graphify query "<question>"` when graphify-out/graph.json exists. Use `graphify path "<A>" "<B>"` for relationships and `graphify explain "<concept>"` for focused concepts. These return a scoped subgraph, usually much smaller than GRAPH_REPORT.md or raw grep output.
- If graphify-out/wiki/index.md exists, use it for broad navigation instead of raw source browsing.
- Read graphify-out/GRAPH_REPORT.md only for broad architecture review or when query/path/explain do not surface enough context.
- After modifying code, run `graphify update .` to keep the graph current (AST-only, no API cost).

## Project spec

Start with [doc/PROJECT_SPEC.md](doc/PROJECT_SPEC.md): what the game is, pillars, architecture, directory map, data flow, content layers, build/tests, what is obsolete, current directions.
