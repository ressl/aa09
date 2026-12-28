# Contributing to ResslCore AA09

English and German contributions are welcome. For compatibility reports, give the appliance model, radio part number, PCB revision and controller version. Please avoid photos of identification labels. Keep observations from real hardware separate from host tests and simulations.

Read the [code of conduct](CODE_OF_CONDUCT.md) and [security policy](SECURITY.md). Do not run relay tests, change installer settings or send live commands to demonstrate a software fix. Use synthetic data or an isolated test rig.

## Local checks

Install [uv](https://docs.astral.sh/uv/), Node.js, Git, a C++17 compiler and KiCad 10. The CLI build is tested with Python 3.13 on Apple Silicon. CI also checks Python 3.14 on Linux. From the repository root, run the following.

```sh
uv sync --locked --python 3.13
uv run ruff check .
uv run python tools/entities.py
uv run python tools/check.py
uv run python tools/bundle.py --check
node --check dist/aa09.js
uv run playwright install --only-shell chromium
uv run python tools/test_card.py
uv run python tools/test_firmware.py --compile
(cd esphome && ../.venv/bin/python -m unittest discover -s tests -v)
mkdir -p build
c++ -std=c++17 -Iesphome/tests/host esphome/tests/host/regression.cpp -o build/regression
build/regression
uv audit --locked
```

The full build runs in a temporary directory with disposable credentials and deletes the images on exit. Omit `--compile` for code generation only. The host suite covers parsing, samples, writes, batch updates, stop requests and timers. It cannot verify physical bus timing or ISR behavior. See [test coverage](esphome/tests/README.md) and the [known upstream advisory](SECURITY.md#maintenance).

- **Firmware** — Edit the C6 YAML or the local component. Rebuild the reference with `uv run python tools/entities.py --write`. Preserve the existing names unless you include a migration plan. Exercise bounds, stale reads, lost acknowledgments and failure to confirm writes.
- **Dashboard** — Edit `homeassistant/dashboard.yaml` and `homeassistant/aa09.js`. Run `uv run python tools/bundle.py` to update the single-file distribution. Check keyboard navigation, long labels, missing states and narrow layouts. To refresh the mock previews use `uv run python tools/test_card.py --screenshots`.
- **Hardware** — Follow [the KiCad checks](docs/manufacturing.md#verify-and-regenerate). Keep the original production files together. A new revision deserves a new export directory, manufacturing checksums and explicit notes about pinout or mechanical changes.
- **Documentation** — Verify relative links and update `llms.txt`. The pinned [shared project check](https://github.com/ressl/.github/tree/9b3abcb83ca5d36ce42f20208f8bea1dc4857e49/project-checks) reads the Git index. Stage your docs before running its `check.py --write`, then stage the updated index file.
- **Privacy** — Check `git diff --cached` and run `gitleaks git --pre-commit --staged --redact` before committing. Do not include device storage, `.esphome`, secrets, firmware binaries, private network data or trace captures.

## Pull requests and releases

Work on a branch. Include verification results, known limitations, diagrams or redacted visuals where helpful, and any effect on existing installations. GitHub runs **Required tests** and **Project checks**. The HACS validator checks the dashboard plugin. The device uses the native ESPHome integration, so Hassfest integration validation is outside the plugin's scope.

Publish a semantic software tag such as `v0.1.0` only after validating that revision. Use a separate PCB revision number. The release workflow attaches the plugin, dashboard, schematic and matching manufacturing files. For public releases it also invokes the shared verification workflow to add a source archive, SPDX inventory, checksums and attestation. A manual verification run creates a short-lived preview without publishing. Never distribute a configured firmware binary.
