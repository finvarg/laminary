# FPGA prototype board shortlist

Target: iCE40UP5K development board with external LAN8720A PHY module, for validating the Laminary RX architecture before fabrication of Rev A.

| Board | Status | Notes |
| --- | --- | --- |
| [MuseLab iCESugar](https://github.com/wuxx/icesugar/blob/master/README_en.md) | Preferred purchase candidate; not yet confirmed | Original iCE40UP5K variant (not Nano or Pro); Pmod I/O and integrated iCELink programmer. |
| [iCEBreaker Bitsy](https://1bitsquared.com/products/icebreaker-bitsy) | Candidate | Compact board; Pmod breakout considered. Availability is a constraint. |
| [pico2-ice](https://github.com/tinyvision-ai-inc/pico2-ice) | Candidate | iCE40UP5K plus RP2350B, with Pmod-style headers. The additional MCU and its clocking are not needed for the final RX concept. |
| UPduino v3.1 | Alternative | Previously shortlisted for iCE40UP5K prototyping. |
| iCEBreaker V1.1b / V1.0e | Alternative | Previously shortlisted. |
| Lattice ICE40UP5K-B-EVN | Alternative | Previously shortlisted. |
| Elecrow iCE40UP5K development board | Alternative | Previously shortlisted; exact variant to verify. |

Before ordering the selected board, verify the revision-specific pinout: RMII (including 50 MHz reference clock), external audio MCLK on a suitable clock input, I²S, PHY management and reset. Confirm voltage compatibility and external supply arrangement. A development board is for functional validation; it is not an electrical or clock-noise equivalent of Rev A.

Purchase preference is provisional as of 2026-12-27. No board availability or order is confirmed by this list.
