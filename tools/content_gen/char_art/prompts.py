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

# ---- pass 2 (approved 03.12): clothing / tools as an EDIT of our bald base sheets, cut out as a layer ----
CLEAN = ("Clothing style: large simple readable shapes, plain cloth fields with 3 tones, folds as a few clean dark lines; "
         "ornament ONLY as one thin border at hems or edges, never all-over patterns or noise. ")
WORK_GRID = ("The sheet is strictly a grid of 4 rows x 2 columns of equal cells. Rows top to bottom: facing north (away), "
             "west (left), south (towards the viewer), east (right). Columns: two frames of a working swing (arm raised, arm down).")
def edit(base, out, what, grid, extra=""):
    return ("Use your built-in image generation tool to EDIT the attached reference sprite sheet " + base + " (keep its exact "
            "size and grid). It is our LPC 64x64 body sheet scaled x4: keep the same bald body, head, skin, poses and the exact "
            "same position of every pixel of the figure in every cell; ADD ONLY " + what + ". Do not add hair or a background; "
            "add headwear only if it is named above. " + extra + grid + " " + CLEAN + COMMON + " Save it as PNG at ./raw/" + out + ".png.")
OUTFITS = {
 "peplos_f": ("base_f", "an ancient Greek Doric peplos of saffron-yellow wool reaching the ankles, with a folded overfold "
              "(apoptygma) to the waist, belted with a cord, pinned on both shoulders with small bronze fibulae, one thin "
              "dark red border at the hem and overfold edge, simple leather sandals"),
 "shenti_m": ("base_m", "an ancient Egyptian outfit: a white pleated linen shenti kilt to the knee wrapped at the waist with a "
              "tied linen belt, a broad usekh collar of blue lapis, red carnelian and gold bead rows on the bare chest, "
              "simple papyrus sandals"),
 "kaftan_m": ("base_m", "a Scythian steppe outfit: a knee-length wrap-over leather-and-wool kaftan in deep red, edged with "
              "fur trim and a row of small sewn gold plaques along the front edge, a leather belt, loose dark trousers "
              "tucked into soft felt boots"),
 "apron_f":  ("base_f", "an Iron Age Norse women's outfit: a long plain linen underdress to the ankles with long sleeves, "
              "over it a blue-green wool apron dress (hangerok) held by shoulder straps and two oval bronze tortoise "
              "brooches with a short string of glass beads between them, simple leather turnshoes"),
}
TOOLS = {
 "axe_m": ("base_m", "a Bronze Age socketed axe with a short wooden haft held in the right hand (in the walk cycle it hangs "
           "down in the hand at the side, in the work frames it is raised and swung); nothing else"),
}
for k, (b, what) in {**OUTFITS, **TOOLS}.items():
    P[k + "_walk"] = edit(f"{b}_walk.png", k + "_walk", what, GRID)
    P[k + "_work"] = edit(f"{b}_work.png", k + "_work", what, WORK_GRID,
                          f"The second attached image raw/{k}_walk.png shows the same item already drawn on the walk sheet: "
                          "match its colours, shapes and details exactly. ")
ANIMAL_GRID = ("The sheet is strictly a grid of 4 rows x 6 columns of equal cells. Rows top to bottom: facing away from the "
               "viewer (north, seen from behind), facing left (west, full side view), facing the viewer (south, seen from "
               "the front), facing right (east, full side view). Columns left to right: standing, 4 frames of a walk cycle, "
               "grazing with the head down to the ground. Same size in every cell, hooves on one baseline, centred.")
def animal(out, what, frame):
    return ("Use your built-in image generation tool to create ONE image: a pixel-art animal sprite sheet of " + what + ". "
            f"Each cell is a {frame}x{frame} sprite frame scaled x4 ({frame*4}x{frame*4} px per cell). Match the attached "
            "horse_walk.png exactly in style, outline, shading and pixel size, and the attached ref_hellene_m.png (an adult "
            "human, 64x64 frames x4) for the scale against a person. " + ANIMAL_GRID + " " + COMMON +
            " Save it as PNG at ./raw/" + out + ".png.")
