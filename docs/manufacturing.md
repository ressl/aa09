# Fabricating Rev 1.2

Use the [assembled board shop](https://shop.ressl.ch/en/products/resslcore-aa09) or the files below. The archived job is the original JLCPCB submission. The checksums let you verify that the fabrication package, bill of materials and placement data still match.

| File | Use |
| --- | --- |
| [Gerber ZIP](../hardware/jlcpcb/wwk-aa09-esp32c6_gerbers.zip) | Upload as a single PCB job. Contains four copper layers, two masks, paste, silkscreen, outline, separate plated and non-plated drills, maps and job metadata. |
| [JLCPCB BOM](../hardware/jlcpcb/wwk-aa09-esp32c6_JLCPCB_BOM.csv) | Match 25 lines to **46 parts** using the LCSC column. Verify any substitution. |
| [JLCPCB CPL](../hardware/jlcpcb/wwk-aa09-esp32c6_JLCPCB_CPL.csv) | Upload for assembly. Contains corrected rotations and the USB connector offset. |
| [Native positions](../hardware/jlcpcb/kicad_pos.csv) | Compare with a fresh KiCad export. Use the corrected CPL for ordering. |
| [STEP model](../hardware/jlcpcb/wwk-aa09-esp32c6.step) | Check the outline and alignment in a mechanical assembly. Some component bodies are absent. |
| [SHA256SUMS](../hardware/jlcpcb/SHA256SUMS) | From `hardware/jlcpcb`, run `shasum -a 256 -c SHA256SUMS` or `sha256sum -c SHA256SUMS`. |

> **How to identify this run**
>
> The archived PCB job inherited revision `1.1` from an old title block. Its project metadata also says `Finish: None`. The matching schematic, BOM and physical build are Rev 1.2 with **AP63200WU-7, R1 = 47 kΩ, R2 = 15 kΩ and C11 = 100 pF**. Select ENIG in the order form. The repository corrects the PCB title block to 1.2 and preserves the original ZIP, BOM and placements. The 40.05 mm plotted extents include the stroke around the nominal 40 mm outline.

## Reference order

1. Upload the ZIP and inspect both keyed slots, both locating holes, the outline and the antenna area. Separate drill maps from routing layers. Select **four layers**, FR-4 TG135, **1.6 mm**, 1 oz outer / 0.5 oz inner copper, green mask, white silk, **ENIG 1 µin** and plugged vias.
2. The reference run used standard ENIG pads, with the separate hard-gold fingers option off. Inspect the mating edge for burrs and confirm your supplier's edge finish. Keep factory markings off the contact and seating areas.
3. Choose **Standard PCBA, top only**. The original module was a standard-assembly part. Request confirmation of production files and placements. Allow tooling rails outside the finished outline. Use the supplier BOM and CPL above together.
4. Verify matched parts, polarity, orientation and the X/Y offset before release. J1/J2, H1/H2 and G1 are built into the board. No one should populate them. Lead times and stock change between orders.
5. After delivery, inspect the depanelled edges, the USB shell and pins, the antenna clearance, solder bridges and polarity. Check for shorts before powering the disconnected board. Continue with [bench setup](getting-started.md).

### Placement review

![Original placement preview with ESP32-C6 antenna up and USB-C opening left](images/pcb-aa09-jlcpcb-3d-preview.png)

| Part | CPL angle | Visual check from above |
| --- | ---: | --- |
| U1 | 0° | Module antenna at top, pin 1 upper left |
| U2 | 180° | Pin 1 upper left by the triangle |
| J3 | 270° | USB opening faces left. X = 105.15 mm, Y = −123.50 mm. The **+1.50 mm X offset** aligns both locating pegs. |
| Q1, Q2 | 180° | Two pins left, single drain right |
| D4 / D5 | 270° / 0° | Pin 1 upper left / lower left |
| D1 / D2 / D3 | 90° / 270° / 270° | Cathode band down / up / up |
| D6, D7 | 0° | Cathodes left, towards ground |
| SW1, SW2 and TP1–TP6 | 0° | Horizontal |

The placement angles depend on the supplier's library. Check again when changing part numbers or assemblers. See [power, USB, I²C and test points](../hardware/README.md) for circuit details.

## Bill of materials

| References | Specification | LCSC | Function |
| --- | --- | --- | --- |
| U1 | ESP32-C6-MINI-1-H4 | C6553337 | MCU, radio and antenna |
| U2 | AP63200WU-7, TSOT-23-6 | C2071868 | Adjustable buck converter |
| L1 | WPN4020H4R7MT, 4.7 µH | C98363 | Shielded inductor |
| F1 | JK-nSMD050-30, 500 mA, 1206 | C720075 | Local branch PTC |
| J3 | TYPE-C-31-M-12 | C165948 | USB-C receptacle |
| D1, D2 | B5819W, SOD-123 | C8598 | Supply selection |
| D3 | SMBJ6.0A, SMB | C19077560 | Transient suppression |
| D4, D5 | USBLC6-2SC6 | C7519 | USB and bus ESD protection |
| D6 | KT-0805G | C2297 | Green power LED |
| D7 | KT-0805Y | C2296 | Yellow status LED |
| Q1, Q2 | BSS138, SOT-23 | C7420339 | Level shifters |
| SW1, SW2 | TS-1088-AR02016, two-pin | C720477 | Reset and boot |
| TP1–TP6 | Keystone 5015 | C2906768 | Test loops |
| C1, C2, C4, C5 | 22 µF, 25 V X5R, 0805 | C45783 | Buck input and output |
| C3, C6, C8, C10 | 100 nF, 50 V X7R, 0603 | C14663 | Bypass and bootstrap |
| C7 | 10 µF, 10 V X5R, 0603 | C19702 | Module decoupling |
| C9 | 1 µF, 50 V X5R, 0603 | C15849 | Reset delay |
| C11 | 100 pF, 50 V C0G, 0603 | C14858 | Feedforward |
| R1 | 47 kΩ, 1%, 0603 | C25819 | Upper feedback |
| R2 | 15 kΩ, 1%, 0603 | C22809 | Lower feedback |
| R3, R4 | 5.1 kΩ, 1%, 0603 | C23186 | CC pull-downs |
| R5, R6 | 4.7 kΩ, 1%, 0603 | C23162 | 3.3 V bus pull-ups |
| R7–R10, R13 | 10 kΩ, 1%, 0603 | C25804 | 5 V bus, reset and boot pull-ups |
| R11 | 330 Ω, 1%, 0603 | C23138 | Power LED |
| R12 | 1 kΩ, 1%, 0603 | C21190 | Status LED |

## Verify and regenerate

With KiCad 10 and its standard libraries installed, run these commands from the repository root. Keep generated files separate from the reference order.

```sh
mkdir -p build/gerbers
kicad-cli sch erc --severity-all --exit-code-violations -o build/erc.txt hardware/*.kicad_sch
kicad-cli pcb drc --schematic-parity --refill-zones --severity-all -o build/drc.txt hardware/*.kicad_pcb
kicad-cli pcb drc --schematic-parity --refill-zones --severity-error --exit-code-violations -o build/errors.txt hardware/*.kicad_pcb
kicad-cli sch export pdf -o build/schematic.pdf hardware/*.kicad_sch
kicad-cli pcb export gerbers --layers "F.Cu,In1.Cu,In2.Cu,B.Cu,F.Paste,B.Paste,F.Silkscreen,B.Silkscreen,F.Mask,B.Mask,Edge.Cuts" --subtract-soldermask --use-drill-file-origin --no-x2 -o build/gerbers/ hardware/*.kicad_pcb
kicad-cli pcb export drill --format excellon --drill-origin plot --excellon-units mm --excellon-separate-th --generate-map --map-format gerberx2 -o build/gerbers/ hardware/*.kicad_pcb
python3 tools/compare_gerbers.py build/gerbers
```

KiCad 10.0.9 found no ERC messages, no DRC errors, no unconnected pads and no schematic parity issues. **Three DRC warnings remain.** Two mark J3 silkscreen clipping at the flush board edge. The third flags U1's local footprint variation, which adjusts the keepout near H1. Review any additional warnings and avoid overwriting the local footprint during a library refresh. These checks cannot verify RF performance, electrical isolation, component orientation at assembly or fit in another appliance.

The comparison checks all 16 files, ignoring the generator version, dates and revision field. The original KiCad 10.0.8 plots and the 10.0.9 re-export match after those metadata differences are removed. Run it against a clean directory. For an intentional board revision, review every changed layer before producing a new order.
