# ESPHome firmware and controller behavior

[Setup](getting-started.md) · [All 142 entities](entities.md) · [Device YAML](../esphome/wwk-i-300-c6.yaml) · [Component source](../esphome/components/stiebel_wwk_i2c)

The ESP32-C6 acts as an AA09 participant on the same bus as the AA02 controller and AA06 front panel. The controller still runs the heating cycle. Home Assistant accesses the board through the built-in ESPHome integration over the LAN.

## Build and network settings

| Setting | Repository default | Why it matters |
| --- | --- | --- |
| Build | ESPHome 2026.12.2, ESP-IDF 5.5.6, 4 MB flash | The IDF pin preserves the version used during original board commissioning. ESPHome warns that it now recommends a newer framework. |
| USB | Native USB Serial/JTAG, INFO logs | Initial upload and recovery on a detached board |
| Wi-Fi | 2.4 GHz, power saving off | Both Wi-Fi and API reboot timeouts are disabled to prevent a network outage from repeatedly resetting the bus participant |
| API | TCP 6053, encrypted | Device discovery and entity updates on a trusted LAN |
| Updates | ESPHome OTA, encrypted with the API key | Web OTA is off. No standalone captive portal uploader is included. |
| Web interface | HTTP port 80, digest login, locally embedded JavaScript | Exposes controls. Limit access to trusted hosts. HTTP has no transport encryption. |
| Clock | Home Assistant time, Europe/Zurich | Checks for a clock correction 15 seconds after time sync and daily at 03:05 local time |
| Polling | 15 s fast, 60 s normal | Selected temperatures and operating flags update more frequently. Low-change settings may only be polled initially. |

The fallback Wi-Fi network is named `stiebel-wwk-300-c6-fallback` by default. Protect both its password and the web credentials. The setup script generates all three unique secrets locally. The web UI, Home Assistant and network discovery are independent of the controller link.

## What changes the heater

**This firmware is an active bus participant by default.** Even if the user never opens the dashboard, it responds to discovery, publishes gateway status, polls registers, can set the controller clock and can request that manual relay tests stop. For an isolated test setup, `listen_only: true` requests passive operation. Such a device cannot serve as the active AA09 replacement.

The original German entity names keep existing dashboards stable. The [entity table](entities.md) lists sensor scales, register banks, masks, select options and writable limits. The controller may limit, delay or reject a command. Verify the reported value after a write and check the local panel if the two disagree.

| Typical question | Entity on the ESPHome device | Interpretation |
| --- | --- | --- |
| How warm is the top of the tank? | Warmwasser oben (BT21) | Temperature at the upper sensor |
| Why does the second value differ? | Warmwasser Integral (BT22) | Separate controller reading. It can differ from BT21 as the tank stratifies. |
| Which target applies now? | Aktive Solltemperatur | Current target, which can differ from the stored Comfort or Eco setting |
| How much water is available? | Mischwasser 40 °C | Appliance estimate at the configured reference temperature. It is independent of a flow meter. |
| Is electricity going to the backup heater? | E-Heizstab | Controller status bit. Actual power requires a meter. |
| Is the controller communicating? | I2C Bus Online | At least one qualifying AA02 frame in the past 25 seconds. Network connectivity alone cannot establish this. |

### Limits of the expert controls

The dashboard omits commissioning resets, raw data entry, expert controls and relay tests. **They still exist on the device.** Anyone with write access to the web interface or API may be able to request them. Keep the device off the public internet.

- The component checks a 60-second expert window for flagged parameter changes, critical switch activation, protected buttons and raw writes. An unlock is temporary and shared across clients. It is an accident guard, not an identity or permission check.
- Each of the three manual relay tests has a 120-second timer. The board requests OFF on expiry, retries at 10-second intervals while needed and requests OFF if a test is already active on the first read after boot. The time limit applies to these test entities only.
- The software stop button requests that the controller end manual tests and emergency operation. It also clears the bench mode and expert unlock. Lost power, a failed link or controller behavior may prevent delivery. **It cannot isolate power or serve as a physical emergency stop.**
- Bench mode changes how missing acknowledgments are handled. Leave it off on installed hardware. No installer parameters, resets or raw writes are necessary for normal use.
- Appliance hygiene settings, temperature limits and protective functions must be set by a qualified professional for the installed system. The dashboard makes no water-quality determination.

