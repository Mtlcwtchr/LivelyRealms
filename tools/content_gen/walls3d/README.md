# walls3d (LR-179)

1 m wall modules (wood/daub/stone x wall/window/door) rendered from the Quaternius Medieval Village
MegaKit (CC0, glTF folder of the Standard zip, not in git) in 8 views, pixel-filtered into
`content/sprites_2d/walls3d.png/.json` plus two 32x32 roof textures.

```
blender -b --factory-startup -P tools/content_gen/walls3d/render_walls.py -- <kit>/glTF <tmp>/raw
python tools/content_gen/walls3d/filter_walls.py <tmp>/raw <kit>/glTF content/sprites_2d [sheet.png]
```
The kit folder path must not contain `[ ]` (Blender's glTF import refuses it): rename it after unzipping.
