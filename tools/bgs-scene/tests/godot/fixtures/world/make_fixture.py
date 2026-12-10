"""Regenerate the minimal binary-glTF fixture used by test_world_capture.py.

Two triangles, positions only, no textures: enough for the contract tests to check a
pinned world file's header/pin handling without shipping a real multi-megabyte world.
Run: python -X utf8 -B make_fixture.py
"""
import json
import struct
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "triangle.glb"

positions = [
    0.0, 0.0, 0.0,
    100.0, 0.0, 0.0,
    0.0, 100.0, 0.0,
    100.0, 0.0, 0.0,
    100.0, 100.0, 0.0,
    0.0, 100.0, 0.0,
]
vertex_bytes = b"".join(struct.pack("<3f", *positions[i:i + 3]) for i in range(0, len(positions), 3))
# Pad to a four-byte boundary before the next chunk alignment.
while len(vertex_bytes) % 4:
    vertex_bytes += b"\x00"

doc = {
    "asset": {"version": "2.0", "generator": "bgs-scene world-capture fixture"},
    "scene": 0,
    "scenes": [{"nodes": [0]}],
    "nodes": [{"mesh": 0, "name": "LAND_0_0_fixture"}],
    "meshes": [{"primitives": [{"attributes": {"POSITION": 0}}]}],
    "accessors": [{
        "bufferView": 0, "componentType": 5126, "count": 6, "type": "VEC3",
        "min": [0.0, 0.0, 0.0], "max": [100.0, 100.0, 0.0],
    }],
    "bufferViews": [{"buffer": 0, "byteOffset": 0, "byteLength": len(vertex_bytes)}],
    "buffers": [{"byteLength": len(vertex_bytes)}],
}
json_bytes = json.dumps(doc, separators=(",", ":")).encode("utf-8")
while len(json_bytes) % 4:
    json_bytes += b" "

total = 12 + 8 + len(json_bytes) + 8 + len(vertex_bytes)
glb = b"glTF" + struct.pack("<II", 2, total) + struct.pack("<I4s", len(json_bytes), b"JSON") + json_bytes \
    + struct.pack("<I4s", len(vertex_bytes), b"BIN\x00") + vertex_bytes
OUT.write_bytes(glb)
print("wrote", OUT, len(glb), "bytes")
