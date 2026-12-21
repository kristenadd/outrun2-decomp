#!/bin/sh
# Heart Attack, the request courses (girls) and Flagman 1's missions, effects off and on, four at a time.
cd "$(dirname "$0")/../.."; mkdir -p build/programs
run(){ X=$1 E=$2 NAME=$3 PATHS=$4 END=$5; sh tools/program_sweep/home.sh $X $E; RUN_X=$X EXIT_FRAME=$END RUN_TIMEOUT=2400 tools/autoplay_shots.py $NAME "$PATHS" $((END-500)) OR2_HOST_UNTHROTTLED=1 OR2_HOST_HOLD_TIME=1 "OR2_RECORD_PROGRAMS=$PWD/build/programs/$NAME.txt" > build/programs/$NAME.out 2>&1; }
batch(){ E=$1; S=$2
  run 900  $E ha-or2-$S  "@A A RIGHT RIGHT A A A A A 200* ZR:40000" 42000 &
  run 1000 $E ha-sp-$S   "@A A RIGHT RIGHT A RIGHT A A A A 200* ZR:40000" 42000 &
  run 1100 $E clarissa-$S "@A A A DOWN A A A A A 200* ZR:40000" 42000 &
  run 1200 $E jennifer-$S "@A A A DOWN RIGHT A A A A A 200* ZR:40000" 42000 &
  wait
  run 900  $E holly-$S   "@A A A DOWN RIGHT RIGHT A A A A A 200* ZR:40000" 42000 &
  run 1000 $E holly2-$S  "@A A A DOWN RIGHT RIGHT RIGHT A A A A A 200* ZR:40000" 42000 &
  run 1100 $E mission1-$S "@A A A A A A A A A 200* ZR:20000" 22000 &
  run 1200 $E mission2-$S "@A A A A A RIGHT A A A A 200* ZR:20000" 22000 &
  wait
  run 900  $E mission3-$S "@A A A A A RIGHT RIGHT A A A A 200* ZR:20000" 22000 &
  run 1000 $E mission4-$S "@A A A A A RIGHT RIGHT RIGHT A A A A 200* ZR:20000" 22000 &
  run 1100 $E mission5-$S "@A A A A A RIGHT RIGHT RIGHT RIGHT A A A A 200* ZR:20000" 22000 &
  wait
}
batch 0 off; batch 1 on
for f in build/programs/*.txt; do echo "$(basename $f .txt) $(wc -l < $f) lines, $(grep -c '\[flow\] mode 13 -> 16' build/autoplay-shots/$(basename $f .txt)/run.log 2>/dev/null) races"; done
