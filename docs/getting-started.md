# From a bare AA09 to Home Assistant

Use this guide with **ResslCore AA09 Rev 1.2** and the **WWK-I 300 Plus CH**. For a board already provisioned with your Wi-Fi and API key, skip to [pairing](#pair-with-home-assistant). If you already have a working ESPHome node, keep its key, node name and configuration before updating.

> [!WARNING]
> A heat pump water heater contains mains circuits and can deliver scalding water. Have a qualified professional isolate all supplies, verify absence of voltage and follow the exact appliance's service instructions before opening it. **Connect USB only to a loose board disconnected from the appliance.** The USB port, edge contacts and test points share ground. Never work on the refrigerant circuit or defeat the appliance's protective controls. See the [manufacturer's model page and manuals](https://www.stiebel-eltron.ch/de/home/produkte-loesungen/erneuerbare_energien/waermepumpe/warmwasser-waermepumpen/wwk-i-plus-ch/wwk-i-300-plus-ch_209068.html).

## Check the fit first

- Confirm the exact model, original AA09 part number **STE 361252**, AA06 mounting points and keyed X101 harness. Compare the [connector drawing and pinout](../hardware/README.md#connector-orientation). An identical-looking plug alone cannot establish compatibility.
- The replacement takes the radio's place on the bus. Keep the original module for rollback. Expect manufacturer app and remote service functions that depend on it to go away.
- Have a 2.4 GHz Wi-Fi network, a USB-C **data** cable, Home Assistant, Git and [uv](https://docs.astral.sh/uv/getting-started/installation/) available. Use Linux or Apple Silicon macOS for the documented CLI build. The current ESPHome dependency set conflicts on Intel macOS. Use a Linux build host in that case.

## Prepare the firmware

On the build computer, run the following in a terminal. You can also download the source ZIP from GitHub and run the commands inside the extracted directory.

```sh
git clone https://github.com/ressl/aa09.git
cd aa09
uv sync --locked --python 3.13
uv run python tools/new_secrets.py
```

Open the new **`esphome/secrets.yaml`** in a local editor. Fill in `wifi_ssid` and `wifi_password`. Retain the generated API key, fallback password and web password in your password manager. The generator refuses to overwrite an existing file.

| Setting | Purpose |
| --- | --- |
| `wifi_ssid` and `wifi_password` | Local Wi-Fi credentials |
| `api_encryption_key` | A unique 32-byte key encoded in Base64, shared by the native API and encrypted OTA |
| `fallback_ap_password` | Protects the device's fallback access point |
| `web_username` and `web_password` | Digest login for the board's local HTTP interface |

For manual setup, copy [secrets.yaml.example](../esphome/secrets.yaml.example) to `esphome/secrets.yaml` and replace every placeholder. Generate the API key with `openssl rand -base64 32`. Use independent random passwords for the web UI and fallback network. The example intentionally has no usable key.

Check [wwk-i-300-c6.yaml](../esphome/wwk-i-300-c6.yaml) before flashing.

- Set `timezone` to the appliance's local time zone. The default is `Europe/Zurich`. Firmware can write the appliance clock after Home Assistant supplies the time.
- The default network name is `stiebel-wwk-300-c6`. For a second board, give it a unique `device_name`, `friendly_name` and key. A changed friendly name can change the generated entity prefix.
- Keep the YAML and [components](../esphome/components) directory together. The build target `esp32-c6-devkitm-1` describes the toolchain for this custom board. A development kit alone lacks the AA09 power and bus interfaces.

## Flash and verify on the bench

1. Check the disconnected board for solder bridges, damage and reversed parts. Make sure both card edges are clear. Connect J3 directly to the computer with a USB data cable. D6 should light green.
2. Validate, compile and flash. Replace `/dev/ttyACM0` with the USB serial port on your computer, for example `/dev/cu.usbmodem…` on macOS. The first build downloads the ESP-IDF toolchain.

   ```sh
   uv run esphome config esphome/wwk-i-300-c6.yaml
   uv run esphome run esphome/wwk-i-300-c6.yaml --device /dev/ttyACM0
   ```

3. Watch for a successful boot and Wi-Fi connection. The board should appear as `stiebel-wwk-300-c6.local` on networks with mDNS. **I2C Bus Online remains off on the bench.** A powered ESP and a connected controller are separate checks.
4. If the serial port is missing, try another data cable. Hold SW2 (BOOT), tap and release SW1 (RESET), then release SW2. Choose the newly enumerated serial port. After flashing, tap SW1 if it stays in download mode.
5. Stop log streaming with Ctrl+C. Disconnect USB before handing the board to the installer. Never share the resulting firmware image. It includes your network credentials.

### ESPHome Device Builder

If you use Device Builder, put the device YAML in its configuration directory and copy `components/stiebel_wwk_i2c/` beside it under `components/`. Merge the six secret entries into the existing secrets file without overwriting shared credentials. Where keys collide, give this board unique secret names and update the corresponding `!secret` references. Select **Validate** and **Install**. Use USB for a new board. Keep the same device name and key when moving between builders.

## Pair with Home Assistant

You can pair the device while it is still on USB. Under **Settings → Devices & services**, configure the discovered ESPHome device. For manual discovery, [add ESPHome](https://my.home-assistant.io/redirect/config_flow_start/?domain=esphome), enter the hostname or DHCP address, use port **6053**, then supply the API encryption key. The official [ESPHome integration guide](https://www.home-assistant.io/integrations/esphome/) covers discovery and network requirements.

Open the device page. The ESP temperature, uptime and Wi-Fi signal should update. Unknown appliance values are expected until the controller is connected. Keep administrator access to this device limited to trusted users.

## Appliance commissioning

<img src="images/installed.jpg" width="280" alt="Installed AA09 board seated in the white AA06 carrier with the grey cable connected at the right">

*Reference installation. The grey X101 cable runs to the panel. X100 at the bottom remains open.*

For the qualified installer, the mechanical sequence after safe isolation is to record the original cable orientation, remove the original module, seat H1 and H2 on the holder pins and align the keyed harness with X101. Stop if the key, polarity, clearances or cable route differ. Never force the connector. Refit all covers before returning the unit to service.

Check the following with the appliance closed.

- **Diagnostics → AA02 · I²C** changes to connected and the RX counter advances. Allow at least one 60-second polling interval for secondary values.
- **Hot water** shows plausible tank and target values compared with the local display. **Settings** shows the correct appliance time. Readings should continue to change.
- No new missing-participant fault appears. Watch CRC errors, overflows and watchdog resets over time. A saved old fault can remain in history.
- Install the [dashboard](dashboard.md). Check the read-only views before using any controls. No expert unlock is needed for commissioning.

## Updates and rollback

Save the working revision and secrets separately. With the original key in place, update over the trusted LAN.

```sh
uv sync --locked --python 3.13
uv run esphome run esphome/wwk-i-300-c6.yaml --device stiebel-wwk-300-c6.local
```

Use the node's address if mDNS does not cross subnets. Keep power stable and verify the bus again after restart. For older firmware without encrypted OTA or a lost key, use the disconnected USB procedure. See [ESPHome's OTA migration guide](https://esphome.io/components/ota/esphome/).

For a firmware rollback, rebuild the last working source revision with its original configuration and credentials. If the local display behaves unexpectedly, the bus stays offline, or new faults appear, stop sending commands and arrange professional restoration of the original AA09. Restoring the module does not undo controller settings already written. See [troubleshooting](troubleshooting.md).
