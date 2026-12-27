# Rev A — hardware review

## First-batch design review candidate

This iteration is ready for design review. The review baseline is the
StationPi Pro stack with JP1 in INT. The deliverables are the KiCad
schematic and PCB, the project symbol and footprint libraries,
`BOM-review.csv`, `FPGA-pinout.csv`, and the ERC and DRC reports. The BOM
matches all 85 numbered PCB components that require parts and lists the JP1
shunt separately. TP1–TP4 are exposed copper probe pads.
The PCB passes DRC with refilled zones and schematic parity enabled.
Fabrication approval follows design review and the agreed bench checks.

| Item | Status |
|---|---|
| J1 | Even pins are in the edge row, matching the Raspberry Pi 3B+ layout. The 5 V and I²S routes follow the corrected physical pins. |
| J2 | The numbered, shield and mounting locations match the stock KiCad HR911105A pattern after rotation and translation. The signal drills are 0.90 mm, compared with 0.89 mm in the stock footprint. The PHY-side pin assignments match the HanRun drawing. |
| MCLK | J6 to U1.44 is routed via T1 and U6. KiCad checks the primary-side track exclusion on all four layers. The small-signal ngspice check is described in the README. |
| Mounting hardware | The mounting pitch is 58 × 49 mm. Each 32-sided all-layer keepout has a 3.234 mm minimum radius. Use M2.5 brass standoffs no more than 5 mm across flats. With power off, verify no DC continuity between the two FifoPi ground domains with a multimeter on the assembled stack. |
| Supply bypass | Added C28–C34 for the PHY, FPGA PLL, X1, external PHY input and magnetics. The EPADs have additional ground vias. Verify solder wicking, rail ramp and effective capacitance with the selected parts. |
| RJ45 shield | R21 and C35 form a 1 MΩ / 1 nF link from CHASSIS to board GND. Validate ESD and common-mode behavior with the intended cable and enclosure. |
| RMII and power routing | Added local return vias and an In2 ground region beneath the B.Cu clock and RMII routes. The FPGA drives TXD0, TXD1 and TXEN through 33 Ω source series resistors R27–R29. Validate the remaining return-path interruptions on the prototypes. |
| FPGA implementation | No receiver RTL is present in the repository. Timing at 50 MHz and 98.304 MHz, FIFO drift handling, and clock-loss recovery require that implementation. |
| Physical checks | The standard StationPi Pro daughter-board spacing accommodates the nominal Endpoint component heights. Bench validation covers the isolation of the complete assembly, both clock families and clock loss. Validate JP1 startup and back-powering separately when qualifying EXT. INT is the baseline. |

### Second review changes

- MCLK terminates at the free GBIN on U1.44. The copper route is 10.43 mm
  on B.Cu plus 1.41 mm on F.Cu. In1 carries no MCLK track, and a DRC rule
  guards against reintroducing it there.
- C36–C40 are 100 nF on the back of U1 with individual ground vias.
  Supply-pad center distances for U1 pins 22, 24, 30, 33 and 5 are
  2.64, 1.65, 1.81, 1.96 and 0.61 mm, respectively. C41 adds 100 nF
  to PHY VDDIO at 4.02 mm, supplementing the closer 10 nF capacitor.
- R27–R29 are 33 Ω source damping positions for TXD0, TXD1 and TXEN.
  Use the 33 Ω build for review and evaluate the value at bring-up.
- The primary copper exclusion is wider, I²S BCLK takes a wider detour,
  and the In1 clearance rule between CHASSIS and GND is 0.6 mm.
  U6 input net names now match the actual IN+ and IN− pins.
- T1 pad numbering and the pin-6 index match the W38 case drawing.
  Confirm solder land and stencil suitability with the assembler. Specify
  filled and capped vias under the exposed pads. Verify U5 temperature and
  the effective capacitance of the selected 4.7 µF parts under DC bias.

### Return path review

