# LR-246: procedural pixel art (replaces codex-made assets)

Deterministic generators, numpy + Pillow only. Same recipe -> same bytes on any machine.
No neural network, no image model, no downloaded pictures: every pixel comes from code + seed + data.

```
python build.py recipes/pilot.json out/pilot          # render
python pilot_sheet.py recipes/pilot.json out/pilot s.png   # codex vs procedural sheet (approval only)
python test_proc_art.py                               # determinism, seams, palette size, prop bounds
```

## What the codex art does (analysis) and how we reproduce it

| Codex trait (measured on out2/*) | Procedural technique | Code |
|---|---|---|
| 24-28 colours per tile, long ramps (12-14 steps) per material | `pa.ramp`: hue-shifted ramp, n steps | pa.py |
| Shadows drift to red/violet (terracotta h 22 -> 12, wood h 28 -> 20, outline h 320-340), lights to yellow, saturation peaks mid-ramp | `shift_dark`, `shift_light`, sat curve (Slynyrd / Lospec ramp method) | pa.ramp |
| Light from top-left, bevelled blocks: lit top/left lip, dark bottom/right | height field -> normals -> Lambert, fixed light | pa.normals, pa.lambert |
| Soft texture inside a stone/plank, no noise "salt" | tileable value noise + fBm (IQ), small amplitude | pa.value_noise, pa.fbm |
| Smooth gradients broken into steps with checker transitions | ordered Bayer 4x4 dither between ramp steps | pa.quantize |
| Rubble, flagstones, cobbles | periodic Worley F1/F2-F1, bevel from edge distance | pa.voronoi, materials.stones |
| Courses: bricks/ashlar, roof tiles, shingles, thatch, logs, planks | row/course layouts with per-piece tone, wrap-around rows (seamless) | materials.py |
| Plaster flaking off masonry, plinths | fBm threshold mask over an under-material | materials.plaster |
| Ornament: meander, waves, zigzag | binary pattern masks, wrapped in cylinder coords on pots | materials.PATTERNS, props.lathe |
| Props: dark coloured outline (not black), 3/4 south view | lathe (profile -> vessel), box (chest/table/bench), selout from ramp[0] | props.py |

Not reproducible by pure rules at the same quality: figurative motifs (horses, deer, hieroglyphs, lotus,
knotwork). Plan: small hand-made pixel stamps (our own, in data) placed procedurally, or geometric ornament.

## Inventory of codex-made assets in the game (07.12)

| Asset | Where | Count |
|---|---|---|
| Building materials, doors, windows, trims, friezes | content/sprites_2d/build_mats.png/.json (vibe_art raw/raw2/raw6) | 145 sprites, 6 belts |
| Furniture and decor | furniture2d.png/.json (raw2, raw3) | 243 sprites |
| Nature: tree parts, bushes, rocks | nature_art.png/.json (raw3, raw4) | 347 sprites |
| Ground tiles, ground detail | ground_tiles.png, ground_detail.png (raw5, raw6) | ~25 tiles |
| UI frames and widgets | content/ui/art/*.json (ui_art/raw) | 7 themes |
| Animals | animals2d/ (char_art/raw an_*) | 24 of 28 species |
| LPC clothes/tools, centaur horse | assets_local/lpc/gen (char_art) | 129 files |

Not codex, keep: LPC character base (Liberated Pixel Cup, CC-BY-SA 3.0 / GPL 3.0, credits required),
sheep/pig/chicken (LPC farm animals, Daniel Eddeland, CC-BY 3.0), our own own/ layers, older code-drawn sprites.
Normal maps (gen_normals_2d.py) are already computed from the colour atlases.
