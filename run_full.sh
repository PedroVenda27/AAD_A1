#!/bin/bash
#
# full search (32 zero bits) for all file types, followed by a one minute benchmark for each
#   usage: ./run_full.sh [program] [tag]
#   results go to results/<tag>/ (modified files and logs)
#

PROG=${1:-./a1_cpu}
TAG=${2:-cpu}
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
DIR=results/$TAG
mkdir -p "$DIR"

for f in $FILES; do
  b=$(basename "$f")
  out="$DIR/${b/_original/}"
  echo "=== search $f" >> "$DIR/search.log"
  "$PROG" "$f" "$out" >> "$DIR/search.log" 2>&1
  sha1sum "$out" >> "$DIR/search.log"
done

for f in $FILES; do
  echo "=== benchmark 60 s $f" >> "$DIR/benchmark.log"
  "$PROG" -t 60 "$f" /tmp/a1_bench_out >> "$DIR/benchmark.log" 2>&1
done
echo "done" >> "$DIR/search.log"
