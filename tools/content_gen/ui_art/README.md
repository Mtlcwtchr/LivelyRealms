# LR-193: UI art of the culture themes (codex)

Рамки окон и виджеты интерфейса по культурам, нарисованные codex на ПК и нарезанные под 2D-клиент.

1. `python prompts.py --list` — наборы: hellenic, egyptian, assyrian, steppe, slavic, norse, celtic (запасной); виды
   `frame` (одна рамка целиком) и `widgets` (лист 4x3: button, button_lit, banner, divider, slot, portrait, bar,
   close, flourish, crest, arrows, band).
2. На ПК: `bash run.sh <набор> <вид>` → `raw/<набор>_<вид>.png` (codex, ~1 мин, фон #ff00ff).
3. `python slice.py <наборы...>` → `out/<набор>/` (пиксель исходника ~4 px, 9-slice рамки: углы по выступу
   над лентой, период ленты для плитки; виджеты по ячейкам).
4. `python pack.py` → `content/ui/art/<тема>.png/.json` и `"art"` в `content/ui/themes/<тема>.json`.
   Тема → набор в `SETS` (лесная тема — славянская резьба, северная — норманнская).
5. `python mock.py out.png фон.png <наборы...>` — макет экрана для апрува.

Клиент: `src/client2d/theme2d` (ThemeArt), `tools/game_2d/native/window2d.cpp` (panel/ornament/artPlate,
кнопки через ui::Theme::buttonSkin), `screens2d.cpp` (баннер заголовка, крестик, разделитель).
Большие панели (окна) в нарисованной рамке, мелкие (HUD) — прежняя процедурная.
