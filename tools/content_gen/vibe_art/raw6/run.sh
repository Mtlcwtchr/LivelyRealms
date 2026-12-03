#!/bin/bash
# usage: bash raw6/run.sh <name>   (from vibe_art/)
p="$(python raw6/prompts.py "$1")"
codex exec --skip-git-repo-check -s workspace-write "$p" > "raw6/logs/$1.log" 2>&1
echo "$1 exit $?" >> raw6/logs/done.txt
