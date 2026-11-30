"""Pack the Windows addon with the NVSE directory at the archive root."""
from pathlib import Path
from sys import argv
from zipfile import ZIP_DEFLATED, ZipFile

bridge = Path(__file__).resolve().parent
output = Path(argv[1])
target = output / "TTWVR-Physical-Walking.zip"
files = {
    "NVSE/Plugins/TTWVRWebcamWalk.dll": output / "TTWVRWebcamWalk.dll",
    "NVSE/Plugins/TTWVRPhysicalWalking.ini": bridge / "TTWVRPhysicalWalking.ini",
    "docs/TTWVR-Physical-Walking/LICENSE.txt": bridge.parent / "LICENSE",
}
temporary = target.with_suffix(".tmp")
with ZipFile(temporary, "w", compression=ZIP_DEFLATED) as archive:
    for name, source in files.items():
        archive.write(source, name)
temporary.replace(target)
print(target)
