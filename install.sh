#!/bin/bash
# Install a build on the card in the USB reader: point U-Boot's bootcmd at the dispatcher (partition 3, the
# environment), then burn the image to the boot partition (partition 4, burn.sh). Backs up the environment the
# first time, to env_backup.img next to this script.
#     ./install.sh IMAGE DISK       e.g. ./install.sh out.img /dev/sdX (the whole card, not a partition)
set -e
B=$(cd "$(dirname "$0")" && pwd)
IMG=$1 DISK=$2
[ -f "$IMG" ] && [ -n "$DISK" ] || { echo "usage: $0 IMAGE DISK   (e.g. $0 out.img /dev/sdX)" >&2; exit 2; }
case $DISK in *[0-9]) P=${DISK}p ;; *) P=$DISK ;; esac   # /dev/sdX3, but /dev/mmcblk0p3
ENV=${P}3 BOOT=${P}4
for d in "$ENV" "$BOOT"; do
    [ -b "$d" ] || { echo "$d is not a block device: is $DISK the card?" >&2; exit 1; }
done
BOOTCMD='run setargs_mmc; sunxi_flash read 45000000 boot 3000000; go 46400000; bootm 45000000'

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
python3 -I "$B/scripts/make_env.py" "$ENV" --print > "$T/env.txt" 2> "$T/err.txt"
if grep -q 'bad CRC' "$T/err.txt"; then
    echo "$ENV: the environment's CRC is wrong: is this the RG35XX (2024) card?" >&2; exit 1
fi
if grep -qxF "bootcmd=$BOOTCMD" "$T/env.txt"; then
    echo "$ENV: bootcmd already set"
else
    if [ ! -e "$B/env_backup.img" ]; then
        dd if="$ENV" of="$B/env_backup.img" bs=128K count=1 status=none
        echo "$ENV: backed up to env_backup.img"
    fi
    python3 -I "$B/scripts/make_env.py" "$ENV" --set "bootcmd=$BOOTCMD" -o "$T/env.img" > /dev/null
    dd if="$T/env.img" of="$ENV" conv=fsync status=none
    cmp -n $((128 << 10)) "$T/env.img" "$ENV"
    echo "$ENV: bootcmd set"
fi
"$B/scripts/burn.sh" "$IMG" "$BOOT"
