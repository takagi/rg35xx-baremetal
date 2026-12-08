# How it boots

The RG35XX (2024) boots from its SD card in three stages: boot0, U-Boot, then the Linux kernel. U-Boot boots the kernel by running its `bootcmd` (in U-Boot's environment, partition 3), which reads an Android-format boot image from partition 4 into RAM and starts the kernel in it. Running bare-metal code instead takes two changes: `bootcmd` and the boot image.

## bootcmd

```
run setargs_mmc; sunxi_flash read 45000000 boot 3000000; go 46400000; bootm 45000000
```

1. Read the first 48 MB of partition 4 to `0x45000000`. Without a size, `sunxi_flash read` reads only the stock boot image, not the bare-metal code after it.
2. `go` to the dispatcher at `+0x1400000`.
3. `bootm` the boot image. It starts the core, or the stock Linux if MENU was held.

`install.sh` writes this `bootcmd` with `scripts/make_env.py`, which also updates the environment's CRC: U-Boot ignores the whole environment if the CRC is wrong.

Keep `bootdelay` at 1 or more if you use the UART: at 0 you cannot stop U-Boot, and the only way back is to rewrite the environment from a PC.

## Partition 4

| Offset | What |
|---|---|
| `0x0000000` | The stock boot image (kernel, ramdisk) |
| `0x1400000` | The dispatcher (`dispatch32.S`, 32-bit) |
| `0x1410000` | The core (`main.c`, 64-bit) |
| `0x1480000` | The app pack: a table of contents, then one image per app |
| `0x3000000` | The save area, to the end (16 MB). Installing leaves it alone |

## The dispatcher

The dispatcher (`dispatch32.S`) is a few lines of 32-bit ARM assembly run just before `bootm`. It replaces the Linux kernel with the core in RAM, so `bootm` boots the core the same way it would boot the kernel. Holding MENU at power-on skips the replacement, so the stock Linux boots as usual.

## The core

The core (`main.c`) is the 64-bit program that runs the apps. It starts at `0x40080000`, where the kernel would.

- **Screen**: the core reads the framebuffer's address from the device tree U-Boot hands over (`boot_fb0` in the `disp` node). The address is not fixed: U-Boot allocates the framebuffer from its heap, so it moves when the environment changes.
- **Caches and cores**: it turns on the caches, which makes the code about 30 times faster, and starts the other three cores through PSCI.
- **Apps**: it checks each app's checksum, lists the good ones in the menu (MENU button), and runs the first. Each app is linked on its own and talks to the core through `core.h`.
