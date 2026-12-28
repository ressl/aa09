// ResslCore AA09 by Robert Ressl · MIT · https://aa09.ressl.ch
// tools/bundle.py provides the native dashboard as AA09_DASHBOARD.
const defaultPrefix = "stiebel_wwk_i_300_plus";
const suffixes = {
  top: "sensor.warmwasser_oben_bt21",
  target: "sensor.aktive_solltemperatur",
  integral: "sensor.warmwasser_integral_bt22",
  mixed: "sensor.mischwasser_40_degc",
  bus: "binary_sensor.i2c_bus_online",
  compressor: "binary_sensor.verdichter",
  heater: "binary_sensor.e_heizstab",
  fan: "binary_sensor.luefter",
};
const labels = {
  en: {
    title: "Hot water", top: "Tank top", target: "Target", integral: "Integral", mixed: "Water at 40 °C",
    bus: "Controller", compressor: "Compressor", heater: "Heater", fan: "Fan",
    online: "Online", offline: "Offline", missing: "Unavailable", on: "On", off: "Off",
    stale: "Controller link lost. Live readings hidden.", setup: "Check the entity prefix or ESPHome connection.",
  },
  de: {
    title: "Warmwasser", top: "Dom", target: "Sollwert", integral: "Integral", mixed: "Wasser bei 40 °C",
    bus: "Steuerung", compressor: "Verdichter", heater: "Heizstab", fan: "Lüfter",
    online: "Online", offline: "Offline", missing: "Nicht verfügbar", on: "Ein", off: "Aus",
    stale: "Verbindung zur Steuerung verloren. Messwerte ausgeblendet.",
    setup: "Entitätspräfix und ESPHome-Verbindung prüfen.",
  },
};

function prefixFor(config) {
  const prefix = config.prefix ?? defaultPrefix;
  if (typeof prefix !== "string" || !/^[a-z0-9]+(?:_[a-z0-9]+)*$/.test(prefix)) {
    throw new Error("AA09 prefix must be an entity prefix without domain or trailing underscore.");
  }
  return prefix;
}

function entityIds(config) {
  const prefix = prefixFor(config);
  const ids = {};
  for (const [key, pattern] of Object.entries(suffixes)) {
    const [domain, name] = pattern.split(".");
    const id = config.entities?.[key] ?? domain + "." + prefix + "_" + name;
    if (typeof id !== "string" || !id.startsWith(domain + ".") || !/^[a-z_]+\.[a-z0-9_]+$/.test(id)) {
      throw new Error("Check the AA09 entity ID for " + key);
    }
    ids[key] = id;
  }
  return ids;
}

// All strings supplied by a device or a user go through textContent.
const layout = document.createElement("template");
layout.innerHTML = `
<style>
  :host { display:block; container-type:inline-size; }
  ha-card { display:block; padding:20px; color:var(--primary-text-color); }
  header, .row { display:flex; align-items:center; gap:10px; justify-content:space-between; }
  header { margin-bottom:18px; flex-wrap:wrap; }
  .brand { font-size:11px; letter-spacing:1.7px; font-weight:650; color:var(--secondary-text-color); }
  h2 { margin:4px 0 0; font-weight:550; line-height:1.25; font-size:21px; overflow-wrap:anywhere; }
  button { appearance:none; font:inherit; color:inherit; border:none; background:none;
           border-radius:12px; cursor:pointer; min-height:44px; padding:8px; min-width:0; }
  button:focus-visible { outline:3px solid var(--primary-color); outline-offset:2px; }
  button:enabled:hover { background-color:color-mix(in srgb,currentColor 8%,transparent); }
  button:disabled { cursor:default; }
  button > span { display:block; font-size:13px; line-height:1.3; color:var(--secondary-text-color); }
  b { font-weight:550; display:block; font-size:19px; line-height:1.4; font-variant-numeric:tabular-nums; }
  .metrics { display:grid; grid-template-columns:1fr 1fr; gap:6px; }
  .metrics button { text-align:start; padding:12px; overflow-wrap:anywhere; }
  .metrics button:first-child { background:color-mix(in srgb,#159995 13%,transparent); }
  .metrics button:nth-child(2) { background:color-mix(in srgb,#d78a25 13%,transparent); }
  .metrics button:nth-child(-n+2) b { font-size:clamp(21px,7.4cqw,34px); letter-spacing:-.6px; }
  .machines { border-top:1px solid var(--divider-color); padding-top:10px; margin-top:8px;
              display:grid; grid-template-columns:repeat(3,1fr); gap:2px; }
  .machines button { padding:8px 2px; overflow-wrap:anywhere; }
  .machines b, #bus b { font-size:14px; }
  .machines b::before, #bus b::before { content:""; display:inline-block; width:8px; height:8px;
     margin-inline-end:6px; border-radius:50%; background:var(--disabled-text-color,#888); }
  #bus[data-active="true"] b::before, button[data-active="true"] b::before { background:var(--success-color,#129887); }
  #bus { text-align:end; }
  #bus[data-active="false"] b::before { background:var(--warning-color,#cc7400); }
  p { margin:0 0 14px; font-size:14px; line-height:1.4; }
  @container (max-width:350px) {
    ha-card { padding:12px; }
    .metrics button { padding:8px; }
    .machines button span { font-size:12px; }
  }
</style>
<ha-card>
  <header><div><div class="brand">RESSLCORE · AA09</div><h2></h2></div></header>
  <p hidden role="status"></p>
  <div class="metrics"></div>
  <div class="machines"></div>
</ha-card>`;

