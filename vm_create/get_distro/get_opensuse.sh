#!/bin/bash
# Mirror openSUSE Leap oss, x86_64 and noarch, into the leap tree, a release
# per number laid out as upstream: <N>/repo/oss. Leap has no update
# repository: its fixes are published into repo/oss.
# ./get_opensuse.sh        every release of RELEASES
# ./get_opensuse.sh 16.1   only the releases named
# A release gone upstream fails here and stays on disk.
RELEASES=(16.1)
[ $# -gt 0 ] && RELEASES=("$@")
. "$(dirname "$0")/distro_common.sh"
UP=rsync://rsync.opensuse.org/opensuse-full-with-factory/opensuse/distribution/leap
for n in "${RELEASES[@]}"; do
  # The other arches excluded, and an excluded path is never deleted here.
  mirror_rsync "${UP}/${n}/repo/oss/" "leap/${n}/repo/oss" \
               --exclude=/aarch64/ --exclude=/ppc64le/ --exclude=/s390x/
  need "leap/${n}/repo/oss/repodata/repomd.xml"
done
finish "leap ${RELEASES[*]}"
