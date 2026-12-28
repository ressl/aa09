# Security and safe operation

Report concerns privately to [Robert Ressl](mailto:rr@ressl.ch) with the subject `AA09 security`. English and German are welcome. A [public encryption key](https://ressl.ch/pgp.txt) is available. Send the affected revision, the observed impact and the smallest safe example. Omit passwords, keys, raw logs, full dashboard exports, network details, QR labels and device identifiers.

For electrical faults or unexpected heating, stop remote changes and contact a qualified installer. A GitHub report is not a service call. The firmware's software stop cannot isolate power.

## Deployment

- Use unique credentials for each board. Limit Wi-Fi, fallback network, ESPHome API and web access to trusted devices. Avoid internet port forwards. The web interface uses HTTP digest authentication and has no transport encryption.
- Treat API access as permission to control the appliance. The temporary expert window and dashboard visibility rules are accident guards. Controls also exist outside the dashboard.
- Keep `secrets.yaml`, compiler caches, ESPHome storage files and all compiled images private. They may contain credentials. Reprovision a board and update paired clients if credentials are disclosed.
- Review changes to ESPHome, the toolchain, Home Assistant and the dashboard module before installing. Only load JavaScript from a source you trust.

## Maintenance

Report issues against the current main branch and name the affected version. GitHub Dependabot checks the dependency graph and proposes updates. CI scans Git history using Gitleaks and audits the Python dependency lock with `uv audit --locked`. These checks do not cover every embedded library, electrical risk or appliance behavior.

**Build-tool advisory, 27 December 2026.** ESPHome 2026.12.2 pins Pillow 13.0.0. [GHSA-rr9w-vmjp-9cg9](https://github.com/advisories/GHSA-rr9w-vmjp-9cg9) affects Pillow ImageMath. This project uses no ImageMath expressions. Pillow runs in the build environment and is absent from the MCU application. The audit reports the finding. Only this advisory may pass the required gate while upstream has no fixed version. The gate fails when a fix is available or another finding appears. Recheck the lock and remove the temporary exception when updating ESPHome.
