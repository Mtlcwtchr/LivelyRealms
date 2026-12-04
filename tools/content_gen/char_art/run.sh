#!/bin/bash
# LR-183. usage (from tools/content_gen/char_art/): bash run.sh <name>   ; names: python -c "import prompts;print(*prompts.P)"
mkdir -p raw logs
export PYTHONIOENCODING=utf-8   # prompts with non-cp1251 letters (e.g. north_shaman_f) printed empty on Windows
p="$(python prompts.py "$1")"
ref="$(python prompts.py --ref "$1")"
codex exec --skip-git-repo-check -s workspace-write "$p" -i $ref > "logs/$1.log" 2>&1
echo "$1 exit $?" >> logs/done.txt
