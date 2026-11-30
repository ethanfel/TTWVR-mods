# SPDX-License-Identifier: GPL-3.0-only
import hashlib
import os
from pathlib import Path
from native_grip import with_canteen_grip
from zipfile import ZIP_DEFLATED, ZipFile

root = Path(__file__).resolve().parents[1]
build = root / "build"
name = "TTWVRPhysicalCanteen"
source = os.environ.get("TTWVR_DATA")
if not source:
    raise SystemExit("Set TTWVR_DATA to the installed TTWVR 1.1.9 TTWVR.dat to build the release ZIP.")
stock = Path(source).read_bytes()
# The ZIP replaces the entire pack in the mod manager. Build this release
# only from its matching upstream pack so newer host resources survive.
if hashlib.sha256(stock).hexdigest() != "5890a2c7c83b60d6446c66dfee40417ba56e22ef7aec89b266c30fc7d0e9e7b2":
    raise SystemExit("Use the original TTWVR.dat from the TTWVR 1.1.9 archive.")
native = with_canteen_grip(stock, (root / "assets/canteen-grip.txt").read_bytes())
with ZipFile(build / "TTWVR-Physical-Canteen-1.1.9-r2.zip", "w", ZIP_DEFLATED) as archive:
    archive.write(build / f"{name}.esp", f"{name}.esp")
    archive.write(build / f"{name}.dll", f"NVSE/Plugins/{name}.dll")
    archive.write(root / f"assets/{name}.ini", f"NVSE/Plugins/{name}.ini")
    archive.writestr("NVSE/Plugins/TTWVR/TTWVR.dat", native)
    for file in ("README.md", "LICENSE"):
        archive.write(root / file, file)
