# Laminary RX

KiCad 10 board layout for the FPGA receiver designed to connect to Ian Canada's FifoPi. Open `Laminary-RX-RevA.kicad_pro` in KiCad. The local footprint library and project-specific 3D models are included. Standard 3D models are loaded from KiCad's installed model libraries.

JP1 selects the PHY supply. Pins 1–2 select the board's 3.3 V rail. Pins 2–3 select regulated external 3.3 V on J5. Change the jumper with both supplies off. External-supply startup and back-powering through signal pins still require bench verification.

J1 replaces the Raspberry Pi 3B+ header. Viewed from the component side
with the RJ45 at right, the even row is nearest the board edge. The mounting
holes have pour, track and via keepouts on all four copper layers. Use
M2.5 brass standoffs no more than 5 mm across flats. With power off, use a
multimeter on the assembled stack to verify that the FifoPi input-side and
isolated output-side grounds have no DC continuity. See
[FABRICATION.md](FABRICATION.md) for the exposed-pad via process.

The KiCad schematic and PCB share the same component and pin assignments.
The connectivity checks are recorded in `ERC.txt` and `DRC.txt`.

The PHY has 10 nF local bypass capacitors on both analog supply pins and on
VDDIO. The RJ45 PHY-side center taps share VDDA and have a nearby 22 nF
bypass. Its cable-side Bob Smith network and high-voltage capacitor are
inside the HR911105A. CHASSIS is coupled to Endpoint GND through R21 (1 MΩ)
in parallel with C35 (1 nF, 2 kV). Check the assembly and ESD behavior on
the bench.

U5 uses the TI TLV75533PDYDR in the DYD0005A package on F.Cu.
The grounded exposed pad connects to the ground planes and local B.Cu
copper through four 0.30 mm drilled vias directly in the exposed pad.
Use filled and copper-capped vias.

Four 1.0 mm probe pads on B.Cu provide CDONE (TP1, U1.7), FPGA UART TX
(TP2, U1.9), FPGA UART RX (TP3, U1.10) and GND (TP4). TX and RX are named
from the FPGA perspective and require UART support in the FPGA image.
The 3D view uses a generic SOT-23-5 body model.

See the [TI land pattern](https://www.ti.com/lit/ds/symlink/tlv755p.pdf).

## Rev A clocking

X1 (50 MHz) is the only local oscillator. It provides the continuous RMII
reference for LAN8720A and FPGA U1. The FPGA uses X1 to generate silent I²S
at the requested sample rate during startup. The former 24.576 MHz oscillator
X2 and its routing have been removed. J6 (MCLK IN) connects to U1 pin 44
through T1 and U6. J6, T1, U6 and the associated passives are on the bottom
side. The primary area excludes copper pours on all four layers and has a
DRC rule for unrelated traces. The J6 shell goes to the T1 primary return.
The T1 center tap and receiver use Endpoint ground. This layout is pending
stack clearance, footprint, timing and bench validation.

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

### Isolated MCLK input

| Stage | PCB connection |
|---|---|
| Coax | FifoPi isolated-side MCLK U.FL → 50 Ω coax → Endpoint U.FL on B.Cu, opposite the main components, for the inverted StationPi Pro mounting. Verify mating clearance and cable exit in the assembled stack. The shell and primary return share a dedicated FifoPi-side net. |
| Barrier | C23 (10 nF) DC-blocks the coax center conductor into T1 pin 4. T1 pin 6 returns to the J6 shell. Pin 5 is open. |
| Secondary | R23, R24 and R25 form a balanced 12.4 Ω / 24.9 Ω / 12.4 Ω divider across T1 pins 3 and 1. C24 and C25 (10 nF) AC-couple its taps to the receiver inputs. Center tap pin 2 connects to Endpoint GND. |
| Receiver | U6 V+ and VDD use Endpoint 3.3 V with 100 nF local bypassing on each. FILTA, FILTB and SD1 are low. SD2 is high and OUT2 is open. OUT1 drives U1 pin 44 (GBIN) through R26 (33 Ω). |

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

Release the PCB and assembly BOM after validating the input network,
ground boundary, W38 land pattern, mating clearance and FPGA timing.

The balanced divider gives approximately 49.3–49.5 Ω in the resistive
model with the datasheet 1.5–2.5 kΩ receiver input resistance. A first-order
98.304 MHz sweep with a 3.3 Vpp Thevenin source, 0–75 Ω source resistance
and 0.76 dB transformer loss gives about 0.60–1.51 Vpp at the receiver.
The divider bounds the amplitude without relying on a nominal 50 Ω source
resistance. This calculation omits connector and transformer reflections,
harmonics and actual driver behavior.

A separate ngspice small-signal check models the differential path with the
three 10 nF coupling capacitors, 1.5 kΩ in parallel with 0.5 pF at the receiver,
and 0.76 dB matched loss represented by a series equivalent resistance.
With a 3.3 Vpp source, sweeping 22.5792–98.304 MHz gave 0.606–1.383 Vpp as
source resistance varied from 75 Ω to approximately zero. This model checks
input headroom and the divider. It omits the coax transmission line,
interwinding capacitance and frequency-dependent transformer behavior.

The ADN4654 alternative uses transformer-based digital isolation with LVDS
input and output. It requires power on both sides and an LVDS interface to
the single-ended coax source. The passive T1-1T+ barrier keeps powered
circuitry on the Endpoint side of the return path.

- [Ian Canada Q7 III product page and Q7 II/III manuals](https://iancanada.ca/products/1d-fifopi-q7-flagship-i2s-dsd-dop-fifo-with-isolator-re-clocker-and-low-phase-noise-xos)
- [Mini-Circuits T1-1T+ datasheet](https://www.minicircuits.com/pdfs/T1-1T%2B.pdf)
- [Analog Devices LTC6957 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/6957fb.pdf)
- [Lattice iCE40UP global clock input pins](https://www.latticesemi.com/support/answerdatabase/5/9/5/5951)
- [Microchip LAN8720A datasheet, REF_CLK In Mode](https://ww1.microchip.com/downloads/en/devicedoc/00002165b.pdf)
- [Microchip LAN8720A schematic checklist](https://ww1.microchip.com/downloads/aemDocuments/documents/OTH/ProductDocuments/SupportingCollateral/LAN8720AQFNRevDSchematicChecklist.pdf)
- [Analog Devices ADN4654 datasheet](https://www.analog.com/media/en/technical-documentation/data-sheets/ADN4654-4655-4656.pdf)
