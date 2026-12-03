"""LR-177: the culture themes' heading fonts (content/ui/themes/*.json "fonts").

Source: github.com/google/fonts, all SIL OFL 1.1. Downloads the .ttf and the
licence of each family into assets/fonts and checks that the face covers the
Russian alphabet (needs fontTools: pip install fonttools).

    python tools/fetch_fonts.py [--ref <google/fonts commit or branch>]
"""
import argparse
import pathlib
import sys
import urllib.request

FONTS = [
    # (family dir, file in the repo, file here)
    ("alegreya", "Alegreya[wght].ttf", "Alegreya-Regular.ttf"),
    ("alegreyasc", "AlegreyaSC-Medium.ttf", "AlegreyaSC-Medium.ttf"),
    ("forum", "Forum-Regular.ttf", "Forum-Regular.ttf"),
    ("cormorantsc", "CormorantSC-SemiBold.ttf", "CormorantSC-SemiBold.ttf"),
    ("kellyslab", "KellySlab-Regular.ttf", "KellySlab-Regular.ttf"),
    ("ruslandisplay", "RuslanDisplay-Regular.ttf", "RuslanDisplay-Regular.ttf"),
]
RU = "АБВГДЕЁЖЗИЙКЛМНОПРСТУФХЦЧШЩЪЫЬЭЮЯабвгдеёжзийклмнопрстуфхцчшщъыьэюя"


def get(url: str) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": "fetch-fonts"})
    with urllib.request.urlopen(req, timeout=60) as r:
        return r.read()


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--ref", default="main")
    ap.add_argument("--out", default=str(pathlib.Path(__file__).resolve().parents[1] / "assets" / "fonts"))
    a = ap.parse_args()
    out = pathlib.Path(a.out)
    out.mkdir(parents=True, exist_ok=True)
    base = f"https://raw.githubusercontent.com/google/fonts/{a.ref}/ofl"
    try:
        from fontTools.ttLib import TTFont
    except ImportError:
        TTFont = None
    bad = 0
    for fam, src, dst in FONTS:
        data = get(f"{base}/{fam}/{urllib.request.quote(src)}")
        (out / dst).write_bytes(data)
        (out / f"OFL-{dst.split('-')[0]}.txt").write_bytes(get(f"{base}/{fam}/OFL.txt"))
        note = ""
        if TTFont:
            cmap = TTFont(out / dst).getBestCmap()
            miss = [c for c in RU if ord(c) not in cmap]
            note = "cyrillic ok" if not miss else "MISSING " + "".join(miss)
            bad += bool(miss)
        print(f"{dst:28} {len(data):8} B  {note}")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
