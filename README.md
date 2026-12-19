# rg35xx-baremetal

Bare-metal programs for the Anbernic RG35XX (2024), a handheld with an Allwinner H700 (four Cortex-A53 cores) and a 640×480 screen. There is no Linux underneath: the stock U-Boot starts the code, which then drives the hardware directly.

<p align="center"><img src="docs/images/device.jpg" width="360" alt="The RG35XX (2024) showing a path-traced Cornell box with a mirror ball and a glass ball"></p>

## What runs

- **Fluid**: Stable Fluids smoke on four cores, about 59 fps.
- **Path tracer**: a Cornell box with glass, a diamond with dispersion, and photon mapping.
- **Life**, **pipes**, and a **3D viewer** (the Utah teapot).
- A **menu** (MENU button) to switch apps, with a volume bar and the battery level.

## Gallery

| | | |
|---|---|---|
| ![Fluid](docs/images/fluid.png) | ![Cornell box](docs/images/cornell.png) | ![Glass Cornell box](docs/images/glass.png) |
| Fluid | Cornell box | Glass Cornell box |
| ![Jensen's box](docs/images/jensen.png) | ![Diamond](docs/images/diamond.png) | ![Teapot](docs/images/teapot.png) |
| Jensen's box | Diamond | Teapot |
| ![Pipes](docs/images/pipes.png) | | |
| Pipes | | |

## How it boots

1. The stock U-Boot runs its `bootcmd`, which reads the boot partition into RAM.
2. A small 32-bit dispatcher (`dispatch32.S`) checks the MENU button. If MENU is held, the stock Linux boots as usual.
3. Otherwise, it copies the core over the stock kernel, and U-Boot's `bootm` starts it.
4. The core (`main.c`) finds the framebuffer, turns on the caches and the other three cores, and runs the apps from the app pack that follows it in the image.

See [docs/boot.md](docs/boot.md) for the details.

## Build

You need an AArch64 cross GCC (`aarch64-linux-gnu-gcc`), 32-bit ARM binutils (`arm-none-eabi-as`, `arm-none-eabi-objcopy`) and Python 3. On Arch: `aarch64-linux-gnu-gcc arm-none-eabi-binutils`. On Debian or Ubuntu: `gcc-aarch64-linux-gnu binutils-arm-none-eabi`.

The build uses the boot partition from your own card (the stock kernel stays in the image so that MENU can still boot Linux). Take it from a card that still has the stock firmware: the build checks that the space it writes to is empty.

```sh
sudo dd if=/dev/sdX4 of=boot_partition.img   # the card's 4th partition, 64 MB
./build.sh out.img                           # builds out.img from boot_partition.img
```

## Install

> **Back up your card first.** A mistake here can stop the device from booting until you restore the card.

```sh
sudo ./install.sh out.img /dev/sdX           # sets bootcmd (partition 3), writes the image (partition 4)
```

It backs up the U-Boot environment to `env_backup.img` the first time.

To update the programs later, run it again; it leaves `bootcmd` alone once it is set.

## License

MIT. See [LICENSE](LICENSE).
