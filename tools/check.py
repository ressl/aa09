"""Check the repository contents without any connection to a heat pump."""

import csv
import hashlib
import json
import re
import subprocess
from zipfile import ZipFile

import yaml
from entities import CONFIG, ROOT, SourceLoader, entity_map

FAB = ROOT / "hardware/jlcpcb"
STEM = "wwk-aa09-esp32c6"


def check_board():
    for line in (FAB / "SHA256SUMS").read_text().splitlines():
        digest, path = line.split()
        assert hashlib.sha256((FAB / path).read_bytes()).hexdigest() == digest, path

    def rows(name):
        with (FAB / name).open(newline="") as data:
            return list(csv.DictReader(data))

    parts = rows(f"{STEM}_JLCPCB_BOM.csv")
    placements = rows(f"{STEM}_JLCPCB_CPL.csv")
    originals = {row["Ref"]: row for row in rows("kicad_pos.csv")}
    refs = [ref for part in parts for ref in part["Designator"].split(",")]
    assert len(parts) == 25 and len(refs) == len(set(refs)) == len(placements) == 46
    assert set(originals) == set(refs) == {row["Designator"] for row in placements}
    assert all(re.fullmatch(r"C[0-9]+", row["LCSC Part #"]) for row in parts)
    for row in placements:
        ref = row["Designator"]
        assert row["Layer"] == "Top", ref
        offset = 1.5 if ref == "J3" else 0
        for axis in ("X", "Y"):
            delta = float(row[f"Mid {axis}"].removesuffix("mm")) - float(originals[ref][f"Pos{axis}"])
            assert abs(delta - (offset if axis == "X" else 0)) < 0.001, ref
        angles = {"U2": 180, "Q1": 180, "Q2": 180, "D4": 270, "D5": 0, "D6": 0, "D7": 0, "J3": 270}
        assert float(row["Rotation"]) == angles.get(ref, float(originals[ref]["Rot"]) % 360), ref
    with ZipFile(FAB / f"{STEM}_gerbers.zip") as archive:
        assert archive.testzip() is None
        assert len(archive.namelist()) == 16
        job = json.loads(archive.read(f"{STEM}-job.gbrjob"))["GeneralSpecs"]
        assert job["LayerNumber"] == 4 and job["BoardThickness"] == 1.6
        for suffix in ["F_Cu.gtl", "In1_Cu.g1", "In2_Cu.g2", "B_Cu.gbl", "PTH.drl", "NPTH.drl", "Edge_Cuts.gm1"]:
            assert archive.getinfo(f"{STEM}-{suffix}").file_size > 0
    print("Verified the Rev 1.2 manufacturing files and 46 top-side placements.")


def check_config():
    config = yaml.load(CONFIG.read_text(), Loader=SourceLoader)
    secrets = yaml.safe_load((ROOT / "esphome/secrets.yaml.example").read_text())
    assert set(re.findall(r"!secret (\w+)", CONFIG.read_text())) == set(secrets)
    assert config["api"]["encryption"]["key"] == "api_encryption_key"
    assert config["ota"] == [{"platform": "esphome", "encryption": {}}]
    assert config["web_server"]["ota"] is False and "captive_portal" not in config
    bus = config["stiebel_wwk_i2c"]
    assert (bus["sda_pin"], bus["scl_pin"], bus["own_address"]) == ("GPIO6", "GPIO7", 0x32)
    data = (ROOT / "homeassistant/dashboard.yaml").read_text()
    views = yaml.safe_load(data)["views"]
    assert len({v["path"] for v in views}) == len(views) == 4
    assert all(view["type"] == "sections" for view in views)
    assert "custom:" not in data
    known = entity_map()
    refs = set(re.findall(r"\b[a-z_]+\.[a-z0-9_]+\b", data.split("title:", 1)[1]))
    assert refs and refs <= known.keys(), refs - known.keys()
    for ref in refs:
        item = known[ref][1]
        assert not any(item.get(k) for k in ("critical", "expert_unlock", "bench_test")), ref
    plugin = json.loads((ROOT / "hacs.json").read_text())
    assert plugin["filename"] == "aa09.js" and (ROOT / "dist" / plugin["filename"]).is_file()
    print(f"Checked {len(refs)} native dashboard references against {len(known)} entities.")


def check_files():
    tracked = subprocess.check_output(["git", "ls-files", "-z"], cwd=ROOT).decode().strip("\0").split("\0")
    for filename in tracked:
        path = ROOT / filename
        assert not path.is_symlink(), path
        assert not re.search(
            r"(^|/)(secrets\.ya?ml|\.env.*|\.esphome|\.mcp-backups|__pycache__)(/|$)|\.(bin|elf|lck|pem|key)$",
            filename,
        ), path
        if path.suffix == ".md":
            for link in re.findall(r"\]\(([^)\s]+)\)", path.read_text()):
                if ":" in link or link.startswith("#"):
                    continue
                target = (path.parent / link.split("#")[0]).resolve()
                assert target.is_relative_to(ROOT) and target.exists(), (path, link)
        if filename.startswith(".github/") and filename.endswith(".yml"):
            yaml.safe_load(path.read_text())
    print("Checked local Markdown links, GitHub YAML and tracked paths.")


if __name__ == "__main__":
    check_board()
    check_config()
    check_files()
