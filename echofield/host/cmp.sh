#!/bin/sh
# cmp.sh <efs> <rate> <frames> <preset> <seconds> <scenario> [key=value ...]: the port and the FM-1 reference, same parameters
export ASAN_OPTIONS=detect_leaks=0
F="$1 $2 $3"; P=$4; S=$5; SC=$6; shift 6
mkdir -p out
./test_ef $F $P out/p.wav $S $SC out/p.txt "$@" >/dev/null && ./ref_render $F out/p.txt out/r.wav $S $SC && ./wavstat.py out/p.wav out/r.wav
