#!/bin/bash
# LR-193. From tools/content_gen/ui_art/: bash run.sh <theme> <kind>   (python prompts.py --list)
# Several at once: bash run.sh hellenic frame & bash run.sh hellenic widgets & wait
mkdir -p raw logs
codex exec --skip-git-repo-check -s workspace-write "$(python prompts.py "$1" "$2")" > "logs/$1_$2.log" 2>&1
echo "$1 $2 exit $? $(ls -la raw/$1_$2.png 2>/dev/null | awk '{print $5}')" >> logs/done.txt
