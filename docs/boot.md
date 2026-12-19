# How it boots

The RG35XX (2024) boots from its SD card in three stages: boot0, U-Boot, then the Linux kernel. U-Boot boots the kernel by running its `bootcmd` (in U-Boot's environment, partition 3), which reads an Android-format boot image from partition 4 into RAM and starts the kernel in it. Running bare-metal code instead takes two changes: `bootcmd` and the boot image.

## bootcmd

The stock `bootcmd` reads the boot image from partition 4 into RAM (`sunxi_flash read 45000000 boot`) and boots the kernel in it (`bootm 45000000`).

This project's `bootcmd` reads more of partition 4 and runs the dispatcher before `bootm`:

```
run setargs_mmc; sunxi_flash read 45000000 boot 3000000; go 46400000; bootm 45000000
```

1. Read the first 48 MB of partition 4 to `0x45000000`. Without a size, `sunxi_flash read` reads only the stock boot image, not the bare-metal code after it.
2. `go` to the dispatcher at `+0x1400000`.
3. `bootm` the boot image. It starts the core, or the stock Linux if MENU was held.

`install.sh` rewrites `bootcmd` in partition 3 with `scripts/make_env.py`.

## Partition 4

| Offset | What |
|---|---|
| `0x0000000` | The stock boot image (kernel, ramdisk) |
| `0x1400000` | The dispatcher (`dispatch32.S`, 32-bit) |
| `0x1410000` | The core (`main.c`, 64-bit) |
| `0x1480000` | The app pack: a table of contents, then one image per app |
| `0x3000000` | The save area, to the end (16 MB). Installing leaves it alone |

## The dispatcher

The dispatcher (`dispatch32.S`) is a few lines of 32-bit ARM assembly run just before `bootm`. It replaces the Linux kernel at `0x45000800` with the core in RAM, so `bootm` boots the core the same way it would boot the kernel. Holding MENU at power-on skips the replacement, so the stock Linux boots as usual.

## The core

The core (`main.c`) is the 64-bit program that runs the apps. It starts at `0x40080000`, where the kernel would. U-Boot has already set up the memory, the clocks and the screen, so the core draws straight to the framebuffer U-Boot left. The apps follow the core in partition 4, already in RAM, and the first one starts right away; the MENU button switches between them.
