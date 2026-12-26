#!/bin/bash
#
# full search (32 bits) and 60 s benchmark for the MPI version
#   usage: ./run_full_mpi.sh [ranks]
# results go to results/mpi/ (same log format as run_full.sh, so gen_results_md.py works)
#

NP=${1:-16}
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
DIR=results/mpi
mkdir -p "$DIR"
: > "$DIR/search.log"
: > "$DIR/benchmark.log"

for f in $FILES; do
  b=$(basename "$f")
  out="$DIR/${b/_original/}"
  echo "=== search $f" >> "$DIR/search.log"
  mpirun --oversubscribe -np "$NP" ./a1_mpi "$f" "$out" >> "$DIR/search.log" 2>&1
  sha1sum "$out" >> "$DIR/search.log"
done

for f in $FILES; do
  echo "=== benchmark 60 s $f" >> "$DIR/benchmark.log"
  mpirun --oversubscribe -np "$NP" ./a1_mpi -t 60 "$f" /tmp/a1_mpi_bench_out >> "$DIR/benchmark.log" 2>&1
done
echo "done" >> "$DIR/search.log"
