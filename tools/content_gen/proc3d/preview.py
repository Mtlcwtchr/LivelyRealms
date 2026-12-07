"""LR-246 probe: labelled preview sheet of the 3D->pixel models (for the user)."""
import sys

from PIL import Image, ImageDraw, ImageFont

sys.path.insert(0, __file__.rsplit("/", 2)[0] + "/proc_art")
from pilot_sheet import font  # noqa: E402

src, dst = sys.argv[1], sys.argv[2]
items = [("пешка + хитон + копьё (S, E, W, N × 4 кадра шага)", "pawn"), ("коза", "goat"), ("корова", "cow"), ("амфора", "amphora")]
S = 3
ims = [(t, Image.open(f"{src}/p_{n}.png")) for t, n in items]
W = sum(i.width * S + 40 for _, i in ims) + 20
H = max(i.height * S for _, i in ims) + 120
out = Image.new("RGB", (W, H), (52, 50, 60))
d = ImageDraw.Draw(out)
d.text((20, 14), "LR-246 проба: 3D-модели из кода (Blender) → пиксель-арт (32 px/м, рампы, контур)", fill=(235, 225, 200), font=font(28))
x = 20
for t, im in ims:
    d.text((x, 60), t, fill=(200, 190, 170), font=font(18))
    big = im.resize((im.width * S, im.height * S), Image.NEAREST)
    out.paste(big, (x, 95), big)
    x += im.width * S + 40
out.save(dst)
