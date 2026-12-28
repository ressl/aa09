# ResslCore AA09

**Local hot water control for the STIEBEL ELTRON WWK-I 300 Plus CH**

Created by **[Robert Ressl](https://github.com/ressl)** · [Project page](https://aa09.ressl.ch) · **[Order the board](https://shop.ressl.ch/en/products/resslcore-aa09)** · [Sponsor this project](#sponsor-this-project) · [Deutsch](docs/deutsch.md)

<!-- ha-marketplace:exclude-start -->
[![Open in HACS](https://badgen.net/badge/Open%20in/HACS/1577a6)](https://my.home-assistant.io/redirect/hacs_repository/?owner=ressl&repository=aa09&category=plugin)
[![Set up ESPHome](https://badgen.net/badge/Home%20Assistant/Add%20ESPHome/00789e)](https://my.home-assistant.io/redirect/config_flow_start/?domain=esphome)
[![Validate AA09](https://github.com/ressl/aa09/actions/workflows/validate.yml/badge.svg)](https://github.com/ressl/aa09/actions/workflows/validate.yml)
[![Hardware license](https://badgen.net/badge/Hardware/CERN-OHL-P-2.0/17684f)](hardware/LICENSE)
[![Software license](https://badgen.net/badge/Software/MIT/475569)](LICENSE)
<!-- ha-marketplace:exclude-end -->

How much hot water is left, and is the compressor or the electric heater running? ResslCore AA09 brings those answers into Home Assistant over your own Wi-Fi. Set Comfort and Eco temperatures, plan a week away and trace a heating cycle without a manufacturer cloud account.

The board replaces the original **AA09 Wi-Fi module (STE 361252)** in the front panel. An ESP32-C6 speaks the controller's I²C protocol and runs ESPHome. The existing controller and front-panel dial stay in place. App and remote service features that rely on the original module are lost.

| Rev 1.2 · back silkscreen | Home Assistant · compact card |
| :---: | :---: |
| [![ResslCore AA09 PCB with keyed contacts, Robert Ressl portrait and pin labels](docs/images/pcb-aa09-esp32c6-bottom.png)](hardware/README.md) | [![Hot water card with sample tank temperature, target, mixed water and compressor states](docs/images/card.png)](docs/dashboard.md) |

*“My Boiler. No Cloud.”* · [Installed board](docs/images/installed.jpg) · [Component placement](docs/images/pcb-aa09-jlcpcb-3d-preview.png) · [Dark theme](docs/images/card-dark.png). The card preview uses simulated readings.

## Start here

| I want to… | Start with |
| --- | --- |
| Check whether the board fits | [Dimensions, connector orientation and pinout](hardware/README.md) |
| Get a board | [Order from shop.ressl.ch](https://shop.ressl.ch/en/products/resslcore-aa09) or [build your own](docs/manufacturing.md) |
| Flash a new board or update an existing one | [USB setup, pairing, encrypted OTA and recovery](docs/getting-started.md) |
| Install the dashboard | [Native YAML](homeassistant/dashboard.yaml) or [AA09 card and dashboard plugin](docs/dashboard.md) |
| Find a sensor or automate a schedule | [142 entities](docs/entities.md) · [API actions and protocol](docs/firmware.md) |
| Investigate an offline controller | [Troubleshooting](docs/troubleshooting.md) |
| Help improve AA09 | [Contributing](CONTRIBUTING.md) · [Changelog](CHANGELOG.md) · [Report an issue](https://github.com/ressl/aa09/issues/new/choose) |

> [!WARNING]
> The documented installation is a **WWK-I 300 Plus CH**. Compatibility with other models is unverified. A qualified professional must isolate the appliance and verify it is de-energized before opening it. **Use USB only on a detached board.** Never connect mains to AA09. Keep the original radio for rollback. Read the [safety and installation guide](docs/getting-started.md) first.

## Connect to Home Assistant

1. **Prepare the board.** Follow the [first-flash guide](docs/getting-started.md) with the [ESPHome configuration](esphome/wwk-i-300-c6.yaml) and [local component](esphome/components/stiebel_wwk_i2c). Generate your own credentials. No private configuration or preconfigured binaries are distributed.
2. **Pair ESPHome.** Under **Settings → Devices & services**, configure the discovered node with its API key. After installation check **I2C Bus Online**, rising RX frames and the tank temperature against the front panel.
3. **Choose a dashboard.** Paste the [complete dashboard YAML](homeassistant/dashboard.yaml) into a **new** dashboard's raw configuration editor. It uses built-in cards. For the compact summary and automatically generated views, install the optional module below.

### Optional dashboard plugin

<!-- ha-marketplace:exclude-start -->
[![Open in HACS](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=ressl&repository=aa09&category=plugin)

The button targets the **dashboard plugin**. ESPHome handles the connection to the board. You can also [install the module manually](docs/dashboard.md#install-the-module-manually) or use the native YAML above.

Add `https://github.com/ressl/aa09` as a **Dashboard** repository through **Settings → Marketplace → Add from link** on Home Assistant 2026.11 or later, or use **Open in HACS** on earlier installations.
<!-- ha-marketplace:exclude-end -->

After installing the AA09 module, refresh the browser and paste this into a new dashboard.

```yaml
strategy:
  type: custom:aa09
```

The **Hot water** view compares tank temperatures with heater activity over 24 hours. **Settings** contains everyday controls and the stored schedule. **Heat pump** shows the refrigerant circuit and fault history. **Diagnostics** separates Wi-Fi health from the controller link.

The [dashboard guide](docs/dashboard.md) covers renamed entities, a second unit and the standalone `custom:aa09-card`. The firmware preserves German entity names. Its expert controls are deliberately absent from the dashboard.

## Hardware at a glance

| | Rev 1.2 |
| --- | --- |
| Mechanical | 37.5 × 40 mm body, 40 × 40 mm including X101, 1.6 mm thick, AA06 mounting holes |
| PCB | Four layers, ENIG, top-only assembly, 46 populated components across 25 BOM lines |
| Module | ESP32-C6-MINI-1-H4, 4 MB flash, 2.4 GHz Wi-Fi 6, native USB-C Serial/JTAG |
| Interface | Two keyed RAST 2.5 edges, 5 V open-drain bus, BSS138 level shifters, GPIO6 SDA and GPIO7 SCL |
| Power | Fused 5 V branch, surge protection, Schottky supply selection, AP63200WU-7 buck to 3.3 V |
| Diagnostics | Six test loops, power and status LEDs, reset and boot buttons, bus and ESP telemetry |

[KiCad project](hardware/wwk-aa09-esp32c6.kicad_pro) · [Schematic PDF](hardware/schematic.pdf) · [Layout](hardware/wwk-aa09-esp32c6.kicad_pcb) · [Gerbers and drills](hardware/jlcpcb/wwk-aa09-esp32c6_gerbers.zip) · [BOM](hardware/jlcpcb/wwk-aa09-esp32c6_JLCPCB_BOM.csv) · [CPL](hardware/jlcpcb/wwk-aa09-esp32c6_JLCPCB_CPL.csv) · [STEP](hardware/jlcpcb/wwk-aa09-esp32c6.step)

Read the [fabrication notes](docs/manufacturing.md) before ordering. The reference job preserves an older revision field, and the assembly CSV contains supplier-specific corrections. The [hardware guide](hardware/README.md) explains the circuit and outstanding KiCad warnings.

## Sponsor this project

**Robert Ressl** designed the board and created the ESPHome and Home Assistant project. Support further hardware revisions, testing and documentation through **[GitHub Sponsors](https://github.com/sponsors/ressl)** or **[Buy Me a Coffee](https://buymeacoffee.com/ressl)**.

[aa09.ressl.ch](https://aa09.ressl.ch) · [Order a board](https://shop.ressl.ch/en/products/resslcore-aa09) · [Security](SECURITY.md) · [Accessibility](ACCESSIBILITY.md) · [Documentation index](llms.txt)

## License and independence

The software and documentation use the [MIT License](LICENSE). The hardware design and fabrication files use [CERN-OHL-P-2.0](hardware/LICENSE). See [third-party notices](THIRD_PARTY_NOTICES.md).

This independent project is unaffiliated with STIEBEL ELTRON. Product names identify the tested equipment. The design is supplied without warranty.
