#!/bin/bash
# Build the boot image: the stock boot partition with, from 20MB on,
#   0x1400000  the 32-bit boot dispatcher (dispatch32.S)
#   0x1410000  the core (main.c), copied over the stock kernel and run from 0x40080000
#   0x1480000  the app pack: a table of contents, then each app linked on its own to run at APP_BASE (core.h)
# up to 0x3000000, all of which bootcmd reads (`sunxi_flash read 45000000 boot 3000000`).
# The image stops there, 48MB: the partition's other 16MB is the save area, which burning must leave alone
# (scripts/burn.sh).
#
#     ./build.sh [OUT [BOOT_PARTITION]]     OUT defaults to out.img
# BOOT_PARTITION: a copy of your own card's 4th partition (dd if=/dev/sdX4 of=boot_partition.img), 64MB.
set -e
B=$(cd "$(dirname "$0")" && pwd)
OUT=${1:-$B/out.img}
SRC=${2:-$B/boot_partition.img}
[ -f "$SRC" ] || { echo "no $SRC: copy your card's 4th partition there first (see README.md)" >&2; exit 1; }
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
cd "$B/src"
CF="-O2 -ffreestanding -nostdlib -fno-stack-protector -fno-pie -fno-tree-loop-distribute-patterns -fno-math-errno -mno-outline-atomics -Wall"
LDF="--no-warn-rwx-segments"

# compile each of its sources into $T/$1_*.o and link them with linker script $2 into $T/$1.bin; $XF adds flags for
# every source, and $XL adds flags for the link
build() {
    local name=$1 script=$2 objs=() o
    shift 2
    for f in "$@"; do
        o="$T/${name}_$(echo "${f%.*}" | tr ./ __).o"
        aarch64-linux-gnu-gcc $CF $XF -c "$f" -o "$o"
        objs+=("$o")
    done
    aarch64-linux-gnu-ld $LDF $XL -T "$script" "${objs[@]}" -o "$T/$name.elf"
    aarch64-linux-gnu-objcopy -O binary "$T/$name.elf" "$T/$name.bin"
}

# the build's identity, for the menu's bottom line and the boot log: the commit, with -dirty if the tree had
# changes, and the time in ISO 8601, UTC
printf '#define BUILD_ID "%s %s"\n' "$(git -C "$B" describe --always --dirty)" "$(date -u '+%Y-%m-%dT%H:%M:%SZ')" > "$T/build_id.h"
XF="-I$T" build core linker_boot.ld start_fp_ftz.S main.c cache.c smp.c smp_entry.S menu.c text.c pmu.c audio.c volume.c sd.c
python3 -I -c "import sys;d=open(sys.argv[1],'rb').read();open(sys.argv[1],'wb').write(d+b'\0'*(-len(d)%4))" "$T/core.bin"
arm-none-eabi-as --defsym CORE_LEN=$(stat -c %s "$T/core.bin") dispatch32.S -o "$T/dispatch32.o"
arm-none-eabi-objcopy -O binary -j .text "$T/dispatch32.o" "$T/dispatch32.bin"

# the apps, in the menu's order; the first starts at boot
build fluid   linker_app.ld app_fluid.c fluid_sim.c
# the Cornell boxes in order of history: Cornell's (1984), Jensen's (2000), then ours after Jensen's
build cornell linker_app.ld app_cornell.c cornell.c pt.c pt_scene.c pt_mesh.c pt_photon.c
build jensen  linker_app.ld app_cornell_jensen.c cornell.c pt.c pt_scene.c pt_mesh.c pt_photon.c
build cornell_glass linker_app.ld app_cornell_glass.c cornell.c pt.c pt_scene.c pt_mesh.c pt_photon.c
build diamond linker_app.ld app_cornell_diamond.c cornell.c pt.c pt_scene.c pt_mesh.c pt_photon.c
build life    linker_app.ld app_life.c life.c
build calib   linker_app.ld app_calib.c
build pipes   linker_app.ld app_pipes.c pipes.c text.c
# the model viewers, oldest model first
build teapot  linker_app.ld app_teapot.c viewer.c teapot_mesh.S text.c
# a tone from the speaker, for the sound driver
build sound   linker_app.ld app_sound.c text.c
# the SD card's partitions, and a write and read back in the save area
build card    linker_app.ld app_card.c text.c
python3 -I - "$SRC" "$T/dispatch32.bin" "$T/core.bin" "$OUT" \
    "$T/fluid.bin" "$T/cornell.bin" "$T/jensen.bin" "$T/cornell_glass.bin" "$T/diamond.bin" "$T/life.bin" "$T/calib.bin" "$T/pipes.bin" "$T/teapot.bin" "$T/sound.bin" "$T/card.bin" <<'EOF'
import struct
import sys
src, stub, core, out, *apps = sys.argv[1:]
d = bytearray(open(src, 'rb').read())
s = open(stub, 'rb').read(); c = open(core, 'rb').read()
STUB, CORE, PACK, END = 0x1400000, 0x1410000, 0x1480000, 0x3000000   # RAM 0x45000000 + these
assert d[:8] == b'ANDROID!' and len(d) == 64 << 20
assert len(s) <= CORE - STUB and CORE + len(c) <= PACK, 'the core has outgrown its space'

# table of contents: "RGPK", version 2, count, 0, then (offset, size, sum, 0) per app; images 16-byte aligned.
# sum: the 32-bit sum of the image's little-endian words, the last padded with zeros (main.c checks it)
images = [open(a, 'rb').read() for a in apps]
pack = bytearray(16 + 16 * len(images))
struct.pack_into('<4sIII', pack, 0, b'RGPK', 2, len(images), 0)
for k, img in enumerate(images):
    pack += b'\0' * (-len(pack) % 16)
    padded = img + b'\0' * (-len(img) % 4)
    total = sum(struct.unpack(f'<{len(padded) // 4}I', padded)) & 0xffffffff
    struct.pack_into('<IIII', pack, 16 + 16 * k, len(pack), len(img), total, 0)
    pack += img
pack += b'\0' * (-len(pack) % 16)   # so the last image's sum, too, reads zeros past its end
assert PACK + len(pack) <= END, f'the apps no longer fit in what bootcmd reads: {PACK + len(pack) - END} bytes over; ' + \
    ', '.join(f'{a.rsplit("/", 1)[1][:-4]} {len(i)}' for a, i in zip(apps, images))

assert set(d[STUB:END]) == {0xff}
d[STUB:STUB + len(s)] = s
d[CORE:CORE + len(c)] = c
d[PACK:PACK + len(pack)] = pack
open(out, 'wb').write(d[:END])   # not the save area past END
print(f'{out}: dispatcher {len(s)} bytes, core {len(c)} bytes, pack {len(pack)} bytes:',
      ', '.join(f'{a.rsplit("/", 1)[1][:-4]} {len(i)}' for a, i in zip(apps, images)))
EOF
