"""Compare shipped page artwork to its bake, including all compressed mip levels."""
from pathlib import Path
import struct
import sys
from zipfile import ZipFile

import numpy as np


def verify(source, shipped):
    if source[84:88] != b"DXT1" or shipped[84:88] != b"DXT1":
        raise ValueError("Unsupported texture format")
    h, w = struct.unpack_from("<2I", source, 12)
    oh, ow = struct.unpack_from("<2I", shipped, 12)
    levels = struct.unpack_from("<I", shipped, 28)[0]
    assert (w, h, ow, oh, levels) == (1536, 768, 2048, 1024, 12)
    assert struct.unpack_from("<I", source, 28)[0] == 11
    si = oi = 128
    for level in range(levels):
        rows, cols = (h+3)//4, (w+3)//4
        out_rows, out_cols = (oh+3)//4, (ow+3)//4
        if level < 11:
            original = np.frombuffer(source, "<u8", rows*cols, si).reshape(rows, cols)
            si += rows*cols*8
        output = np.frombuffer(shipped, "<u8", out_rows*out_cols, oi).reshape(out_rows, out_cols)
        assert np.array_equal(original, output[:rows, :cols]), f"Mip {level} differs"
        oi += out_rows*out_cols*8
        h, w, oh, ow = (max(1, v//2) for v in (h, w, oh, ow))
    assert si == len(source) and oi == len(shipped)


if __name__ == "__main__":
    folder, package = map(Path, sys.argv[1:])
    with ZipFile(package) as output:
        present = {p for p in output.namelist() if p.startswith("textures/RBR/Print/")}
        count = len(present)
        for archive in sorted(folder.glob("*.zip")):
            with ZipFile(archive) as original:
                for name in original.namelist():
                    try:
                        verify(original.read(name), output.read(name))
                        present.remove(name)
                    except Exception as error:
                        raise AssertionError(f"Texture mismatch in {name}") from error
        assert count and not present, present
        print(f"Verified all original print blocks at every mip level on {count} spreads")
