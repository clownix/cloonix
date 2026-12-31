#!/bin/bash
# mediapack <dir> <seconds> - a test picture of <seconds> encoded once at
# three rates, 240p at 400 kbit/s, 480p at 1200, 720p at 2800, cut by
# ffmpeg in segments of 2 s of fragmented MP4, CMAF, and written into
# <dir> with its two manifests: manifest.mpd for DASH, master.m3u8 and
# media_<n>.m3u8 for HLS, the same segments for both.
set -e
if [ $# -ne 2 ]; then
  echo "usage: mediapack <dir> <seconds>"
  exit 1
fi
mkdir -p "$1"
cd "$1"
rm -f manifest.mpd master.m3u8 media_*.m3u8 init-stream*.m4s chunk-stream*.m4s
ffmpeg -hide_banner -loglevel error -y \
  -f lavfi -i "testsrc2=size=1280x720:rate=25" -t "$2" \
  -filter_complex "[0:v]split=3[a][b][c];[a]scale=426:240[v0];[b]scale=854:480[v1];[c]null[v2]" \
  -map "[v0]" -map "[v1]" -map "[v2]" \
  -c:v libx264 -preset veryfast -g 50 -keyint_min 50 -sc_threshold 0 \
  -b:v:0 400k -maxrate:v:0 440k -bufsize:v:0 800k \
  -b:v:1 1200k -maxrate:v:1 1320k -bufsize:v:1 2400k \
  -b:v:2 2800k -maxrate:v:2 3080k -bufsize:v:2 5600k \
  -f dash -seg_duration 2 -use_template 1 -use_timeline 0 -hls_playlist 1 \
  -adaptation_sets "id=0,streams=v" manifest.mpd
echo "mediapack: $(ls chunk-stream0-*.m4s | wc -l) segments of 2 s a rendition, 240p 480p 720p, in $1"