The table gives centerline length with no filled adjacent ground directly
under it, sampled at intervals of at most 0.1 mm. It measures projected copper
coverage, using In2 for B.Cu and B.Cu for In2. B.Cu is 0.10 mm from
In2, while In1 is 1.265 mm away. This metric describes geometry only.

| Net and layer | Length (mm) | Without adjacent GND (mm) | Adjacent GND coverage |
|---|---:|---:|---:|
| AUDIO_MCLK on B.Cu | 10.43 | 1.65 | ~84% |
| RMII_RXD0 on In2 | 9.40 | ~7.97 | 15.2% |
| RMII_RXER on In2 | 10.84 | ~2.12 | 80.4% |
| RMII_TXD0 after R27 on B.Cu | 20.58 | 6.12 | ~70% |
| RMII_TXD0 before R27 on B.Cu | 2.01 | 1.71 | ~15% |

RXD0 and MDIO were rerouted in the earlier review to reduce overlap with
the rear TX path. Check the return-path interruptions on the prototypes.
Near U1.44, MCLK escapes between RXD0 and TXD0 on the 0.50 mm QFN pitch.
Moving the MCLK via toward U1 would bring it closer to the RXD0 route on In2.

### StationPi Pro fit

The PCB outline is 85 × 56 mm. In the KiCad coordinate system the J6
center is at (65, 62) mm, 14.30 mm from the nearest mounting-hole center.
The T1 courtyard is more than 15 mm from the nearest mounting-hole center
in the horizontal direction. Both parts are on B.Cu.

Ian Canada's standard daughter-board stack lists 11 mm M2.5 spacers.
Using 11 mm board-to-board spacing, the W38 nominal height of 6.86 mm
leaves 4.14 mm to the opposing bare board. A Hirose U.FL mated height of
2.5 mm leaves 8.5 mm. These figures are component envelopes. Any opposing
daughter-board component at the same XY position consumes part of that
allowance, as do mounting tolerances. The mechanical check uses the
standard stack and does not assume the dimensions of a custom enclosure.

- [Ian Canada StationPi Pro kit and manual](https://iancanada.ca/products/35b-stationpi-pro-fully-finished)
- [Mini-Circuits W38 component outline](https://www.minicircuits.com/pdfs/T1-1T%2B.pdf)
- [Hirose U.FL mating dimensions](https://www.hirose.com/en/product/document?documentid=ed_U.FL_CAT&documenttype=Catalog&lang=en&series=U.FL)

## MDI layout review

- Provisional four-layer JLC04161H-3313 1.6 mm stackup. MDI nominal trace width 0.135 mm and coupled gap 0.285 mm. Estimated straight-section differential impedance is approximately 99 Ω for a 100 Ω target. Confirm the production stackup and geometry with the board house.
- RX_N length compensation now uses 45-degree bends. Approximate centerline lengths in mm: RX_P 25.885, RX_N 25.830, TX_P 27.243, TX_N 27.242. Planar lengths exclude via barrels. RX has one layer transition per leg.
- Added KiCad rules for 0.135 mm MDI track width and maximum 0.10 mm intra-pair skew, checked separately for TX and RX. The skew limit is a project constraint.
- Extended In2 ground under the chip side of the connector and added one GND stitching via at (118.85, 98.92). Adjacent ground coverage sampled along the RX_P centerline improved: cumulative uncovered length approximately 5.98 mm before the change and 2.98 mm after. The other uncovered lengths are approximately 2.08 mm on RX_N, 0.99 mm on TX_P and 1.05 mm on TX_N. The audit includes pad and via clearances and measures projected geometry only.
- Review remaining interruptions at the connector and layer transitions with final footprints and stackup. Confirm the supply routing and return path together in the connector area. Check supported dielectric and copper dimensions, then recalculate MDI geometry before production export.
- KiCad 10 DRC with filled zones: zero violations, zero unconnected pads, zero footprint errors under active checks. See DRC.txt for ignored checks.
