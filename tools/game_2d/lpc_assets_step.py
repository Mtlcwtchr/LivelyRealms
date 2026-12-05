#!/usr/bin/env python3
"""LR-203: the build step of lr_game_2d (CMake target lr_lpc_assets, option LR_LPC_FETCH).

Runs lpc_fetch.py (the LPC sheets, then lpc_own.py and char_art/build.py) so that every copy of the
repository that builds the game also has assets_local/lpc/own and gen: without them nymphs, satyrs,
centaurs, orcs and the codex outfits silently fall back to the old figures.

Never fails the build (no network, no Pillow: it says so and the game keeps the old figures).
Writes the stamp only when everything the figures need is there, so the next build tries again.

  python tools/game_2d/lpc_assets_step.py <stamp>
"""
import json
import os
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..', '..'))


def missing_layers(lpc, root):
    """the sheets of lpc2d.json layers (LPC, own/) and of gen (codex) that are not on disk"""
    out = []
    for layer in lpc.get('layers', {}).values():
        for anims in layer.get('paths', {}).values():
            out += [f for f in anims.values() if not os.path.isfile(os.path.join(root, f))]
    return sorted(set(out))


def main():
    stamp = sys.argv[1] if len(sys.argv) > 1 else None
    lpc = json.load(open(os.path.join(ROOT, 'content/sprites_2d/lpc2d.json'), encoding='utf-8'))
    root = os.path.join(ROOT, lpc.get('root', 'assets_local/lpc'))
    if missing_layers(lpc, root) or not os.path.isdir(os.path.join(root, 'gen')):
        try:
            subprocess.run([sys.executable, os.path.join(HERE, 'lpc_fetch.py')], cwd=ROOT, timeout=1800)
        except Exception as e:   # noqa: BLE001 - a build step must not break the build
            print(f'lpc_assets_step: lpc_fetch.py failed: {e}')
    left = missing_layers(lpc, root)
    if left:
        print(f'lpc_assets_step: {len(left)} LPC sheets still missing (e.g. {left[0]}): those peoples keep the old figures')
        return 0
    if stamp:
        os.makedirs(os.path.dirname(os.path.abspath(stamp)), exist_ok=True)
        open(stamp, 'w').write('ok\n')
    return 0


if __name__ == '__main__':
    sys.exit(main())
