#!/bin/bash
# LR-183 pass 2 (from tools/content_gen/char_art/): every outfit/tool walk then work, all in parallel; animals in parallel.
for k in peplos_f shenti_m kaftan_m apron_f axe_m; do (bash run.sh ${k}_walk && bash run.sh ${k}_work) & done
bash run.sh sheep & bash run.sh cattle & bash run.sh centaur_horse &
wait
cat logs/done.txt
