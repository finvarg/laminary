# Laminary

Laminary is a digital network audio transport project. The transmitter, the dedicated link, and the receiver next to the DAC are designed as a single system.

## Concept

An analog signal is a continuous physical process. Digital playback involves discrete operations such as packet transmission, memory access, computation, and buffering. These operations produce electrical activity that varies over time and can affect sensitive parts of an audio system.

**Laminarity is the guiding design principle behind Laminary.** The aim is to make each process predictable, minimize bursts of activity, and reduce interference between processes. As in laminar flow, receiving data, sending packets, and delivering audio samples under a local clock can proceed in parallel, each at its own pace.

## A controlled signal path

A good CD player can sometimes sound more convincing than an expensive streamer on a home network. One possible explanation is the short, predictable data path inside the player before digital-to-analog conversion. On a home network, the streamer shares infrastructure with other devices.

Specialized switches, network reclockers, optical links, and wireless bridges act on individual parts of the network path. Each intervention changes how the system operates and can affect the sound in its own way. An optical link breaks the conductive path between devices, while a media converter on the receiving side adds active circuitry that can itself be a source of interference. In Laminary, the transmitter, dedicated link, and receiver are designed together so their interactions can be addressed at the system level.

<p align="center">
  <img src="docs/images/laminary-signal-flow.png" width="66%" alt="Laminary signal path: PCM source → Laminary TX ⇄ dedicated Ethernet ⇄ Laminary RX → I²S → FifoPi → DAC">
</p>

TX and RX connect directly, without a switch or unrelated traffic on the link. The design coordinates buffering, packet timing, and the electrical characteristics of the link across both ends.

## Target hardware

**Laminary TX** is a separate device with two Ethernet ports. It receives and buffers PCM on the port facing the source. FPGA logic schedules frames on the second port, which is dedicated to the receiver.

**Laminary RX** is a custom FPGA board designed for Ian Canada's [**FifoPi**](https://github.com/iancanada/DocumentDownload). An Ethernet PHY feeds the FPGA directly. A FIFO bridges the network and audio clock domains, and the FPGA outputs samples over I²S.

![3D render of the Laminary RX board](docs/images/Laminary-RX-RevA-3D.png)

## Network sources

**Laminary RX can also connect directly to a conventional network audio source.** Laminary Endpoint runs on Raspberry Pi Zero 2 W with a W5500 and has an experimental Raspberry Pi 3 Model B+ build for its onboard Ethernet port. Scream is the default input. UPnP/DLNA renderer mode is available in Settings → Playback → Input and accepts stereo PCM WAV over HTTP. Diretta takes a similar approach to pacing network audio and serves as a reference for Laminary.

For Laminary TX, the initial plan is to use existing servers and players that can stream PCM over the network. **Laminary Server** is planned for a later stage.

## Endpoint software license

The Laminary Endpoint software in [endpoint](endpoint/) is distributed under [GPL-3.0-only](endpoint/LICENSE). The Raspberry Pi 3 Model B+ build links to Circle, which retains its own GPL notices. Raspberry Pi boot firmware distributed with the images is covered by its [separate license](endpoint/LICENCE.broadcom).
