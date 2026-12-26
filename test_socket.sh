#!/bin/bash
# end-to-end test of the server + clients version
#   usage: ./test_socket.sh [zero_bits] [n_clients]
BITS=${1:-24}
NCLI=${2:-4}
PORT=24611
FILES="examples/example_frame_001.ppm examples/example_frame_001_original.png inputs/example_frame_001.gif examples/deti_4_2_37_original.pdf"
mkdir -p /tmp/a1_sock
for f in $FILES; do
  b=$(basename "$f")
  out=/tmp/a1_sock/$b
  ./a1_server -z "$BITS" -u 2000000 -p "$PORT" "$f" "$out" > /tmp/a1_sock/srv.log 2>&1 &
  srv=$!
  sleep 0.4
  for c in $(seq 1 "$NCLI"); do ./a1_client 127.0.0.1 "$PORT" >/dev/null 2>&1 & done
  wait "$srv"
  claimed=$(grep '^SHA1' /tmp/a1_sock/srv.log | awk '{print $3}')
  real=$(sha1sum "$out" | awk '{print $1}')
  nclients=$(grep -c 'client connected' /tmp/a1_sock/srv.log)
  nzeros=$(( BITS / 4 ))
  zeros=$(printf '%0*d' "$nzeros" 0)
  tail_hex=${real: -$nzeros}
  if [ "$claimed" = "$real" ] && [ "$tail_hex" = "$zeros" ]; then
    echo "OK   $b -> $real  ($nclients clients)"
  else
    echo "FAIL $b claimed=$claimed real=$real tail=$tail_hex"
  fi
  wait 2>/dev/null
done
