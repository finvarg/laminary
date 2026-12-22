# Laminary Endpoint for Raspberry Pi Zero 2 W

A bare-metal Scream receiver for the Raspberry Pi Zero 2 W and a W5500 Ethernet module. The Pi receives PCM over Ethernet through the W5500 on SPI0 and outputs I²S using DMA.

## Run

Connect the W5500 to SPI0 and connect the Pi's I²S output to the receiving board. The audio image defaults to chip select CE0. Use the build option `-ChipSelect 1` for a module wired to CE1.

Boot the Pi from a microSD card. The default endpoint address is `192.168.1.77/24`. Set the Scream sender to that address and UDP port `4011`. The status page at `http://192.168.1.77/` is available while playback is idle by default.

## Try UPnP playback

Scream is active on boot. To enable UPnP while idle, choose it under **Settings → Playback → Input**. Select **Laminary Endpoint** in a UPnP controller on the same subnet. The media server must serve stereo PCM WAV over HTTP with a numeric IPv4 address. Try a standard PCM WAV file at 44.1 kHz and 16 bits first. The endpoint accepts 16-, 24- and 32-bit stereo PCM. Use a media server that converts compressed files to PCM WAV if needed.

Stop playback to switch back to **Scream**. The input selection resets to Scream on reboot.

## Set the IP address

Open **Settings → Advanced → IP address**, enter the full IPv4 address, and select **Save** while playback is idle. After the write has been verified, the page links to the new address. The subnet mask is /24 and the firmware does not configure a gateway. Only the IP address is saved across reboots.

Use the complete Laminary disk image to enable saving on a microSD card or an eMMC module in the Pi's card slot. The `Copy diagnostics` output identifies storage as `1` (SD) or `2` (eMMC) and shows the state of initialization and saving. It reserves two configuration sectors outside the FAT32 boot partition. Copying only the boot files to an existing partition allows playback at the build's default address. To recover the default after losing track of a saved address, write a fresh disk image to a spare microSD card.

## Build on Windows

Use PowerShell, Node.js for the optional disk-image step, and an Arm GNU bare-metal AArch64 toolchain with `aarch64-none-elf-gcc.exe` and `aarch64-none-elf-objcopy.exe`. Set `LAMINARY_ARM_BIN` to the toolchain's `bin` directory, or install it under `tools/bin`.

Place the Raspberry Pi boot files `bootcode.bin`, `start.elf`, `fixup.dat`, `bcm2710-rpi-zero-2-w.dtb`, and `bcm2710-rpi-zero-2.dtb` in `build/diagnostic`, or point `LAMINARY_PI_BOOT` to their directory. The project keeps both DTB names for the same board. If your firmware distribution supplies only `bcm2710-rpi-zero-2-w.dtb`, copy that file under the second name as well. The Raspberry Pi firmware repository has the upstream boot files.

Run these commands from this directory.

```powershell
.\build-audio.ps1
node .\make-image.js .\build\audio-001-udp .\build\endpoint-zero2w-0.2.1.img
```

The build produces a boot-files ZIP at `build/audio-001-udp.zip`. Write the generated image with a disk imaging tool to enable IP address persistence. The ZIP is useful for updating boot files on a card that already has the reserved configuration area. An audio disk image should be written to a spare microSD card because imaging replaces its existing partition table.
