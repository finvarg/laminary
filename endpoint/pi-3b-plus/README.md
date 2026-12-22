# Laminary Endpoint for Raspberry Pi 3 Model B+

This target uses the onboard USB Ethernet controller through Circle. It uses the same Scream receiver, UPnP transport, PCM queue, and I²S/DMA code as the Zero 2 W target. Circle runs networking on core 0, I²S on core 1, and the web interface on core 2.

Flash the Pi 3B+ image to a microSD card and connect the onboard Ethernet jack. The default address is 192.168.1.77/24, with Scream UDP on port 4011. Enable UPnP while idle under Settings → Playback → Input. If testing both targets on the same subnet, give them different IP addresses.

The Windows build script takes paths to a Circle source tree, Pi 3B+ boot files and an Arm GNU AArch64 toolchain. It builds Circle with multicore enabled and generates the disk image under build.
