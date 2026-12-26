#!/bin/bash
#
# Arquiteturas de Alto Desempenho 2026/2027 --- assignment A1 (the "awesome" task)
#
# make a short movie whose PPM frames ALL have a SHA1 hash ending with 32 zero bits
#   usage: ./make_movie.sh <input_video> [output_name] [search_program]
#   (default output: movie_sha1zeros ; default program: ./a1_cuda)
#
# pipeline: extract PPM frames -> modify each one so its SHA1 ends in 32 zeros -> remux with the
# lossless FFV1 codec -> extract again and prove every frame still ends in 32 zeros (diff + sha1sum)
#

set -e
VIDEO="${1:?usage: ./make_movie.sh <input_video> [output_name] [search_program]}"
OUT="${2:-movie_sha1zeros}"
PROG="${3:-./a1_cuda}"
WORK=/tmp/a1_movie
FPS=$(ffprobe -v error -select_streams v:0 -show_entries stream=r_frame_rate -of csv=p=0 "$VIDEO")
echo "input: $VIDEO  (fps $FPS)"

rm -rf "$WORK"; mkdir -p "$WORK/raw" "$WORK/mod" "$WORK/check"

# 1. extract the frames to PPM (P6)
ffmpeg -loglevel error -i "$VIDEO" "$WORK/raw/frame_%04d.ppm"
N=$(ls "$WORK"/raw/*.ppm | wc -l)
echo "extracted $N frames"

# 2. modify each frame so its SHA1 ends in 32 zero bits
i=0
for f in "$WORK"/raw/*.ppm; do
  "$PROG" "$f" "$WORK/mod/$(basename "$f")" >/dev/null
  i=$((i + 1))
  [ $((i % 20)) -eq 0 ] && echo "  modified $i/$N"
done

# 3. remux the modified frames with the lossless FFV1 codec (so the bytes survive)
ffmpeg -loglevel error -y -framerate "$FPS" -i "$WORK/mod/frame_%04d.ppm" \
  -vcodec ffv1 -level 3 -threads 1 -coder 1 -context 1 -g 4 -slices 24 -slicecrc 1 "$OUT.mkv"
echo "wrote $OUT.mkv"

# 4. extract again and verify nothing changed and every frame ends in 32 zeros
ffmpeg -loglevel error -i "$OUT.mkv" "$WORK/check/frame_%04d.ppm"
echo "=== round-trip diff (should report identical) ==="
if diff -rq "$WORK/mod" "$WORK/check" | grep -v identical; then
  echo "WARNING: some frames changed in the round-trip (codec is not lossless?)"
else
  echo "OK: all frames identical after the FFV1 round-trip"
fi
echo "=== sha1 check (every frame must end in 00000000) ==="
bad=0
for f in "$WORK"/check/*.ppm; do
  h=$(sha1sum "$f" | awk '{print $1}')
  [ "${h: -8}" != "00000000" ] && { echo "BAD ${f##*/} $h"; bad=$((bad + 1)); }
done
echo "frames NOT ending in 32 zero bits: $bad / $N"
