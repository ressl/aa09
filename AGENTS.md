# Working on ResslCore AA09

Read the [contribution guide](CONTRIBUTING.md) and [hardware overview](hardware/README.md). Work from the checked-in sources. The firmware is in `esphome/`, dashboard sources in `homeassistant/` and KiCad sources in `hardware/`.

- Keep the source component, configuration, [entity reference](docs/entities.md) and [dashboard](homeassistant/dashboard.yaml) consistent. Rebuild `dist/aa09.js` with `uv run python tools/bundle.py`.
- Use the disposable [firmware test](tools/test_firmware.py) and browser fixtures. Never read a user's secrets into a test fixture or store compiled device images in Git.
- Keep documentation and CI checks offline from the appliance. Label bench tests and hardware observations separately. Review changes to timeouts, controller writes and bus arbitration carefully.
- For hardware changes, review [manufacturing notes](docs/manufacturing.md) and distinguish historical fabrication assets from new exports.
- Run the [local checks](CONTRIBUTING.md#local-checks) and report which tests were actually performed.
