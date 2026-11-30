"""Pack the original printed pixels in a power-of-two BC1 surface for Fallout."""
import struct

import numpy as np

PRINT_SIZE = (1536, 768)
TEXTURE_SIZE = (2048, 1024)
PRINT_U = PRINT_SIZE[0] / TEXTURE_SIZE[0]
PRINT_V = PRINT_SIZE[1] / TEXTURE_SIZE[1]


def pack_spread(data):
    height, width, _, depth, levels = struct.unpack_from("<5I", data, 12)
    if (data[:4] != b"DDS " or data[84:88] != b"DXT1" or
            (width, height) != PRINT_SIZE or levels != width.bit_length()):
        raise ValueError("Expected a complete mipmapped 1536 x 768 BC1 spread")

    dst_width, dst_height = TEXTURE_SIZE
    dst_levels = dst_width.bit_length()
    header = bytearray(data[:128])
    struct.pack_into("<5I", header, 12, dst_height, dst_width,
                     dst_width * dst_height // 2, depth, dst_levels)

    offset = 128
    output = [header]
    for level in range(dst_levels):
        if level < levels:
            rows, cols = (height + 3) // 4, (width + 3) // 4
            blocks = np.frombuffer(data, dtype="<u8", count=rows * cols,
                                   offset=offset).reshape(rows, cols)
            offset += rows * cols * 8
        # Keep every source block verbatim. Repeat the edge blocks into the
        # unused margin and the final 1x1 mip so filtering stays on the paper.
        dst_rows, dst_cols = (dst_height + 3) // 4, (dst_width + 3) // 4
        padded = np.pad(blocks, ((0, dst_rows - rows), (0, dst_cols - cols)), mode="edge")
        output.append(padded.tobytes())
        width, height = max(1, width // 2), max(1, height // 2)
        dst_width, dst_height = max(1, dst_width // 2), max(1, dst_height // 2)
    if offset != len(data):
        raise ValueError("Unexpected data after the spread's mip chain")
    return b"".join(output)
