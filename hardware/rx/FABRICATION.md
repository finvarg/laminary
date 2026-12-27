# Laminary RX Rev A fabrication notes

- Use the JLC04161H-3313 four-layer, nominal 1.6 mm stackup.
- Control Ethernet MDI pairs ETH_RX_P/N and ETH_TX_P/N to 100 ohms
  differential. Layout nominal width is 0.135 mm and edge gap is 0.285 mm.
  Confirm the stackup and impedance geometry with the board house before
  release. Request approval before changing the layout geometry.
- Fill and copper-cap the plated through vias in the exposed pads of U1,
  U2 and U5. Use the via-in-pad fill and plate-over process (IPC-4761
  Type VII). Confirm that the filled surfaces are planar and solderable.

Via-in-pad centers below use the KiCad board coordinates in mm. If the
manufacturing export uses a different origin, identify these holes by
their positions within the three exposed pads.

| Part | Via centers (X, Y), mm |
|---|---|
| U1 | (89.80, 76.30), (89.80, 77.70), (90.50, 77.00), (91.20, 76.30), (91.20, 77.70) |
| U2 | (110.00, 77.00), (110.70, 76.30), (110.70, 77.70) |
| U5 | (73.08, 91.16), (73.08, 91.72), (73.08, 92.28), (73.08, 92.84), all 0.30 mm nominal drill |

- [JLCPCB via covering options](https://jlcpcb.com/help/article/pcb-via-covering)
