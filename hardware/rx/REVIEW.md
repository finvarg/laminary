# Rev A — MDI layout review

- Provisional four-layer JLC04161H-3313 1.6 mm stackup. MDI nominal trace width 0.135 mm and coupled gap 0.285 mm. Estimated straight-section differential impedance is approximately 99 Ω for a 100 Ω target. Confirm the production stackup and geometry with the board house.
- RX_N length compensation now uses 45-degree bends. Approximate centerline lengths in mm: RX_P 25.885, RX_N 25.830, TX_P 27.243, TX_N 27.242. Planar lengths exclude via barrels. RX has one layer transition per leg.
- Added KiCad rules for 0.135 mm MDI track width and maximum 0.10 mm intra-pair skew, checked separately for TX and RX. The skew limit is a project constraint.
- Extended In2 ground under the chip side of the connector and added one GND stitching via at (118.85, 98.92). Adjacent ground coverage sampled along the RX_P centerline improved: cumulative uncovered length approximately 5.98 mm before the change and 2.98 mm after. The other uncovered lengths are approximately 2.08 mm on RX_N, 0.99 mm on TX_P and 1.05 mm on TX_N. See MDI-reference.json for sample locations. The audit includes pad and via clearances and measures projected geometry only.
- Review remaining interruptions at the connector and layer transitions with final footprints and stackup. Confirm the supply routing and return path together in the connector area. Check supported dielectric and copper dimensions, then recalculate MDI geometry before production export.
- KiCad 10 DRC with filled zones: zero violations, zero unconnected pads, zero footprint errors under active checks. See DRC.txt for ignored checks.

Front silkscreen updated to two lines: Laminary RX Rev A / for Ian Canada FifoPi. DRC rerun after label update.

## 3D assembly preview and ETH power footprint placement

- Added plated J5 holes with 0.9 mm finished drill as a layout proposal and JP1 2.54 mm source selector. JP1 pin 1 is on internal 3.3 V, pin 3 is routed to J5 positive, and J5 ground meets the common ground zone. The JP1 center (3V3_ETH) is still reserved for integration. It does not feed the PHY in this board file. The PHY retains its original feed until the signal and power sequencing design is integrated.
- The front logo and power legends are on F.SilkS. PCB geometry has been checked by KiCad DRC at this stage. DRC does not detect an intentionally single-pad net with no other assigned destination.
- STEP models are illustrative package proxies, bundled for portable 3D viewing. The RJ45 is a geometric envelope, and pin-header height / mating side remain subject to the actual connector choice. The solder-only J5 holes and DNP R21 have no component models.
- This is a working layout, not a production release.

## J4 clearance

J4 moved 12.7 mm left with pin order unchanged. The six routed connections were reworked and obsolete track branches removed. ETH external power pads now have clear access from the bottom edge of the board. The PHY source selector center output remains pending electrical integration.

## Bottom silkscreen

J5 has bottom-side ETH EXT 3V3, positive pad marker and GND legend. No electrical change. Current layout remains a work in progress.

## Ethernet PHY supply selector

JP1 is now routed. Pin 1 takes the on-board 3.3 V rail, pin 2 supplies 3V3_ETH, and pin 3 takes regulated external 3.3 V from J5. J5 ground uses board ground. Install a 2.54 mm shunt on pins 1–2 for INT or on pins 2–3 for EXT. Change positions with both supplies off. The assembly render shows the default INT position.

3V3_ETH feeds U2 VDDIO, C5 and the MDIO pull-up R5, plus FB1. Downstream of FB1, VDDA still supplies the PHY analog pins and the existing magnetics connections. The shared RMII reference oscillator X1 remains on the board's 3.3 V rail.

KiCad DRC reports zero violations and zero unconnected items with the project checks enabled. External-supply sequencing, reset, and possible back-power through the signal pins still require bench verification.

## Enlarged silkscreen

The front title is 1.3 mm high, front power labels are 1.1 mm, and the rear power legend is 1.2 mm. INT and EXT are positioned alongside JP1 so both remain visible with the black shunt installed. Both previews use the shadow-free render mode.