P["sheep"] = animal("sheep", "an ancient domestic sheep (small, hairy-woolled, light cream fleece, dark brown face and legs, "
                    "small curled horns), shoulder height about 0.65 m, about knee-to-hip high to the human", 64)
P["cattle"] = animal("cattle", "Bronze Age domestic cattle (a sturdy reddish-brown cow with long lyre-shaped horns, lighter "
                     "muzzle, dark tail tuft), shoulder height about 1.3 m, chest high to the human", 96)
P["centaur_horse"] = ("Use your built-in image generation tool to EDIT the attached reference sprite sheet ref_centaur_m.png "
    "(keep its exact size and grid; each cell is a 96x96 frame scaled x4). Keep the human upper body, head, hair, arms and "
    "its exact pixel positions unchanged; REDRAW ONLY the horse body below the waist as the dun Bronze Age horse from the "
    "attached horse_walk.png (same coat, dark dorsal stripe, dark legs, dark tail, same style and shading), with the same leg "
    "poses per cell as in the reference, the human waist blending into the horse withers. " + GRID + " " + COMMON +
    " Save it as PNG at ./raw/centaur_horse.png.")

# ---- pass 3 (03.12): everything ----
import outfits3
for o, d in outfits3.O.items():
    for mf in "mf":
        k = f"{o}_{mf}"
        P[k + "_walk"] = edit(f"base_{mf}_walk.png", k + "_walk", d[mf], GRID)
        P[k + "_work"] = edit(f"base_{mf}_work.png", k + "_work", d[mf], WORK_GRID,
                              f"The second attached image raw/{k}_walk.png shows the same outfit already drawn on the walk sheet: "
                              "match its colours, shapes and details exactly. ")
for t, (d, carry, use) in outfits3.T.items():
    for mf in "mf":
        k = f"tool_{t}_{mf}"
        P[k + "_walk"] = edit(f"base_{mf}_walk.png", k + "_walk", d + "; while standing and walking it is " + carry + ". "
                              + outfits3.TOOL_RULES, GRID)
        P[k + "_work"] = edit(f"base_{mf}_work.png", k + "_work", d + ", in use: " + use + ". " + outfits3.TOOL_RULES, WORK_GRID,
                              f"The second attached image raw/{k}_walk.png shows the same item already drawn on the walk sheet: "
                              "match its look exactly. ")
