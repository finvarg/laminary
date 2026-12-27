# Laminary RX

KiCad 10 board layout for the FPGA receiver designed to connect to Ian Canada's FifoPi. Open `Laminary-RX-RevA.kicad_pro` in KiCad. The local footprint library and project-specific 3D models are included. Standard 3D models are loaded from KiCad's installed model libraries.

JP1 selects the PHY supply. Pins 1–2 select the board's 3.3 V rail. Pins 2–3 select regulated external 3.3 V on J5. Change the jumper with both supplies off. External-supply startup and back-powering through signal pins still require bench verification.

## Rev A clocking

X1 (50 MHz) is the only local oscillator. It provides the continuous RMII
reference for LAN8720A and FPGA U1. The FPGA uses X1 to generate silent I²S
at the requested sample rate during startup. The former 24.576 MHz oscillator
X2 and its routing have been removed. U1 pin 20 is reserved for isolated audio
MCLK and is currently open. This layout is an intermediate revision.

With valid FifoPi MCLK, the FPGA derives I²S BCLK and LRCLK using integer
division for the configured sample rate and slot width. For example, at
192 kHz with two 32-bit slots and 98.304 MHz MCLK, BCLK is 12.288 MHz
(divide by eight) and LRCLK is 192 kHz (divide by 512). Qualify the expected
MCLK family and rate from the 50 MHz domain. On start, rate change or clock
loss, mute, reinitialize the I²S serializer and restart on a frame boundary.
Verify that clock loss cannot stall the return to startup I²S. Cross PCM and
control between the RMII and audio domains with explicit CDC. MCLK selection
and clock-loss recovery are FPGA requirements pending implementation and timing
closure. The Ethernet reference runs continuously throughout.

### Isolated MCLK input under evaluation

| Stage | Candidate connection |
|---|---|
| Coax | FifoPi isolated-side MCLK U.FL → 50 Ω coax → Endpoint U.FL on B.Cu, opposite the main components, for the inverted StationPi Pro mounting. Verify mating clearance and cable exit in the assembled stack. The shell and primary return share a dedicated FifoPi-side net. |
| Barrier | Series DC block on the coax center conductor → T1-1T+ pin 4. Start with 10 nF and check its RF impedance near 100 MHz. Pin 6 returns to the U.FL shell. Pin 5 is unused. Keep the primary and connector shell clear of Endpoint copper on all layers and away from grounded hardware. |
| Secondary | Start with 49.9 Ω across pins 3 and 1. Tie center tap pin 2 to Endpoint GND. AC-couple pins 3 and 1 to IN+ and IN− with 10 nF each so the LTC6957-3 can establish its input bias. Determine final coupling and termination values from the loaded waveform. |
| Receiver | Power V+ and VDD from Endpoint 3.3 V with local bypassing. Tie GND and GNDOUT to Endpoint ground. Start with FILTA/FILTB low for maximum bandwidth, SD1 low and SD2 high, and leave OUT2 open. Drive U1 pin 20 (GBIN) from OUT1 using a short CMOS trace and source damping selected on the bench. |

The Q7 III is offered in 90/98 MHz variants and specifies outputs optimized
for 50 Ω. That description alone leaves the loaded swing and drive current
unspecified. A 3.3 V ideal source with 50 Ω series impedance would deliver
about 1.65 Vpp into 50 Ω at midband. Treat this as a sizing example. The
T1-1T+ is a 1:1, 50 Ω transformer specified over 0.08–200 MHz. Near 100 MHz
its typical insertion loss is about 0.76 dB and typical return loss about
8.8 dB. The 295 MHz third harmonic of 98.304 MHz lies outside the specified
passband. Verify amplitude, slew and ringing at the receiver input. The
LTC6957-3 specifies 0.2–2.0 Vpp differential input through 300 MHz, with
3.15–3.45 V supplies. Check that peaks and duty cycle stay within limits over
startup, clock switching and steady operation. The transformer provides a
functional DC barrier. Interwinding capacitance and PCB coupling still carry
common-mode RF, and the datasheet gives no safety isolation rating.

Route I²S and power to the FifoPi input side. The Endpoint AUX return header
and traces have been removed. The FifoPi manuals list J11 as a second MCLK
U.FL output on the underside. Use it as the candidate feed for Endpoint when
J6 feeds HdmiPi Pro. The underside MCLK connector is populated on the photographed
Q7 II. Verify access in the assembled stack and independent buffering before
using both outputs with their normal loads.
The FifoPi 40-pin header tables provide no MCLK pin. Check the complete assembly
for parallel ground paths through hardware, power, DAC, external Ethernet
supply and test equipment.

### Bench checks before the first batch

1. On Q7 II and Q7 III, identify the MCLK outlet and ground domain. With the
   15–20 cm coax, characterize loaded swing and duty cycle, including power-up,
   rate changes and missing clock. Measure the effect of this load on the
   normal DAC clock path. Use isolated or differential probing to preserve
   the ground boundary.
2. Measure the secondary and receiver at each fitted clock frequency, including
   90.3168 and 98.304 MHz on the 90/98 MHz hardware. Check input headroom, edge
   slew, overshoot, duty cycle and added timing noise. Verify DC isolation
   with all normal system cables fitted and power off.
3. On the iCE40UP5K + LAN8720A setup, constrain X1 at 50 MHz and MCLK at
   98.304 MHz and check post-route timing. Verify continuous Ethernet traffic
   during cold start, MCLK removal/reconnection and changes between 44.1 kHz
   and 48 kHz families. Scope BCLK, LRCLK and data for short pulses and lost
   frames during handover. Verify FifoPi lock and clean restart after a loss
   of MCLK.

The U.FL, transformer, receiver and their passives are candidates for the
bench circuit. Release the PCB and assembly BOM for fabrication only after
the input network, ground boundary and FPGA timing are validated.

- [Ian Canada Q7 III product page and Q7 II/III manuals](https://iancanada.ca/products/1d-fifopi-q7-flagship-i2s-dsd-dop-fifo-with-isolator-re-clocker-and-low-phase-noise-xos)
- [Mini-Circuits T1-1T+ datasheet](https://www.minicircuits.com/pdfs/T1-1T%2B.pdf)
- [Analog Devices LTC6957 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/6957fb.pdf)
- [Lattice iCE40UP global clock input pins](https://www.latticesemi.com/support/answerdatabase/5/9/5/5951)
- [Microchip LAN8720A datasheet, REF_CLK In Mode](https://ww1.microchip.com/downloads/en/devicedoc/00002165b.pdf)
