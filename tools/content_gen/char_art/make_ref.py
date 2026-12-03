"""LR-183: reference sheets for the image generator (codex): our LPC figures on the LPC grid.
Rows N, W, S, E (as LPC), columns stand + walk 1..4; frame 64x64 scaled x4, magenta background.
Needs assets_local/lpc (python tools/game_2d/lpc_fetch.py). Usage: python make_ref.py <out_dir>"""
import os, sys
sys.path.insert(0, os.path.join(os.path.dirname(__file__), '..', '..', 'game_2d'))
import lpc_sheet as L
from PIL import Image

POSES = [{'step': -1}, {'step': 0}, {'step': 1}, {'step': 2}, {'step': 3}]
WORK = [{'step': -1, 'work': 1, 'swing': 0}, {'step': -1, 'work': 1, 'swing': 1}]
# LR-183 pass 2: bald, in the underwear of lpc2d.json "bare": the clothing is cut out as the difference
BASE = {
    'base_m': dict(people='human', culture='', slot='daily', outfit='', fem=False, child=False, v=0, hair='bald', beard='none'),
    'base_f': dict(people='human', culture='', slot='daily', outfit='', fem=True, child=False, v=0, hair='bald'),
}
PICK = {
    'ref_hellene_f': dict(people='hellene', slot='daily', fem=True),
    'ref_hellene_m': dict(people='hellene', slot='daily', fem=False),
    'ref_centaur_m': dict(people='centaur', slot='daily', fem=False),
}


def find(S, kw):
    return next(s for s in S if all(s.get(k) == v for k, v in kw.items()) and not s.get('tool'))


def sheet(lpc, s, scale=4, poses=None):
    poses = poses or POSES
    pc = lpc.place(s)
    F = pc['frame']
    out = Image.new('RGBA', (F * len(poses), F * 4), (255, 0, 255, 255))
    for r, side in enumerate('NWSE'):
        for c, pose in enumerate(poses):
            px = lpc.frame(s, side, pose)
            if px is None: continue
            im = Image.new('RGBA', (F, F)); im.putdata(px)
            out.alpha_composite(im, (c * F, r * F))
    return out.resize((out.width * scale, out.height * scale), Image.NEAREST)


def main():
    out = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(__file__), 'ref')
    os.makedirs(out, exist_ok=True)
    lpc = L.Lpc(L.Images(None)); S = L.specs()
    for name, kw in PICK.items():
        p = os.path.join(out, name + '.png')
        sheet(lpc, find(S, kw)).convert('RGB').save(p)
        print(p)
    for name, s in BASE.items():
        for kind, poses in (('walk', POSES), ('work', WORK)):
            p = os.path.join(out, f'{name}_{kind}.png')
            sheet(lpc, s, poses=poses).convert('RGB').save(p)
            print(p)


if __name__ == '__main__':
    main()
