# LR-183 probe: characters through codex. Run: python prompts.py <name>  -> prints the full codex prompt.
# Reference sheets ref/*.png come from make_ref.py: our LPC figures, rows N, W, S, E (top to bottom),
# columns stand + walk 1..4, each cell one 64x64 LPC frame scaled x4, magenta background.
import sys
COMMON = ("Style: pixel art exactly like the Universal LPC (Liberated Pixel Cup) character sprites: crisp square pixels, "
          "no anti-aliasing, no blur, no gradients, 3 tones per colour plus a dark coloured outline, light from top-left, "
          "top-down RPG camera looking from the south at 3/4 view. Setting: Bronze Age / Early Iron Age antiquity, strictly "
          "NO late-medieval elements (no plate armour, no buttons, no tailored doublets, no stirrups, no horseshoes, no "
          "metal buckles). Adults only. No text, no labels, no numbers, no borders, no shadows on the background. "
          "Flat solid magenta #ff00ff background.")
GRID = ("The sheet is strictly a grid of 4 rows x 5 columns of equal cells. Rows top to bottom: facing away from the "
        "viewer (north), facing left (west), facing the viewer (south), facing right (east). Columns left to right: "
        "standing still, then 4 frames of a walk cycle. Every cell shows the same character at the same size, feet on "
        "the same baseline, centred in the cell.")
P = {
 # 1. image edit on our LPC sheet: does the generator keep grid and poses?
 "peplos_edit": ("Use your built-in image generation tool to EDIT the attached reference sprite sheet ref_hellene_f.png "
   "(keep its exact size and grid). Keep the same woman, the same body, head, hair, poses and the exact same position of "
   "every figure in every cell; change ONLY her clothing to: an ancient Greek Doric peplos of saffron-yellow wool, "
   "reaching the ankles, with a folded overfold (apoptygma) to the waist, belted with a cord, pinned on both shoulders "
   "with bronze fibulae, a dark red woven meander border at the hem and overfold edge, leather sandals. " + GRID + " " + COMMON +
   " Save it as PNG at ./raw/peplos_edit.png."),
 # 2. design sheet: the same outfit drawn freely, as a reference to move onto the LPC template by hand/code
 "peplos_design": ("Use your built-in image generation tool to create ONE image: a pixel-art character design sheet of an "
   "ancient Greek woman in a Doric peplos of saffron-yellow wool reaching the ankles, with a folded overfold "
   "(apoptygma) to the waist, belted with a cord, pinned on both shoulders with bronze fibulae, a dark red woven "
   "meander border at the hem, a light himation shawl over the left shoulder, leather sandals, black hair in a low knot. "
   "Use the attached ref_hellene_f.png for body proportions, pixel scale and style (it is an LPC 64x64 sprite scaled x4). "
   + GRID + " " + COMMON + " Save it as PNG at ./raw/peplos_design.png."),
 # 3. an animal on the LPC grid; the centaur reference fixes scale and directions
 "horse_walk": ("Use your built-in image generation tool to create ONE image: a pixel-art animal sprite sheet of a small "
   "Bronze Age steppe horse (stocky, dun coat with a dark dorsal stripe, dark legs, short upright dark mane, no saddle, "
   "no bridle, unshod hooves). Use the attached ref_centaur_m.png for scale, pixel size, style and directions: the "
   "horse body must be the same size as the horse part of that centaur (each cell there is a 96x96 frame scaled x4). "
   + GRID + " In the side rows the horse is seen fully from the side, in the north row from behind, in the south row "
   "from the front, as LPC animals are drawn. " + COMMON + " Save it as PNG at ./raw/horse_walk.png."),
}
REFS = {"peplos_edit": "ref/ref_hellene_f.png", "peplos_design": "ref/ref_hellene_f.png", "horse_walk": "ref/ref_centaur_m.png"}

if __name__ == "__main__":
    if sys.argv[1:2] == ["--ref"]: print(REFS[sys.argv[2]])
    else: print(P[sys.argv[1]])
