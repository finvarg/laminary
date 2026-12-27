# Rev A — hardware review

## First-batch design review candidate

This iteration is ready for design review. The review baseline is the
StationPi Pro stack with JP1 in INT. The deliverables are the KiCad
schematic and PCB, the project symbol and footprint libraries,
`BOM-review.csv`, `FPGA-pinout.csv`, and the ERC and DRC reports. The BOM
matches all 76 numbered PCB components and lists the JP1 shunt separately.
The PCB passes DRC with refilled zones and schematic parity enabled.
Fabrication approval follows design review and the agreed bench checks.

| Item | Status |
|---|---|
| J1 | Even pins are in the edge row, matching the Raspberry Pi 3B+ layout. The 5 V and I²S routes follow the corrected physical pins. |
| J2 | The numbered, shield and mounting locations match the stock KiCad HR911105A pattern after rotation and translation. The signal drills are 0.90 mm, compared with 0.89 mm in the stock footprint. The PHY-side pin assignments match the HanRun drawing. |
| MCLK | J6 to U1.20 is routed via T1 and U6. KiCad checks the primary-side track exclusion on all four layers. The small-signal ngspice check is described in the README. |
| Mounting hardware | The mounting pitch is 58 × 49 mm. Each 32-sided all-layer keepout has a 3.234 mm minimum radius. Specify insulating M2.5 hardware in the stack. |
| Supply bypass | Added C28–C34 for the PHY, FPGA PLL, X1, external PHY input and magnetics. The EPADs have additional ground vias. Verify solder wicking, rail ramp and effective capacitance with the selected parts. |
| RJ45 shield | R21 and C35 form a 1 MΩ / 1 nF link from CHASSIS to board GND. Validate ESD and common-mode behavior with the intended cable and enclosure. |
| RMII and power routing | Added local return vias and an In2 ground region beneath the B.Cu clock and RMII routes. Existing rail tracks and direct FPGA-to-PHY TX routes are the review baseline. Review the remaining ground interruptions and determine whether rerouting or source termination is justified before approving fabrication. |
| FPGA implementation | No receiver RTL is present in the repository. Timing at 50 MHz and 98.304 MHz, FIFO drift handling, and clock-loss recovery require that implementation. |
| Physical checks | The standard StationPi Pro daughter-board spacing accommodates the nominal Endpoint component heights. Bench validation covers the isolation of the complete assembly, both clock families and clock loss. Validate JP1 startup and back-powering separately when qualifying EXT. INT is the baseline. |

### Return path review

The table gives B.Cu centerline length with no filled In2 ground directly
under it, sampled at intervals of at most 0.1 mm. It measures projected copper
coverage. It does not measure impedance, ground-plane detour or coupling
through other layers.

| Net | B.Cu length (mm) | Without In2 GND before (mm) | After (mm) |
|---|---:|---:|---:|
| AUDIO_MCLK | 6.26 | 6.26 | 1.14 |
| FPGA_CLK_IN | 8.13 | 8.13 | 1.79 |
| MCLK_IN_P / MCLK_IN_N, each | 2.16 | 2.16 | 0.00 |
| RMII_RXER | 11.18 | 11.18 | 9.49 |
| RMII_TXD0 | 23.59 | 23.59 | 8.73 |
| RMII_TXD1 | 13.71 | 13.71 | 2.40 |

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
- Extended In2 ground under the chip side of the connector and added one GND stitching via at (118.85, 98.92). Adjacent ground coverage sampled along the RX_P centerline improved: cumulative uncovered length approximately 5.98 mm before the change and 2.98 mm after. The other uncovered lengths are approximately 2.08 mm on RX_N, 0.99 mm on TX_P and 1.05 mm on TX_N. See MDI-reference.json for sample locations. The audit includes pad and via clearances and measures projected geometry only.
- Review remaining interruptions at the connector and layer transitions with final footprints and stackup. Confirm the supply routing and return path together in the connector area. Check supported dielectric and copper dimensions, then recalculate MDI geometry before production export.
- KiCad 10 DRC with filled zones: zero violations, zero unconnected pads, zero footprint errors under active checks. See DRC.txt for ignored checks.
