# -*- coding: utf-8 -*-
"""Index the static base records of a Starfield plugin: formID -> signature, EDID, MODL.

Read-only single pass with mmap. Only the signatures that can carry a renderable
model path are kept (STAT/MSTT/TREE/FLOR/GRAS/ACTI/FURN/DOOR/ADDN/TERM/CONT/IDLM).

  python -X utf8 -I -B scan_bases.py --out bases.json
"""
from __future__ import annotations

import argparse
import json
import mmap
import os
import struct
import sys
import zlib
from pathlib import Path

ESM = Path(os.environ.get("BGS_STARFIELD_ESM", "Starfield.esm"))
COMPRESSED = 0x00040000
BASE_SIGS = {b"STAT", b"MSTT", b"TREE", b"FLOR", b"GRAS", b"ACTI", b"FURN",
             b"DOOR", b"ADDN", b"TERM", b"CONT", b"IDLM", b"PKIN", b"BNDS"}


def subrecords(buf, start, end):
    i = start
    big = None
    while i + 6 <= end:
        sig = buf[i:i + 4]
        size = struct.unpack_from("<H", buf, i + 4)[0]
        i += 6
        if sig == b"XXXX" and size == 4:
            big = struct.unpack_from("<I", buf, i)[0]
            i += 4
            continue
        if big is not None:
            size, big = big, None
        yield sig, i, size
        i += size


def scan(path: Path) -> dict:
    f = open(path, "rb")
    mm = mmap.mmap(f.fileno(), 0, access=mmap.ACCESS_READ)
    n = len(mm)
    _sig, hdr_size = struct.unpack_from("<4sI", mm, 0)
    bases: dict[str, dict] = {}
    stats = {"records": 0, "bases": 0, "with_model": 0}

    def body_bytes(start: int, size: int, flags: int) -> bytes:
        raw = mm[start:start + size]
        if flags & COMPRESSED:
            return zlib.decompress(raw[4:])
        return raw

    def walk(start: int, end: int) -> None:
        off = start
        while off + 24 <= end:
            sig = mm[off:off + 4]
            if sig == b"GRUP":
                size, _label, _gtype = struct.unpack_from("<I4si", mm, off + 4)
                walk(off + 24, off + size)
                off += size
                continue
            size, flags, formid = struct.unpack_from("<III", mm, off + 4)
            stats["records"] += 1
            if sig in BASE_SIGS:
                bb = body_bytes(off + 24, size, flags)
                edid = None
                modl = None
                for sg, o, sz in subrecords(bb, 0, len(bb)):
                    if sg == b"EDID" and edid is None:
                        edid = bytes(bb[o:o + sz]).split(b"\0", 1)[0].decode("latin-1")
                    elif sg in (b"MODL", b"MOD2", b"MOD3", b"MOD4") and modl is None:
                        modl = bytes(bb[o:o + sz]).split(b"\0", 1)[0].decode("latin-1")
                if not mm[off + 4:off + 8] or size:
                    pass
                entry = {"sig": sig.decode("latin-1"), "edid": edid, "modl": modl}
                bases[f"0x{formid:08X}"] = entry
                stats["bases"] += 1
                if modl:
                    stats["with_model"] += 1
            off += 24 + size

    walk(24 + hdr_size, n)
    mm.close()
    f.close()
    return {"bases": bases, "stats": stats}


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--esm", type=Path, default=ESM)
    ap.add_argument("--out", type=Path, default=Path("bases.json"))
    a = ap.parse_args()
    data = scan(a.esm)
    a.out.write_text(json.dumps({"schema": "starfield-static-bases/v1",
                                 "esm": str(a.esm), **data}), encoding="utf-8")
    print(json.dumps(data["stats"]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
