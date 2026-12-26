#!/bin/bash
#
# quick correctness test of a search program on all file types
#   usage: ./run_tests.sh [program] [zero_bits]
#   (24 zero bits takes about a second per file; the result is checked with the sha1sum program)
#

PROG=${1:-./a1_cpu}
BITS=${2:-24}
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
MASK_HEX=$(( BITS / 4 ))

mkdir -p /tmp/a1_tests
for f in $FILES; do
  out=/tmp/a1_tests/$(basename "$f")
  "$PROG" -z "$BITS" "$f" "$out" > /tmp/a1_tests/log.txt || { echo "FAIL (program error) $f"; cat /tmp/a1_tests/log.txt; continue; }
  claimed=$(grep '^SHA1' /tmp/a1_tests/log.txt | awk '{print $3}')
  real=$(sha1sum "$out" | awk '{print $1}')
  tail_hex=${real: -$MASK_HEX}
  if [ "$claimed" == "$real" ] && [ "$tail_hex" == "$(printf '%0*d' $MASK_HEX 0)" ]; then
    echo "OK   $f -> $real  ($(grep '^attempts/s' /tmp/a1_tests/log.txt | awk '{print $3}') attempts/s, $(grep '^chunks/attempt' /tmp/a1_tests/log.txt | awk '{print $3}') chunk(s)/attempt)"
  else
    echo "FAIL $f claimed=$claimed real=$real"
  fi
done
