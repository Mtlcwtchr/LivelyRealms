#!/bin/bash
# LR-183. usage (from tools/content_gen/char_art/): bash run.sh <name>   ; names: python -c "import prompts;print(*prompts.P)"
mkdir -p raw logs
p="$(python prompts.py "$1")"
ref="$(python prompts.py --ref "$1")"
codex exec --skip-git-repo-check -s workspace-write -i "$ref" "$p" > "logs/$1.log" 2>&1
echo "$1 exit $?" >> logs/done.txt
