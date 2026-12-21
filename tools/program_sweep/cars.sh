#!/bin/sh
# Every car at CAR SELECT in every class (ZR x c, c = 0..3, then Right x k, k = 0..31; Right stops at
# the last car), START and about 10 s of driving, effects off and on, four at a time.
cd "$(dirname "$0")/../.."; mkdir -p build/programs
run(){ X=$1 E=$2 C=$3 K=$4; S=$([ $E = 1 ] && echo on || echo off); R=""; i=0; while [ $i -lt $C ]; do R="$R ZR"; i=$((i+1)); done
  i=0; while [ $i -lt $K ]; do R="$R RIGHT"; i=$((i+1)); done
  N=class$C-car$K-$S; END=$((400+120*(7+C+K)+1600)); sh tools/program_sweep/home.sh $X $E
  RUN_X=$X EXIT_FRAME=$END RUN_TIMEOUT=300 tools/autoplay_shots.py $N "@A A RIGHT A A$R A A A 200* ZR:2000" $((END-300)) OR2_HOST_UNTHROTTLED=1 OR2_HOST_HOLD_TIME=1 "OR2_RECORD_PROGRAMS=$PWD/build/programs/$N.txt" > build/programs/$N.out 2>&1; }
for E in 0 1; do for C in 0 1 2 3; do k=0; while [ $k -lt 32 ]; do
  run 900 $E $C $k & run 1000 $E $C $((k+1)) & run 1100 $E $C $((k+2)) & run 1200 $E $C $((k+3)) & wait; k=$((k+4)); done; done; done
