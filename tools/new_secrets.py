"""Create credentials for one board without printing or overwriting them."""

import base64
import os
import secrets
from pathlib import Path

import yaml


def main():
    folder = Path(__file__).resolve().parents[1] / "esphome"
    values = yaml.safe_load((folder / "secrets.yaml.example").read_text())
    values.update(
        api_encryption_key=base64.b64encode(secrets.token_bytes(32)).decode(),
        web_password=secrets.token_urlsafe(24),
        fallback_ap_password=secrets.token_urlsafe(24),
    )
    path = folder / "secrets.yaml"
    try:
        fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_EXCL, 0o600)
    except FileExistsError:
        raise SystemExit("Kept existing esphome/secrets.yaml. Edit it locally.") from None
    with os.fdopen(fd, "w") as stream:
        yaml.safe_dump(values, stream, sort_keys=False)
    print("Created esphome/secrets.yaml. Set wifi_ssid and wifi_password before flashing.")


if __name__ == "__main__":
    main()
