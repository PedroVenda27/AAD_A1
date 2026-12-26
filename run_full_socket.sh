#!/bin/bash
#
# full search (32 bits) and 60 s benchmark for the server + clients version
#   usage: ./run_full_socket.sh [n_clients]
# results go to results/socket/ (same log format as run_full.sh, so gen_results_md.py works)
#
# n_clients local client processes are launched per run (each uses AVX2 on one core)
#

NCLI=${1:-16}
PORT=24620
FILES="examples/deti_4_2_37_original.pdf examples/example_frame_001_original.png examples/example_frame_001.ppm inputs/example_frame_001.gif"
DIR=results/socket
mkdir -p "$DIR"
: > "$DIR/search.log"
: > "$DIR/benchmark.log"

run_once() { # $1 = extra server args, $2 = logfile, $3 = input, $4 = output
  "./a1_server" $1 -u 8000000 -p "$PORT" "$3" "$4" >> "$2" 2>&1 &
  local srv=$!
  sleep 0.5
  for c in $(seq 1 "$NCLI"); do ./a1_client 127.0.0.1 "$PORT" >/dev/null 2>&1 & done
  wait "$srv"
  wait 2>/dev/null
}

for f in $FILES; do
  b=$(basename "$f")
  out="$DIR/${b/_original/}"
  echo "=== search $f" >> "$DIR/search.log"
  run_once "" "$DIR/search.log" "$f" "$out"
  sha1sum "$out" >> "$DIR/search.log"
done

for f in $FILES; do
  echo "=== benchmark 60 s $f" >> "$DIR/benchmark.log"
  run_once "-t 60" "$DIR/benchmark.log" "$f" /tmp/a1_sock_bench_out
done
echo "done" >> "$DIR/search.log"
