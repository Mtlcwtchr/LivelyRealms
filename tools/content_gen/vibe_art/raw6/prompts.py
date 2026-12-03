# LR-185 raw6: top-down seamless ground sheets for roads, paths, plazas, fields, shores.
# Run from vibe_art/: bash raw6/run.sh <name>   (python raw6/prompts.py <name> prints the codex prompt)
import sys
BASE = ("Use your built-in image generation tool to create ONE image, then save it as PNG at ./raw6/ground_{name}.png. "
        "A square SEAMLESS TILEABLE ground texture filling the whole image edge to edge (left edge continues into right edge, "
        "top into bottom), seen straight from above with no perspective, for a top-down 16-bit pixel-art RPG. Pixel art, crisp "
        "hard pixels, no anti-aliasing, limited palette of about 8-12 colours, rough grainy retro look, 1960s dark fantasy mood "
        "(Frazetta, Vallejo), even lighting from the upper left, no cast shadows of objects, {density} "
        "No text, no labels, no grid lines, no border, no frame, no magenta. Setting: bronze and early iron age mythic world. {what}")
EVEN = ("small details only (no big objects, no single focal point), uniform density so it repeats without visible seams or obvious repeats.")
BAND = ("the pattern runs top to bottom and must tile seamlessly both vertically and horizontally.")
S = {
 "paving_hellenic": (EVEN, "Hellenic paved street: pale weathered limestone flagstones of irregular polygonal shapes, "
                            "thin dark joints with grit and a little dry grass, worn smooth tops, chips and cracks."),
 "paving_nile": (EVEN, "Nile paving of sun-dried mud bricks laid in a running bond, ochre, tan and sand colours, "
                      "crumbled corners, drifted sand in the joints."),
 "path_planks": (BAND, "Northern log road: split logs and rough planks laid across the path side by side, dark weathered "
                      "wood, green moss and lichen on the edges, mud showing between the logs."),
 "path_gravel": (EVEN, "Forest path of grey and brown gravel mixed with fallen pine needles, small twigs and a few cones, "
                      "dark earth between the stones."),
 "path_footpath": (BAND, "Narrow trodden earth footpath running vertically through the middle of the tile, bare packed brown "
                        "soil in a central strip about one third of the width, ragged grassy edges, the left and right parts "
                        "are green-olive grass that tiles into each other."),
 "plaza_cobble": (EVEN, "Town square of dark rounded cobblestones packed tightly, basalt grey and dark brown, worn shiny tops, "
                       "black grime and moss in the gaps."),
 "field_plowed": (BAND, "Freshly plowed field: parallel furrows of dark rich brown soil running top to bottom, turned clods, "
                       "a few stones and roots."),
 "field_wheat_stubble": (EVEN, "Harvested wheat field: short pale yellow stubble stalks in loose rows over dry brown earth, "
                              "scattered straw bits and a few weeds."),
 "shore_mud": (EVEN, "Muddy river bank: grey-brown silt and wet mud, small shallow puddles reflecting the sky, footprints of "
                    "birds, sparse thin reeds and sedge tufts."),
 "sand_wet": (EVEN, "Wet sand at the waterline: darker damp beige sand with gentle ripple marks, tiny shells and pebbles, "
                   "small glistening wet patches."),
}
def prompt(name):
    density, what = S[name]
    return BASE.format(name=name, density=density, what=what)
if __name__ == "__main__":
    print(prompt(sys.argv[1]))
