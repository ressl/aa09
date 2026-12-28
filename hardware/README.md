# ResslCore AA09 hardware · Rev 1.2

Designed by **Robert Ressl** for the **STIEBEL ELTRON WWK-I 300 Plus CH**. This board replaces the AA09 radio module (STE 361252) in the AA06 front panel. The main AA02 controller stays in the appliance.

[Order an assembled board](https://shop.ressl.ch/en/products/resslcore-aa09) · [Schematic PDF](schematic.pdf) · [KiCad 10 project](wwk-aa09-esp32c6.kicad_pro) · [Schematic source](wwk-aa09-esp32c6.kicad_sch) · [PCB layout](wwk-aa09-esp32c6.kicad_pcb) · [Assembly and fabrication](../docs/manufacturing.md)

| Component side | Back, as seen from behind |
| :---: | :---: |
| ![Top with USB-C on the left and the X101 contacts on the right](../docs/images/pcb-aa09-esp32c6-top.png) | ![Bottom with two pin legends and Robert Ressl's portrait in silkscreen](../docs/images/pcb-aa09-esp32c6-bottom.png) |

The KiCad view shows the pads for parts whose models are missing, including the radio and USB-C socket. See the [placement preview](../docs/images/pcb-aa09-jlcpcb-3d-preview.png) for their installed orientation.

## Mechanical fit

- The main body is 37.5 mm wide by 40.0 mm high. The 2.5 mm projection at X101 brings the envelope to 40 × 40 mm. The board is 1.6 mm thick. X100 is recessed at the bottom. Check both upper cutouts against the retaining clips.
- Viewed from the component side with the USB socket on the left, H1 is at the upper right and H2 at the lower left. Both are Ø 2.7 mm non-plated locating holes. Their centers are (32.5, 3.0) and (10.9, 34.4) mm from the top left of the bounding box, measured right and down.
- J3 sits flush with the left edge. All 46 assembled parts are on top. Keep the back clear so it seats flat in the white AA06 holder.
- U1 uses its printed antenna at the top edge. Preserve the copper keepout on every layer. The module has 4 MB of flash and operates here as a 2.4 GHz Wi-Fi station. Bluetooth and IEEE 802.15.4 are unused by the supplied firmware.

## Connector orientation

**Read the legends on the back.** Pin 1 is the isolated finger next to the key slot. J1/X101 is the projecting edge, J2/X100 the recessed one. On the back as pictured, read X101 top to bottom and X100 left to right. Turning the board over mirrors the view.

| Pin | Back legend | KiCad net | Function |
| ---: | --- | --- | --- |
| 1 | SCL | `SCL_5V` | Clock via Q2 to GPIO7 |
| | **Key slot** | | 1.00 × 5.50 mm, 0.50 mm end radius |
| 2 | GND or G | `GND` | Common return |
| 3 | +5V or 5V | `5V_BUS` | Nominal 5 V bus supply |
| 4 | SDA | `SDA_5V` | Data via Q1 to GPIO6 |

Both RAST 2.5 edges use double-sided ENIG contacts with two plated stitching holes per finger. The pins pass straight through from J1 to J2. F1 protects the local power branch only. X100 shares the bus and offers no separate power protection or isolation. The documented installation uses X101 and leaves X100 empty. Never attach a second active AA09.

## Power path

```mermaid
flowchart LR
  A["X101 · 5V_BUS"] --- B["X100 · pass-through"]
  A --> F["F1 · 500 mA PTC"]
  F --> V["5V_BUS_FUSED"]
  V --> D1["D1"]
  V --> T["D3 · TVS to GND"]
  C["J3 · USB 5 V"] --> D2["D2"]
  D1 --> I["5V_IN"]
  D2 --> I
  I --> U["U2 + L1 · buck"]
  U --> R["+3V3 · ESP32-C6"]
```

F1 is a JK-nSMD050-30 resettable fuse. D3 is a unidirectional SMBJ6.0A transient suppressor. D1 and D2 are B5819W Schottky diodes that combine the supplies. D4 protects USB data lines and D5 protects the 5 V bus lines. All parts share ground. Weak current paths can still exist through the level shifters when only USB is powered.

> **Use USB on the disconnected board only.** The input rating of the regulator does not set the board input rating. Use the specified 5 V interface. Never apply mains, 12 V or 24 V to an AA09 contact.

U2 is the adjustable AP63200WU-7 with a 4.7 µH WPN4020H4R7MT inductor. The 47 kΩ / 15 kΩ divider gives a nominal 0.8 × (1 + 47/15) = **3.307 V**. C11 (100 pF) parallels R1. C1/C2 and C4/C5 give two 22 µF, 25 V X5R capacitors on each side. The supply powers this board. No spare load budget is specified.

## Signal path and controls

| Circuit | Connection | Design notes |
| --- | --- | --- |
| SDA | GPIO6 → Q1 → pin 4 | BSS138, R5 4.7 kΩ to 3.3 V and R7 10 kΩ to fused 5 V |
| SCL | GPIO7 → Q2 → pin 1 | BSS138, R6 4.7 kΩ to 3.3 V and R8 10 kΩ to fused 5 V |
| USB-C | J3 D− / D+ → GPIO12 / GPIO13 | Native USB Serial/JTAG, R3/R4 5.1 kΩ on CC1/CC2 |
| Reset | SW1 → EN | Active low, R9 10 kΩ and C9 1 µF establish the power-on delay |
| Download mode | SW2 → GPIO9 | Active low, R10 pulls GPIO9 up, R13 holds GPIO8 high for boot strapping |
| Green LED | D6 / R11, 330 Ω | 3.3 V power indicator |
| Yellow LED | D7 / R12, 1 kΩ | GPIO2, active high, driven by ESPHome status. Check the bus sensor separately. |

SDA and SCL are open drain. The firmware handles both receiving and transmitting on one shared bus. Adding ESPHome's generic I²C component on these pins would conflict with that driver.

### Test points

The six Keystone 5015 loops form two rows. With USB-C at the left, read across the board as follows.

| Row | Left | Center | Right |
| --- | --- | --- | --- |
| Top | TP1 · S5 · SDA 5 V | TP2 · C5 · SCL 5 V | TP6 · 3V · +3.3 V |
| Bottom | TP3 · GND | TP4 · S3 · SDA 3.3 V | TP5 · C3 · SCL 3.3 V |

The loops are about 1.52 mm high. The 3.3 V and ground points are diagonally separated by 9.36 mm. On an isolated USB bench setup, check TP6 relative to TP3. The 5 V side has no normal bus supply in this setup. Never connect a grounded scope or computer to the installed board.

## Stack and design rules

| Layer | Use |
| --- | --- |
| F.Cu | Top assembly, signals, 0.50–0.80 mm supply routing and ground pour |
| In1.Cu | Ground reference plane without signal traces |
| In2.Cu | 3.3 V distribution plane |
| B.Cu | Short return routes, ground pour and card-edge contacts |

The layout contains 83 routing vias. The minimum copper clearance is 0.20 mm and the board rule for minimum copper-to-edge clearance is 0.22 mm. Preserve the connector slots, antenna clearance and plated contact holes when porting the design. The [project library](wwk_local.pretty) contains the two-pin switch, contact, test loop and reverse-side portrait footprints, plus the switch and test-loop VRML models. `fp-lib-table` uses `${KIPRJMOD}`, so open the whole project directory.

## History and licensing

The first prototype used TLV62569. Rev 1.1 introduced a protected bus feed, revised card edges, GPIO8 pull-up and the two-row test points. **Rev 1.2** uses AP63200WU-7 with R1/R2/C11, a revised USB via and corrected assembly coordinates. The reference run was ordered on 2 December 2026. Two boards were checked on the bench on 10 December 2026 and one was installed in the WWK-I 300 Plus CH. This is the extent of the documented compatibility evidence.

Copyright © 2026 Robert Ressl. This hardware design and its fabrication outputs are licensed under [CERN-OHL-P-2.0](LICENSE). Source location [github.com/ressl/aa09](https://github.com/ressl/aa09). Provided without warranty. See [third-party notices](../THIRD_PARTY_NOTICES.md).
