# LR-182 raw2: prompts per belt. Run: python prompts.py <belt> <kind>  -> prints the full codex prompt
import sys
COMMON = ("Style: cozy detailed pixel art like Stardew Valley and Graveyard Keeper, crisp large square pixels, "
          "no anti-aliasing, no blur, limited warm palette, light from top-left. Setting: Bronze/Iron Age antiquity, "
          "strictly NO late-medieval elements (no half-timbering, no red brick, no glass windows with mullions, "
          "no wrought-iron hinges, no European wardrobes or fireplaces). No text, no labels, no numbers, no borders. "
          "Flat solid magenta #ff00ff background.")
BUILD = ("a pixel-art building texture sheet for {era}, strictly a 4 columns x 2 rows grid of 8 equal square cells "
         "separated by solid magenta #ff00ff gaps. Top row, left to right: three horizontally seamless wall textures "
         "seen strictly from the front (orthographic, no perspective): (1) {w1}; (2) {w2}; (3) {w3}; then (4) a seamless "
         "floor texture seen from directly above: {floor}. Bottom row, left to right: two seamless roofing textures seen "
         "from directly above onto the roof slope, courses in horizontal rows: (5) {r1}; (6) {r2}; then (7) a door seen "
         "strictly from the front, isolated on magenta: {door}; (8) a window or opening seen strictly from the front, "
         "isolated on magenta: {win}.")
FURN = ("a pixel-art household furniture sprite sheet for {era}, for a top-down RPG, camera looking from the south at "
        "3/4 view exactly like Stardew Valley, exactly 12 separate objects arranged in a 4 columns x 3 rows grid with "
        "clear magenta gaps between them, no shadows on the background, in this order left to right, top to bottom: {items}.")
B = {
 "hellenic": dict(era="archaic/classical ancient Greece (Hellas)",
  w1="whitewashed lime plaster over mud brick with a low fieldstone plinth", w2="dressed limestone ashlar blocks",
  w3="white marble blocks with a simple Greek meander (key) frieze band", floor="Greek pebble mosaic floor",
  r1="terracotta Laconian roof tiles: flat pan tiles with half-round cover tiles", r2="flat packed-clay earthen roof",
  door="wooden double-leaf door studded with bronze nails in a stone frame",
  win="small window opening with wooden shutters, no glass",
  items="1 kline couch-bed, 2 diphros backless stool, 3 klismos chair with curved legs, 4 low three-legged trapeza table, "
        "5 larnax wooden chest, 6 large pithos storage jar, 7 amphorae standing in a wooden rack, 8 bronze tripod brazier, "
        "9 upright warp-weighted loom with clay loom weights, 10 small household stone altar, 11 krater mixing bowl on a stand, "
        "12 oil lamp on a tall bronze lampstand"),
 "nilotic": dict(era="ancient Egypt on the Nile",
  w1="sun-dried mud brick", w2="whitewashed plaster with a painted colourful lotus frieze band",
  w3="sandstone blocks with carved Egyptian relief", floor="packed clay floor partly covered with a woven reed mat",
  r1="flat mud-and-reed roof", r2="layered palm fronds",
  door="wooden door in a frame topped with an Egyptian cavetto cornice",
  win="narrow tall window opening with a carved stone grille",
  items="1 Egyptian bed with a wooden headrest, 2 folding stool, 3 chair with carved lion paw legs, 4 low small table, "
        "5 painted wooden chest, 6 large clay jars on wooden stands, 7 stone saddle quern for grinding grain, "
        "8 horizontal ground loom, 9 lidded woven basket, 10 clay brazier, 11 small shrine niche with a god statuette, "
        "12 feather fan and a water jug"),
 "mesopotamian": dict(era="ancient Mesopotamia (Sumer and Babylon)",
  w1="mud brick wall with a black bitumen band near the ground", w2="fired brick wall with a glazed blue-tile frieze band",
  w3="mud brick wall with recessed niches and pilasters", floor="square fired clay floor tiles",
  r1="flat mud roof over palm-trunk beams", r2="bundled reed thatch",
  door="wooden door on a stone pivot socket in an arched brick doorway",
  win="small window with a terracotta lattice grille",
  items="1 bed with a woven rope frame, 2 woven reed stool, 3 low wooden table, 4 clay storage bin chest, "
        "5 large grain storage jars, 6 tandoor clay oven, 7 shelf with clay cuneiform tablets, 8 loom, 9 clay brazier, "
        "10 altar with an incense burner, 11 rolled woven reed mat, 12 beer jars with drinking reed straws"),
 "forest": dict(era="Iron Age Celtic and Slavic forest peoples",
  w1="horizontal log wall with moss stuffed in the gaps", w2="woven wattle wall daubed with clay, no timber frame",
  w3="sunken hut wall of turf blocks and poles", floor="trodden earth floor strewn with straw",
  r1="straw thatch", r2="turf roof with growing grass",
  door="plank door held by wooden pegs in a carved wooden doorframe",
  win="tiny slit window closed by a sliding wooden board",
  items="1 sleeping bench covered with furs, 2 wooden bench, 3 table of thick split planks, 4 carved wooden chest, "
        "5 clay and stone oven, 6 cauldron hanging on a chain over a hearth, 7 wooden tub, "
        "8 distaff and drop spindle with whorl beside a small upright loom, 9 wooden mortar and pestle, "
        "10 rotary hand quern millstones, 11 carved wooden idol pillar, 12 hanging wooden cradle"),
 "norse": dict(era="Viking Age and earlier Norse north",
  w1="vertical wooden staves", w2="turf wall on a stone plinth", w3="log wall with carved dragon-head boards",
  floor="wooden plank floor with a stone-lined hearth pit",
  r1="turf roof with grass", r2="wooden shingle scales",
  door="oak door with carved knotwork and an iron ring handle",
  win="small smoke hole opening with a sliding wooden shutter",
  items="1 box bed with carved posts, 2 long bench, 3 trestle table, 4 iron-bound sea chest, "
        "5 long hearth lined with stones, 6 cauldron on an iron tripod, 7 barrel, 8 upright loom with stone weights, "
        "9 rack with round painted shields, 10 shelf with a drinking horn and bowl, 11 carved high-seat chair, "
        "12 animal fur rug"),
 "steppe": dict(era="Scythian steppe nomads",
  w1="yurt felt wall with stitched ornament", w2="yurt lattice wall frame (kerege) seen from inside",
  w3="nomad wagon cart side with felt covering", floor="felt carpet with a nomad pattern",
  r1="felt yurt dome roof", r2="wooden poles with stretched hides",
  door="ornamented felt door flap in a wooden frame",
  win="yurt smoke ring crown (tono) seen from below",
  items="1 low bed with felts and cushions, 2 low small table, 3 painted wooden chest, 4 tripod hearth with a cauldron, "
        "5 leather waterskin on a stand, 6 saddle on a wooden stand, 7 rack with bows and a gorytos quiver, "
        "8 leather saddlebags, 9 rolled felt rug, 10 butter churn tub with dasher, 11 bronze incense burner, "
        "12 wooden bowl and jug"),
}
def prompt(belt, kind):
    b = B[belt]
    sheet = (BUILD if kind == "build" else FURN).format(**b)
    return (f"Use your built-in image generation tool to create ONE image, then save it as PNG at ./{belt}_{kind}.png "
            f"in the current directory (copy the generated file there; do not write code to draw it). Image: {sheet} {COMMON}")
if __name__ == "__main__":
    print(prompt(sys.argv[1], sys.argv[2]))
