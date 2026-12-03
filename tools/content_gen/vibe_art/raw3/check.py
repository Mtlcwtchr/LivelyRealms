# LR-182 raw3: count objects on magenta per sheet, build a contact sheet. python check.py out.png
import sys, glob, numpy as np
from PIL import Image, ImageDraw
from scipy import ndimage
rows = []
for f in sorted(g for g in glob.glob("*.png") if not g.startswith("contact")):
    im = Image.open(f).convert("RGB"); a = np.asarray(im).astype(int)
    mag = (a[..., 0] > 180) & (a[..., 2] > 180) & (a[..., 1] < 90)
    obj = ~mag
    obj = ndimage.binary_opening(obj, iterations=2)
    obj = ndimage.binary_closing(obj, iterations=12)
    lab, n = ndimage.label(obj)
    sizes = ndimage.sum(obj, lab, range(1, n + 1))
    big = int((sizes > obj.size * 0.004).sum())
    print(f"{f}: {im.size[0]}x{im.size[1]} objects={big}")
    rows.append((f, im, big))
th = []
for f, im, n in rows:
    t = im.copy(); t.thumbnail((480, 480)); c = Image.new("RGB", (480, 500), "black"); c.paste(t, (0, 20))
    ImageDraw.Draw(c).text((4, 4), f"{f} n={n}", fill="white"); th.append(c)
W = 4; H = (len(th) + W - 1) // W
sheet = Image.new("RGB", (480 * W, 500 * H), "black")
for i, c in enumerate(th): sheet.paste(c, ((i % W) * 480, (i // W) * 500))
sheet.save(sys.argv[1] if len(sys.argv) > 1 else "contact.png")