class AA09Card extends HTMLElement {
  static getStubConfig() { return { prefix: defaultPrefix }; }
  getCardSize() { return 6; }
  getGridOptions() { return { columns: 12, rows: "auto", min_columns: 6 }; }

  constructor() {
    super();
    const root = this.attachShadow({ mode: "open" });
    root.append(layout.content.cloneNode(true));
    this.heading = root.querySelector("h2");
    this.notice = root.querySelector("p");
    this.fields = {};
    for (const key of Object.keys(suffixes)) {
      const container = key === "bus" ? "header" : suffixes[key].startsWith("sensor.") ? ".metrics" : ".machines";
      const button = document.createElement("button");
      button.type = "button";
      button.id = key;
      const name = document.createElement("span");
      const value = document.createElement("b");
      button.append(name, value);
      button.addEventListener("click", () => this.dispatchEvent(new CustomEvent("hass-more-info", {
        detail: { entityId: this.ids[key] }, bubbles: true, composed: true,
      })));
      root.querySelector(container).append(button);
      this.fields[key] = { button, name, value };
    }
  }

  setConfig(config) {
    this.ids = entityIds(config);
    this.config = config;
    this.previous = null;
    if (this.current) this.hass = this.current;
  }

  set hass(hass) {
    this.current = hass;
    if (!this.ids) return;
    const locale = hass.locale?.language || hass.language || "en";
    const states = Object.values(this.ids).map(id => hass.states[id]);
    const inputs = [locale, hass.locale, ...states];
    if (this.previous && inputs.every((item, i) => item === this.previous[i])) return;
    this.previous = inputs;
    const t = labels[locale.split("-")[0]] ?? labels.en;
    this.heading.textContent = this.config.title ?? t.title;
    const bus = hass.states[this.ids.bus]?.state;
    const online = bus === "on";
    this.notice.hidden = online;
    this.notice.textContent = online ? "" : bus === "off" ? t.stale : t.setup;
    for (const [key, id] of Object.entries(this.ids)) {
      const { button, name, value } = this.fields[key];
      const item = hass.states[id];
      const raw = item?.state;
      const valid = !!raw && !["unknown", "unavailable"].includes(raw) && (online || key === "bus");
      name.textContent = t[key];
      button.disabled = !item;
      button.dataset.active = String(valid && raw === "on");
      if (!valid) value.textContent = key === "bus" ? t.missing : "—";
      else if (key === "bus") value.textContent = online ? t.online : t.offline;
      else if (id.startsWith("binary_sensor.")) value.textContent = raw === "on" ? t.on : t.off;
      else value.textContent = hass.formatEntityState(item);
    }
  }
}

class AA09Dashboard extends HTMLElement {
  static registryDependencies = [];

  static async generate(config) {
    const prefix = prefixFor(config);
    const dashboard = JSON.parse(JSON.stringify(AA09_DASHBOARD).replaceAll(defaultPrefix + "_", prefix + "_"));
    const summary = dashboard.views[0].sections[0];
    // Preserve the status and history cards. The optional compact card takes
    // the place of the four tank tiles and three running-state tiles.
    const replaced = new Set(Object.values(entityIds({ prefix })));
    summary.cards = summary.cards.filter(card => !replaced.has(card.entity) && card.type !== "markdown"
      && card.heading !== "Running now");
    summary.cards.splice(1, 0, { type: "custom:aa09-card", prefix, grid_options: { columns: "full" } });
    return dashboard;
  }
}

if (!customElements.get("aa09-card")) {
  customElements.define("aa09-card", AA09Card);
  window.customCards = window.customCards || [];
  window.customCards.push({
    type: "aa09-card", name: "ResslCore AA09", preview: true,
    description: "Tank temperatures, available hot water and controller link.",
    documentationURL: "https://github.com/ressl/aa09/blob/main/docs/dashboard.md",
  });
}
if (!customElements.get("ll-strategy-dashboard-aa09")) {
  customElements.define("ll-strategy-dashboard-aa09", AA09Dashboard);
}
