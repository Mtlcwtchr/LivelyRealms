#!/bin/bash
# LR-183: only the animals (an_*) missing in raw/, N codex at a time (sheep, pig, chicken come from LPC farm animals: skipped).
N=${N:-6}
mkdir -p raw logs
python prompts.py --jobs | grep '^an_' | grep -vx 'an_sheep\|an_pig\|an_chicken' | while read k; do [ -f "raw/$k.png" ] || echo "$k"; done \
  | xargs -P "$N" -I{} bash run.sh {}
python prompts.py --missing | tr ' ' '\n' | grep '^an_'
