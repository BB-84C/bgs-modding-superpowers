"""CPU-only contract for the finite world-capture job (no Godot, no device).

The Godot side is `godot/world_capture.gd`; this module mirrors its admission rules in
Python so a caller (and its tests) can reject a bad job before spending a device run,
and can check the produced receipt without trusting the worker's own `ok` flag.
Contract: docs/world-capture.md.
"""
import hashlib
import json
import os
import struct
from pathlib import Path

SCHEMA_JOB = "bgs-scene-world-capture/v1"
SCHEMA_RECEIPT = "bgs-scene-world-capture-result/v1"
MAX_POSES = 16
MAX_MSAA = (0, 2, 4, 8)
DEVICE_KINDS = ("hardware",)
PNG_MAGIC = b"\x89PNG\r\n\x1a\n"


class ContractError(ValueError):
    """A caller-side contract violation (never sent to a worker)."""


def _is_number(value):
    return isinstance(value, (int, float)) and not isinstance(value, bool) and value == value and abs(value) < 1e9


def _is_vectors(value):
    return isinstance(value, list) and len(value) == 3 and all(_is_number(v) for v in value)


def _is_sha(value):
    return isinstance(value, str) and len(value) == 64 and all(c in "0123456789abcdef" for c in value)


def _is_id(value):
    return isinstance(value, str) and 1 <= len(value) <= 64 and all(c.isalnum() or c in "_-" for c in value)


