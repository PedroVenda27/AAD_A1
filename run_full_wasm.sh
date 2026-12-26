#!/bin/bash
#
# benchmark of the WebAssembly version (node.js), scalar and SIMD (-msimd128)
#   usage: ./run_full_wasm.sh [seconds]
# results go to results/wasm/ (scalar) and results/wasm_simd/ (simd128); gen_results_md.py reads them
#
# the modified 32-bit files are NOT reproduced here: for a given file the winning counter is deterministic,
# so they are byte-identical to the ones in results/cpu/. end-to-end correctness is checked with -z 24 below.
#

SECS=${1:-20}
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
TYPES="PDF PNG PPM GIF"
mkdir -p results/wasm results/wasm_simd /tmp/a1_wasm
: > results/wasm/benchmark.log
: > results/wasm_simd/benchmark.log
: > results/wasm/search.log

# generate one .a1job per file
set -- $FILES
for f in $FILES; do
  b=$(basename "$f")
  ./a1_wasm_host "$f" "/tmp/a1_wasm/$b" >/dev/null 2>&1
done

run_bench() { # $1 module, $2 variant-env, $3 outlog
  local i=0
  for f in $FILES; do
    local b=$(basename "$f"); local t=$(echo $TYPES | cut -d' ' -f$((i+1)))
    echo "=== benchmark $SECS s $f" >> "$3"
    ( cd src/wasm && VARIANT="$2" node run_wasm.js "$1" bench "/tmp/a1_wasm/$b.a1job" "$t" "$SECS" ) >> "$3" 2>&1
    i=$((i+1))
  done
}

run_bench a1_wasm.js      ""        results/wasm/benchmark.log
run_bench a1_wasm_simd.js "simd128" results/wasm_simd/benchmark.log

# quick end-to-end correctness (24 bits) with the PPM, using the scalar module
./a1_wasm_host -z 24 examples/example_frame_001.ppm /tmp/a1_wasm/chk.ppm >/dev/null 2>&1
C=$( (cd src/wasm && node run_wasm.js a1_wasm.js search /tmp/a1_wasm/chk.ppm.a1job PPM) | grep '^counter' | awk '{print $3}')
./a1_wasm_host -s "$C" -z 24 examples/example_frame_001.ppm /tmp/a1_wasm/chk.ppm >/dev/null 2>&1
echo "=== correctness (24 bits, PPM): counter $C -> $(sha1sum /tmp/a1_wasm/chk.ppm | awk '{print $1}')" >> results/wasm/search.log
echo "done" >> results/wasm/search.log
