# LR-182 raw3: nature and village decor sheets. Run: python prompts.py <sheet>  -> prints the full codex prompt
import sys
COMMON = ("Style: cozy detailed pixel art like Stardew Valley and Graveyard Keeper, crisp large square pixels, "
          "no anti-aliasing, no blur, limited warm palette, light from top-left. Setting: Bronze/Iron Age antiquity, "
          "wild nature, strictly NO late-medieval elements. No text, no labels, no numbers, no borders. "
          "Flat solid magenta #ff00ff background.")
SHEET = ("a pixel-art sprite sheet of {what} for a top-down RPG, camera looking from the south at 3/4 view exactly like "
         "Stardew Valley, every object standing upright as if on the ground, but with NO cast shadow on the ground and "
         "NO patch of soil, grass or base under it (the object ends where it touches the ground, pure magenta around it), "
         "exactly 12 separate objects strictly arranged in a 4 columns x 3 rows grid, each object centered in its own cell "
         "with clear magenta gaps between them, nothing touching or overlapping, in this order left to right, top to bottom: {items}.")
S = {
 "nature_mediterranean": ("Mediterranean wild plants and rocks",
  "1 old gnarled olive tree, 2 young olive tree, 3 tall slender cypress, 4 stone pine (umbrella pine), 5 bay laurel tree, "
  "6 fig tree, 7 grapevine on a wooden support, 8 flowering oleander bush, 9 myrtle bush, 10 agave, "
  "11 clump of thyme and lavender, 12 white limestone boulder"),
 "nature_nile": ("Nile valley plants and rocks",
  "1 tall date palm, 2 doum palm with forked trunk, 3 sycamore fig tree, 4 umbrella acacia, 5 tamarisk, "
  "6 papyrus thicket, 7 reeds, 8 lotus flowers on floating leaves seen from above at an angle, 9 henna bush, "
  "10 dry thorny bush, 11 sandstone boulder, 12 termite mound / clay hummock"),
 "nature_forest": ("temperate forest trees, plants and rocks",
  "1 big oak, 2 birch, 3 spruce, 4 pine, 5 linden tree, 6 rowan with red berries, 7 hazel bush, 8 raspberry bush, "
  "9 fern, 10 tree stump with mushrooms, 11 fallen mossy log, 12 mossy boulder"),
 "nature_north": ("cold northern taiga and tundra nature",
  "1 spruce covered in snow, 2 crooked pine, 3 dwarf birch, 4 juniper, 5 bare leafless winter tree, 6 heather bush, "
  "7 lingonberry hummock, 8 moss with small stones, 9 boulder with lichen, 10 rune stone, "
  "11 snowdrift with dry grass, 12 block of ice"),
 "nature_steppe": ("Eurasian steppe nature and landmarks",
  "1 big tuft of feather grass, 2 small tuft of feather grass, 3 wormwood, 4 tumbleweed, 5 lone elm tree, "
  "6 wild rose bush, 7 wild steppe tulips, 8 thistle, 9 Scythian stone idol statue (kurgan stela), 10 kurgan marker stone, "
  "11 dead dry tree, 12 bull skull in the grass"),
 "nature_mountain": ("mountain rocks and plants",
  "1 large brown layered rock outcrop, 2 small rock outcrop, 3 pile of stones, 4 sharp rock spire, "
  "5 rock with a snow cap, 6 mountain pine growing on a rock, 7 juniper shrub, 8 edelweiss and alpine flowers, "
  "9 scree of gravel, 10 round boulder, 11 crystals growing out of a rock, 12 dry snag"),
 "village_decor": ("ancient village decor objects",
  "1 woven wattle fence section, 2 rail fence section, 3 dry-stone wall section, 4 shadoof well sweep, 5 woodpile, "
  "6 haystack, 7 two-wheeled cart, 8 drying rack for fish and hides, 9 log beehive, 10 clay pots hung on a wattle fence, "
  "11 campfire ring of stones, 12 boundary post / herm"),
 "crops": ("farm crops and field objects",
  "1 ripe standing wheat, 2 barley, 3 flowering flax, 4 cabbage bed, 5 onion and garlic bed, 6 beans on poles, "
  "7 pumpkin, 8 grape bush with bunches, 9 basket of olives, 10 sheaf of grain, 11 scarecrow, 12 empty dug garden bed"),
}
def prompt(name):
    what, items = S[name]
    return (f"Use your built-in image generation tool to create ONE image, then save it as PNG at ./{name}.png "
            f"in the current directory (copy the generated file there; do not write code to draw it). Image: "
            f"{SHEET.format(what=what, items=items)} {COMMON}")
if __name__ == "__main__":
    print(prompt(sys.argv[1]))
