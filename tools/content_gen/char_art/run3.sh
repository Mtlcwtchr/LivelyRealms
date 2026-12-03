#!/bin/bash
# LR-183 pass 3 (from tools/content_gen/char_art/): everything missing in raw/, 6 codex at a time.
# A pair "<key>" runs <key>_walk then <key>_work; an animal "an_<kind>" is one sheet. Already present files are skipped.
N=${N:-6}
mkdir -p raw logs
one() { [ -f "raw/$1.png" ] || bash run.sh "$1"; }
pair() { case "$1" in an_*) one "$1";; *) one "$1_walk" && one "$1_work";; esac; }
export -f one pair
python prompts.py --jobs | xargs -P "$N" -I{} bash -c 'pair {}'
python prompts.py --missing
