# LR-182: raw pixel-art sheets (codex)

Raw sources, not yet cut to the game grid. Generated 2026-12-03 with codex CLI 0.172.0
(feature `image_generation`, built-in image tool), one call per sheet, run inside this folder:

```
codex exec --skip-git-repo-check -s workspace-write "<PROMPT>"
```

`<PROMPT>` = `Use your built-in image generation tool to create ONE image, then save it as PNG at ./<file> in the current directory (copy the generated file there; do not write code to draw it). Image: <SHEET> <COMMON>`

`<COMMON>` = `Crisp large square pixels, no anti-aliasing, no blur, limited warm palette, cozy medieval-antique fantasy vibe like Stardew Valley, Graveyard Keeper, Eastward. Light from top-left. No text, no labels, no numbers, no decorative borders.`

| File | Size | `<SHEET>` |
|------|------|-----------|
| walls_sheet.png | 1774x887 | a pixel-art texture sheet, 4 columns x 2 rows grid of square cells separated by thin solid magenta #ff00ff gaps, solid flat magenta #ff00ff background. Each cell is a horizontally seamless wall texture seen strictly from the front (orthographic, no perspective): 1 horizontal log wall (log cabin), 2 vertical wooden planks, 3 whitewashed daub with half-timber frame, 4 adobe mud-brick clay wall, 5 rubble fieldstone masonry, 6 dressed ashlar stone blocks, 7 red brick, 8 antique white marble/limestone blocks. |
| roofs_sheet.png | 2172x724 | a pixel-art roof texture sheet, 4 columns x 1 row of square cells separated by thin solid magenta #ff00ff gaps on a flat magenta #ff00ff background. Each cell is a seamless roofing texture seen from directly above onto the roof slope (orthographic top-down), courses run in horizontal rows: 1 red clay terracotta tiles, 2 wooden shingles, 3 straw thatch, 4 grey-blue slate. |
| openings_sheet.png | 1774x887 | a pixel-art sprite sheet of building doors and windows seen strictly from the front (orthographic elevation, no perspective), each item separate with generous gaps on a flat solid magenta #ff00ff background. Top row, 4 doors: simple plank door, plank door with wrought-iron strap hinges, round-arched wooden door, antique Greco-Roman double-leaf panelled door. Bottom row, 4 windows: window with open wooden shutters, plain unshuttered window opening, round-arched window, window with a flower box. |
| furniture_a.png | 1199x1312 | a pixel-art furniture sprite sheet for a top-down RPG, camera looking from the south at 3/4 view exactly like Stardew Valley, each object separate with clear gaps on a flat solid magenta #ff00ff background, no shadows on the background: single bed, double bed, wooden table, chair, bench, chest, wardrobe/cupboard, shelf with pottery dishes, barrel, wooden crate, hearth/fireplace, clay oven, cooking cauldron. |
| furniture_b.png | 1448x1086 | a pixel-art furniture and props sprite sheet for a top-down RPG, camera looking from the south at 3/4 view exactly like Stardew Valley, each object separate with clear gaps on a flat solid magenta #ff00ff background, no shadows on the background: carpenter workbench, upright weaving loom, spinning wheel, anvil, blacksmith forge, brazier, group of clay amphorae, wicker basket, woven rug, stone well, haystack, wooden feeding trough. |

Notes: codex rewrites the prompt before generating. Images are RGB (no alpha); the magenta is
close to but not exactly #ff00ff, cells are not exactly square and pixels are not on an exact grid:
key out magenta with a tolerance and resample to the grid when slicing. Seamlessness is not verified.
