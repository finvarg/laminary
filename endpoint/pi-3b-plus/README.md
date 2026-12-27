# Laminary Endpoint 0.2.1 — Raspberry Pi 3 Model B+

**Experimental branch:** dev21 native implementation; not yet a replacement for the stable release. Hardware and interoperability validation is ongoing.

Native ARM64 bare-metal endpoint for **Raspberry Pi 3 Model B+** with its onboard LAN7800 Ethernet controller. No Linux, Circle, W5500 emulation or external USB device enumeration. The default input is Scream UDP. The full UPnP renderer from Laminary Endpoint for Zero 2 W has been ported to the native TCP/UDP implementation.

## Installation and use

Extract `Laminary-Endpoint-Pi3BPlus-0.2.1.zip` and write the enclosed `.img` to a microSD card using an image writer. Use wired Ethernet. The default IPv4 address is `192.168.1.77/24`, Scream UDP port `4011`. Open `http://192.168.1.77/` in a browser while playback is idle. Switch between Scream and UPnP in Settings → Playback → Input. Configuration changes apply when idle and reset on reboot. Web access during playback is disabled by default; the status page reconnects after playback stops.

UPnP supports stereo PCM WAV over HTTP, playback, pause/resume, seeking when the media server supports HTTP byte ranges, HTTP redirects, GENA subscriptions and notifications, transport and position queries, and same-rate gapless playback when the controller supplies the next URI in advance. No FLAC/DSD decoder, volume processing, TLS, DNS, HTTP chunked transfer, Scream TCP or routing outside the local /24. Music servers must provide compatible PCM. Keep the unencrypted control interface on a trusted LAN.

## Architecture

Core 0 owns the native DWC2 USB host, onboard Ethernet and network transports. Core 1 owns audio output over I²S/DMA. Core 2 services browser/status jobs; core 3 is parked. Native USB access is required because the onboard Ethernet is USB-connected. The firmware does not enumerate external USB devices. The board-specific boot-time power policy requests unused peripheral domains off and audits their status; diagnostic state 3 means unknown, not proof of power removal. Physical power gating, clock-domain shutdown and external VBUS isolation are not asserted. The PCM queue remains 16,384 stereo frames; the media TCP windows are 8 and 4 KiB. No additional cache modes or buffer capacities were introduced in the final performance fixes.

## Build

Requires Bash, GNU AArch64 GCC/binutils and Node.js. The release was built using GCC 14.2.0. Supply `bootcode.bin`, `start.elf`, `fixup.dat` and `bcm2710-rpi-3-b-plus.dtb` from the accompanying release image's FAT boot partition. To extract those files without mounting the image, the included Python 3 helper can read the Laminary image:

```sh
python3 extract-boot.py /path/to/Laminary-Endpoint-Pi3BPlus-0.2.1.img boot-files
bash build.sh boot-files
```

Output: `build/Laminary-Endpoint-Pi3BPlus-0.2.1.img`, `build/boot/kernel8.img`, and `build/build-id`. The boot firmware is not bundled separately in the source archive; its license is included. `CC`, `OBJCOPY`, and `NM` can override the default `aarch64-linux-gnu-*` executables.

## Validation

The release is the dev21 implementation with final version branding. Hardware diagnostics on a Pi 3B+ recorded zero underruns, overruns, late refills and errors during approximately 85 seconds of Scream at 192 kHz/32-bit and 146 seconds of UPnP at 192 kHz/24-bit. Seeking was exercised on the preceding dev20 implementation. Gapless/NextURI, GENA and Range/206 passed packet-driven host integration tests, but a natural gapless transition on the physical Pi 3B+ has not yet been confirmed. These tests are functional checks, not a guarantee of interoperability with every controller or server.

Host tests (run from this directory after building the page header with `build.sh`):

```sh
F='-O2 -Wall -Wextra -Werror -Wno-misleading-indentation -DENDPOINT_PI3_NATIVE -I. -Ishared/src'
cc $F tests/test_bulk.c shared/src/pcm.c -o /tmp/laminary-test-bulk
/tmp/laminary-test-bulk
cc $F tests/test_socket.c native_socket.c -o /tmp/laminary-test-socket
/tmp/laminary-test-socket
cc $F -DNATIVE_HOST_TEST tests/test_upnp.c native_upnp.c native_socket.c shared/src/pcm.c -o /tmp/laminary-test-upnp
for t in normal seek approximate highres highres24; do /tmp/laminary-test-upnp "$t"; done
cc $F -DNATIVE_HOST_TEST -Ibuild tests/test_tcp.c native_tcp.c native_web.c -o /tmp/laminary-test-tcp
/tmp/laminary-test-tcp
```

## License

Laminary Endpoint software: GPL-3.0-only (see `LICENSE`). Raspberry Pi boot firmware distributed in the image: see `LICENCE.broadcom`.
