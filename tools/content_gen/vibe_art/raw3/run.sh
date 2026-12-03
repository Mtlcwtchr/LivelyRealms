#!/bin/bash
# usage: bash run.sh <sheet>   (from raw3/)
p="$(python prompts.py "$1")"
codex exec --skip-git-repo-check -s workspace-write "$p" > "logs/$1.log" 2>&1
echo "$1 exit $?" >> logs/done.txt
