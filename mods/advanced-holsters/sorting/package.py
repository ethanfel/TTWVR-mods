from pathlib import Path
import sys
from zipfile import ZIP_DEFLATED, ZipFile

data = Path(__file__).resolve().parent / "Data"
dll, output = map(Path, sys.argv[1:])
with ZipFile(output, "w", compression=ZIP_DEFLATED) as archive:
    for path in sorted(data.rglob("*")):
        if path.is_file():
            archive.write(path, path.relative_to(data))
    archive.write(dll, "NVSE/Plugins/" + dll.name)
with ZipFile(output) as archive:
    assert archive.testzip() is None
print(output)
