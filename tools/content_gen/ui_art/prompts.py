# LR-193: codex prompts for the culture UI art (frames, widgets) of the 2D client.
# python prompts.py <theme> <kind>   -> the full codex prompt;  kinds: frame, widgets
# python prompts.py --list            -> "<theme> <kind>" lines (what run.sh makes)
import sys

COMMON = ("Style: crisp hand-made pixel art for a game user interface, like the UI of Stardew Valley, "
          "Heroes of Might and Magic III and Kingdom Come, but strictly in the style of the culture below. "
          "Large clean square pixels (each art pixel about 6-8 screen pixels), NO anti-aliasing, NO blur, NO gradients, "
          "limited palette of at most 16 colours, light from the top-left, a 1-pixel dark outline around every piece. "
          "Front view, perfectly flat and orthographic, no perspective, no drop shadows on the background. "
          "Setting: Bronze/Iron Age antiquity, strictly NO late-medieval or modern elements "
          "(no gothic, no fleur-de-lis, no rivets, no wrought iron scrolls, no glass, no steampunk). "
          "No text, no letters, no runes that read as words, no numbers, no watermarks. "
          "Flat solid magenta #ff00ff background everywhere outside the pieces.")

FRAME = ("ONE single empty ornate rectangular window frame for a game UI panel, centered, filling about 90% of a "
         "square image, its border band about one tenth of the image wide on every side. The four corners are "
         "larger decorated corner pieces ({corner}). Between the corners the border band is a straight strictly "
         "REPEATING pattern of identical small motifs ({band}) so it can be tiled, the same on all four sides. "
         "Material of the frame: {mat}. The inside of the frame is a flat plain panel filled with the colour {panel} "
         "with a very subtle small repeating texture ({tex}), no picture inside. Palette: {pal}.")

WIDGETS = ("a pixel-art UI widget sprite sheet, strictly a 4 columns x 3 rows grid of 12 equal square cells separated "
           "by solid magenta #ff00ff gaps, each piece isolated and centered in its cell, all in the same style and "
           "palette. Material: {mat}. Palette: {pal}. Order left to right, top to bottom: "
           "(1) a wide horizontal button plate with plain flat middle, ends decorated ({btn}); "
           "(2) the same button pressed and highlighted, lit with the accent colour; "
           "(3) a wide title banner / cartouche for a window heading, flat plain middle ({banner}); "
           "(4) a horizontal divider line with a small medallion in the middle ({divider}); "
           "(5) an empty square item slot, sunk frame, dark plain inside; "
           "(6) an empty portrait frame, slightly taller than wide, dark plain inside ({portrait}); "
           "(7) an empty long horizontal bar gauge frame for a health bar, dark plain inside; "
           "(8) a small square close button with a simple X-shaped cross mark; "
           "(9) a small decorative corner flourish for the top-left corner of a screen ({flourish}); "
           "(10) a round family crest medallion with an empty plain centre ({crest}); "
           "(11) a pair of small arrow buttons pointing left and right; "
           "(12) a horizontal seamless ornament strip / frieze band ({band}).")

