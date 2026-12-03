# LR-182: setting-authentic raw sheets by belt (second pass)

Second pass after user feedback "vibe is right, but not our setting". Bronze/Iron Age, one continent in belts;
no late-medieval elements. Generated 2026-12-03 with codex CLI (built-in image tool), one call per sheet,
all 12 in parallel, from this folder:

```
bash run.sh <belt> <build|furniture>     # = codex exec --skip-git-repo-check -s workspace-write "$(python prompts.py <belt> <kind>)"
```

`prompts.py` holds the exact prompt text (common style + per-belt lists); `python prompts.py norse build` prints it.

Layout:
- `<belt>_build.png`: 4x2 cells on magenta. Top: walls 1-3 (front, horizontally seamless), floor (top-down).
  Bottom: roofs 5-6 (top-down onto slope, horizontal courses), door (front), window/opening (front).
- `<belt>_furniture.png`: 12 objects, Stardew-like south 3/4 view, 4x3 grid, order as in `prompts.py`.

Checks: `python check.py contact.png` (object count + contact sheet), `python grid.py` (build grid cells by
magenta separators). Result: every furniture sheet has 12 objects; every build sheet has 2 rows x 4 cells
(in forest/steppe the door cell merges with the gutter in grid.py because the window is small; checked by eye).
No sheet needed regeneration. Seamlessness is not verified. Images are RGB, magenta ~#ff00ff: key with tolerance.

## Files

| File | Size |
|------|------|
| forest_build.png | 1774x887 |
| forest_furniture.png | 1448x1086 |
| hellenic_build.png | 1774x887 |
| hellenic_furniture.png | 1448x1086 |
| mesopotamian_build.png | 1774x887 |
| mesopotamian_furniture.png | 1448x1086 |
| nilotic_build.png | 1774x887 |
| nilotic_furniture.png | 1448x1086 |
| norse_build.png | 1774x887 |
| norse_furniture.png | 1536x1024 |
| steppe_build.png | 1774x887 |
| steppe_furniture.png | 1448x1086 |
