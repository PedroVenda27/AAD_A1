#!/bin/bash
# quick correctness test of the MPI version
#   usage: ./test_mpi.sh [zero_bits] [ranks]
BITS=${1:-24}
NP=${2:-4}
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
nzeros=$(( BITS / 4 ))
zeros=$(printf '%0*d' "$nzeros" 0)
mkdir -p /tmp/a1_mpi
for f in $FILES; do
  b=$(basename "$f")
  out=/tmp/a1_mpi/$b
  mpirun --oversubscribe -np "$NP" ./a1_mpi -z "$BITS" "$f" "$out" > /tmp/a1_mpi/log.txt 2>&1
  claimed=$(grep '^SHA1' /tmp/a1_mpi/log.txt | awk '{print $3}')
  real=$(sha1sum "$out" | awk '{print $1}')
  tail_hex=${real: -$nzeros}
  if [ "$claimed" = "$real" ] && [ "$tail_hex" = "$zeros" ]; then
    echo "OK   $b -> $real"
  else
    echo "FAIL $b claimed=$claimed real=$real tail=$tail_hex"
    tail -3 /tmp/a1_mpi/log.txt
  fi
done
