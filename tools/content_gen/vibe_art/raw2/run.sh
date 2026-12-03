#!/bin/bash
# usage: bash run.sh belt kind   (from raw2/)
p="$(python prompts.py "$1" "$2")"
codex exec --skip-git-repo-check -s workspace-write "$p" > "logs/$1_$2.log" 2>&1
echo "$1_$2 exit $?" >> logs/done.txt
