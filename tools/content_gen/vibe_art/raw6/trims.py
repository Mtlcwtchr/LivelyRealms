# LR-185 raw6 trims: narrow seamless border strips (roofs, kerbs, verandas, fences, friezes).
# Run from vibe_art/: bash raw6/run_trim.sh <name>   -> ./raw6/trim_<name>.png
import sys
BASE = ("Use your built-in image generation tool to create ONE image, then save it as PNG at ./raw6/trim_{name}.png. "
        "A pixel-art TRIM STRIP for a 16-bit pixel-art RPG: ONE long narrow horizontal band running across the full width "
        "of the image edge to edge, its height about one sixth of the image width, centered vertically, the rest of the image "
        "flat solid magenta #ff00ff above and below it. The band tiles SEAMLESSLY left to right (the left end continues exactly "
        "into the right end), uniform repeating detail, no single focal point. {view} No cast shadows outside the band. Pixel art, "
        "crisp hard pixels, no anti-aliasing, limited palette, rough grainy retro look, 1960s dark fantasy mood (Frazetta, "
        "Vallejo), even lighting from the upper left. No text, no labels, no numbers, no frame. Setting: bronze and early iron "
        "age mythic world. The band: {what}")
TOP = "Seen straight from above with no perspective."
FRONT = "Seen straight from the front (elevation view) with no perspective."
S = {
 "roof_ridge": (FRONT, "the ridge of a terracotta tile roof, a row of half-round ridge tiles overlapping, weathered red-brown clay."),
 "roof_eave_tile": (FRONT, "the eave edge of a terracotta tile roof, round ends of the tiles hanging over with small antefixes."),
 "roof_eave_thatch": (FRONT, "the eave of a straw thatched roof, thick shaggy uneven straw ends hanging down."),
 "roof_eave_shingle": (FRONT, "the eave of a split wooden shingle roof, overlapping grey-brown shingles with moss."),
 "kerb_stone": (TOP, "a kerb of dressed limestone blocks laid end to end along a pavement, chipped edges, grit in the joints."),
 "kerb_brick": (TOP, "a kerb of fired bricks set on edge in a row, ochre and red-brown, worn tops."),
 "paving_edge": (TOP, "a ragged broken edge of stone paving fading into grass: flagstones along the upper half, "
                      "uneven gaps and tufts of grass taking over toward the lower edge."),
 "veranda_edge": (FRONT, "the front edge of a plank veranda floor: ends of the floor boards over a thick wooden beam, rough dark wood."),
 "railing": (FRONT, "a wooden veranda railing: top rail and bottom rail with turned balusters evenly spaced, dark weathered wood, "
                    "magenta showing through the gaps between balusters."),
 "fence_wattle": (FRONT, "a woven wattle fence of bent willow rods between upright stakes, magenta showing through small gaps."),
 "meander": (FRONT, "a carved stone frieze with a Greek meander key pattern, pale limestone with darker recessed grooves."),
 "carved_wood": (FRONT, "a northern carved wooden bargeboard trim, interlaced knotwork and pointed teeth along the lower edge, "
                        "dark tarred wood with faded red paint, magenta between the teeth."),
}
def prompt(name):
    view, what = S[name]
    return BASE.format(name=name, view=view, what=what)
if __name__ == "__main__":
    print(prompt(sys.argv[1]))
