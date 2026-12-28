# Home Assistant dashboard

[Pair the ESPHome device](getting-started.md#pair-with-home-assistant) first. The board supplies the entities. Choose one dashboard installation below. Both use the same four views, with no site-specific helpers, solar forecast, smart relays, notification services or other custom cards required.

| View | What to look for |
| --- | --- |
| **Hot water** | Tank top (BT21), integral (BT22), target and estimated mixed water at 40 °C. Compare the last 24 hours with compressor, fan and heater activity. |
| **Settings** | Change Comfort and Eco targets or heating selections. Review the appliance clock, stored week and holiday period. Extra hot water and weekly program toggles ask for confirmation. |
| **Heat pump** | Compare inlet and refrigerant temperatures, pressure, valve position, superheat and runtimes. Inspect fault history without clearing it. |
| **Diagnostics** | Check the AA02 link, received and sent frames, CRC and retry counters, Wi-Fi signal, heap, CPU, uptime and controller firmware. |

> Settings can change the water heater. Number and selection edits can take effect immediately. Remove the Settings view from a native YAML copy for a monitoring dashboard. Hiding a card does not limit API access. Restrict access to the actual device and network. No expert unlock, relay test or fault reset appears on these dashboards.

## Option 1 · Native dashboard

1. Open [dashboard.yaml](../homeassistant/dashboard.yaml) and copy the entire file.
2. In Home Assistant select **Settings → Dashboards → Add dashboard**. Start with a new empty dashboard, name it **Hot water** and use a path such as `aa09-water`.
3. Open the new dashboard, select **Edit dashboard → ⋮ → Raw configuration editor** and replace the contents of this new dashboard with the copied YAML. Save and refresh. Avoid replacing a dashboard that already contains your own cards.
4. Check **Diagnostics** first. If entities are missing, compare the IDs below. History graphs populate as Home Assistant records data.

This copy is editable with the visual editor. It works without the JavaScript bundle. Keep a local copy of your edits when adopting a newer template.

## Option 2 · AA09 plugin

The plugin adds a compact card and a dashboard strategy. The strategy builds all four views from a short configuration and includes the compact card. Its generated views follow plugin updates. Use the native copy for per-card customization.

| Light theme | Dark theme |
| --- | --- |
| ![AA09 summary with simulated tank temperatures and compressor running](images/card.png) | ![The same AA09 summary with a dark background](images/card-dark.png) |

*Card preview with synthetic readings. Select a value or use Tab and Enter to open the entity details. The card hides live measurements when the controller link is lost. The controller's own history still appears in the graphs.*

### Install the module manually

1. Copy **[dist/aa09.js](../dist/aa09.js)** into `www/aa09.js` under your Home Assistant configuration folder. Create `www` if needed. Restart Home Assistant if this is the first time you have created that directory.
2. Enable advanced mode in your profile if necessary. Under **Settings → Dashboards → ⋮ → Resources** add `/local/aa09.js?v=1` as a **JavaScript module**. With YAML-managed resources, use that URL with type `module` in your existing resource list.
3. Refresh the browser. When you replace the file later, change the query string to `?v=2` and so on. Register only one copy of the module.

### Install from GitHub

[![Open in HACS](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=ressl&repository=aa09&category=plugin)

[Marketplace](https://www.home-assistant.io/integrations/marketplace/) and [HACS](https://www.hacs.xyz/docs/faq/private_repositories/) install the module directly from GitHub.

- **Home Assistant 2026.11 and later** — Open **Settings → Marketplace → Add from link**, connect GitHub if prompted and enter `https://github.com/ressl/aa09`. Choose **Dashboard** if asked. Install **ResslCore AA09** and refresh the browser.
- **Earlier Home Assistant with HACS** — Follow the button or use **HACS → ⋮ → Custom repositories**. Add the same GitHub URL under **Dashboard** (plugin), download it and reload the browser.

With automatic resource management the module is registered during installation. If you manage resources in YAML, use `/local/community/aa09/aa09.js` for Marketplace or `/hacsfiles/aa09/aa09.js` for HACS and bump a version query on updates. The plugin handles dashboard resources only. Provision the hardware separately.

### Create all four views

Paste this into the raw configuration editor of a **new, empty dashboard** after installing the module.

```yaml
strategy:
  type: custom:aa09
```

For another entity prefix, add `prefix: my_water_heater` beneath `type` at the same indentation. A strategy owns the view layout. To switch to a manually editable dashboard, create the native copy before removing the strategy.

### Add one card to an existing dashboard

Find **ResslCore AA09** in the card picker or use a manual card.

```yaml
type: custom:aa09-card
title: Hot water
prefix: stiebel_wwk_i_300_plus
```

Both settings are optional. Without a title, the card uses English or German based on the Home Assistant language. The full dashboard uses English headings and preserves the controller's German option labels. To handle an individually renamed sensor, override it in the card.

```yaml
type: custom:aa09-card
entities:
  top: sensor.my_tank_top
  bus: binary_sensor.my_aa02_link
```

The keys `top`, `target`, `integral`, `mixed` expect sensors. The keys `bus`, `compressor`, `heater`, `fan` expect binary sensors. Individual overrides apply to that card only.

## Match entity IDs

Open **Settings → Devices & services → ESPHome → Stiebel WWK-I 300 Plus**. Find **Warmwasser oben (BT21)**. The reference ID is `sensor.stiebel_wwk_i_300_plus_warmwasser_oben_bt21`. For `sensor.utility_room_warmwasser_oben_bt21`, set the plugin prefix to `utility_room` or replace `stiebel_wwk_i_300_plus_` with `utility_room_` throughout the native YAML. Do not change IDs on the device just to fit the template.

For duplicate IDs ending in `_2` or individually renamed entities, use the [entity reference](entities.md) and edit each affected ID in a native dashboard copy. If you see **Custom element doesn't exist**, verify the resource returns JavaScript, reload the frontend and check for duplicate registrations.
