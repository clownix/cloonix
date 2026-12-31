#!/bin/bash
# toy_images.sh [<toy>...]: the images the specialised toys merge, all or
# those named, the IMAGE= of each create_<toy>_toy_targz.sh of toy_targz,
# one a line, each once.
D=$(cd "$(dirname "$0")/.." && pwd)
for t in "${@:-*}"; do
  sed -n 's/^IMAGE="\(.*\)"$/\1/p' "${D}"/create_${t}_toy_targz.sh
done | tr ' ' '\n' | sed '/^$/d' | sort -u
