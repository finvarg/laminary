# Laminary TX

Laminary TX is a dedicated transmitter between an audio server and Laminary RX. The server delivers PCM. TX receives and buffers the samples and sends them over a dedicated link. RX outputs PCM over I²S to an Ian Canada FifoPi Q7II and then to the DAC.

`Server → PS Ethernet → Laminary TX → dedicated PL Ethernet ⇄ Laminary RX → I²S → FifoPi Q7II → DAC`

Decoding, resampling, and DSP run on the server. TX and RX preserve the PCM sample values.

## Transmitter architecture

Candidate boards for the first prototype use the AMD/Xilinx Zynq-7000 and have two physical Ethernet ports:

- **PS Ethernet** receives PCM from the server. The ARM processor handles the input stream, control, and diagnostics, then passes blocks of PCM to a queue in the FPGA.
- **PL Ethernet** serves the direct link to RX. FPGA logic builds the frames and schedules their transmission with a hardware timer. The ARM processor replenishes the queue, and the PL sends frames on schedule.
- **The copper link between TX and RX** is a direct **100BASE-TX full-duplex** connection in the first implementation. It carries audio in one direction and feedback in the other.

The TX buffer decouples irregular arrivals from the server from the regular transmission schedule to RX. It absorbs short pauses in the input stream. Measurements under normal operating load will determine the buffer size.

## Network pacing and audio clocking

TX sends audio frames at **fixed intervals**. RX reports the fill level of its FIFO. Using this feedback, TX gradually adjusts the **number of PCM samples per frame** while keeping the transmission interval fixed. The average delivery rate follows the rate at which RX consumes samples.

In the proposed Q7II setup, the receiver-side audio clock sets the long-term delivery rate. The TX network timer runs in its own clock domain. The RX clock reference and the startup sequence when changing sample rates require separate validation. The existing bare-metal receiver on a Pi Zero 2 W with a W5500 already plays PCM over Scream and serves as a baseline. The Laminary transport with feedback still needs end-to-end hardware validation.

The fixed interval governs when each frame starts. Frame length can vary with the number of samples it carries. **Frame start intervals, the distribution of frame sizes, and FIFO fill level** are separate test measurements.

## First prototype tests

1. **Independent ports.** Verify that PS receives PCM from the server while PL maintains a direct 100 Mb/s full-duplex link to RX.
2. **Transmission schedule.** Measure frame intervals with both regular and irregular PCM delivery to PS. Check how ARM activity and memory traffic affect those intervals.
3. **Feedback stability.** Test startup, sustained playback, pause, sample-rate changes, and recovery after a link interruption. Use PCM at 44.1, 48, and 192 kHz, including 192 kHz with 32-bit samples.
4. **Standalone boot and power.** Start with microSD and evaluate onboard flash where available. Compare power consumption at startup, idle, and during playback. A native **12 V input** is preferred because it allows the existing linear power supply to be used.

## Optical link and PCIe

An **optical link** is the next direct-link option. A board with SFP supports comparison of copper and optical output on the same TX while keeping the PCM input on PS Ethernet. An end-to-end test requires an RX with optical input and compatible link implementations on both ends. This setup allows fiber to be evaluated without a separate media converter next to the DAC.

**PCIe** is an alternative input for TX. With the transmitter installed in the server, the server could deliver PCM over PCIe while the FPGA continues to schedule frames on the dedicated output. This is a separate experiment after the standalone Ethernet version is running.

## Prototype board shortlist

| Board | Why it is on the shortlist | What to verify |
| --- | --- | --- |
| **TZT RK-ZYNQ7020-F V1.1** | Separate PS and PL RJ45 ports, native **12 V input**, and 8 GB eMMC. A detailed review covers the power tree, clocks, both PHYs, and boot options. Preferred for the copper prototype if available at a reasonable price. | Availability of the exact revision and an example for bringing up PL Ethernet. [Schematic review](https://habr.com/ru/companies/beget/articles/1050026/) |
| **Puzhi PZ7010-StarLite / PZ7020-KFB** | Both models have separate PS and PL Ethernet ports. StarLite is the compact budget option. Puzhi explicitly lists a PL Ethernet example for the KFB. | Match the schematic and examples to the exact model. The KFB example still needs to be checked for compatibility with StarLite. The KFB is specified for **5 V / 2 A**. [StarLite](https://www.en.puzhi.com/Product/AMD-FPGA-Development-Board/Zynq-7000-SoC/PZ7010-StarLite.html) · [KFB](https://www.en.puzhi.com/Product/AMD-FPGA-Development-Board/Zynq-7000-SoC/PZ7020-KFB) |
| **Bo Chen Jing Xin ZYNQ MINI RevB** | Compact board with two RJ45 ports on PS and PL. Available with a **7010** or **7020**. The 7010 is a budget candidate if a schematic and verified Vivado constraints are available for the revision being sold. | Requires **5 V over USB-C**. Check the PL PHY pinout against the schematic. A documentation bundle for an earlier RevB had discrepancies in its XDC files. [Manufacturer page](https://bochenjingxin.com/enterprise/products/5529c6c5-cd42-493d-ab23-142c999610c9) |
| **Bo Chen Jing Xin ZYNQ DEV** | A larger board from the same manufacturer, based on the 7020. It has two RJ45 ports split between PS and PL and a native **9–12 V input**. The manufacturer lists schematics, Vivado constraints, and examples. | Ordering availability and how the dedicated USB-C `DC-IN` accepts 12 V. [Manufacturer page](https://bochenjingxin.com/enterprise/products/1d5290b9-4e46-49d2-918f-4fb565b5a9f5) |
| **ALINX AX7015B V2.0** | The most versatile TX development platform on this list. It combines an **XC7Z015**, two RJ45 ports split between **PS and PL**, two **SFP** slots wired to GTP transceivers, **PCIe ×2**, external **12 V** power, and 8 GB eMMC. It covers copper, optical, and PCIe experiments on one board. | Costs considerably more than a copper-only setup. Verify the exact revision, kit contents, and availability of an example for the intended optical mode. One retailer's Ethernet port count differs from the ALINX manual. [User manual](https://docs.alinx.com/wiki/AMD-Dev-Board/Zynq-7000/AX7015B/AX7015B-User-Manual.html) · [Vivado/Vitis resources](https://github.com/alinxalinx/AX7015B_2023.1) |

A **Zynq-7010** is expected to be sufficient for the first copper TX. Synthesis with the chosen MAC, FIFO, and debug instrumentation will show how much headroom remains. The **7020** provides more logic and memory. The **7015** on the AX7015B is particularly useful for its GTP transceivers, which support optical links and PCIe. The board choice depends on whether the immediate goal is a copper prototype or a single platform to test all three paths.
