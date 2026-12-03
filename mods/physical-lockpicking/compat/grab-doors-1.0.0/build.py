"""Build the optional MO2/Fluorine overlay from the Grab Doors 1.0.0 source archive."""
import argparse
import hashlib
from pathlib import Path
import subprocess
import tempfile
from zipfile import ZIP_DEFLATED, ZipFile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path, help="Original TTWVR Grab Doors 1.0.0 zip")
    parser.add_argument("minhook", type=Path, help="MinHook source checkout")
    parser.add_argument("output", type=Path, help="Destination zip")
    args = parser.parse_args()
    here = Path(__file__).resolve().parent
    mh = args.minhook.resolve()
    with ZipFile(args.archive) as original, tempfile.TemporaryDirectory() as tmp:
        work = Path(tmp)
        source = original.read("source/grabdoors.cpp")
        if hashlib.sha256(source).hexdigest() != "aa1e7d99a6c092c05fc83d38b0c32389274f4c753f66477e3ed4b0b1f16494e3":
            raise SystemExit("Expected the Grab Doors 1.0.0 source")
        (work / "source").mkdir()
        (work / "source/grabdoors.cpp").write_bytes(source.replace(b"\r\n", b"\n"))
        subprocess.run(["patch", "--fuzz=0", "-p1", "-i", here / "grabdoors.patch"], cwd=work, check=True)
        objects = []
        for name in ("buffer", "hook", "trampoline", "hde/hde32"):
            obj = Path(name).stem + ".o"
            subprocess.run(["i686-w64-mingw32-gcc", "-O2", "-I", mh / "include", "-c", mh / "src" / (name + ".c"), "-o", obj], cwd=work, check=True)
            objects.append(obj)
        dll = work / "TTWVR Grab Doors.dll"
        subprocess.run(["i686-w64-mingw32-g++", "-std=c++17", "-O2", "-shared", "-static", "-s", "-I", mh / "include",
             "source/grabdoors.cpp", *objects, "-o", dll], cwd=work, check=True)
        with ZipFile(args.output, "w", ZIP_DEFLATED) as result:
            result.write(dll, "NVSE/Plugins/" + dll.name)
            result.write(here / "UseKey.txt", "NVSE/user_defined_functions/TTWVRLockKit/UseKey.txt")
            result.write(here / "README.md", "docs/GrabDoors-Lockpicking/README.md")
            result.writestr("docs/GrabDoors-Lockpicking/LICENSE-MinHook.txt", original.read("LICENSE-MinHook.txt"))


if __name__ == "__main__":
    main()
