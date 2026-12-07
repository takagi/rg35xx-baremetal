#!/bin/bash
# Burn a boot image (build.sh) to the card's boot partition in the USB reader: its 48MB only, so the
# save area in the partition's other 16MB is kept. Checks first that the device is a 64MB partition holding
# an Android-format boot image, says which build is there and which is going on, and compares after.
#     scripts/burn.sh IMAGE DEVICE  e.g. scripts/burn.sh out.img /dev/sdX4 (install.sh calls it)
set -e
IMG=$1 DEV=$2
[ -f "$IMG" ] && [ -n "$DEV" ] || { echo "usage: $0 IMAGE DEVICE   (e.g. $0 out.img /dev/sdX4)" >&2; exit 2; }
size=$(stat -c %s "$IMG")
[ "$size" -eq $((48 << 20)) ] || { echo "$IMG is $size bytes, not 48MB: an image for another layout?" >&2; exit 1; }
[ "$(blockdev --getsize64 "$DEV")" -eq $((64 << 20)) ] || { echo "$DEV is not a 64MB partition" >&2; exit 1; }
[ "$(head -c 8 "$DEV")" = "ANDROID!" ] || { echo "$DEV does not start with an Android-format boot image" >&2; exit 1; }
build() { strings -n 8 "$1" | grep -m1 -E '^build [0-9a-f]{7}' || echo "(no build line)"; }
echo "on the card: $(head -c $((48 << 20)) "$DEV" | build /dev/stdin)"
echo "burning:     $(build "$IMG")"
dd if="$IMG" of="$DEV" bs=1M conv=fsync status=none
cmp -n "$size" "$IMG" "$DEV"
echo "now on the card: $(head -c $((48 << 20)) "$DEV" | build /dev/stdin) (compared, the same)"
