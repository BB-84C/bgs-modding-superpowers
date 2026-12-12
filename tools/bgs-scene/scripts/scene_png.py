"""Fast lossless PNG from the viewport's already-sRGB RGBA8 bytes."""
import struct
import zlib


def encode_fast_png(rgba, width, height):
    stride = width * 4
    if width < 1 or height < 1 or len(rgba) != stride * height:
        raise ValueError("RGBA8 size differs from the viewport dimensions")
    scanlines = bytearray((stride + 1) * height)
    for y in range(height):
        offset = y * (stride + 1) + 1
        scanlines[offset:offset + stride] = rgba[y * stride:(y + 1) * stride]

    def chunk(kind, payload):
        data = kind + payload
        return struct.pack(">I", len(payload)) + data + struct.pack(">I", zlib.crc32(data))

    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(scanlines, 1)) + chunk(b"IEND", b""))
