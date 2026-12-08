# How it boots

The RG35XX (2024) boots from its SD card: the stock boot0, then U-Boot, which loads the stock Linux kernel from an Android-format boot image in partition 4. This project keeps all of that, and changes only `bootcmd` (in U-Boot's environment, partition 3) and the boot image.

## bootcmd

```
run setargs_mmc; sunxi_flash read 45000000 boot 3000000; go 46400000; bootm 45000000
```

1. Read the first 48 MB of partition 4 to `0x45000000`. Without a size, `sunxi_flash read` reads only the stock boot image, not the bare-metal code after it.
2. `go` to the dispatcher at `+0x1400000`.
3. `bootm` the boot image, which by now holds the core in place of the kernel, unless MENU was held.

`install.sh` sets it with `scripts/make_env.py`. U-Boot ignores the whole environment if its CRC is wrong; `make_env.py` writes it.

Keep `bootdelay` at 1 or more if you use the UART: at 0 you cannot stop U-Boot, and the only way back is to rewrite the environment from a PC.

## Partition 4

| Offset | What |
|---|---|
| `0x0000000` | The stock boot image (kernel, ramdisk) |
| `0x1400000` | The dispatcher (`dispatch32.S`, 32-bit) |
| `0x1410000` | The core (`main.c`, 64-bit) |
| `0x1480000` | The app pack: a table of contents, then one image per app |
| `0x3000000` | The save area, to the end (16 MB). `burn.sh` leaves it alone |

## The dispatcher

The dispatcher (`dispatch32.S`) is a few lines of 32-bit ARM assembly run just before `bootm`. It replaces the Linux kernel with the core in RAM, so `bootm` boots the core the same way it would boot the kernel. Holding MENU at power-on skips the replacement, so the stock Linux boots as usual.

## The core

`main.c` starts at `0x40080000` like the kernel would.

- **Screen**: U-Boot allocates the framebuffer from its heap, so its address moves when the environment changes. The core reads it from the device tree U-Boot hands over (`boot_fb0` in the `disp` node).
- **Caches and cores**: it turns on the caches (about 30 times faster) and starts the other three cores through PSCI.
- **Apps**: it checks each app's checksum, lists the good ones in the menu (MENU button), and runs the first. Each app is linked on its own and talks to the core through `core.h`.
