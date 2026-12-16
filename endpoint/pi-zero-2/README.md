# Laminary Endpoint for Raspberry Pi Zero 2 W

A bare-metal Scream receiver for the Raspberry Pi Zero 2 W and a W5500 Ethernet module. The Pi receives PCM over Ethernet through the W5500 on SPI0 and outputs I²S using DMA. The current source version is 0.1.20.

## Run

Connect the W5500 to SPI0 and connect the Pi's I²S output to the receiving board. The audio image defaults to chip select CE0. Use the build option `-ChipSelect 1` for a module wired to CE1.

Boot the Pi from a microSD card. The default endpoint address is `192.168.1.77/24`. Set the Scream sender to that address and UDP port `4011`. The status page at `http://192.168.1.77/` is available while playback is idle by default.

## Build on Windows

Use PowerShell, Node.js for the optional disk-image step, and an Arm GNU bare-metal AArch64 toolchain with `aarch64-none-elf-gcc.exe` and `aarch64-none-elf-objcopy.exe`. Set `LAMINARY_ARM_BIN` to the toolchain's `bin` directory, or install it under `tools/bin`.

Place the Raspberry Pi boot files `bootcode.bin`, `start.elf`, `fixup.dat`, `bcm2710-rpi-zero-2-w.dtb`, and `bcm2710-rpi-zero-2.dtb` in `build/diagnostic`, or point `LAMINARY_PI_BOOT` to their directory. The project keeps both DTB names for the same board. If your firmware distribution supplies only `bcm2710-rpi-zero-2-w.dtb`, copy that file under the second name as well. The Raspberry Pi firmware repository has the upstream boot files.

Run these commands from this directory.

```powershell
.\build-audio.ps1
node .\make-image.js .\build\audio-001-udp .\build\endpoint.img
```

The build produces a boot-files ZIP at `build/audio-001-udp.zip`. Use the generated image with a disk imaging tool, or extract the ZIP onto a FAT32 microSD partition.
