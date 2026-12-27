"""Generate independent legacy BMP/DP/DR golden fixtures for M0.

This script intentionally does not import or compile any production code. It
encodes the legacy on-disk contract from docs/reference/contracts/dataset-formats.md
using explicit little-endian offsets, then writes 3-row tight-row fixtures for
widths 3, 4 and 1919 under tests/fixtures/legacy/.
"""

from pathlib import Path
import struct

HEIGHT = 3
WIDTHS = (3, 4, 1919)
OUT_DIR = Path(__file__).resolve().parent / "fixtures" / "legacy"

COLOR_W3 = (
    ((0x11, 0x22, 0x33, 0x44), (0x55, 0x66, 0x77, 0x88), (0x99, 0xAA, 0xBB, 0xCC)),
    ((0x12, 0x34, 0x56, 0x78), (0x21, 0x43, 0x65, 0x87), (0x0F, 0x1E, 0x2D, 0x3C)),
    ((0xF0, 0xE1, 0xD2, 0xC3), (0xB4, 0xA5, 0x96, 0x87), (0x78, 0x69, 0x5A, 0x4B)),
)

DR_Z_CYCLE = (0x0000, 0x3400, 0x3800, 0x3C00)  # 0.0, 0.25, 0.5, 1.0


def rgba_pixel(width, row, col):
    if width == 3:
        return COLOR_W3[row][col]
    r = (col * 13 + row * 41 + 0x11) & 0xFF
    g = (col * 29 + row * 67 + 0x22) & 0xFF
    b = (col * 47 + row * 83 + 0x33) & 0xFF
    a = (col * 5 + row * 17 + 0x44) & 0xFF
    return (r, g, b, a)


def dp_texel(width, row, col):
    last = width - 1
    if row == 0 and col == 0:
        return 0x00000000
    if row == 0 and col == last:
        return 0xAB123456
    if row == 1 and col == width // 2:
        return 0x55FFFFFF
    if row == 2 and col == 0:
        return 0x12ABCDEF
    if row == 2 and col == last:
        return 0xE1000000
    stencil = (0x11 + row * 0x31 + col * 0x07) & 0xFF
    depth = (col * 7919 + row * 104729 + 0x0F0F0F) & 0xFFFFFF
    return (stencil << 24) | depth


def dr_pixel(width, row, col):
    z = DR_Z_CYCLE[(row * width + col) % len(DR_Z_CYCLE)]
    return (0x7BFF, 0xFBFF, z, 0x1234)


def make_bmp(width, height):
    e = 4 - ((width * 3) % 4)
    img_size = (3 * width + e) * height
    header = struct.pack(
        "<2sIIIIiiHHIIiiII",
        b"BM",
        img_size + 54,
        0,
        54,
        40,
        width,
        -height,
        1,
        24,
        0,
        img_size,
        0x03C3,
        0x03C3,
        0,
        0,
    )
    assert len(header) == 54
    payload = bytearray()
    for row in range(height):
        for col in range(width):
            r, g, b, _a = rgba_pixel(width, row, col)
            payload.extend((b, g, r))
    return header + payload


def make_dp(width, height):
    min_val = 1.0
    max_val = 0.0
    payload = bytearray()
    for row in range(height):
        for col in range(width):
            texel = dp_texel(width, row, col)
            depth = texel & 0xFFFFFF
            value = depth / 16777215.0
            if value < min_val:
                min_val = value
            if value > max_val:
                max_val = value
            payload.extend((depth & 0xFF, (depth >> 8) & 0xFF, (depth >> 16) & 0xFF))
    header = struct.pack(
        "<2sIiiffHi",
        b"DP",
        28 + 3 * width * height,
        width,
        height,
        min_val,
        max_val,
        24,
        28,
    )
    assert len(header) == 28
    return header + payload


def make_dr(width, height):
    min_val = 1.0
    max_val = 0.0
    payload = bytearray()
    for row in range(height):
        for col in range(width):
            _x, _y, z_bits, _a = dr_pixel(width, row, col)
            value = struct.unpack("<e", struct.pack("<H", z_bits))[0]
            if value < min_val:
                min_val = value
            if value > max_val:
                max_val = value
            payload.extend(struct.pack("<H", z_bits))
    header = struct.pack(
        "<2sIiiffHi",
        b"DR",
        28 + 2 * width * height,
        width,
        height,
        min_val,
        max_val,
        16,
        28,
    )
    assert len(header) == 28
    return header + payload


def main():
    OUT_DIR.mkdir(parents=True, exist_ok=True)
    for width in WIDTHS:
        (OUT_DIR / f"bmp_w{width}_tight.bmp").write_bytes(make_bmp(width, HEIGHT))
        (OUT_DIR / f"dp_w{width}_tight.depth.raw").write_bytes(make_dp(width, HEIGHT))
        (OUT_DIR / f"dr_w{width}_tight.depth.raw").write_bytes(make_dr(width, HEIGHT))
    print(f"wrote legacy goldens for widths {WIDTHS} to {OUT_DIR}")


if __name__ == "__main__":
    main()
