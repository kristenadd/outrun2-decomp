#!/bin/sh
# OutRun2 and OutRun2SP 15 stages continuous (race clock held), effects off and on, four at once.
cd "$(dirname "$0")/../.."
run(){ X=$1 E=$2 NAME=$3 PATHS=$4; sh tools/program_sweep/home.sh $X $E; RUN_X=$X EXIT_FRAME=96000 RUN_TIMEOUT=3000 tools/autoplay_shots.py $NAME "$PATHS" 95000 OR2_HOST_UNTHROTTLED=1 OR2_HOST_HOLD_TIME=1 "OR2_RECORD_PROGRAMS=$PWD/build/programs/$NAME.txt" > build/programs/$NAME.out 2>&1; }
mkdir -p build/programs
OR2="@A A RIGHT A RIGHT RIGHT A A A A 200* ZR:100000"; SP="@A RIGHT RIGHT A A A RIGHT RIGHT RIGHT A A 200* ZR:100000"
run 900 0 or2-15-off "$OR2" & run 1000 1 or2-15-on "$OR2" & run 1100 0 sp-15-off "$SP" & run 1200 1 sp-15-on "$SP" & wait
