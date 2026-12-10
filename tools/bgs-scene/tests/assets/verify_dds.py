"""Read-only semantic verifier for dds_tests JSON and an explicitly supplied DDS.

No fixture writes, renderer, reference decoder, game discovery or CDB reads.
Native invocation: dds_tests --actual ROOT LOGICAL_DDS
"""
import argparse
import hashlib
import json
import struct
from pathlib import Path


def texture(document):
    return document["surfaces"][0]["diffuse"]


def metadata(t, header, dxgi, authority):
    assert t["header_bytes"] == header
    assert t["dxgi_format"] == dxgi
    assert t["srgb_tagged"] is (dxgi == 72)
    assert t["srgb_authority"] == authority
    raw = bytes.fromhex(t["raw_header_hex"])
    assert len(raw) == header and raw[:4] == b"DDS "
    if dxgi:
        assert struct.unpack_from("<5I", raw, 128) == (72, 3, 0, 1, 0)
    assert t["mips"][0]["source_offset"] == header
    end = header
    for mip in t["mips"]:
        assert mip["source_offset"] == end
        end += mip["size_bytes"]
    assert end == t["file_eof"] == t["source"]["size"]


def bc1_pixel(raw, width, x, y):
    at = 148 + ((y // 4) * ((width + 3) // 4) + x // 4) * 8
    c0, c1, indices = struct.unpack_from("<HHI", raw, at)

    def rgb(c):
        r, g, b = (c >> 11) & 31, (c >> 5) & 63, c & 31
        return [(r << 3) | (r >> 2), (g << 2) | (g >> 4), (b << 3) | (b >> 2), 255]

    a, b = rgb(c0), rgb(c1)
    if c0 > c1:
        colors = [a, b, [(2 * a[i] + b[i]) // 3 for i in range(3)] + [255],
                  [(a[i] + 2 * b[i]) // 3 for i in range(3)] + [255]]
    else:
        colors = [a, b, [(a[i] + b[i]) // 2 for i in range(3)] + [255], [0, 0, 0, 0]]
    return at, colors[(indices >> (2 * ((y % 4) * 4 + x % 4))) & 3]


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--synthetic-log", required=True, type=Path)
    p.add_argument("--actual-log", required=True, type=Path)
    p.add_argument("--source", required=True, type=Path)
    a = p.parse_args()
    synthetic = json.loads(a.synthetic_log.read_text(encoding="utf-8"))
    actual = json.loads(a.actual_log.read_text(encoding="utf-8"))
    assert synthetic["ok"] and actual["ok"]
    authority = "observed DXGI_FORMAT_BC1_UNORM_SRGB (72)"
    positive = texture(synthetic["positive"]["asset"])
    metadata(positive, 148, 72, authority)
    legacy = texture(synthetic["legacy"])
    metadata(legacy, 128, 0, "diffuse-role preview policy, not a legacy header tag")
    assert [m["source_offset"] for m in positive["mips"]] == [148, 164, 172, 180]
    t = texture(actual["actual"]["asset"])
    metadata(t, 148, 72, authority)
    raw = a.source.read_bytes()
    assert len(raw) == 699212
    digest = hashlib.sha256(raw).hexdigest()
    assert digest == "38b65e19984ca6e918ae57cf83e4ee7bb69baab4494134f805f4ff0e61ec2ec2"
    assert t["source"]["sha256"] == digest
    assert bytes.fromhex(t["raw_header_hex"]) == raw[:148]
    assert struct.unpack_from("<5I", raw, 128) == (72, 3, 0, 1, 0)
    height, width = struct.unpack_from("<2I", raw, 12)
    assert height == width == t["width"] == t["height"] == 1024
    assert struct.unpack_from("<I", raw, 28)[0] == len(t["mips"]) == 11
    end = 148
    for level, mip in enumerate(t["mips"]):
        side = max(1, 1024 >> level)
        pitch = ((side + 3) // 4) * 8
        size = pitch * ((side + 3) // 4)
        assert mip == {"width": side, "height": side, "row_pitch": pitch,
                       "source_offset": end, "size_bytes": size}
        end += size
    assert end == len(raw) and end - 148 == 699064
    for probe in actual["actual"]["probes"]:
        u, v = probe["source_uv"]
        x, y = int((u % 1) * width), int((v % 1) * height)
        assert probe["texel"] == [x, y]
        offset, color = bc1_pixel(raw, width, x, y)
        assert probe["source_offset"] == offset and probe["encoded_rgba"] == color
    assert actual["actual"]["source_unchanged"] is True
    print(json.dumps({"ok": True, "native_checks": synthetic["checks"],
                      "actual_sha256": digest, "header_bytes": 148, "payload_bytes": 699064,
                      "mips": t["mips"], "actual_probes": actual["actual"]["probes"],
                      "legacy_metadata_unchanged": True}))


if __name__ == "__main__":
    main()
