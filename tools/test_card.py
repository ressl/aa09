"""Exercise the built plugin against synthetic states, with no Home Assistant access."""

import argparse
import os
from pathlib import Path

from playwright.sync_api import sync_playwright

ROOT = Path(__file__).resolve().parents[1]
STYLE = """
body { margin:0; font-family:Arial,sans-serif; }
aa09-card { display:block; padding:14px; --success-color:#168674; --primary-color:#037985;
  --primary-text-color:#142e3a; --secondary-text-color:#47616a; --divider-color:#d3dfe3;
  background:#eef4f6; }
aa09-card.dark { --primary-text-color:#e9f1f5; --secondary-text-color:#b1c5ce; --divider-color:#354b54;
  background:#0a161d; --surface:#142831; --success-color:#4bceba; }
"""
HARNESS = """
async () => {
  customElements.define("ha-card", class extends HTMLElement {
    connectedCallback() {
      this.style.cssText = "border-radius:16px;background:var(--surface, white);border:1px solid var(--divider-color)";
    }
  });
  const strategy = customElements.get("ll-strategy-dashboard-aa09");
  const first = await strategy.generate({prefix:"demo"});
  const second = await strategy.generate({});
  const summary = first.views[0].sections[0].cards;
  window.card = document.createElement("aa09-card");
  document.body.append(card);
  card.setConfig(summary.find(c => c.type === "custom:aa09-card"));
  const states = {};
  const samples = {
    top: ["50.6","°C"], target: ["52.0","°C"], integral: ["44.2","°C"], mixed: ["213","L"],
    bus: ["on"], heater: ["off"], compressor: ["on"], fan: ["on"],
  };
  for (const [key, [state, unit]] of Object.entries(samples)) {
    const entity_id = card.ids[key];
    states[entity_id] = {entity_id, state, attributes:{unit_of_measurement:unit}};
  }
  window.hass = { states, language:"en", formatEntityState:s=>s.state+" "+s.attributes.unit_of_measurement };
  card.hass = hass;
  window.lastClick = null;
  document.addEventListener("hass-more-info", e => window.lastClick = e.detail.entityId);
  return [first.views.length, JSON.stringify(first).includes("stiebel_wwk_i_300_plus_"),
          JSON.stringify(second).includes("sensor.stiebel_wwk_i_300_plus_"), window.customCards.length,
          Object.values(card.ids)];
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--screenshots", action="store_true")
    args = parser.parse_args()
    with sync_playwright() as p:
        browser = p.chromium.launch(executable_path=os.getenv("AA09_CHROMIUM"))
        page = browser.new_page(device_scale_factor=2)
        errors = []
        page.on("pageerror", lambda exc: errors.append(str(exc)))
        page.set_content(f'<html lang="en"><style>{STYLE}</style><body></body></html>')
        page.add_script_tag(path=str(ROOT / "dist/aa09.js"), type="module")
        page.wait_for_function("!!customElements.get('aa09-card')")
        count, leaked, defaults, registered, ids = page.evaluate(HARNESS)
        assert (count, leaked, defaults, registered) == (4, False, True, 1)
        assert all(".demo_" in key for key in ids)
        assert page.locator("#top b").inner_text() == "50.6 °C"
        assert page.locator("#heater b").inner_text() == "Off"
        for width in (320, 420, 700):
            page.set_viewport_size({"width": width, "height": 650})
            for dark in (False, True):
                page.evaluate("dark => card.classList.toggle('dark', dark)", dark)
                assert page.evaluate("document.documentElement.scrollWidth <= innerWidth")
                assert page.evaluate("Array.from(card.shadowRoot.querySelectorAll('button'))"
                                     ".every(b => b.scrollWidth <= b.clientWidth)")
                if args.screenshots and width == 420:
                    name = "card-dark.png" if dark else "card.png"
                    page.locator("aa09-card").screenshot(path=ROOT / "docs/images" / name)
        page.locator("#top").focus()
        page.keyboard.press("Enter")
        assert page.evaluate("lastClick") == "sensor.demo_warmwasser_oben_bt21"
        page.evaluate("hass.states[card.ids.bus] = {state:'off'}; card.hass = hass")
        assert page.locator("#top b").inner_text() == "—"
        assert "lost" in page.locator("p").inner_text()
        page.evaluate("delete hass.states[card.ids.bus]; hass.language='de-CH'; card.hass=hass")
        assert page.locator("#bus").is_disabled()
        assert "Entitätspräfix" in page.locator("p").inner_text()
        page.evaluate("""card.setConfig({title:'<b>example</b>',entities:{top:'sensor.custom_top'}})""")
        assert page.locator("h2").inner_text() == "<b>example</b>"
        assert page.locator("#top").is_disabled()
        assert not errors, errors
        browser.close()
    print("Card and dashboard strategy passed the Chromium checks.")


if __name__ == "__main__":
    main()
