#!/bin/bash
# usage: bash raw6/run_trim.sh <name>   (from vibe_art/)
p="$(python raw6/trims.py "$1")"
codex exec --skip-git-repo-check -s workspace-write "$p" > "raw6/logs/trim_$1.log" 2>&1
echo "trim_$1 exit $?" >> raw6/logs/done.txt