A = {
 "sheep": ("an ancient domestic sheep (hairy-woolled, light cream fleece, dark brown face and legs, small curled horns), drawn "
           "a quarter larger than life for readability: its back about hip high to the human", 64),
 "goat": ("a domestic goat (brown and white, beard, backswept horns), back about hip high to the human", 64),
 "pig": ("an ancient domestic pig (lean, bristly, dark brown, small tusks), back about knee-to-hip high to the human", 64),
 "boar": ("a wild boar (dark grey-brown bristly coat, big tusks, ridge of bristles), back about hip high to the human", 64),
 "chicken": ("a domestic hen (red-brown, red comb), small, about shin high to the human, drawn a little larger for readability", 64),
 "wolf": ("a grey wolf (grey-brown coat, pale belly, bushy tail), back about hip high to the human", 64),
 "shepherd_dog": ("a large molossian shepherd dog (cream-tan short coat, heavy head), back about hip high to the human", 64),
 "deer": ("a red deer stag (red-brown coat, pale rump, branching antlers), shoulder about chest high to the human", 96),
 "moose": ("a moose (dark brown, broad palmate antlers, long legs, dewlap), shoulder higher than the human's head", 96),
 "bear": ("a brown bear (thick dark brown fur, shoulder hump), on four legs, shoulder about chest high to the human", 96),
 "horse": ("a small Bronze Age domestic horse (bay: brown coat, black mane, tail and legs, no saddle, no bridle), shoulder about "
           "shoulder high to the human", 96),
 "wild_horse": ("a wild steppe horse like Przewalski's (dun coat, dark dorsal stripe, short upright dark mane, pale muzzle), "
                "shoulder about shoulder high to the human", 96),
 "cattle": ("Bronze Age domestic cattle (a sturdy reddish-brown cow with long lyre-shaped horns, lighter muzzle, dark tail tuft), "
            "shoulder about chest high to the human", 96),
 "aurochs": ("a wild aurochs bull (huge, black-brown with a pale dorsal stripe, long forward-curving horns), shoulder higher than "
             "the human's shoulder", 96),
 "yak": ("a domestic yak (long shaggy black and white hair hanging to the ground, short horns), shoulder about chest high", 96),
 "donkey": ("a domestic donkey (grey-brown, pale muzzle and belly, long ears, dark cross on the shoulders), shoulder about "
            "chest high to the human", 96),
 "hare": ("a brown hare (long ears, long hind legs), small, about ankle-to-shin high, drawn a little larger for readability", 64),
 "wild_yak": ("a wild yak (huge, long shaggy black hair, long upward-curving horns), shoulder higher than the human's head", 96),
 # small forest life (the user, 03.12: "чтобы лесочки живые были"), scattered by the nature thread too
 "fox": ("a red fox (rusty orange coat, white chest and tail tip, black socks, bushy tail), small, about knee high to the human, "
         "drawn a little larger for readability", 64),
 "squirrel": ("a red squirrel (rusty red, ear tufts, big bushy tail curled up), tiny, drawn larger for readability: about shin "
              "high to the human", 64),
 "hedgehog": ("a hedgehog (brown-grey spines, pale face, tiny legs), tiny, drawn larger for readability: about ankle-to-shin high",
              64),
 "badger": ("a badger (grey body, black and white striped face, short legs), low, about shin-to-knee high to the human", 64),
 "roe_deer": ("a roe deer (slender, red-brown summer coat, white rump patch, small short antlers), shoulder about hip high", 64),
 "rabbit": ("a wild grey-brown rabbit (short ears, white scut tail), small, about ankle high, drawn larger for readability", 64),
 "duck": ("a mallard duck (drake: green head, white collar, grey-brown body, orange feet), small, about shin high, drawn larger "
          "for readability", 64),
 "goose": ("a grey domestic goose (grey-brown back, pale belly, orange beak and feet, long neck), about knee high to the human", 64),
 "cat": ("a tabby cat (grey-brown striped, long tail), small, about shin high to the human, drawn a little larger for readability",
         64),
 "lynx": ("a Eurasian lynx (spotted tawny-grey coat, black ear tufts, short black-tipped tail, big paws), about knee high", 64),
}
for a, (d, F) in A.items():
    P["an_" + a] = animal("an_" + a, d, F)
REFS = {"peplos_edit": "ref/ref_hellene_f.png", "peplos_design": "ref/ref_hellene_f.png", "horse_walk": "ref/ref_centaur_m.png",
        "sheep": "ref/ref_hellene_m.png raw/horse_walk.png", "cattle": "ref/ref_hellene_m.png raw/horse_walk.png",
        "centaur_horse": "ref/ref_centaur_m.png raw/horse_walk.png"}
for k, (b, _) in {**OUTFITS, **TOOLS}.items():
    REFS[k + "_walk"] = f"ref/{b}_walk.png"
    REFS[k + "_work"] = f"ref/{b}_work.png raw/{k}_walk.png"
for k in P:
    if k.endswith("_walk") and k not in REFS: REFS[k] = f"ref/base_{k.split('_')[-2]}_walk.png"
    if k.endswith("_work") and k not in REFS: REFS[k] = f"ref/base_{k.split('_')[-2]}_work.png raw/{k[:-5]}_walk.png"
    if k.startswith("an_"): REFS[k] = "ref/ref_hellene_m.png raw/horse_walk.png"

if __name__ == "__main__":
    if sys.argv[1:2] == ["--ref"]: print(REFS[sys.argv[2]])
    elif sys.argv[1:2] in (["--jobs"], ["--missing"]):
        import os
        jobs = [k[:-5] for k in P if k.endswith("_walk") and (k.startswith("tool_") or k[:-5].rsplit("_", 1)[0] in outfits3.O)]
        jobs += [k for k in P if k.startswith("an_")]
        if sys.argv[1] == "--jobs": print("\n".join(jobs))
        else:
            miss = [k for j in jobs for k in ([j] if j.startswith("an_") else [j + "_walk", j + "_work"])
                    if not os.path.exists(f"raw/{k}.png")]
            print("missing:", len(miss), *miss)
    else: print(P[sys.argv[1]])