T = {
 "hellenic": dict(
  mat="painted terracotta and dark bronze, like a black-figure Greek vase", panel="#1f1813 (dark brown-black)",
  tex="faint fired clay grain", pal="black #140e0b, terracotta orange #c4683d, light orange #e08a52, cream #e8d7b0, dark brown #2c221b",
  corner="square Greek key (meander) corner blocks with a small palmette (anthemion)",
  band="Greek key meander, running", btn="small volutes like an Ionic capital", banner="ends shaped like a temple pediment with acroteria",
  divider="a small round shield with a star", portrait="a slim column on each side", flourish="olive branch and meander",
  crest="laurel wreath around"),
 "egyptian": dict(
  mat="painted plaster and gold leaf, like an Egyptian tomb painting", panel="#ebdfbd (light papyrus cream)",
  tex="papyrus fibres, very faint", pal="gold #c99a2e, lapis blue #1f3f7a, red #a8392b, turquoise #2f8f86, cream #ebdfbd, black #24180c",
  corner="papyrus-bundle column capitals and a winged sun disk",
  band="Egyptian block border of coloured rectangles blue-gold-red-gold-turquoise-gold", btn="cavetto cornice ends",
  banner="shaped like a cartouche with rounded ends", divider="a winged sun disk", portrait="a cavetto cornice on top and lotus at the bottom",
  flourish="lotus flowers and a papyrus umbel", crest="a ring of lotus petals"),
 "assyrian": dict(
  mat="glazed blue bricks and gold, like the Ishtar Gate", panel="#16234a (deep lapis blue)",
  tex="glazed brick courses, very faint", pal="deep blue #16234a, blue #1d3a7a, gold #d9a441, bright gold #e9b54a, ivory #f5efe0, dark navy #070d22",
  corner="stepped ziggurat merlons and an eight-petal rosette",
  band="a row of white eight-petal rosettes on blue between gold lines", btn="stepped merlon ends",
  banner="stepped battlement ends like a city gate", divider="an eight-pointed star of Ishtar", portrait="crenellated stepped top",
  flourish="date palm frond and rosette", crest="a ring of rosettes"),
 "steppe": dict(
  mat="felt, leather and Scythian gold appliques", panel="#28140f (very dark red-brown)",
  tex="felt fibres, very faint", pal="dark brown #100605, felt red #b0402a, gold #c9963a, bright gold #e0a43a, cream #f2e0c0, deep red #391c15",
  corner="Scythian animal-style gold plaques of a curled panther and a stag",
  band="running gold triangles and red felt zigzags", btn="stitched felt edges with gold studs at the ends",
  banner="a leather strap with gold plaque ends shaped like stag heads", divider="a gold curled stag", portrait="gold felt-applique border",
  flourish="a gold griffin head", crest="a gold torc ring"),
 "northern": dict(
  mat="dark carved pine wood with bone inlay, like Slavic forest woodwork", panel="#1c1913 (dark wood black-brown)",
  tex="dark wood grain", pal="near black #090806, wood brown #7a5634, dark wood #28231a, bone white #d8cfbd, moss green #9cc06a",
  corner="carved wooden horse heads and solar rosettes (kolovrat-like six-petal rosette)",
  band="carved zigzag and triangle chip-carving in bone white on brown wood", btn="carved wooden plank with chip-carved ends",
  banner="a carved wooden board with gable horse-head ends like a log house roof", divider="a six-petal solar rosette",
  portrait="a carved window casing (nalichnik)", flourish="pine branch and carved wood", crest="a ring of oak leaves"),
 "norse": dict(
  mat="carved dark oak and weathered grey runestone with iron, Viking Age Urnes and Ringerike style", panel="#1a1a1c (dark slate grey-black)",
  tex="faint weathered wood grain", pal="near black #0a0a0c, slate grey #4a4e52, pale stone #b8b4a8, oak brown #6a4a2a, rune red #a8382a, iron #7a7e84",
  corner="carved dragon heads biting their own bodies, Urnes style",
  band="an interlaced ribbon of a long thin serpent, Viking knotwork", btn="carved ends with small dragon-head terminals",
  banner="a carved board with dragon-head prow ends like a longship", divider="a round Viking shield boss", portrait="a runestone-shaped arch with a carved serpent border",
  flourish="a carved dragon head and knotwork", crest="a ring of interlaced serpent"),
 "forest": dict(
  mat="dark oak wood and green bronze, Celtic La Tene style", panel="#18201a (dark green-black)",
  tex="faint mossy wood grain", pal="near black #0a0d0a, oak brown #6a4a2a, bronze green #4f8a5a, verdigris #7fb89a, bone #e0d8c0, gold #c8a040",
  corner="Celtic triskele spirals in bronze",
  band="a Celtic knotwork interlace", btn="bronze ends with small spirals",
  banner="a carved oak board with spiral ends", divider="a bronze triskele", portrait="knotwork border",
  flourish="mistletoe and oak leaves", crest="a bronze torc ring"),
}
KINDS = {"frame": FRAME, "widgets": WIDGETS}

def prompt(theme, kind):
    file = f"raw/{theme}_{kind}.png"
    return (f"Use your built-in image generation tool to create ONE image, then save it as PNG at ./{file} "
            f"(create the folder if needed). Do not write any code. Image: " + KINDS[kind].format(**T[theme]) + " " + COMMON)

if __name__ == "__main__":
    if sys.argv[1:] == ["--list"]:
        for t in T:
            for k in KINDS: print(t, k)
    else:
        print(prompt(sys.argv[1], sys.argv[2]))
