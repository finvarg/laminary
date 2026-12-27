#!/usr/bin/env bash
# Standalone ARM64 firmware; no Circle or OS library. Run from any directory.
set -euo pipefail
boot=$(realpath "${1:?Usage: ./build.sh <directory containing bootcode.bin start.elf fixup.dat bcm2710-rpi-3-b-plus.dtb>}")
cd "$(dirname "$0")"
cc=${CC:-aarch64-linux-gnu-gcc}
objcopy=${OBJCOPY:-aarch64-linux-gnu-objcopy}
nm=${NM:-aarch64-linux-gnu-nm}
mkdir -p build/boot
files=(bootcode.bin start.elf fixup.dat bcm2710-rpi-3-b-plus.dtb)
for f in "${files[@]}"; do test -s "$boot/$f"; done
id=$( { sha256sum build.sh config.txt *.S *.c *.h native_web.html make-image.js shared/platform/* shared/src/*; for f in "${files[@]}"; do sha256sum "$boot/$f" | sed "s@  $boot/@  boot/@"; done; "$cc" -dumpmachine; "$cc" -dumpfullversion -dumpversion; } | sha256sum | cut -c1-12 )
node -e 'const fs=require("fs"), b=fs.readFileSync("native_web.html");fs.writeFileSync("build/web_page_native.h","static const unsigned char web_page_native[]={"+Array.from(b).join(",")+"};\nstatic const unsigned web_page_native_len=sizeof web_page_native;\n");'
echo "0.2.1 Pi 3B+ native build $id"
"$cc" -mcpu=cortex-a53 -ffreestanding -fno-stack-protector -fno-pie -nostdlib -static -no-pie -Wl,--build-id=none -O2 -mgeneral-regs-only -mstrict-align -Wall -Wextra -Werror -Wno-misleading-indentation -DENDPOINT_PI3_NATIVE "-DBUILD_ID=\"$id\"" -Ishared/src -Ishared/platform -Ibuild -T shared/platform/link.ld start.S audio.c usb.c lan.c pi3_power.c network.c native_tcp.c native_socket.c native_upnp.c native_web.c boottrace.c shared/platform/sd_card.c shared/platform/audio_hw.c shared/src/pcm.c -o build/native.elf
undefined=$("$nm" -u build/native.elf)
test -z "$undefined"
"$objcopy" -O binary --gap-fill 0 --pad-to 0x90000 build/native.elf build/boot/kernel8.img
for f in "${files[@]}"; do cp "$boot/$f" build/boot/; done
cp config.txt build/boot/config.txt
node -e 'const fs=require("fs"), b=Buffer.alloc(512,32); b.write("LAMINARY_BOOT_TRACE_V1\r\nNOT RUN: 0.2.1\r\n"); fs.writeFileSync("build/boot/TRACE.TXT",b);' 
node make-image.js build/boot build/Laminary-Endpoint-Pi3BPlus-0.2.1.img
printf '%s\n' "$id" > build/build-id