def sha256_file(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def glb_header(data):
    """Return (magic, version, declared_length) or raise ContractError."""
    if len(data) < 20:
        raise ContractError("world file is shorter than a GLB header")
    magic, version, length = struct.unpack("<4sII", data[:12])
    if magic != b"glTF":
        raise ContractError("world file is not a binary glTF")
    if version != 2:
        raise ContractError("world file is not glTF 2.0")
    if length != len(data):
        raise ContractError("world declared length does not match the pinned bytes")
    chunk_length, chunk_type = struct.unpack("<I4s", data[12:20])
    if chunk_type != b"JSON" or chunk_length == 0 or 12 + 8 + chunk_length > len(data):
        raise ContractError("world file has no leading JSON chunk")
    return magic, version, length


def normalize_camera(camera):
    """Validate one pose camera and return its contract normal form."""
    if not isinstance(camera, dict) or not {"eye", "look_at", "up"} <= set(camera):
        raise ContractError("camera needs eye, look_at and up")
    for key in ("eye", "look_at", "up"):
        if not _is_vectors(camera[key]):
            raise ContractError("camera %s must be three finite numbers" % key)
    eye, look_at = camera["eye"], camera["look_at"]
    up = camera["up"]
    direction = [look_at[i] - eye[i] for i in range(3)]
    cross = [
        direction[1] * up[2] - direction[2] * up[1],
        direction[2] * up[0] - direction[0] * up[2],
        direction[0] * up[1] - direction[1] * up[0],
    ]
    if sum(c * c for c in cross) <= 0.000001:
        raise ContractError("camera look direction is parallel to up")
    has_span = "span" in camera
    has_fov = "fov" in camera
    if has_span == has_fov:
        raise ContractError("camera needs exactly one of span (orthographic) or fov (perspective)")
    out = {"eye": list(eye), "look_at": list(look_at), "up": list(up)}
    if has_span:
        if not _is_number(camera["span"]) or camera["span"] <= 0:
            raise ContractError("camera span must be positive")
        out["projection"] = "orthogonal"
        out["span"] = float(camera["span"])
    else:
        if not _is_number(camera["fov"]) or not 1.0 < camera["fov"] < 179.0:
            raise ContractError("camera fov must be between 1 and 179 degrees")
        out["projection"] = "perspective"
        out["fov"] = float(camera["fov"])
    return out


def verify_world_pin(path, pin):
    """Check a world pin against the actual file: bytes, sha256 and GLB header."""
    if not isinstance(pin, dict) or not {"path", "bytes", "sha256"} <= set(pin):
        raise ContractError("world pin needs path, bytes and sha256")
    if pin["path"] != path:
        raise ContractError("world pin path does not match the file being read")
    try:
        data = Path(path).read_bytes()
    except OSError as exc:
        raise ContractError("world file is unreadable: %s" % exc)
    if len(data) != pin["bytes"]:
        raise ContractError("world file length does not match its pin")
    if hashlib.sha256(data).hexdigest() != pin["sha256"]:
        raise ContractError("world file sha256 does not match its pin")
    glb_header(data)
    return {"bytes": len(data), "sha256": pin["sha256"]}

def validate_job(value):
    """Validate a job config and return it with cameras normalised."""
    if not isinstance(value, dict):
        raise ContractError("job config must be an object")
    required = {"schema", "world", "resolution", "antialiasing", "device", "poses", "camera_limits", "device_name", "output"}
    missing = required - set(value)
    if missing:
        raise ContractError("job config is missing fields: " + ", ".join(sorted(missing)))
    if value["schema"] != SCHEMA_JOB:
        raise ContractError("job config schema must be " + SCHEMA_JOB)
    world = value["world"]
    if not isinstance(world, dict) or not {"path", "bytes", "sha256"} <= set(world):
        raise ContractError("world needs path, bytes and sha256")
    if not isinstance(world["path"], str) or not os.path.isabs(world["path"]):
        raise ContractError("world path must be absolute")
    if not isinstance(world["bytes"], int) or isinstance(world["bytes"], bool) or world["bytes"] <= 0:
        raise ContractError("world bytes must be a positive integer")
    if not _is_sha(world["sha256"]):
        raise ContractError("world sha256 must be a lowercase 64-hex digest")
    resolution = value["resolution"]
    if not isinstance(resolution, dict) or not {"width", "height"} <= set(resolution):
        raise ContractError("resolution needs width and height")
    for key in ("width", "height"):
        if not isinstance(resolution[key], int) or isinstance(resolution[key], bool) or not 64 <= resolution[key] <= 8192:
            raise ContractError("resolution %s must be an integer in 64..8192" % key)
    antialiasing = value["antialiasing"]
    if not isinstance(antialiasing, dict) or "msaa_samples" not in antialiasing:
        raise ContractError("antialiasing needs msaa_samples")
    if antialiasing["msaa_samples"] not in MAX_MSAA:
        raise ContractError("msaa_samples must be one of 0, 2, 4, 8")
    device = value["device"]
    if not isinstance(device, dict) or device.get("kind") not in DEVICE_KINDS:
        raise ContractError("device kind must be one of " + ", ".join(DEVICE_KINDS))
    limits = value["camera_limits"]
    if not isinstance(limits, dict) or not {"near", "far"} <= set(limits):
        raise ContractError("camera_limits needs near and far")
    if not _is_number(limits["near"]) or not _is_number(limits["far"]) or limits["near"] <= 0 or limits["far"] <= limits["near"]:
        raise ContractError("camera_limits must satisfy 0 < near < far")
    if not isinstance(value["device_name"], str) or not value["device_name"]:
        raise ContractError("device_name must be a non-empty string")
    if not isinstance(value["output"], str) or not os.path.isabs(value["output"]):
        raise ContractError("output must be an absolute path")
    poses = value["poses"]
    if not isinstance(poses, list) or not 1 <= len(poses) <= MAX_POSES:
        raise ContractError("poses must hold 1..%d entries" % MAX_POSES)
    seen = set()
    normalised = []
    for pose in poses:
        if not isinstance(pose, dict) or not {"id", "camera"} <= set(pose):
            raise ContractError("each pose needs id and camera")
        if not _is_id(pose["id"]):
            raise ContractError("pose id must be 1..64 of [A-Za-z0-9_-]")
        if pose["id"] in seen:
            raise ContractError("duplicate pose id: " + pose["id"])
        seen.add(pose["id"])
        normalised.append({"id": pose["id"], "camera": normalize_camera(pose["camera"])})
    out = dict(value)
    out["poses"] = normalised
    return out


def load_job(path):
    """Load and validate a job config from disk, plus its own pin material."""
    with open(path, "rb") as handle:
        raw = handle.read()
    value = json.loads(raw.decode("utf-8"))
    return validate_job(value), {"path": path, "bytes": len(raw), "sha256": hashlib.sha256(raw).hexdigest()}


def png_size(data):
    """Return (width, height) from a PNG IHDR, or raise ContractError."""
    if not data.startswith(PNG_MAGIC) or len(data) < 24:
        raise ContractError("frame is not a PNG")
    if data[12:16] != b"IHDR":
        raise ContractError("PNG has no leading IHDR")
    return struct.unpack(">II", data[16:24])


def check_receipt(receipt, job, verify_files=False):
    """Reject a receipt that does not describe exactly the job that was asked for.

    `verify_files` re-hashes each PNG and compares IHDR size with the job resolution.
    """
    if not isinstance(receipt, dict):
        raise ContractError("receipt must be an object")
    if receipt.get("schema") != SCHEMA_RECEIPT:
        raise ContractError("receipt schema must be " + SCHEMA_RECEIPT)
    device = receipt.get("device")
    if not isinstance(device, dict):
        raise ContractError("receipt needs a device object")
    for key in ("name", "driver", "method", "adapter_type"):
        if key not in device:
            raise ContractError("receipt device is missing " + key)
    if device["name"] != job["device_name"]:
        raise ContractError("receipt device name %r != expected %r" % (device["name"], job["device_name"]))
    if device["driver"] != "d3d12":
        raise ContractError("receipt device driver must be d3d12")
    viewport = receipt.get("viewport")
    if not isinstance(viewport, dict) or viewport.get("width") != job["resolution"]["width"] \
            or viewport.get("height") != job["resolution"]["height"]:
        raise ContractError("receipt viewport does not match the job resolution")
    frames = receipt.get("frames")
    if not isinstance(frames, list):
        raise ContractError("receipt needs a frames array")
    expected = [pose["id"] for pose in job["poses"]]
    got = [frame.get("id") for frame in frames]
    if got != expected:
        raise ContractError("receipt frames %r do not match job poses %r" % (got, expected))
    checked = []
    for frame in frames:
        png = frame.get("png")
        if not isinstance(png, dict) or not {"path", "bytes", "sha256"} <= set(png):
            raise ContractError("frame %r needs png{path,bytes,sha256}" % frame.get("id"))
        if not isinstance(png["path"], str) or not os.path.isabs(png["path"]):
            raise ContractError("frame png path must be absolute")
        if not isinstance(png["bytes"], int) or png["bytes"] <= 0:
            raise ContractError("frame png bytes must be a positive integer")
        if not _is_sha(png["sha256"]):
            raise ContractError("frame png sha256 must be a lowercase 64-hex digest")
        if frame.get("width") != job["resolution"]["width"] or frame.get("height") != job["resolution"]["height"]:
            raise ContractError("frame %r size does not match the job resolution" % frame["id"])
        if verify_files:
            try:
                with open(png["path"], "rb") as handle:
                    data = handle.read()
            except OSError as exc:
                raise ContractError("frame %r is unreadable: %s" % (frame["id"], exc))
            if len(data) != png["bytes"] or hashlib.sha256(data).hexdigest() != png["sha256"]:
                raise ContractError("frame %r bytes do not match its pin" % frame["id"])
            if png_size(data) != (job["resolution"]["width"], job["resolution"]["height"]):
                raise ContractError("frame %r IHDR size does not match the job resolution" % frame["id"])
        checked.append(frame["id"])
    if receipt.get("ok") is not True:
        raise ContractError("receipt is not a successful capture")
    return {"frames": checked, "device": device["name"],
            "viewport": [viewport["width"], viewport["height"]]}
