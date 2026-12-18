# -*- coding: utf-8 -*-
"""Assemble a `bgs-scene-exterior-view/v1` job for a Starfield exterior.

The three inputs are the two outputs the exterior build already produces:

  --scene           directory with `meshes.json`, `instances.json`, `textures/*.dds`
  --terrain-assets  directory with `terrain.json`, `terrain_index.bin`, `mat*.dds`
  --btd-root/--btd  frozen root + logical BTD path for the height mesh (`bgs-scene-btd`)

It writes into --work:

  terrain_mesh.bin     <u32 vcount><u32 tcount><f32 xyz...><f32 uv...><u32 idx...> (y-up)
  terrain_heights.bin  f32 grid, native Z per material sample
  package/             scene-package JSON plus the vertex/index/image streams it names
  exterior-job.json    the pinned job config the worker's `exterior-view` command consumes

Coordinates: the viewer places package objects in the game's native z-up frame and rotates that
frame into its y-up world, so object vertices and matrices are converted back to native here.

  python starfield_exterior_view.py --scene ... --terrain-assets ... --btd-root ... --work ... \
      --device-name "NVIDIA GeForce RTX 4090"
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import subprocess
import sys
from pathlib import Path

SCHEMA = "bgs-scene-exterior-view/v1"
PACKAGE_SCHEMA = "bgs-scene-scene-package/v1"

# native (x, y, z) -> godot (x, z, -y);  C is that map, CI its inverse.
C = ((1.0, 0.0, 0.0), (0.0, 0.0, 1.0), (0.0, -1.0, 0.0))
CI = ((1.0, 0.0, 0.0), (0.0, 0.0, -1.0), (0.0, 1.0, 0.0))

# Godot's Image formats: classic DDS fourCC on one side, DX10 DXGI ids on the other. Starfield
# ships BC1 through a DX10 header, whose 20 extra bytes must be skipped or every image arrives
# 20 bytes out of step and refuses to initialise.
DDS_FOURCC = {b"DXT1": "DXT1", b"DXT3": "DXT3", b"DXT5": "DXT5",
              b"ATI1": "RGTC_R", b"BC4U": "RGTC_R", b"BC4S": "RGTC_R",
              b"ATI2": "RGTC_RG", b"BC5U": "RGTC_RG", b"BC5S": "RGTC_RG"}
DXGI_FORMATS = {71: "DXT1", 72: "DXT1", 74: "DXT3", 75: "DXT3", 77: "DXT5", 78: "DXT5",
                80: "RGTC_R", 81: "RGTC_R", 83: "RGTC_RG", 84: "RGTC_RG",
                98: "BPTC_RGBA", 99: "BPTC_RGBA", 28: "RGBA8", 29: "RGBA8"}


def level_zero_bytes(width: int, height: int, image_format: str) -> int:
    blocks_x = max(1, (width + 3) // 4)
    blocks_y = max(1, (height + 3) // 4)
    if image_format in ("DXT1", "RGTC_R"):
        return blocks_x * blocks_y * 8
    if image_format in ("DXT3", "DXT5", "RGTC_RG", "BPTC_RGBA"):
        return blocks_x * blocks_y * 16
    return width * height * 4


def sha256(path: Path) -> str:
    dig = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1 << 20), b""):
            dig.update(block)
    return dig.hexdigest()


def pin(path: Path) -> dict:
    return {"path": str(path.resolve()), "bytes": path.stat().st_size, "sha256": sha256(path)}


def mat3_mul(a, b):
    return tuple(tuple(sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)) for i in range(3))


def apply3(m, v):
    return tuple(sum(m[i][k] * v[k] for k in range(3)) for i in range(3))


def godot_to_native_matrix(m: list[float]) -> list[float]:
    """Row-major 4x4 with translation in the last column: M_native = CI * M_godot * C."""
    a = tuple(tuple(float(m[i * 4 + j]) for j in range(3)) for i in range(3))
    t = (float(m[3]), float(m[7]), float(m[11]))
    a_native = mat3_mul(mat3_mul(CI, a), C)
    t_native = apply3(CI, t)
    out = [0.0] * 16
    for i in range(3):
        for j in range(3):
            out[i * 4 + j] = a_native[i][j]
    out[3], out[7], out[11] = t_native
    out[15] = 1.0
    return out


def dds_level_zero(path: Path) -> dict | None:
    raw = path.read_bytes()
    if len(raw) < 128 or raw[:4] != b"DDS ":
        raise SystemExit("not a DDS: %s" % path)
    height, width = struct.unpack_from("<II", raw, 12)
    fourcc = raw[84:88]
    offset = 128
    if fourcc == b"DX10":
        if len(raw) < 148:
            return None
        image_format = DXGI_FORMATS.get(struct.unpack_from("<I", raw, 128)[0])
        offset = 148
    else:
        image_format = DDS_FOURCC.get(fourcc)
    if image_format is None:
        return None
    size = level_zero_bytes(width, height, image_format)
    if len(raw) < offset + size:
        return None
    return {"width": width, "height": height, "format": image_format,
            "level_zero": size, "bytes": raw[offset:offset + size]}


BTD_SAMPLES = 128
BTD_CELL_UNITS = 100.0
BTD_FULL_GRID = (-2, -2, 2, 2)


def surface_texels(ltex, codes, slots):
    base = slots[ltex[0]]
    result = bytearray()
    unresolved = 0
    for code in codes:
        slot, weight = code & 7, code >> 3
        if slot and weight and (slot >= len(ltex) or ltex[slot] not in slots):
            unresolved += 1
            slot = 0
        second = slots[ltex[slot]] if slot and weight else base
        result.extend((base, second, min(255, weight >> 4) if slot and weight else 0, 255))
    return result, unresolved


# Source order is topmost first; the five 3-bit fields are opacities,
# not file-wide texture indices. Quadrant values run backwards from N to 1.
BTD_PALETTE_LIMIT = 12


def btd_quadrant_layers(ltex, row):
    if len(row) != 8 or not ltex:
        raise ValueError("invalid BTD quadrant palette")
    refs = tuple(ltex[len(ltex) - k] if 0 < k <= len(ltex) else None for k in row)
    return next((ref for ref in reversed(refs) if ref is not None), None), refs[:5]


def btd_layer_weights(word, palette, slots):
    """Ordered linear-alpha preview, not the game's height/material blend."""
    base, layers = palette
    mass = [0.0] * (((len(slots) + 3) // 4) * 4)
    remainder = 1.0
    invalid = int(base not in slots)
    for j, form in enumerate(layers):
        alpha = (word >> (3*j)) & 7
        if not alpha:
            continue
        if form is None or form not in slots:
            invalid = 1
            continue
        weight = remainder * alpha / 7.0
        mass[slots[form]] += weight
        remainder -= weight
    mass[slots.get(base, 0)] += remainder
    # Preserve total coverage despite UNORM8 quantization.
    scaled = [w * 255.0 for w in mass]
    packed = [int(w) for w in scaled]
    for i in sorted(range(len(mass)), key=lambda j: scaled[j]-packed[j], reverse=True)[:255-sum(packed)]:
        packed[i] += 1
    return bytes(packed), invalid


def terrain_height_samples(btd_exe: Path, root: Path, logical: str, grid=BTD_FULL_GRID, *, cells=None):
    """Read the admitted BTDB height plane without making a mesh."""
    x0, y0, x1, y1 = grid
    if not (x0 <= x1 and y0 <= y1 and x1-x0 < 32 and y1-y0 < 32):
        raise ValueError("invalid fixed-world BTDB sample grid")
    samples = BTD_SAMPLES
    width, height = samples * (x1 - x0 + 1), samples * (y1 - y0 + 1)
    heights = [0.0] * (width * height)
    for cx in range(x0, x1 + 1):
        for cy in range(y0, y1 + 1):
            if cells is None:
                p = subprocess.run([str(btd_exe), "inspect-btd-cell", "--root", str(root),
                                    "--input", logical, "--x", str(cx), "--y", str(cy)],
                                   capture_output=True, text=True, encoding="utf-8", errors="replace")
                out = json.loads((p.stdout or "{}").strip().splitlines()[-1])
                if not out.get("ok"):
                    raise SystemExit("btd cell %d,%d: %s" % (cx, cy, json.dumps(out.get("error"))[:300]))
                data = out["data"]
            else:
                data=cells[cx,cy]
            codes = data["height_codes"]
            lo = float(data["header_range"][0])
            hi = float(data["header_range"][1])
            for index, code in enumerate(codes):
                v, u = divmod(index, samples)
                z = lo + (hi - lo) * float(code) / 65535.0
                gx = (cx - x0) * samples + u
                gy = (cy - y0) * samples + v
                heights[gy * width + gx] = z
    return heights, width, height


def adaptive_btd_mesh(heights, width, height, near, *, origin, step, stride=4,
                      parent=None, band_width=BTD_SAMPLES, horizon=0, bands=None):
    """Clip successive grids to rectangular annuli and share every finer seam vertex.

    Parent heights are direct BTDB samples. The optional outer apron derives its
    relief from perimeter statistics only; no interior feature is projected out.
    """
    import math
    if band_width < 1 or horizon < 0:
        raise ValueError('invalid BTD ring extent')
    if len(heights) != width * height or stride < 2:
        raise ValueError("invalid BTD height or ring stride")
    nx0, ny0, nx1, ny1 = near
    if not (0 <= nx0 < nx1 < width and 0 <= ny0 < ny1 < height):
        raise ValueError("invalid BTD near footprint")
    positions, uvs, indices = [], [], []
    known = {}
    level = 0

    if horizon:
        border = [heights[i*width+j] for i in (0,height-1) for j in range(width)]
        border.extend(heights[i*width+j] for i in range(1,height-1) for j in (0,width-1))
        mean_border = sum(border)/len(border)
        roughness = min(55., max(16.,math.sqrt(sum((h-mean_border)**2 for h in border)/len(border))))

    def hill(x,y,period):
        # Continuous, deterministic value noise in metres, not tiled terrain.
        def corner(i,j):
            v = (i*0x45D9F3B + j*0x27D4EB2D) & 0xffffffff
            v = ((v ^ (v >> 16))*0x45D9F3B) & 0xffffffff
            return ((v ^ (v >> 16)) & 0xffff)/32767.5-1.
        x,y=x/period,y/period
        ix,iy=math.floor(x),math.floor(y)
        u,v=x-ix,y-iy
        u,v=u*u*(3-2*u),v*v*(3-2*v)
        lo=corner(ix,iy)*(1-u)+corner(ix+1,iy)*u
        hi=corner(ix,iy+1)*(1-u)+corner(ix+1,iy+1)*u
        return lo*(1-v)+hi*v

    def elevation(x, y):
        if level > 3:
            edge_x, edge_y = min(width-1,max(0,x)), min(height-1,max(0,y))
            distance = math.hypot(x-edge_x,y-edge_y) * step
            edge = heights[edge_y * width + edge_x]
            # Ease out of the edge over about two cells. Only the boundary
            # height is local; hills further out depend on mean and variance.
            t = min(1., distance / 230.)
            blend = t*t*(3.-2.*t)
            a,b = x*step,y*step
            relief = (hill(a,b,470.) + .62*hill(a-125.,b+132.,227.)
                      + .37*hill(a+246.,b,83.) + .16*hill(a,b-191.,41.))
            # Let short-wavelength changes die out rapidly rather than dragging
            # an individual ridge perpendicular to the border for 230 metres.
            radius = min(int(distance/step*.8), 100)
            if radius:
                taps = [heights[min(height-1,max(0,edge_y+(dy*radius)//4))*width+
                                min(width-1,max(0,edge_x+(dx*radius)//4))]
                        for dx,dy in (((0,i) if edge_x!=x else (i,0)) for i in range(-4,5))]
                edge = sum(taps)/len(taps)
            return edge + blend*(mean_border-edge) + min(1.,distance/80.)*roughness*relief
        if level and parent and not (x % (1<<level) or y % (1<<level)):
            return parent(level,x,y)
        return heights[y * width + x]

    def vertex(x, y):
        if (x, y) not in known:
            known[x, y] = len(known)
            X, Y = origin[0] + x * step, origin[1] + y * step
            positions.extend((X, elevation(x,y), -Y))
            uvs.extend((X / BTD_CELL_UNITS, Y / BTD_CELL_UNITS))
        return known[x, y]

    def quad(x0, y0, x1, y1):
        a,b,c,d = vertex(x0,y0),vertex(x1,y0),vertex(x0,y1),vertex(x1,y1)
        indices.extend((a,b,c,b,d,c))

    for y in range(ny0, ny1):
        for x in range(nx0, nx1):
            quad(x,y,x+1,y+1)
    near_triangles = len(indices) // 3
    def axis(lo, hi, pitch, a, b):
        return sorted({lo, hi, a, b, *range(lo + (-lo % pitch), hi, pitch)})

    def ring(inner, outer, pitch):
        left, bottom, right, top = inner
        xs = axis(outer[0],outer[2],pitch,left,right)
        ys = axis(outer[1],outer[3],pitch,bottom,top)
        start = len(indices)
        for y0,y1 in zip(ys,ys[1:]):
            for x0,x1 in zip(xs,xs[1:]):
                in_x = left <= x0 and x1 <= right
                in_y = bottom <= y0 and y1 <= top
                if in_x and in_y:
                    continue
                # A coarse face adjacent to a finer edge is split along every existing
                # edge sample. Fan from the opposite corner, including one-sample strips.
                if in_x and y0 == top:
                    seam = [(x,y0) for x in range(x0,x1+1) if (x,y0) in known]
                    anchor, tail = (x1,y1), (x0,y1)
                elif in_x and y1 == bottom:
                    seam = [(x,y1) for x in range(x1,x0-1,-1) if (x,y1) in known]
                    anchor, tail = (x0,y0), (x1,y0)
                elif in_y and x0 == right:
                    seam = [(x0,y) for y in range(y1,y0-1,-1) if (x0,y) in known]
                    anchor, tail = (x1,y0), (x1,y1)
                elif in_y and x1 == left:
                    seam = [(x1,y) for y in range(y0,y1+1) if (x1,y) in known]
                    anchor, tail = (x0,y1), (x0,y0)
                else:
                    quad(x0,y0,x1,y1)
                    continue
                # Order around this quad is tail -> seam -> anchor (counterclockwise).
                for a,b in zip([tail]+seam,seam):
                    indices.extend((vertex(*anchor),vertex(*a),vertex(*b)))
        if bands is not None and len(indices)>start:
            bands.append(dict(lod=level if level<=3 else None, stride=pitch, inner=inner,
                              outer=outer, triangles=(len(indices)-start)//3,
                              source='preview-edge-extension' if level>3 else 'BTDB'))

    if parent:
        for level in (1,2,3):
            radius = band_width*level if level<3 else max(width,height)
            outer = (max(0,nx0-radius),max(0,ny0-radius),min(width-1,nx1+radius),min(height-1,ny1+radius))
            if outer != near:
                ring(near,outer,1<<level)
                near = outer
    else:
        ring(near,(0,0,width-1,height-1),stride)
    level = 4
    margin, pitch = 0, 16
    near = (0,0,width-1,height-1)
    while margin < horizon:
        margin = min(horizon,margin+16*pitch)
        outer = (-margin,-margin,width-1+margin,height-1+margin)
        ring(near,outer,pitch)
        near, pitch = outer, pitch*2
    blob = (struct.pack("<II", len(known), len(indices)//3)
            +struct.pack("<%df"%len(positions),*positions)+struct.pack("<%df"%len(uvs),*uvs)
            +struct.pack("<%dI"%len(indices),*indices))
    return blob, near_triangles, len(indices)//3 - near_triangles


def terrain_mesh(btd_exe: Path, root: Path, logical: str, heights_out: Path,
                 z_sign: float = -1.0, grid=BTD_FULL_GRID) -> tuple[bytes, int, int]:
    """Compatibility full-resolution BTD mesh for a caller-provided asset set."""
    x0,y0,_,_=grid
    step=BTD_CELL_UNITS/BTD_SAMPLES
    heights,width,height=terrain_height_samples(btd_exe,root,logical,grid)
    vertices: list[float] = []
    uvs: list[float] = []
    indices: list[int] = []
    for gy in range(height):
        for gx in range(width):
            x = x0 * BTD_CELL_UNITS + gx * step
            y = y0 * BTD_CELL_UNITS + gy * step
            z = heights[gy * width + gx]
            # y-up frame the viewer works in after its own object-frame rotation.
            vertices.extend((x, z, z_sign * y))
            uvs.extend((x / 100.0, y / 100.0))
    for gy in range(height - 1):
        for gx in range(width - 1):
            i0 = gy * width + gx
            i1 = i0 + 1
            i2 = i0 + width
            i3 = i2 + 1
            indices.extend((i0, i1, i2, i1, i3, i2))
    heights_out.write_bytes(struct.pack("<%df" % len(heights), *heights))
    blob = bytearray()
    blob += struct.pack("<II", len(vertices) // 3, len(indices) // 3)
    blob += struct.pack("<%df" % len(vertices), *vertices)
    blob += struct.pack("<%df" % len(uvs), *uvs)
    blob += struct.pack("<%dI" % len(indices), *indices)
    return bytes(blob), width, len(indices) // 3


def convert_package(scene: Path, out_dir: Path) -> Path:
    """Turn the builder's per-mesh bins plus instances into a scene package."""
    meshes = json.loads((scene / "meshes.json").read_text(encoding="utf-8"))
    rows = json.loads((scene / "instances.json").read_text(encoding="utf-8"))["instances"]
    out_dir.mkdir(parents=True, exist_ok=True)
    files: list[dict] = []
    textures: list[dict] = []
    surfaces: list[dict] = []
    draws: list[dict] = []
    texture_by_name: dict[str, str] = {}

    def add_file(name: str, blob: bytes) -> str:
        file_id = name
        (out_dir / name).write_bytes(blob)
        files.append({"file_id": file_id, "path": name, "bytes": len(blob)})
        return file_id

    for mesh_key, meta in meshes.items():
        raw = (scene / str(meta["bin"])).read_bytes()
        vcount, tcount = struct.unpack_from("<II", raw, 0)
        positions = struct.unpack_from("<%df" % (vcount * 3), raw, 8)
        uv_off = 8 + vcount * 12
        uvs = struct.unpack_from("<%df" % (vcount * 2), raw, uv_off)
        idx_off = uv_off + vcount * 8
        indices = struct.unpack_from("<%dI" % (tcount * 3), raw, idx_off)
        verts = bytearray()
        for v in range(vcount):
            gx, gy, gz = positions[v * 3], positions[v * 3 + 1], positions[v * 3 + 2]
            # back to the native z-up frame the viewer expects
            verts += struct.pack("<fffff", gx, -gz, gy, uvs[v * 2], uvs[v * 2 + 1])
        vfile = add_file("v_%s.bin" % hashlib.sha256(mesh_key.encode()).hexdigest()[:16], bytes(verts))
        ifile = add_file("i_%s.bin" % hashlib.sha256(mesh_key.encode()).hexdigest()[:16],
                         struct.pack("<%dI" % len(indices), *indices))
        texture_id = None
        texture_name = meta.get("texture")
        opacity_id = None
        opacity_name_meta = meta.get("opacity")
        normal_id = None
        normal_name_meta = meta.get("normal")
        if texture_name:
            if texture_name not in texture_by_name:
                info = dds_level_zero(scene / "textures" / texture_name)
                if info is None:
                    texture_by_name[texture_name] = ""
                    texture_name = None
                img_file = add_file("t_%s.bin" % texture_name.replace(".dds", ""), info["bytes"])
                texture_id = "tex_%s" % hashlib.sha256(texture_name.encode()).hexdigest()[:16]
                textures.append({"texture_id": texture_id, "file_id": img_file,
                                 "width": info["width"], "height": info["height"],
                                 "image_format": info["format"],
                                 "mips": [{"bytes": info["level_zero"]}]})
                texture_by_name[texture_name] = texture_id
            else:
                texture_id = texture_by_name[texture_name]
        if opacity_name_meta:
            if opacity_name_meta not in texture_by_name:
                info = dds_level_zero(scene / "textures" / opacity_name_meta)
                if info is not None:
                    img_file = add_file("t_%s.bin" % opacity_name_meta.replace(".dds", ""), info["bytes"])
                    opacity_id = "tex_%s" % hashlib.sha256(opacity_name_meta.encode()).hexdigest()[:16]
                    textures.append({"texture_id": opacity_id, "file_id": img_file,
                                     "width": info["width"], "height": info["height"],
                                     "image_format": info["format"],
                                     "mips": [{"bytes": info["level_zero"]}]})
                    texture_by_name[opacity_name_meta] = opacity_id
                else:
                    texture_by_name[opacity_name_meta] = ""
            else:
                opacity_id = texture_by_name[opacity_name_meta] or None
        if normal_name_meta:
            if normal_name_meta not in texture_by_name:
                info = dds_level_zero(scene / "textures" / normal_name_meta)
                if info is not None:
                    img_file = add_file("t_%s.bin" % normal_name_meta.replace(".dds", ""), info["bytes"])
                    normal_id = "tex_%s" % hashlib.sha256(normal_name_meta.encode()).hexdigest()[:16]
                    textures.append({"texture_id": normal_id, "file_id": img_file,
                                     "width": info["width"], "height": info["height"],
                                     "image_format": info["format"],
                                     "mips": [{"bytes": info["level_zero"]}]})
                    texture_by_name[normal_name_meta] = normal_id
                else:
                    texture_by_name[normal_name_meta] = ""
            else:
                normal_id = texture_by_name[normal_name_meta] or None
        constant = meta.get("color")
        alpha_test = bool(meta.get("alpha_test")) and (opacity_id is not None)
        surface_id = "s_%s" % hashlib.sha256(mesh_key.encode()).hexdigest()[:16]
        surfaces.append({
            "surface_id": surface_id,
            "geometry": {"vertices": {"file_id": vfile, "count": vcount, "stride_bytes": 20},
                         "indices": {"file_id": ifile, "count": len(indices)}},
            "material": {"bindings": [{"role": "color", "texture_id": texture_id},
                                      {"role": "opacity", "texture_id": opacity_id},
                                      {"role": "normal", "texture_id": normal_id}],
                         "raster": {"alpha_test": alpha_test,
                                    "alpha_threshold": float(meta.get("alpha_threshold", 0.5))},
                         "tint": constant,
                         "constant_color": constant},
        })
        draws.append({"surface_id": surface_id, "mesh": mesh_key})
    surface_of = {row["mesh"]: row["surface_id"] for row in draws}
    draw_rows = []
    for inst in rows:
        draw_rows.append({"instance_id": str(inst["refr"]),
                          "surface_id": surface_of[str(inst["mesh"])],
                          "effective_world_source": godot_to_native_matrix(
                              [float(v) for v in inst["matrix"]])})
    textured_surfaces = sum(1 for row in surfaces
                            if any(b.get("texture_id") for b in row["material"]["bindings"]
                                   if b.get("role") == "color"))
    alpha_surfaces = sum(1 for row in surfaces if row["material"]["raster"].get("alpha_test"))
    tinted_surfaces = sum(1 for row in surfaces if row["material"].get("tint"))
    surface_textured = {row["surface_id"]: bool(
        any(b.get("texture_id") for b in row["material"]["bindings"])) for row in surfaces}
    textured_draws = sum(1 for row in draw_rows if surface_textured.get(row["surface_id"]))
    package = {"schema": PACKAGE_SCHEMA, "files": files, "textures": textures,
               "surfaces": surfaces, "draws": draw_rows,
               "summary": {"surfaces": len(surfaces), "texturedSurfaces": textured_surfaces,
                            "tintedSurfaces": tinted_surfaces,
                            "alphaCutSurfaces": alpha_surfaces, "draws": len(draw_rows),
                            "texturedDraws": textured_draws}}
    path = out_dir / "scene.json"
    path.write_text(json.dumps(package), encoding="utf-8")
    return path


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--scene", type=Path, help="builder output directory; omitted = terrain-only job")
    ap.add_argument("--terrain-assets", required=True, type=Path)
    ap.add_argument("--btd-root", required=True, type=Path, help="frozen root holding the BTD")
    ap.add_argument("--btd", default="terrain/settletheeleosretreatworld.btd")
    ap.add_argument("--btd-exe", required=True, type=Path)
    ap.add_argument("--work", required=True, type=Path)
    ap.add_argument("--device-name", required=True)
    ap.add_argument("--z-sign", type=float, default=-1.0, help="world z = z_sign * native y")
    ap.add_argument("--resolution", default="1280x720")
    a = ap.parse_args()

    work = a.work.resolve()
    work.mkdir(parents=True, exist_ok=True)
    terrain = json.loads((a.terrain_assets / "terrain.json").read_text(encoding="utf-8"))
    heights_path = work / "terrain_heights.bin"
    blob, grid, triangles = terrain_mesh(a.btd_exe, a.btd_root.resolve(), a.btd, heights_path, a.z_sign)
    mesh_path = work / "terrain_mesh.bin"
    mesh_path.write_bytes(blob)
    index_path = work / "terrain_index.bin"
    index_path.write_bytes((a.terrain_assets / "terrain_index.bin").read_bytes())
    # The weight rides in its own 8-bit page so the shader can filter it linearly while the layer
    # indices stay nearest: hard per-sample material steps become a smooth blend.
    index_raw = (a.terrain_assets / "terrain_index.bin").read_bytes()
    weight_path = work / "terrain_weight.bin"
    weight_path.write_bytes(bytes(index_raw[i] for i in range(2, len(index_raw), 4)))
    materials = [pin(a.terrain_assets / str(row["file"])) for row in terrain["materials"]]
    package_path = None
    if a.scene is not None:
        package_path = convert_package(a.scene.resolve(), work / "package")
    width, height = (int(v) for v in a.resolution.lower().split("x"))
    job = {
        "schema": SCHEMA,
        "device_name": a.device_name,
        "resolution": {"width": width, "height": height},
        "frames_per_pose": 6,
        "ground_objects": True,
        "terrain": {
            "source": "btd_surface",
            "mesh": pin(mesh_path),
            "index": pin(index_path),
            "weight": pin(weight_path),
            "heights": pin(heights_path),
            "materials": materials,
            "grid": {"width": grid, "height": grid, "cells": 25,
                     "worldOrigin": float(terrain["worldOrigin"]),
                     "sampleStep": float(terrain["sampleStep"]),
                     "tiling": float(terrain.get("tilingDistance", 10.0)),
                     "ambient": 0.45},
        },
        **({} if package_path is None else {"package": pin(package_path)}),
        "poses": [
            {"id": "eleos-s9-ground",
             "camera": {"eye": [90.8, 23.1, -132.8], "look_at": [80.77, 30.0, -94.77],
                        "up": [0.0, 1.0, 0.0], "fov": 65.0}},
            {"id": "eleos-s9-wide",
             "camera": {"eye": [-120.0, 180.0, 60.0], "look_at": [80.0, 22.0, -95.0],
                        "up": [0.0, 1.0, 0.0], "fov": 55.0}},
        ],
    }
    job_path = work / "exterior-job.json"
    job_path.write_text(json.dumps(job, indent=1), encoding="utf-8")
    summary = {"job": str(job_path), "terrainVertices": grid * grid,
               "terrainTriangles": triangles}
    if package_path is not None:
        package = json.loads(package_path.read_text(encoding="utf-8"))
        summary.update({"draws": len(package["draws"]), "surfaces": len(package["surfaces"]),
                        "textures": len(package["textures"])})
    print(json.dumps(summary, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