## Native API actions

Look under **Developer Tools → Actions** (called **Tools** on newer Home Assistant versions). The ESPHome node name forms part of the action ID, for example `esphome.stiebel_wwk_300_c6_set_weekly_interval`. Search by suffix if you renamed the node.

| Suffix | Fields | Semantics |
| --- | --- | --- |
| `set_weekly_interval` | `day`, `slot`, `start_hour`, `start_min`, `end_hour`, `end_min` | Monday = 0, Sunday = 6. Slots 1–3 per day. Use 15-minute boundaries. |
| `set_holiday_window` | `start_year`, `start_month`, `start_day`, `start_hour`, corresponding `end_*` fields | Valid calendar dates in 2015–2099, hours 0–23. Start must precede end. |
| `read_raw_register` | `bank_f`, `reg` | Diagnostic read request. Look in the device logs for the response. |
| `write_raw_register` | `bank_f`, `reg`, `value` | Expert-gated low-level write with unsigned 16-bit fields. The raw interface bypasses normal entity-level units and ranges. |

**Weekly program example.** This replaces Monday's first interval. Record the original slot first and only run it if you intend to edit that schedule.

```yaml
action: esphome.stiebel_wwk_300_c6_set_weekly_interval
data:
  day: 0
  slot: 1
  start_hour: 6
  start_min: 0
  end_hour: 8
  end_min: 30
```

Read back **Wochen-Zeitprogramm**. The firmware rounds minutes down to the preceding quarter hour. An end time of 23:59 maps to 24:00. Split overnight periods into two days. Zeroing all four time fields clears the addressed slot. Editing an interval and enabling the weekly program are separate actions.

The holiday request updates eight register fields. An interrupted transfer may leave a partial change. Inspect **Urlaubszeitraum** and the local controller after the operation. A successful API call alone does not establish readback.

## Protocol reference

The custom component handles a multi-master, open-drain I²C bus with a nominal transmit clock of 15.625 kHz. The ESP32-C6 uses the I2C0 hardware receive path with `hw_slave_rx: true`, then releases it for software-timed transmission and arbitration. The driver also has a GPIO receive path. See [bus implementation](../esphome/components/stiebel_wwk_i2c/i2c_multimaster.cpp) and [protocol definitions](../esphome/components/stiebel_wwk_i2c/wwk_protocol.h).

| Participant | 7-bit analyzer display | 8-bit write address used by the firmware |
| --- | ---: | ---: |
| General call | `0x00` | `0x00` |
| AA02 main controller | `0x10` | `0x20` |
| AA06 front panel | `0x14` | `0x28` |
| AA09 radio replacement | `0x19` | `0x32` |

The leading destination address is separate from the payload. The payload carries the command, source address, command-specific fields and a final CRC-8 byte. The parser checks the payload with polynomial `0x49`, initial value zero, most significant bit first and final XOR zero. Multi-byte fields are big-endian. Known frames include discovery and beacons (`C1`/`C0`), read requests (`E2`/`F2`), values (`E3`/`F3`), acknowledgments (`E0`/`F0`) and batch reads, values and acknowledgments (`E4`/`E5`/`E6`). Direction and the subsequent readback matter when interpreting a value frame.

The gateway advertises device ID `0x7830` and protocol version `0x0200`. Bank E includes gateway status at `0xFBC7`, WLAN status at `0xFA03`, weekly slots at `0x08B7–0x08CB` and the ten fault records at `0xF80C–0xF851`. The [hub](../esphome/components/stiebel_wwk_i2c/stiebel_wwk_i2c.cpp) assembles multi-register values, manages polling, retries and readback. The mapping describes the tested unit. Confirm controller compatibility before reusing it on another model.
