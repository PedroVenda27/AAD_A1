#!/bin/bash
# clean benchmark (no search) for the given programs, writing results/<tag>/benchmark.log
#   usage: ./run_bench.sh <seconds> <prog1> [prog2 ...]
SECS=${1:-60}; shift
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
for prog in "$@"; do
  tag=${prog#./a1_}; tag=${tag#a1_}
  mkdir -p "results/$tag"
  : > "results/$tag/benchmark.log"
  for f in $FILES; do
    echo "=== benchmark $SECS s $f" >> "results/$tag/benchmark.log"
    "$prog" -t "$SECS" "$f" /tmp/rb_out >> "results/$tag/benchmark.log" 2>&1
  done
  echo "done $prog"
done
