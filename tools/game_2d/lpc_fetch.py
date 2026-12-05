#!/usr/bin/env python3
"""LR-175: download the LPC sheets lpc2d.json needs into its root (LR-203: the root is now in git as plain files;
run this only after changing lpc2d.json, then commit assets_local/lpc).

  python tools/game_2d/lpc_fetch.py            fetch what is missing (the pinned commit of source.commit)
  python tools/game_2d/lpc_fetch.py --list     only print what is missing
  python tools/game_2d/lpc_fetch.py --credits  write CREDITS_LPC.md from lpc2d.json credits

LR-176: after the download it runs lpc_own.py, which draws our own layers (paths own/...) from
the LPC sheets (needs Pillow and numpy; --no-own skips it).

Standard library only. The files keep their LPC paths under root, e.g.
assets_local/lpc/body/bodies/male/walk.png. A sheet LPC lacks for a move (some have no slash)
is reported and skipped: the figure then stands instead of playing that move.
"""
import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..'))
DATA = os.path.join(ROOT, 'content/sprites_2d/lpc2d.json')


def needed(lpc):
    files = set()
    for layer in lpc['layers'].values():
        for anims in layer['paths'].values():
            files.update(f for f in anims.values() if not f.startswith(('own/', 'gen/')))   # own/: drawn by lpc_own.py, gen/ (LR-203): by char_art/build.py
    files.update(lpc.get('own_sources', []))
    return sorted(files)


def fetch(url, dst):
    for attempt in range(4):
        try:
            req = urllib.request.Request(url, headers={'User-Agent': 'lr-lpc-fetch'})
            with urllib.request.urlopen(req, timeout=60) as r:
                data = r.read()
            os.makedirs(os.path.dirname(dst), exist_ok=True)
            tmp = dst + '.part'
            with open(tmp, 'wb') as f:
                f.write(data)
            os.replace(tmp, dst)
            return True
        except urllib.error.HTTPError as e:
            if e.code == 404:
                return False
            time.sleep(2 ** attempt)
        except (urllib.error.URLError, TimeoutError, ConnectionError):
            time.sleep(2 ** attempt)
    return False


def credits_md(lpc):
    src = lpc.get('source', {})
    lines = ['# LPC character art (LR-175)', '',
             'People in the 2D client are built from layers of the '
             f"[Universal LPC Spritesheet Character Generator]({src.get('repo', '')}) "
             f"(commit `{src.get('commit', '')[:12]}`), recoloured by the game. Each layer is used under the licence named "
             'below (LPC art is multi-licensed; we pick CC0, OGA-BY or CC-BY, never share-alike). '
             'Generated from content/sprites_2d/lpc2d.json by `python tools/game_2d/lpc_fetch.py --credits`.', '']
    used = {}
    for lid, l in lpc['layers'].items():
        for c in l.get('credits', []):
            used.setdefault(c, []).append(lid)
    for cid in sorted(used):
        c = lpc['credits'][cid]
        lines.append(f"- **{cid}** ({c.get('license', '')}): {', '.join(c.get('authors', []))}")
        for u in c.get('urls', []):
            lines.append(f'  - {u}')
    return '\n'.join(lines) + '\n'


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--credits', action='store_true')
    ap.add_argument('--no-own', action='store_true', help='do not run lpc_own.py after the download')
    a = ap.parse_args()
    lpc = json.load(open(DATA, encoding='utf-8'))
    if a.credits:
        out = os.path.join(ROOT, 'CREDITS_LPC.md')
        with open(out, 'w', encoding='utf-8', newline='\n') as f:
            f.write(credits_md(lpc))
        print(out)
        return 0
    root = os.path.join(ROOT, lpc.get('root', 'assets_local/lpc'))
    src = lpc['source']
    missing = [f for f in needed(lpc) if not os.path.isfile(os.path.join(root, f))]
    print(f'{len(needed(lpc))} sheets, {len(missing)} missing in {root}')
    if a.list:
        for f in missing: print(' ', f)
        return 0
    lost = []
    for i, f in enumerate(missing, 1):
        url = src['raw'].format(commit=src['commit'], file=f)
        ok = fetch(url, os.path.join(root, f))
        print(f'[{i}/{len(missing)}] {"ok " if ok else "-- "} {f}')
        if not ok: lost.append(f)
    walk_lost = [f for f in lost if '/walk' in f]
    if lost: print(f'{len(lost)} not fetched ({len(walk_lost)} walk sheets): those people keep the old figures')
    if not a.no_own and not walk_lost:   # LR-176: our own layers are drawn from the LPC sheets
        import subprocess
        r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'lpc_own.py')])
        if r.returncode: print('own layers not drawn (python -m pip install pillow numpy, then python tools/game_2d/lpc_own.py): non-humans keep the old figures')
        else:   # LR-183: codex's outfits, tools and the centaur's horse (tools/content_gen/char_art/raw) cut into layers
            r = subprocess.run([sys.executable, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'content_gen', 'char_art', 'build.py')])
            if r.returncode: print('codex layers not built (tools/content_gen/char_art/build.py): the LPC outfits stay')
    return 1 if walk_lost else 0


if __name__ == '__main__':
    sys.exit(main())
