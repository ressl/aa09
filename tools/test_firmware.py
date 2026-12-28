"""Validate or compile a disposable configuration without reading local secrets."""

import argparse
import shutil
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compile", action="store_true", help="Build the complete ESP32-C6 image")
    args = parser.parse_args()
    project = Path(__file__).resolve().parents[1]
    with TemporaryDirectory(prefix="aa09-") as temp:
        root = Path(temp)
        config = root / "esphome"
        config.mkdir()
        (root / "tools").mkdir()
        for name in ("wwk-i-300-c6.yaml", "secrets.yaml.example"):
            shutil.copy(project / "esphome" / name, config)
        shutil.copytree(
            project / "esphome/components", config / "components", ignore=shutil.ignore_patterns("__pycache__")
        )
        script = root / "tools/new_secrets.py"
        shutil.copy(project / "tools/new_secrets.py", script)
        subprocess.run([sys.executable, script], check=True, stdout=subprocess.DEVNULL)
        action = ["compile"] if args.compile else ["compile", "--only-generate"]
        subprocess.run(
            [sys.executable, "-m", "esphome", *action, "wwk-i-300-c6.yaml"], cwd=config, check=True
        )


if __name__ == "__main__":
    main()
