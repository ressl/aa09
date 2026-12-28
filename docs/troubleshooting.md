# Troubleshooting

Start with **Diagnostics**. Work from the ESP32 outward. Check the network, then the controller link, then the specific sensor. These are independent signals.

| Symptom | First check | What to do |
| --- | --- | --- |
| Green LED off during USB setup | Cable and J3 | Disconnect USB. Inspect for damage or shorts. Test a known data cable on the loose board only. |
| Computer cannot find a port | USB Serial/JTAG enumeration | [Enter download mode](getting-started.md#flash-and-verify-on-the-bench) and select the new port. A charging-only cable can power D6 without carrying data. |
| ESPHome cannot find the external component | File structure | Keep `components/stiebel_wwk_i2c/__init__.py` next to the device YAML under `esphome/`. Copy the complete component, including C++ and header files. |
| Dependency resolution fails | Host architecture and lockfile | Use Python 3.13 and `uv sync --locked --python 3.13` on Linux or Apple Silicon. ESPHome's Intel Mac dependency conflict is upstream. |
| Framework version warning | ESP-IDF version | The project pins 5.5.6 to match the commissioned design. A recommendation warning is expected. Check the final compilation result. |
| Home Assistant cannot discover the node | Wi-Fi association and routing | Check the router's lease list. Add ESPHome by address on TCP 6053. Verify reachability between VLANs. |
| API or OTA rejects the key | Which board and credentials are in use | Restore the API key used to flash that board. Reflashing an isolated board over USB is the recovery route if it was lost. |
| Wi-Fi works, but I²C is offline | Whether AA02 frames arrive | Normal on USB alone. In service, stop writes and have the installer check the isolated harness, module identity and fit. |
| Error 30272 appears | Time and recurrence | The controller reports that a device is missing from the I²C bus. A stored event can predate installation. If new events recur, restore the original module and seek service. |
| CRC, watchdog or overflows keep rising | Changes between readings | Record counter changes and uptime without resetting the device. Compare with the prior working build. Have the installer inspect the isolated connection. |
| A setting reverts or stays unknown | Controller readback | Allow a full polling cycle. Some parameters are polled only initially. Use **Alle Register aktualisieren** once if needed. Avoid repeated writes. |
| Graphs are blank | Current reading and Recorder | Verify the entity ID and history settings. Time series need new samples. |
| Missing cards or entities | Resource URL and prefix | Use the [dashboard checklist](dashboard.md#match-entity-ids). The native YAML works without JavaScript resources. |

If the heater behaves unexpectedly or reports a fresh protective fault, stop remote changes. Do not clear faults, change limits or use relay tests to make the warning disappear. Consult the installer and the manufacturer instructions. The [rollback guide](getting-started.md#updates-and-rollback) covers restoration.

## A useful bug report

Include the exact appliance model, AA09 PCB revision, firmware commit, ESPHome and Home Assistant versions, whether the fault occurs on USB or after installation, and the change in relevant counters over a measured interval. A short redacted log is enough. Remove network names, addresses, serials, labels, passwords and keys. Do not attach a firmware binary or the ESPHome build directory.

[Report a problem](https://github.com/ressl/aa09/issues/new/choose) · [Private security contact](../SECURITY.md)
