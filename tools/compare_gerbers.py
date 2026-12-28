"""Compare a new KiCad 10 plot with the historical Rev 1.2 manufacturing archive."""

import argparse
import json
import re
from pathlib import Path
from zipfile import ZipFile

REFERENCE = Path(__file__).resolve().parents[1] / "hardware/jlcpcb/wwk-aa09-esp32c6_gerbers.zip"
HEADER = re.compile(r"^(?:(?:G04 #@! |; #@! |%)TF\.(?:GenerationSoftware|CreationDate),"
                    r"|G04 Created by KiCad \(PCBNEW |; DRILL file KiCad )")
REVISION = re.compile(r"^((?:G04 #@! |%)TF\.ProjectId,[^,]+,[^,]+,)[^*]+(\*%?)$")


def normalized(name, data):
    if name.endswith(".gbrjob"):
        job = json.loads(data)
        del job["Header"]["GenerationSoftware"]["Version"]
        del job["Header"]["CreationDate"]
        del job["GeneralSpecs"]["ProjectId"]["Revision"]
        return job
    return [REVISION.sub(r"\1\2", line) for line in data.decode().splitlines() if not HEADER.match(line)]


def compare(folder):
    with ZipFile(REFERENCE) as archive:
        expected = set(archive.namelist())
        actual = {item.name for item in folder.iterdir() if item.is_file()}
        if expected != actual:
            raise SystemExit(f"Missing files: {sorted(expected - actual)}. Extra files: {sorted(actual - expected)}")
        changed = [
            name for name in sorted(expected)
            if normalized(name, archive.read(name)) != normalized(name, (folder / name).read_bytes())
        ]
    if changed:
        raise SystemExit(f"Changed production data, review before ordering: {', '.join(changed)}")
    print(f"All {len(expected)} production files match after normalizing KiCad version, date and revision.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    compare(parser.parse_args().directory)
