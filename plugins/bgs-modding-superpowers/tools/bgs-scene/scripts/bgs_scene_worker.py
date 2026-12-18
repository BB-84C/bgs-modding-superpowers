"""T5 persistent Godot worker entry: one background-start command, then file requests.

`start` stages the qualified Godot closure outside the checkout, launches the
existing development worker as a detached background process, and returns once
the worker has published `ready.json`. Later invocations (`camera`, `capture`,
`close`, `status`) drive that same process through the owned-file session wire
that `scene_session_io.gd` / `scene_control.gd` already own; this module never
re-implements the wire, the ready/closed schemas or the rejection rules of
`godot_session.SessionClient`.

The resident launcher uses an owned Windows Job for parent loss. It does not
claim a private desktop or global device qualification, and it never guesses
the GPU ordinal or adapter name. Contract: docs/godot-worker-control-contract.md.
"""
import argparse
import ctypes
import hashlib
import json
import math
import os
import re
import shutil
import struct
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import godot_session  # noqa: E402  (sibling module; no package install)
import gpu_memory  # noqa: E402
import bgs_scene_reconnect as reconnect  # noqa: E402
import world_capture_contract as world_contract  # noqa: E402
from scene_asset_freeze import missing_logical_paths  # noqa: E402
from starfield_ref_math import package_placement_matrix, placement_matrix  # noqa: E402
import xedit_pipe  # noqa: E402
from xedit_form_ids import file_slots, owner_slot  # noqa: E402

SCHEMA_CONTROL = "bgs-scene-worker-control/v1"
SCHEMA_SESSION = "bgs-scene-godot-session/v1"
SCHEMA_CAPTURE = "bgs-scene-capture-settings/v1"
SCHEMA_CONTROL_OP = "bgs-scene-godot-control/v1"
SCHEMA_RECORD_UPDATES = "bgs-scene-record-updates/v1"
READY_SCHEMA = "bgs-scene-godot-ready/v1"
CLOSED_SCHEMA = "bgs-scene-godot-closed/v1"

#: The seven REFR leaves xEdit returns for one placement, in wire order.
SCENE_GAMES = ("starfield", "fallout4", "skyrim-se-classic", "skyrim-ng")
REFR_FIELDS = (
    "DATA\\Position\\X",
    "DATA\\Position\\Y",
    "DATA\\Position\\Z",
    "DATA\\Rotation\\X",
    "DATA\\Rotation\\Y",
    "DATA\\Rotation\\Z",
    "XSCL",
)
MAX_RECORD_UPDATES = 256

#: The production files the graphical session worker needs, including the
#: transitive preload closure of scene_worker.gd (godot-session.md §1). A file
#: preloaded by the worker but missing here fails the launch with a GDScript
#: parse error, so keep this list in step with that preload chain.
CLOSURE = (
    "project.godot",
    "scene_worker.gd",
    "scene_session_io.gd",
    "scene_control.gd",
    "scene_runtime.gd",
    "scene_draw_map.gd",
    "signed_normal_texture.gd",
    "scene_texture_upload.gd",
    "scene_capture_config.gd",
    "scene_package_validation.gd",
    "scene_json_admission.gd",
    "scene_residency_capture.gd",
    "scene_residency_package.gd",
    "scene_cell_residency.gd",
    "bgs_preview.gdshader",
    "position_contrast.gdshaderinc",
)

#: The finite world-capture job needs only these staged files (world_capture.gd preloads the rest).
WORLD_CLOSURE = ("project.godot", "world_capture.gd", "scene_json_admission.gd")
EXTERIOR_CLOSURE = ("project.godot", "exterior_view.gd", "lod_ring_layer.gd", "scene_draw_map.gd",
                    "scene_json_admission.gd", "exterior_camera_clearance.gd", "exterior_water_layer.gd", "signed_normal_texture.gd", "exterior_overview_color.gd",
                    "exterior_object_lod.gd", "starfield_object_lod.gd", "fo4_object_lod_import.gd", "skyrim_object_lod_import.gd",
                    "skyrim_terrain_import.gd", "scene_texture_upload.gd", "exterior_two_layer.gd",
                    "exterior_tree_lod.gd", "exterior_weather.gd", "bgs_preview.gdshader", "position_contrast.gdshaderinc")

DEFAULT_READY_TIMEOUT = 300.0
DEFAULT_REQUEST_TIMEOUT = 120.0
DEFAULT_EXIT_TIMEOUT = 60.0
DEFAULT_JOB_TIMEOUT = 300.0
MAX_SCENE_JSON = 64 * 1024 * 1024
MAX_FILE = 512 * 1024 * 1024
DEVICE_KINDS = ("hardware", "software-regression")
PNG_SIGNATURE = b"\x89PNG\r\n\x1a\n"

EXIT_OK = 0
EXIT_USAGE = 2
EXIT_REJECTED = 3
EXIT_TIMEOUT = 4
EXIT_PROCESS = 5


class WorkerError(ValueError):
    """Bounded diagnostic: a short code plus one message. Never carries payloads."""

    def __init__(self, code, message, *, exit_code=EXIT_USAGE, detail=None):
        super().__init__(f"{code}: {message}")
        self.code = code
        self.exit_code = exit_code
        self.detail = detail


def gpu_preflight(layout, args, config, payload=0, *, streaming=False):
    if getattr(args, 'device', 'hardware') != 'hardware':
        return None
    name = getattr(args, 'expected_device_name', None) or getattr(args, 'device_name', None)
    plan = gpu_memory.request(args.adapter_index, name, config, payload, streaming=streaming)
    detail = gpu_memory.diagnostic(layout, plan, 'preflight')
    if detail:
        raise WorkerError(gpu_memory.CODE, gpu_memory.describe(detail), exit_code=EXIT_PROCESS, detail=detail)
    return plan


def check_gpu_readback(layout, plan, reason):
    if plan and gpu_memory.readback_failed(reason, layout):
        detail = gpu_memory.diagnostic(layout, plan, 'readback')
        if isinstance(reason, dict):
            if reason.get('retryable') is True:
                detail['retryable'] = True
            if type(reason.get('readback_errors')) is int:
                detail['readbackErrors'] = reason['readback_errors']
        raise WorkerError(gpu_memory.CODE, gpu_memory.describe(detail), exit_code=EXIT_PROCESS, detail=detail)


def require(condition, code, message, exit_code=EXIT_USAGE):
    if not condition:
        raise WorkerError(code, message, exit_code=exit_code)
    return True


def sha256(raw):
    return hashlib.sha256(raw).hexdigest()


def ordinary_directory(value):
    path = Path(godot_session.ordinary_path(value))
    require(path.is_dir(), "path_type", "existing ordinary directory required")
    require(path != Path(path.anchor), "ownership", "drive root is not an owned work root")
    return path


def read_bounded(path, cap):
    with Path(path).open("rb") as stream:
        raw = stream.read(cap + 1)
    require(len(raw) <= cap, "file_budget", "file exceeds bounded read")
    require(bool(raw), "file_empty", "file must not be empty")
    return raw


def read_json(path, cap=16 * 1024 * 1024):
    return godot_session.strict_json(read_bounded(path, cap))


def write_new_json(path, value):
    path = Path(path)
    require(not os.path.lexists(path), "path_exists", "refusing to overwrite an existing file")
    raw = json.dumps(value, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False).encode("utf-8")
    with path.open("xb") as stream:
        stream.write(raw)
        stream.flush()
        os.fsync(stream.fileno())
    require(read_bounded(path, len(raw)) == raw, "publication", "written file readback differs")
    return pin(path, raw)


def write_atomic_json(path, value):
    path = Path(path)
    raw = json.dumps(value, indent=2, sort_keys=True, ensure_ascii=True, allow_nan=False).encode("utf-8")
    pending = path.with_name("." + path.name + ".pending")
    with pending.open("xb") as stream:
        stream.write(raw)
        stream.flush()
        os.fsync(stream.fileno())
    os.replace(pending, path)
    return path


def touch_cache_entry(path):
    """Refresh a leased entry's LRU stamp, never a shared payload or a symlink."""
    try:
        if not path.is_symlink() and path.stat().st_nlink == 1:
            os.utime(path, None)
    except OSError:
        pass  # Failure to refresh recency must not fail an otherwise valid view.


def pin(path, raw=None):
    path = Path(path)
    raw = read_bounded(path, MAX_FILE) if raw is None else raw
    return {"path": str(path), "bytes": len(raw), "sha256": sha256(raw)}


def parse_vector(name, value):
    require(isinstance(value, (list, tuple)) and len(value) == 3, "camera_vector", f"{name} needs three components")
    out = []
    for index, component in enumerate(value):
        require(
            isinstance(component, (int, float)) and not isinstance(component, bool) and math.isfinite(float(component)),
            "camera_f32",
            f"{name}[{index}] must be a finite number",
        )
        out.append(float(component))
    return out


def parse_camera(value):
    """Validate and normalize the wire camera shape (`eye/look_at/up/span`)."""
    require(isinstance(value, dict), "camera_shape", "camera must be an object")
    require(set(value) == {"eye", "look_at", "up", "span"}, "camera_keys", "camera needs exactly eye/look_at/up/span")
    eye = parse_vector("eye", value["eye"])
    look_at = parse_vector("look_at", value["look_at"])
    up = parse_vector("up", value["up"])
    span = value["span"]
    require(
        isinstance(span, (int, float)) and not isinstance(span, bool) and math.isfinite(float(span)) and float(span) > 0.0,
        "camera_span",
        "span must be a finite positive number",
    )
    require(eye != look_at, "camera_degenerate", "eye and look_at must differ")
    require(up != [0.0, 0.0, 0.0], "camera_up", "up must be nonzero")
    forward = [look_at[i] - eye[i] for i in range(3)]
    cross = [
        forward[1] * up[2] - forward[2] * up[1],
        forward[2] * up[0] - forward[0] * up[2],
        forward[0] * up[1] - forward[1] * up[0],
    ]
    require(any(component != 0.0 for component in cross), "camera_parallel", "eye/look_at direction must not be parallel to up")
    return {"eye": eye, "look_at": look_at, "up": up, "span": float(span)}


def camera_from_arguments(args):
    if getattr(args, "camera", None):
        require(
            not any(getattr(args, field, None) for field in ("eye", "look_at", "up", "span")),
            "camera_source",
            "--camera cannot be combined with --eye/--look-at/--up/--span",
        )
        try:
            value = json.loads(args.camera)
        except ValueError:
            raise WorkerError("camera_json", "--camera must be one JSON object") from None
        return parse_camera(value)
    fields = {field: getattr(args, field, None) for field in ("eye", "look_at", "up", "span")}
    if not any(fields.values()):
        return None
    require(all(fields[field] is not None for field in ("eye", "look_at", "span")), "camera_arguments", "eye/look_at/span are all required")
    try:
        camera = {
            "eye": [float(part) for part in fields["eye"].split(",")],
            "look_at": [float(part) for part in fields["look_at"].split(",")],
            "up": [float(part) for part in (fields["up"] or "0,0,1").split(",")],
            "span": float(fields["span"]),
        }
    except ValueError:
        raise WorkerError("camera_arguments", "camera vectors must be comma-separated numbers") from None
    return parse_camera(camera)


def build_capture_config(device_kind, width, height, msaa_samples, camera):
    require(device_kind in DEVICE_KINDS, "device_kind", "device must be hardware or software-regression")
    if width is None and height is None:
        width, height = (640, 360) if device_kind == "software-regression" else (2560, 1440)
    require(width is not None and height is not None, "resolution", "--width and --height go together")
    require(all(isinstance(size, int) and size >= 1 for size in (width, height)), "resolution", "positive integer resolution required")
    samples = (0 if device_kind == "software-regression" else 4) if msaa_samples is None else msaa_samples
    require(samples in (0, 2, 4, 8), "msaa", "msaa_samples must be 0, 2, 4 or 8")
    value = {
        "schema": SCHEMA_CAPTURE,
        "device": {"kind": device_kind},
        "resolution": {"width": width, "height": height},
        "antialiasing": {"msaa_samples": samples},
    }
    if camera is not None:
        value["camera"] = parse_camera(camera)
    return value


def decode_bits(text):
    require(isinstance(text, str) and len(text) == 8 and all(c in "0123456789abcdefABCDEF" for c in text),
            "record_bits", "bits must be exactly eight hex digits")
    value = struct.unpack(">f", bytes.fromhex(text))[0]
    require(math.isfinite(value), "record_bits", "NaN/Inf f32 is not a placement value")
    return value


def record_placement(fields, game="starfield"):
    """Derive one absolute row-major placement from the seven xEdit REFR leaves.

    Starfield REFR angles read as the validated engine (inverse-rotation) convention; the native
    dialects (fallout4 / skyrim-se-classic / skyrim-ng) read as the package-direct convention the
    exporter emits. A restored edit must reproduce the package placement byte-for-byte, and the two
    pipelines disagree by a rotation transpose, so the package game selects the reading.
    """
    require(isinstance(fields, list) and len(fields) == len(REFR_FIELDS), "record_fields", "exactly seven REFR leaves required")
    values = {}
    for entry, expected in zip(fields, REFR_FIELDS):
        require(isinstance(entry, dict) and set(entry) == {"path", "bits"}, "record_fields", "each field needs exactly path+bits")
        require(entry["path"] == expected, "record_fields", f"field order/path must be {expected}")
        require(expected not in values, "record_fields", f"duplicate field {expected}")
        values[expected] = decode_bits(entry["bits"])
    position = [values[REFR_FIELDS[index]] for index in range(3)]
    rotation = [values[REFR_FIELDS[index]] for index in range(3, 6)]
    try:
        if game == "starfield":
            matrix = placement_matrix(position, rotation, values["XSCL"])
        else:
            matrix = package_placement_matrix(position, rotation, values["XSCL"])
    except ValueError as error:
        raise WorkerError("record_placement", str(error)) from None
    return values, matrix


def validate_record_batch(value, known_instances, game="starfield"):
    """Validate one `bgs-scene-record-updates/v1` batch and derive its absolute placements."""
    require(isinstance(value, dict), "batch_shape", "record batch must be an object")
    require(set(value) == {"schema", "expected_state_revision", "updates"}, "batch_keys",
            "batch needs exactly schema/expected_state_revision/updates")
    require(value["schema"] == SCHEMA_RECORD_UPDATES, "batch_schema", f"batch schema must be {SCHEMA_RECORD_UPDATES}")
    require(godot_session.integer(value["expected_state_revision"]), "batch_revision",
            "expected_state_revision must be a non-negative integer")
    updates = value["updates"]
    require(isinstance(updates, list) and 0 < len(updates) <= MAX_RECORD_UPDATES, "batch_updates",
            f"batch needs 1..{MAX_RECORD_UPDATES} updates")
    known = set(known_instances)
    normalized, placements, seen = [], {}, set()
    for index, update in enumerate(updates):
        require(isinstance(update, dict) and set(update) == {"instance_id", "record", "fields"}, "batch_update",
                f"update {index} needs exactly instance_id/record/fields")
        instance_id = update["instance_id"]
        require(isinstance(instance_id, str) and instance_id in known, "batch_instance",
                f"update {index} names an instance outside the loaded package")
        require(instance_id not in seen, "batch_instance", f"duplicate instance {instance_id} in one batch")
        seen.add(instance_id)
        record = update["record"]
        require(isinstance(record, dict) and set(record) == {"file", "formId"}, "batch_record",
                f"update {index} record needs exactly file/formId")
        require(isinstance(record["file"], str) and 0 < len(record["file"]) <= 260, "batch_record",
                "record file must be a bounded non-empty string")
        form_id = record["formId"]
        require(isinstance(form_id, str) and bool(form_id), "batch_record", "formId must be a hex string")
        text = form_id[2:] if form_id[:2].lower() == "0x" else form_id
        require(1 <= len(text) <= 8 and all(c in "0123456789abcdefABCDEF" for c in text), "batch_record",
                "formId must be 1..8 hex digits")
        values, matrix = record_placement(update["fields"], game)
        placements[instance_id] = matrix
        normalized.append({"instance_id": instance_id,
                           "record": {"file": record["file"], "formId": text.upper().zfill(8)},
                           "values": values})
    return {"expected_state_revision": int(value["expected_state_revision"]),
            "updates": normalized, "placements": placements}


def _layout_paths(work_root, session_id):
    root = ordinary_directory(work_root)
    require(godot_session.identifier(session_id), "session_id", "session id must be a bounded printable string")
    session = root / session_id
    return {
        "work_root": root,
        "session_dir": session,
        "stage": session / "stage",
        "worker": session / "worker",
        "output": session / "worker",
        "temp": session / "temp",
        "profile": session / "profile",
        "log": session / "godot.log",
        "stdout": session / "child.stdout.log",
        "stderr": session / "child.stderr.log",
        "startup": session / "startup.json",
        "capture_config": session / "capture-settings.json",
        "control": session / "control.json",
        "close": session / "close.json",
        "job": session / "job",
        "job_receipt": session / "job.json",
        "staged_config": session / "job-config.json",
    }


def new_session_layout(work_root, session_id):
    layout = _layout_paths(work_root, session_id)
    require(not os.path.lexists(layout["session_dir"]), "session_exists", "session directory already exists; use a new session id")
    return layout


def existing_session_layout(work_root, session_id):
    layout = _layout_paths(work_root, session_id)
    require(layout["session_dir"].is_dir(), "no_session", "session directory does not exist; run `start` first")
    require((layout["worker"] / "ready.json").is_file(), "no_session", "session has no ready.json; run `start` first")
    return layout


def closure_gaps(product_root, closure, entry="scene_worker.gd"):
    """Return preload targets reachable from `entry` that `closure` does not stage."""
    source = Path(product_root) / "godot"
    pending, seen, gaps = [entry], set(), []
    while pending:
        name = pending.pop()
        if name in seen:
            continue
        seen.add(name)
        path = source / name
        if not path.is_file():
            if name not in closure:
                gaps.append(name)
            continue
        for target in re.findall(r'preload\("res://([^"]+)"\)', path.read_text(encoding="utf-8")):
            pending.append(target)
    return sorted(gaps)


def stage_project(product_root, stage, closure=CLOSURE):
    source = Path(product_root) / "godot"
    require(source.is_dir(), "product_root", "product root must contain godot/")
    gaps = closure_gaps(product_root, closure)
    require(not gaps, "stage_closure", f"staged closure misses preloaded files: {gaps}")
    stage.mkdir(parents=True)
    pins = {}
    for name in closure:
        origin = source / name
        require(origin.is_file(), "dependency", f"missing staged consumer dependency: {name}")
        shutil.copyfile(origin, stage / name)
        require(read_bounded(stage / name, MAX_SCENE_JSON) == read_bounded(origin, MAX_SCENE_JSON), "stage", f"stage copy differs: {name}")
        pins[name] = pin(origin)
    return pins


def load_scene(scene_path):
    path = Path(godot_session.ordinary_path(scene_path))
    require(path.is_file(), "scene", "scene package JSON must be an existing file")
    raw = read_bounded(path, MAX_SCENE_JSON)
    value = godot_session.strict_json(raw)
    require(isinstance(value, dict), "scene", "scene package must be an object")
    require(isinstance(value.get("dataset_id"), str) and value["dataset_id"], "scene", "scene package needs dataset_id")
    revision = value.get("revision")
    require(godot_session.integer(revision, 1), "scene", "scene package needs an integral positive revision")
    # The rotation reading is a per-game property of the record wire, so the
    # package's own adapter id decides which math applies.
    game = value.get("game")
    require(isinstance(game, str) and game in SCENE_GAMES, "scene",
            "scene package needs a supported game adapter id")
    return {
        "pin": {"path": str(path), "bytes": len(raw), "sha256": sha256(raw)},
        "scene": {"dataset_id": value["dataset_id"], "revision": int(revision), "entry_sha256": sha256(raw)},
        "game": value.get("game"),
        "gpu_payload": gpu_memory.payload_bytes(value.get('counts')),
    }


def resident_lifecycle(launcher_pid, owner_pid=None, idle_seconds=None, env=None):
    """A one-shot start CLI hands ownership off; a supplied host remains mandatory."""
    env = os.environ if env is None else env
    raw_pid = owner_pid if owner_pid is not None else env.get("BGS_SCENE_OWNER_PID", "0")
    raw_idle = idle_seconds if idle_seconds is not None else env.get("BGS_SCENE_IDLE_TIMEOUT_SECONDS", "1800")
    try:
        owner = int(str(raw_pid))
        idle = float(raw_idle)
    except (TypeError, ValueError):
        raise WorkerError("lifecycle", "expected a host PID and a finite idle timeout in seconds") from None
    require(0 <= owner <= 0xFFFFFFFF and owner != launcher_pid,
            "lifecycle", "host PID must differ from the one-shot launcher PID")
    require(0.1 <= idle <= 86400 * 7, "lifecycle", "idle timeout must be 0.1..604800 seconds")
    return {"launcher_pid": launcher_pid, "owner_pid": owner, "idle_ms": math.ceil(idle * 1000)}


def build_startup(layout, scene, capture_pin, device_name, session_id):
    return {
        "schema": SCHEMA_SESSION,
        "session_id": session_id,
        "scene": scene["pin"],
        "capture_config": capture_pin,
        "expected_device_name": device_name,
        "work_root": str(layout["session_dir"]),
        "output": str(layout["output"]),
        "package_limits": {},
        "control_limits": {},
    }


def fo4_height_fog(source, scene):
    """Project two authored FO4 height ramps into Godot's one preview fog plane."""
    code = "fo4_height_fog"
    require(isinstance(source, dict) and source.get("schema") == "bgs-scene-lights/v1"
            and source.get("game") == scene.get("game") == "fallout4", code,
            "a Fallout 4 bgs-scene-lights/v1 sidecar and Fallout 4 package are required")
    cell = source.get("cell")
    lighting = scene.get("cell_lighting")
    package_cell = lighting.get("cell") if isinstance(lighting, dict) else None
    require(isinstance(cell, dict) and isinstance(package_cell, dict)
            and cell.get("interior") is package_cell.get("interior") is True
            and all(isinstance(cell.get(key), str) and cell[key]
                    and cell[key].casefold() == str(package_cell.get(key, "")).casefold()
                    for key in ("file", "formId")), code,
            "sidecar cell identity must match the lit interior package")
    authored = source.get("cellLighting")
    effective = authored.get("effective") if isinstance(authored, dict) else None
    require(isinstance(effective, dict), code, "missing cellLighting.effective")

    def number(key, low, high):
        value = effective.get(key)
        require(type(value) in (int, float) and low <= value <= high, code,
                f"invalid or absent effective {key}")
        return float(value)

    mids = [number(f"{end}HeightMid", -1e9, 1e9) for end in ("near", "far")]
    ranges = [number(f"{end}HeightRange", 0.0, 1e9) for end in ("near", "far")]
    low = sum(number(f"fog{end}Scale", 0.0, 1e4) for end in ("Near", "Far")) * 0.5
    high = sum(number(f"fogHigh{end}Scale", 0.0, 1e4) for end in ("Near", "Far")) * 0.5
    high *= number("highDensityScale", 0.0, 1e4)
    # Source Z maps to Godot Y without a scale or sign change. A positive Godot density
    # thickens the fog below the plane; equal authored scales add no height dependence.
    height = sum(mids) * 0.5
    density = (low - high) / max(sum(ranges) * 0.5, 1.0) if any(ranges) else 0.0
    return {"mode": "fo4-height-fog-preview/v1", "height": height,
            "density": max(-0.02, min(0.02, density))}


def write_preview_settings(stage, projection, fov, near=None, height_fog=None, starfield_lights=None, native_shadow_roles=None):
    """Stage optional viewer settings separately from the admitted package."""
    payload = {"projection": projection, "fov": float(fov or 75.0)} if projection else {}
    if near is not None and projection:
        payload["near"] = float(near)
    if height_fog is not None:
        payload["height_fog"] = height_fog
    if starfield_lights is not None:
        payload["starfield_lights"] = starfield_lights
    if native_shadow_roles:
        payload["native_shadow_roles"] = native_shadow_roles
    if payload:
        (Path(stage) / "preview.json").write_text(json.dumps(payload, allow_nan=False), encoding="utf-8")


def resident_rendering_method(game, starfield_lights):
    return "forward_plus" if game == "starfield" and (starfield_lights or {}).get("lights") else "mobile"


def worker_argv(godot, stage, adapter_index, log_path, startup_path, startup_pin, rendering_method="mobile"):
    return [
        str(godot),
        "--path", str(stage),
        "--rendering-driver", "d3d12",
        "--rendering-method", rendering_method,
        "--gpu-index", str(adapter_index),
        "--audio-driver", "Dummy",
        "--xr-mode", "off",
        "--accessibility", "disabled",
        "--disable-render-loop",
        "--render-thread", "safe",
        "--script", "res://scene_worker.gd",
        "--log-file", str(log_path),
        "--",
        "--session", str(startup_path),
        "--session-bytes", str(startup_pin["bytes"]),
        "--session-sha256", startup_pin["sha256"],
    ]


def child_environment(layout):
    env = dict(os.environ)
    for name in ("TEMP", "TMP", "TMPDIR"):
        env[name] = str(layout["temp"])
    profile = layout["profile"]
    env["USERPROFILE"] = str(profile)
    env["APPDATA"] = str(profile / "AppData" / "Roaming")
    env["LOCALAPPDATA"] = str(profile / "AppData" / "Local")
    for name in ("OneDrive", "OneDriveConsumer", "OneDriveCommercial"):
        env.pop(name, None)
    return env


def prepare_profile(layout):
    for directory in (
        layout["temp"],
        layout["profile"] / "AppData" / "Local",
        layout["profile"] / "AppData" / "LocalLow",
        layout["profile"] / "AppData" / "Roaming",
    ):
        directory.mkdir(parents=True, exist_ok=True)


def spawn_worker(argv, cwd, env, stdout_path, stderr_path):
    startupinfo = None
    flags = 0
    if os.name == "nt":
        startupinfo = subprocess.STARTUPINFO()
        startupinfo.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        startupinfo.wShowWindow = 0  # SW_HIDE
        flags = subprocess.CREATE_NO_WINDOW
    with stdout_path.open("wb") as stdout, stderr_path.open("wb") as stderr:
        process = subprocess.Popen(
            argv,
            cwd=str(cwd),
            env=env,
            stdin=subprocess.DEVNULL,
            stdout=stdout,
            stderr=stderr,
            creationflags=flags,
            startupinfo=startupinfo,
        )
    return process


class ResidentProcess:
    def __init__(self, process):
        self.process = process
        self.pid = process.pid

    def poll(self):
        return self.process.exit_code()

    def kill(self):
        if self.poll() is None:
            self.process._api.terminate_process(self.process._live_handle(), 73)

    def close(self):
        self.process.close()


def spawn_resident_worker(argv, layout, lifecycle, detachable=True):
    """Assign the suspended Godot child to an owned Job before it can render."""
    import godot_win32

    api = godot_win32._api()
    k = _kernel32()
    job, port = api.create_job()
    worker = None
    handles = []
    try:
        with layout["stdout"].open("wb") as stdout, layout["stderr"].open("wb") as stderr:
            worker = api.create_suspended(argv, cwd=layout["session_dir"], stdin=None,
                                          stdout=stdout, stderr=stderr, environment=child_environment(layout))
        api.assign(job, worker._live_handle())
        job_ref = api._duplicate(job, 0, True, 2)  # DUPLICATE_SAME_ACCESS
        handles.append(job_ref)
        launcher = api.duplicate_query(api.k.GetCurrentProcess())
        handles.append(launcher)
        owner = None
        if lifecycle["owner_pid"]:
            owner = k.OpenProcess(0x101000, 1, lifecycle["owner_pid"])
            require(bool(owner), "lifecycle", "cannot retain a handle to the resident owner")
            handles.append(owner)
        worker_ref = api.duplicate_query(worker._live_handle())
        handles.append(worker_ref)
        startup = subprocess.STARTUPINFO(lpAttributeList={"handle_list": handles})
        guardian = Path(__file__).with_name("resident_guard.py")
        subprocess.Popen([sys.executable, "-B", str(guardian), str(layout["session_dir"]),
                          str(job_ref), str(launcher), str(owner or 0), str(worker_ref), str(int(detachable))],
                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                         startupinfo=startup, close_fds=True, creationflags=subprocess.CREATE_NO_WINDOW)
        worker._resume()
        return ResidentProcess(worker)
    except BaseException:
        if worker is not None:
            worker._abort_suspended()
            worker.close()
        raise
    finally:
        for handle in (*handles, job, port):
            api.close(handle)


def hide_process_windows(pid, timeout=5.0):
    """Hide the worker's top-level windows; a background session never takes the desktop."""
    if os.name != "nt":
        return 0
    user32 = ctypes.WinDLL("user32", use_last_error=True)
    callback_type = ctypes.WINFUNCTYPE(ctypes.c_bool, ctypes.c_void_p, ctypes.c_void_p)
    hidden = []

    def callback(hwnd, _):
        owner = ctypes.c_ulong(0)
        user32.GetWindowThreadProcessId(ctypes.c_void_p(hwnd), ctypes.byref(owner))
        if owner.value == pid:
            user32.ShowWindow(ctypes.c_void_p(hwnd), 0)  # SW_HIDE
            hidden.append(hwnd)
        return True

    proc = callback_type(callback)
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        user32.EnumWindows(proc, None)
        if hidden:
            break
        time.sleep(0.1)
    return len(hidden)


def _last_lines(path, count=20):
    try:
        lines = Path(path).read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError:
        return []
    return lines[-count:]


def expand_ready(worker_dir, envelope):
    """Restore the complete adoption proof, never accepting a sample as the roster."""
    if 'ready_details' not in envelope:
        return envelope
    leaf = Path(worker_dir) / 'ready-details.json'
    detail = envelope['ready_details']
    require(isinstance(detail, dict) and isinstance(detail.get('path'), str)
            and Path(detail['path']) == leaf and type(detail.get('bytes')) is int
            and 0 < detail['bytes'] <= MAX_FILE, 'ready_details', 'invalid session-local ready detail pin')
    godot_session.guarded(leaf, 'file')
    raw = read_bounded(leaf, detail['bytes'])
    require(len(raw) == detail['bytes'] and sha256(raw) == detail.get('sha256'),
            'ready_details', 'worker ready detail length/hash mismatch')
    full = godot_session.strict_json(raw)
    keys = ('schema', 'session_id', 'scene', 'worker_pid', 'startup_pin', 'device',
            'state_revision', 'next_sequence', 'control_limits')
    require(isinstance(full, dict) and all(k in envelope and full.get(k) == envelope[k] for k in keys),
            'ready_details', 'worker ready detail identity differs from summary')
    summary = envelope.get('ready_summary')
    require(isinstance(summary, dict) and summary.get('instances') == len(full['initial_state']['placements']),
            'ready_details', 'summary does not describe the complete placement table')
    return dict(full, ready_details=detail, ready_summary=summary)


def wait_for_ready(layout, process, expected_device_name, scene, startup_pin, timeout, method="mobile"):
    ready_path = layout["worker"] / "ready.json"
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if os.path.lexists(ready_path):
            ready = read_json(ready_path)
            require(ready.get("schema") == READY_SCHEMA, "ready_schema", "worker ready schema mismatch")
            require(ready.get("session_id") == layout["session_dir"].name, "ready_identity", "ready record belongs to another session")
            identity = {key: scene[key] for key in ("dataset_id", "revision", "entry_sha256")}
            require(ready.get("scene") == identity, "ready_scene", "ready scene identity differs from the requested package")
            require(ready.get("startup_pin") == startup_pin, "ready_startup", "ready record pins another startup file")
            device = ready.get("device")
            require(isinstance(device, dict), "ready_device", "ready record has no device facts")
            actual = device.get("name")
            if actual != expected_device_name:
                raise WorkerError(
                    "device_mismatch",
                    f"worker adopted {actual!r} but {expected_device_name!r} was declared; "
                    "check --adapter-index/--device-name (no silent fallback)",
                    exit_code=EXIT_PROCESS,
                )
            require(device.get("driver") == "d3d12" and device.get("method") == method,
                    "ready_device", f"worker is not D3D12/{method}")
            require(device.get("render_loop_enabled") is False, "ready_device", "render loop must stay disabled")
            return expand_ready(layout['worker'], ready)
        code = process.poll()
        if code is not None:
            raise WorkerError(
                "process_exited",
                f"worker exited with {code} before publishing ready; log tail: {_last_lines(layout['log'])}",
                exit_code=EXIT_PROCESS,
            )
        time.sleep(0.2)
    raise WorkerError(
        "timeout",
        f"worker did not publish ready within {timeout:.0f}s; log tail: {_last_lines(layout['log'])}",
        exit_code=EXIT_TIMEOUT,
    )


def _kernel32():
    kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
    kernel32.OpenProcess.argtypes = [ctypes.c_ulong, ctypes.c_int, ctypes.c_ulong]
    kernel32.OpenProcess.restype = ctypes.c_void_p
    kernel32.CloseHandle.argtypes = [ctypes.c_void_p]
    kernel32.GetExitCodeProcess.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.c_ulong)]
    return kernel32


def process_exit_code(pid, timeout):
    """Return the real exit code of an owned PID, or None if it is still running or gone."""
    require(os.name == "nt", "platform", "process exit proof requires Windows")
    kernel32 = _kernel32()
    handle = kernel32.OpenProcess(0x00100000 | 0x1000, 0, ctypes.c_ulong(pid))  # SYNCHRONIZE|QUERY_LIMITED
    if not handle:
        return None
    try:
        kernel32.WaitForSingleObject.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
        kernel32.WaitForSingleObject.restype = ctypes.c_ulong
        if kernel32.WaitForSingleObject(ctypes.c_void_p(handle), ctypes.c_ulong(int(timeout * 1000))) != 0:
            return None
        code = ctypes.c_ulong(0)
        require(bool(kernel32.GetExitCodeProcess(ctypes.c_void_p(handle), ctypes.byref(code))), "process", "cannot read exit code")
        return int(code.value)
    finally:
        kernel32.CloseHandle(ctypes.c_void_p(handle))


def pid_alive(pid):
    if os.name != "nt":
        return False
    kernel32 = _kernel32()
    handle = kernel32.OpenProcess(0x1000, 0, ctypes.c_ulong(pid))  # QUERY_LIMITED_INFORMATION
    if not handle:
        return False
    try:
        code = ctypes.c_ulong(0)
        if not kernel32.GetExitCodeProcess(ctypes.c_void_p(handle), ctypes.byref(code)):
            return False
        return int(code.value) == 259  # STILL_ACTIVE
    finally:
        kernel32.CloseHandle(ctypes.c_void_p(handle))


def load_control(layout):
    require(os.path.lexists(layout["control"]), "no_session", "no control.json; run `start` first")
    control = read_json(layout["control"])
    require(control.get("schema") == SCHEMA_CONTROL, "control_schema", "control file schema mismatch")
    require(control.get("session_id") == layout["session_dir"].name, "control_identity", "control file belongs to another session")
    return control


def save_control(layout, control):
    return write_atomic_json(layout["control"], control)


_interactive_client = None  # One admitted binding per warm Python process (never shared across processes).
_interactive_stdio = False


def make_client(control):
    global _interactive_client
    worker_dir = control.get("worker_dir") or str(Path(control["session_dir"]) / "worker")
    args = (control["work_root"], worker_dir, control["session_id"], control["scene"], tuple(control["protected_paths"]))
    ready = control.get("ready_pin") if _interactive_stdio else None
    if ready is None:
        return godot_session.SessionClient(*args)
    binding = (args, control["pid"], ready)
    if _interactive_client is None or _interactive_client[0] != binding:
        _interactive_client = (binding, godot_session.SessionClient(*args, ready_pin=ready))
    return _interactive_client[1]


def exchange(control, layout, op, payload, timeout, phases=None):
    """Publish one immutable request and wait for its response; persist sequence/revision."""
    began = time.perf_counter_ns()
    client = make_client(control)
    hits, reads = client.ready_hits, client.ready_reads
    sequence = int(control["next_sequence"])
    request = {
        "schema": SCHEMA_CONTROL_OP,
        "session_id": control["session_id"],
        "sequence": sequence,
        "request_id": f"{op}-{sequence}-{os.urandom(8).hex()}",
        "scene": control["scene"],
        "op": op,
        "payload": payload,
    }
    raw = json.dumps(request, sort_keys=True, separators=(",", ":"), ensure_ascii=True, allow_nan=False).encode("utf-8")
    encoded = time.perf_counter_ns()
    client.submit(raw, sequence)
    submitted = time.perf_counter_ns()
    deadline = time.monotonic() + timeout
    response_path = layout["worker"] / "responses" / f"{sequence:08d}.json"
    while True:
        # The worker publishes the complete response by rename. Until then, a
        # full Client.result() only reparses ready.json and rehashes the same
        # immutable request; perform the guarded, digest-bound read once it exists.
        if os.path.lexists(response_path):
            published = time.perf_counter_ns()
            result = client.result(sequence)
            if result["status"] == "responded":
                response = result["response"]
                parsed = time.perf_counter_ns()
                break
        if not pid_alive(control["pid"]):
            raise WorkerError("process_exited", f"worker pid {control['pid']} is gone before response {sequence}", exit_code=EXIT_PROCESS)
        if time.monotonic() > deadline:
            raise WorkerError("timeout", f"no response for {op} sequence {sequence} within {timeout:.0f}s", exit_code=EXIT_TIMEOUT)
        time.sleep(0.02 if payload.get("compact") else 0.1)
    control["next_sequence"] = int(response["next_sequence"])
    control["state_revision"] = int(response["state_revision"])
    control["last"] = {"sequence": sequence, "op": op, "ok": response["ok"], "status": response["status"]}
    save_control(layout, control)
    if phases is not None:
        phases.update(ipc_request_json=(encoded-began)//1000, ipc_submit=(submitted-encoded)//1000,
                      ipc_wait=(published-submitted)//1000, ipc_reply_read_parse=(parsed-published)//1000,
                      ipc_save_control=(time.perf_counter_ns()-parsed)//1000,
                      ipc_request_bytes=len(raw), ipc_reply_bytes=response_path.stat().st_size,
                      ready_cache_hits=client.ready_hits-hits, ready_full_reads=client.ready_reads-reads)
    if not response["ok"]:
        raise WorkerError(
            "rejected",
            f"{op} sequence {sequence} rejected: {json.dumps(response['error'], sort_keys=True, ensure_ascii=True)}",
            exit_code=EXIT_REJECTED,
        )
    return response


def png_size(raw):
    require(raw[:8] == PNG_SIGNATURE and len(raw) >= 24, "png", "not a PNG image")
    return int.from_bytes(raw[16:20], "big"), int.from_bytes(raw[20:24], "big")


def encode_fast_png(rgba, width, height):
    """Lossless RGBA8 PNG, filter zero and zlib level 1. No color conversion."""
    import zlib
    stride = width * 4
    require(len(rgba) == stride * height, "capture_size", "RGBA8 byte count differs")
    scanlines = bytearray((stride + 1) * height)
    for y in range(height):
        offset = y * (stride + 1) + 1
        scanlines[offset:offset + stride] = rgba[y * stride:(y + 1) * stride]
    def chunk(kind, payload):
        data = kind + payload
        return struct.pack(">I", len(payload)) + data + struct.pack(">I", zlib.crc32(data))
    return (PNG_SIGNATURE + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(scanlines, 1)) + chunk(b"IEND", b""))


def fast_capture_png(capture, layout, expected_size):
    size = capture.get("size")
    require(isinstance(size, list) and len(size) == 2 and
            all(godot_session.integer(n, 1, 8192) for n in size) and
            (expected_size is None or tuple(size) == tuple(expected_size)), "capture_size", "Invalid RGBA dimensions")
    width, height = map(int, size)
    pins = capture.get("raw") or {}
    seq = capture.get("capture_sequence")
    require(godot_session.integer(seq, 1, 100000), "capture_result", "Missing capture sequence")
    leaf = f"captures/{int(seq):08d}/colour.rgba8"
    require(pins.get("path") == leaf and pins.get("bytes") == width * height * 4,
            "capture_file", "Unexpected RGBA artifact path or size")
    source = layout["worker"] / leaf
    start = time.perf_counter_ns()
    godot_session.guarded(source, "file")
    rgba = read_bounded(source, width * height * 4)
    require(len(rgba) == pins["bytes"] and sha256(rgba) == pins.get("sha256"), "capture_file", "RGBA bytes differ from pin")
    verified = time.perf_counter_ns()
    png = encode_fast_png(rgba, width, height)
    encoded = time.perf_counter_ns()
    budget = capture.get("png_budget_bytes")
    require(godot_session.integer(budget, 1, 256 * 1024 * 1024) and len(png) <= budget,
            "capture_output_bound", "Fast PNG exceeds the worker's reservation")
    path = source.with_suffix(".png")
    pending = path.with_name(".colour.fast.png.pending")
    require(not os.path.lexists(path), "capture_file", "PNG publication already exists")
    with pending.open("xb") as stream:
        stream.write(png)
    pending.rename(path)
    return path, png, {"python_rgba_verify": (verified - start) // 1000,
                       "python_png_encode": (encoded - verified) // 1000,
                       "python_png_publish": (time.perf_counter_ns() - encoded) // 1000}


def verify_capture(response, layout, expected_size):
    capture = response["result"].get("capture")
    require(isinstance(capture, dict), "capture_result", "capture response has no capture record")
    phase = dict(capture.get("phase_us") or {})
    if capture.get("output_mode") == "raw_for_fast_png":
        path, raw, codec = fast_capture_png(capture, layout, expected_size)
        phase.update(codec)
    else:
        started = time.perf_counter_ns()
        png = capture.get("png")
        require(isinstance(png, dict) and isinstance(png.get("path"), str), "capture_result", "capture response has no PNG pin")
        path = layout["worker"] / png["path"]
        require(path.is_file(), "capture_file", "captured PNG is missing")
        raw = read_bounded(path, 256 * 1024 * 1024)
        require(len(raw) == png["bytes"] and sha256(raw) == png["sha256"], "capture_file", "captured PNG bytes differ from its pin")
        phase["python_png_verify"] = (time.perf_counter_ns() - started) // 1000
    size = png_size(raw)
    require(size == tuple(capture.get("png_decoded_size", size)), "capture_size", "PNG size differs from decoded size")
    if expected_size is not None:
        require(size == tuple(expected_size), "capture_size", f"capture is {size[0]}x{size[1]}, expected {expected_size[0]}x{expected_size[1]}")
    raw_pin = capture.get("raw") or {}
    shot = {"png": str(path), "bytes": len(raw), "sha256": sha256(raw), "size": list(size),
            "raw_sha256": raw_pin.get("sha256"), "phase_us": phase,
            "diagnostic_mode": capture.get("diagnostic_mode", "audit"),
            "manual_draw_count": capture.get("manual_draw_count", 2)}
    if isinstance(response['result'].get('live_records'),dict):
        shot['live_records'] = response['result']['live_records']
    if isinstance(capture.get("render_performance"), dict):
        shot["render_performance"] = {**capture["render_performance"],
                                       "draw_to_capture_us": capture.get("draw_to_capture_us")}
    # An empty frame is published as a degraded capture, never as a session failure; surface the
    # coverage numbers so callers can distinguish "nothing in frame" from "renderer broke".
    if isinstance(capture.get("diagnostic"), dict):
        shot["diagnostic"] = capture["diagnostic"]
        shot["diagnostic_degraded"] = bool(capture.get("diagnostic_degraded",
                                                    capture["diagnostic"].get("degraded", False)))
    return shot


def verify_capture_poses(response, layout, expected_size, poses):
    result = response["result"]
    frames = result.get("frames")
    require(isinstance(frames, list) and len(frames) == len(poses), "capture_result", "Batch frame count differs from requested poses")
    shots, last = [], None
    f32 = lambda x: struct.unpack("<f", struct.pack("<f", x))[0]
    for i, (frame, pose) in enumerate(zip(frames, poses, strict=True)):
        require(isinstance(frame, dict) and frame.get("pose_index") == i and
                frame.get("output_mode") == "raw_for_fast_png" and frame.get("manual_draw_count") == 1 and
                all(frame.get(k) == response.get(k) for k in ("sequence", "request_id", "state_revision", "scene")),
                "capture_result", "Batch frame order/request binding differs")
        sequence = frame.get("capture_sequence")
        require(godot_session.integer(sequence, 1, 100000) and (last is None or sequence == last + 1),
                "capture_result", "Batch capture sequences are not consecutive")
        last = sequence
        camera = frame.get("camera")
        fov = f32(pose["fov"]) if "fov" in pose else result.get("base_fov")
        require(isinstance(camera, dict) and all(camera.get(k) == [f32(x) for x in pose[k]] for k in ("eye", "look_at"))
                and frame.get("fov") == fov, "capture_result", "Batch frame camera/FOV differs from request")
        shot = verify_capture({"result": {"capture": frame}}, layout, expected_size)
        shots.append({"pose_index": i, "capture_sequence": int(sequence),
                      "camera": camera, "fov": fov, **shot})
    return shots


def state_camera(response):
    return (response["result"].get("adopted_state") or {}).get("camera")


def command_start(args):
    layout = new_session_layout(args.work_root, args.session_id)
    require(args.device in DEVICE_KINDS, "device_kind", "device must be hardware or software-regression")
    require(isinstance(args.adapter_index, int) and args.adapter_index >= 0, "adapter", "--adapter-index must be a non-negative integer")
    require(bool(args.expected_device_name), "device_name", "--device-name is required")
    godot = Path(os.fspath(args.godot or os.environ.get("BGS_SCENE_GODOT") or ""))
    require(str(godot) not in ("", ".") and godot.is_file(), "godot", "--godot or BGS_SCENE_GODOT must name the qualified Godot executable")
    product_root = Path(args.product_root).resolve() if args.product_root else Path(__file__).resolve().parent.parent
    loaded = load_scene(args.scene)
    height_fog = getattr(args, "height_fog", None)
    if getattr(args, "fo4_height_fog", None) is not None:
        height_fog = fo4_height_fog(read_json(args.fo4_height_fog, cap=1024 * 1024),
                                    read_json(args.scene, cap=MAX_SCENE_JSON))
    camera = camera_from_arguments(args)
    lifecycle = resident_lifecycle(os.getpid(), getattr(args, "owner_pid", None),
                                   getattr(args, "idle_timeout_seconds", None))
    if lifecycle["owner_pid"]:
        require(pid_alive(lifecycle["owner_pid"]), "lifecycle", "resident owner is not running")
    layout["session_dir"].mkdir(parents=True)
    if args.capture_config:
        config_path = Path(godot_session.ordinary_path(args.capture_config))
        require(config_path.is_file(), "capture_config", "--capture-config must be an existing file")
        config_pin = pin(config_path)
        config_value = read_json(config_path)
        resolution = config_value.get("resolution") or {}
        expected_size = (resolution.get("width"), resolution.get("height")) if resolution else None
    else:
        config_value = build_capture_config(args.device, args.width, args.height, args.msaa, camera)
        config_pin = write_new_json(layout["capture_config"], config_value)
        expected_size = (config_value["resolution"]["width"], config_value["resolution"]["height"])
    # Publishing startup.json signals a possibly live child to the MCP cleanup
    # guard, so an admission refusal must happen before this handoff.
    gpu = gpu_preflight(layout, args, config_value, getattr(args, 'gpu_payload', 0) or loaded['gpu_payload'])
    stage_pins = stage_project(product_root, layout["stage"])
    write_preview_settings(layout["stage"], getattr(args, "projection", None),
                           getattr(args, "fov", None), getattr(args, "near", None), height_fog,
                           getattr(args, "starfield_lights", None), getattr(args, "native_shadow_roles", None))
    startup = build_startup(layout, loaded, config_pin, args.expected_device_name, args.session_id)
    startup["lifecycle"] = lifecycle
    startup_pin = write_new_json(layout["startup"], startup)
    prepare_profile(layout)
    starfield_lights = getattr(args, "starfield_lights", None)
    method = resident_rendering_method(loaded["game"], starfield_lights)
    argv = worker_argv(godot, layout["stage"], args.adapter_index, layout["log"], layout["startup"], startup_pin, method)
    started = time.time()
    process = spawn_resident_worker(argv, layout, lifecycle, getattr(args, "detachable", True))
    try:
        hidden = hide_process_windows(process.pid)
        ready = wait_for_ready(layout, process, args.expected_device_name, loaded["scene"], startup_pin,
                               args.ready_timeout, method)
        if method == "forward_plus":
            setup = (ready.get("setup") or {}).get("starfield_lights") or {}
            authored_count = len(starfield_lights["lights"])
            require((ready.get("device") or {}).get("method") == method and
                    len(setup.get("active") or []) == authored_count,
                    "starfield_lights", f"Forward+ worker did not enable all {authored_count} authored light placements")
        observed_fog = (ready.get("setup") or {}).get("preview_fog")
        if height_fog is not None:
            require(isinstance(observed_fog, dict) and observed_fog.get("mode") == height_fog["mode"],
                    "fo4_height_fog", "worker did not adopt the FO4 height-fog preview")
    except BaseException as error:
        process.kill()
        if isinstance(error, WorkerError):
            check_gpu_readback(layout, gpu, error)
        raise
    finally:
        process.close()
    nodes = (ready.get("members") or {}).get("nodes") or {}
    instances = sorted({node.get("instance_id") for node in nodes.values()
                        if isinstance(node, dict) and isinstance(node.get("instance_id"), str) and node.get("instance_id")})
    if Path(args.scene).name == "scene-set.json":
        members = ready.get("members") or {}
        ids = members.get("instance_ids")
        placements = (ready.get("initial_state") or {}).get("placements") or {}
        require(members.get("scope") == "cell-set-member-digest-v1" and isinstance(ids, list)
                and len(ids) == len(placements) and set(ids) == set(placements)
                and members.get("nodes_count", 0) >= len(ids), "ready_members",
                "Multipart worker did not adopt the complete cell instance roster")
        instances = sorted(ids)
    require(bool(instances), "ready_members", "ready record lists no instance members")
    control = {
        "schema": SCHEMA_CONTROL,
        "session_id": args.session_id,
        "pid": process.pid,
        "work_root": str(layout["work_root"]),
        "session_dir": str(layout["session_dir"]),
        "worker_dir": str(layout["worker"]),
        "stage": str(layout["stage"]),
        "product_root": str(product_root),
        "godot": str(godot),
        "argv": argv,
        "hidden_windows": hidden,
        "adapter_index": args.adapter_index,
        "expected_device_name": args.expected_device_name,
        "gpu_memory_plan": gpu,
        "scene": loaded["scene"],
        "game": loaded["game"],
        "scene_pin": loaded["pin"],
        "startup_pin": startup_pin,
        "capture_config_pin": config_pin,
        "capture_size": list(expected_size) if expected_size else None,
        "compact_interaction_receipts": (ready.get("setup") or {}).get("compact_interaction_receipts") is True,
        "fast_capture_raw": (ready.get("setup") or {}).get("fast_capture_raw") is True,
        "max_capture_poses": (ready.get("setup") or {}).get("max_capture_poses", 0),
        "protected_paths": [str(Path(loaded["pin"]["path"]).parent), str(product_root)],
        "ready_pin": pin(layout["worker"] / "ready.json"),
        "ready_device": ready["device"],
        "instances": instances,
        "room_source": getattr(args,'room_source',None),
        "state_revision": int(ready["state_revision"]),
        "next_sequence": int(ready["next_sequence"]),
        "started_at": started,
        "stage_pins": stage_pins,
    }
    save_control(layout, control)
    return {
        "ok": True,
        **({'cell_fog': observed_fog} if observed_fog else {}),
        **({'room_reflections': ready['setup']['room_reflections']}
           if (ready.get('setup') or {}).get('room_reflections') else {}),
        "session_id": args.session_id,
        "pid": process.pid,
        "session_dir": str(layout["session_dir"]),
        "stage": str(layout["stage"]),
        "scene": loaded["scene"],
        "scene_game": loaded["game"],
        "capture_size": control["capture_size"],
        "instances": instances,
        "device": ready["device"],
        "ready_pin": control["ready_pin"],
        "ready_us": (ready.get('setup') or {}).get('ready_us', {}),
        **({'ready_details': ready['ready_details'], 'ready_summary': ready['ready_summary']}
           if 'ready_details' in ready else {}),
        "state_revision": control["state_revision"],
        "next_sequence": control["next_sequence"],
        "hidden_windows": hidden,
        "elapsed_ms": int((time.time() - started) * 1000),
    }


def world_job_argv(godot, stage, adapter_index, log_path, config_path, config_pin):
    """Finite job argv: normal render loop, no scene-worker flags, no --disable-render-loop."""
    return [
        str(godot),
        "--path", str(stage),
        "--rendering-driver", "d3d12",
        "--rendering-method", "mobile",
        "--gpu-index", str(adapter_index),
        "--audio-driver", "Dummy",
        "--xr-mode", "off",
        "--accessibility", "disabled",
        "--script", "res://world_capture.gd",
        "--log-file", str(log_path),
        "--",
        "--world-capture", str(config_path), str(config_pin["bytes"]), config_pin["sha256"],
    ]


def load_world_job(config_path, device_name):
    """Validate a world-capture job config, its world pin and the caller-declared device."""
    raw = read_bounded(config_path, 1024 * 1024)
    try:
        job, pin = world_contract.load_job(str(config_path))
    except (world_contract.ContractError, ValueError) as error:
        raise WorkerError("world_job", str(error)) from None
    require(job["device_name"] == device_name, "world_device",
            f"config device_name {job['device_name']!r} != --device-name {device_name!r}")
    require(job["device"]["kind"] == "hardware", "world_device", "world-capture is hardware-only (no software fallback)")
    try:
        world_contract.verify_world_pin(job["world"]["path"], job["world"])
    except (world_contract.ContractError, ValueError) as error:
        raise WorkerError("world_pin", str(error)) from None
    return job, pin, raw


def finalize_world_job(layout, job_output, job, argv, pid, exit_code, elapsed, pins):
    receipt_path = job_output / "capture.json"
    require(receipt_path.is_file(), "world_receipt", "world job exited 0 without capture.json")
    raw = read_bounded(receipt_path, 16 * 1024 * 1024)
    receipt = godot_session.strict_json(raw)
    try:
        checked = world_contract.check_receipt(receipt, job, verify_files=True)
    except (world_contract.ContractError, ValueError) as error:
        raise WorkerError("world_receipt", str(error)) from None
    summary = {
        "schema": "bgs-scene-world-job/v1",
        "ok": True,
        "status": "completed",
        "session_id": layout["session_dir"].name,
        "pid": pid,
        "exit_code": exit_code,
        "elapsed_ms": int(elapsed * 1000),
        "argv": argv,
        "device": receipt["device"],
        "viewport": checked["viewport"],
        "frames": [{"id": frame["id"], "png": pin(frame["png"]["path"])} for frame in receipt["frames"]],
        "receipt": pin(receipt_path),
        "pins": pins,
    }
    write_atomic_json(layout["job_receipt"], summary)
    return summary


def command_world_capture(args):
    """Run a pinned portable world or native exterior with one renderer and ordered poses."""
    config_path = Path(godot_session.ordinary_path(args.config))
    raw_job = read_json(config_path)
    if isinstance(raw_job, dict) and raw_job.get("schema") == "bgs-scene-exterior-view/v1":
        return command_exterior_view(args, raw_job)
    layout = new_session_layout(args.work_root, args.session_id)
    require(isinstance(args.adapter_index, int) and args.adapter_index >= 0, "adapter",
            "--adapter-index must be a non-negative integer")
    godot = Path(os.fspath(args.godot or os.environ.get("BGS_SCENE_GODOT") or ""))
    require(str(godot) not in ("", ".") and godot.is_file(), "godot",
            "--godot or BGS_SCENE_GODOT must name the qualified Godot executable")
    product_root = Path(args.product_root).resolve() if args.product_root else Path(__file__).resolve().parent.parent
    layout["session_dir"].mkdir(parents=True)
    job_output = layout["job"] / "output"
    job, config_pin, _ = load_world_job(Path(godot_session.ordinary_path(args.config)), args.device_name)
    staged = dict(job)
    staged["output"] = str(job_output)
    try:
        staged = world_contract.validate_job(staged)
    except (world_contract.ContractError, ValueError) as error:
        raise WorkerError("world_job", str(error)) from None
    staged_pin = write_new_json(layout["staged_config"], staged)
    stage_pins = stage_project(product_root, layout["stage"], WORLD_CLOSURE)
    prepare_profile(layout)
    argv = world_job_argv(godot, layout["stage"], args.adapter_index, layout["log"], layout["staged_config"], staged_pin)
    if args.dry_run:
        return {"ok": True, "status": "validated", "dry_run": True, "world": job["world"],
                "poses": [pose["id"] for pose in job["poses"]],
                "resolution": job["resolution"], "argv": argv, "stage_pins": stage_pins}
    gpu = gpu_preflight(layout, args, job, job['world']['bytes'])
    started = time.time()
    process = spawn_worker(argv, layout["session_dir"], child_environment(layout), layout["stdout"], layout["stderr"])
    hidden = hide_process_windows(process.pid)
    try:
        exit_code = process.wait(timeout=args.job_timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait()
        raise WorkerError("timeout", f"world job still running after {args.job_timeout:.0f}s; "
                                     f"log tail: {_last_lines(layout['log'])}", exit_code=EXIT_TIMEOUT)
    elapsed = time.time() - started
    if exit_code != 0:
        failed_path = job_output / "failed.json"
        detail = {}
        if failed_path.is_file():
            try:
                detail = read_json(failed_path)
            except WorkerError:
                detail = {"error": "failed.json unreadable"}
        check_gpu_readback(layout, gpu, detail)
        raise WorkerError("world_failed",
                          f"world job exited {exit_code}: {json.dumps(detail, sort_keys=True, ensure_ascii=True)}; "
                          f"log tail: {_last_lines(layout['log'])}", exit_code=EXIT_PROCESS)
    pins = {"godot": pin(godot), "config_source": config_pin, "config_staged": staged_pin,
            "stage": stage_pins,
            "world": {"path": job["world"]["path"], "bytes": job["world"]["bytes"],
                      "sha256": job["world"]["sha256"]}}
    summary = finalize_world_job(layout, job_output, job, argv, process.pid, exit_code, elapsed, pins)
    summary["hidden_windows"] = hidden
    return summary


def command_camera(args):
    began = time.perf_counter_ns()
    layout = existing_session_layout(args.work_root, args.session_id)
    control = load_control(layout)
    loaded = time.perf_counter_ns()
    camera = camera_from_arguments(args)
    require(camera is not None, "camera_arguments", "camera command needs --camera or --eye/--look-at/--span")
    payload = {"expected_state_revision": int(control["state_revision"]), "camera": camera}
    if control.get("compact_interaction_receipts"):
        payload["compact"] = True
    started = time.perf_counter_ns()
    ipc = {}
    response = exchange(control, layout, "state.apply", payload, args.timeout, ipc)
    return {
        "ok": True,
        "status": "applied",
        "sequence": int(response["sequence"]),
        "state_revision": int(response["state_revision"]),
        "camera": state_camera(response),
        "ipc": ipc,
        "phase_us": {**response["result"].get("phase_us", {}),
                     "python_load_control": (loaded - began) // 1000,
                     "python_camera_args": (started - loaded) // 1000,
                     "python_request_reply": (time.perf_counter_ns() - started) // 1000},
    }


def remember_shot(layout, label, shot):
    control = load_control(layout)
    record = {key: value for key, value in shot.items() if key not in ("label", "apply_sequence")}
    control["last_capture"] = record
    control.setdefault("shots", []).append({"label": label, **shot})
    save_control(layout, control)


def command_capture(args):
    layout = existing_session_layout(args.work_root, args.session_id)
    control = load_control(layout)
    payload = {"expected_state_revision": int(control["state_revision"])}
    if control.get("compact_interaction_receipts"):
        payload["compact"] = True
    if getattr(args, "fast", False) and control.get("fast_capture_raw"):
        payload["fast"] = True
    poses = None
    if getattr(args, "poses", None) is not None:
        maximum = control.get("max_capture_poses", 0)
        require(godot_session.integer(maximum, 1, 8), "capture_poses_unsupported", "Restart this session with a worker supporting batch poses")
        poses = godot_session.strict_json(args.poses.encode("utf-8"))
        require(isinstance(poses, list) and 1 <= len(poses) <= maximum, "capture_poses", f"Expected 1 to {maximum} ordered poses")
        require(payload.get("fast") and payload.get("compact"), "capture_poses", "Poses require fast capture with compact receipts")
        payload["poses"] = poses
    started = time.perf_counter_ns()
    ipc_phases = {}
    try:
        response = exchange(control, layout, "capture", payload, args.timeout, ipc_phases)
    except (WorkerError, godot_session.SessionError) as error:
        check_gpu_readback(layout, control.get('gpu_memory_plan'), error)
        raise
    exchanged = time.perf_counter_ns()
    if poses is not None:
        frames = verify_capture_poses(response, layout, control.get("capture_size"), poses)
        control["last_capture"] = frames[-1]
        save_control(layout, control)
        return {"ok": True, "status": "completed", "sequence": int(response["sequence"]),
                "state_revision": int(response["state_revision"]), "camera": state_camera(response),
                "frames": frames, "ipc": ipc_phases,
                "phase_us": {**response["result"].get("phase_us", {}),
                             "python_request_reply": (exchanged - started) // 1000}}
    shot = verify_capture(response, layout, control.get("capture_size"))
    shot["ipc"] = ipc_phases
    shot["phase_us"]["python_request_reply"] = (exchanged - started) // 1000
    control["last_capture"] = shot
    save_control(layout, control)
    return {"ok": True, "status": "completed", "sequence": int(response["sequence"]),
            "state_revision": int(response["state_revision"]), "camera": state_camera(response), **shot}


def apply_record_batch(layout, control, batch_value, *, reason, timeout, session=None, generation=None, batch_pin=None, game=None):
    """Validate one record-update batch and submit it as a single atomic state.apply."""
    batch = validate_record_batch(batch_value, control.get("instances") or (), game or control.get("game", "starfield"))
    overrides = control.get('record_overlays',{})
    original = (control.get('room_source') or {}).get('originals',{})
    hidden = {original[form]['id'] for form in overrides if form in original}
    require(not hidden.intersection(batch['placements']), 'batch_instance',
            'This record was replaced or removed. Refresh it via records, not a stale raw placement.')
    require(batch["expected_state_revision"] == int(control["state_revision"]), "batch_revision",
            f"batch expects revision {batch['expected_state_revision']} but the worker is at "
            f"{control['state_revision']}; re-read and rebuild the batch")
    response = exchange(control, layout, "state.apply",
                        {"expected_state_revision": batch["expected_state_revision"],
                         "placements": batch["placements"]}, timeout)
    control = load_control(layout)
    control["last_records"] = {
        "batch": batch_pin,
        "sequence": int(response["sequence"]),
        "state_revision": int(response["state_revision"]),
        "reason": reason,
        "generation": generation,
        "session": session,
        "updates": [{"instance_id": update["instance_id"], "record": update["record"]} for update in batch["updates"]],
    }
    save_control(layout, control)
    return batch, response


def command_apply_records(args):
    """Apply one batch of xEdit record updates (raw f32 leaves) to the running worker."""
    layout = existing_session_layout(args.work_root, args.session_id)
    control = load_control(layout)
    if getattr(args, 'record', None):
        import cell_record_edits
        return cell_record_edits.apply(args, layout, control)
    batch_path = Path(godot_session.ordinary_path(args.batch))
    require(batch_path.is_file(), "batch_file", "--batch must be an existing file")
    raw = read_bounded(batch_path, 1024 * 1024)
    batch, response = apply_record_batch(layout, control, godot_session.strict_json(raw),
                                         reason="manual", timeout=args.timeout, batch_pin=pin(batch_path, raw))
    return {
        "ok": True,
        "status": "applied",
        "sequence": int(response["sequence"]),
        "state_revision": int(response["state_revision"]),
        "batch": pin(batch_path, raw),
        "updates": [{"instance_id": update["instance_id"], "record": update["record"],
                     "placement": batch["placements"][update["instance_id"]]} for update in batch["updates"]],
    }


def command_reconnect(args):
    """Feed one xEdit session observation to the resident worker through the reconnect machine."""
    layout = existing_session_layout(args.work_root, args.session_id)
    control = load_control(layout)
    state_path = layout["session_dir"] / "reconnect.json"
    state = read_json(state_path) if os.path.lexists(state_path) else reconnect.empty_state()
    observation_path = Path(godot_session.ordinary_path(args.observation))
    require(observation_path.is_file(), "observation_file", "--observation must be an existing file")
    observation_raw = read_bounded(observation_path, 1024 * 1024)
    observation = godot_session.strict_json(observation_raw)
    require(isinstance(observation, dict) and set(observation) == {"schema", "observed_at_ms", "session", "records"},
            "observation_shape", "observation needs exactly schema/observed_at_ms/session/records")
    require(observation["schema"] == reconnect.SCHEMA_OBSERVATION, "observation_schema",
            f"observation schema must be {reconnect.SCHEMA_OBSERVATION}")
    session = reconnect.validate_session(observation["session"])
    records = observation["records"]
    require(isinstance(records, list) and records, "observation_records", "observation needs at least one record")
    probe = {"schema": reconnect.SCHEMA_BATCH, "expected_state_revision": int(control["state_revision"]),
             "updates": records}
    validate_record_batch(probe, control.get("instances") or (), control.get("game", "starfield"))  # record shape/binding only; not applied yet
    records_sha = reconnect.records_digest(records)
    decision = reconnect.decide(state, session, records_sha, observation["observed_at_ms"])
    summary = {"ok": decision["op"] != "reject", "op": decision["op"], "reason": decision["reason"],
               "generation": decision["generation"],
               "session": {"pid": session["pid"], "created_time": session["created_time"],
                           "profile": session["profile"], "contract": session["contract"],
                           "dirty": session["dirty"], "pending": session["pending"]},
               "records_sha256": records_sha,
               "state_revision": int(control["state_revision"])}
    if args.dry_run:
        summary["dry_run"] = True
        return summary
    applied = None
    if decision["op"] in reconnect.APPLY_OPS:
        batch, response = apply_record_batch(layout, control, probe, reason=f"reconnect:{decision['op']}",
                                             timeout=args.timeout,
                                             session={key: session[key] for key in
                                                      ("pid", "created_time", "profile", "contract")},
                                             generation=decision["generation"],
                                             batch_pin=pin(observation_path, observation_raw))
        applied = {"sequence": int(response["sequence"]), "state_revision": int(response["state_revision"]),
                   "records_sha256": records_sha}
        summary.update({"sequence": int(response["sequence"]),
                        "state_revision": int(response["state_revision"]),
                        "updates": [{"instance_id": update["instance_id"], "record": update["record"]}
                                    for update in batch["updates"]]})
    state = reconnect.advance(state, decision, applied)
    write_atomic_json(state_path, state)
    summary["reconnect_state"] = {"path": str(state_path), "generation": state["generation"],
                                  "binding": state["binding"], "last_applied": state["last_applied"]}
    if decision["op"] == "reject":
        raise WorkerError("reconnect_reject",
                          f"new xEdit session is incompatible ({decision['reason']}): contract/profile/plugin digest "
                          "differ from the one this worker was loaded under; restart the worker with a package "
                          "exported from the current load order", exit_code=EXIT_PROCESS)
    return summary


SCHEMA_VIEW = "bgs-scene-view/v1"
SCHEMA_VIEW_MANIFEST = "bgs-scene-view-manifest/v1"
VIEW_GAMES = ("starfield", "fallout4", "skyrim-se-classic", "skyrim-ng")
VIEW_NIF_PATHS = ("Model\\MODL", "MODL")


def _xedit_call(pipe, command, args, label):
    reply = pipe.call(command, args)
    if reply.get("ok") is not True or not isinstance(reply.get("result"), dict):
        raise WorkerError("xedit_read", "%s: %s failed: %s" % (label, command, json.dumps(reply.get("error"))[:200]))
    return reply["result"]


def _xedit_model_path(pipe, base_file, base_form):
    for path in VIEW_NIF_PATHS:
        result = _xedit_call(pipe, "elements.get", {"file": base_file, "formId": base_form, "path": path},
                             "%s:%s %s" % (base_file, base_form, path))
        value = (result.get("object") or {}).get("value")
        if isinstance(value, str) and value.lower().endswith(".nif"):
            return value
    result = _xedit_call(pipe, "elements.get", {"file": base_file, "formId": base_form, "path": "Model"},
                         "%s:%s Model" % (base_file, base_form))
    summary = (result.get("object") or {}).get("summary")
    if isinstance(summary, str) and summary.lower().endswith(".nif"):
        return summary
    raise WorkerError("xedit_model", "%s:%s has no model filename element" % (base_file, base_form))


def _logical_nif(value):
    text = value.replace("\\", "/").strip().lstrip("/").lower()
    text = re.sub(r"/+", "/", text)
    # The game sometimes serializes a Data-relative path under MODL. The
    # daemon may already have prepended the virtual meshes/ prefix to it.
    if text.startswith("meshes/data/meshes/"):
        text = text[len("meshes/data/"):]
    elif text.startswith("data/meshes/"):
        text = text[len("data/"):]
    if not text.startswith("meshes/"):
        text = "meshes/" + text
    if not text.endswith(".nif"):
        raise WorkerError("xedit_model", "model filename is not a NIF: %s" % value[:120])
    return text


def _model_id(nif):
    stem = nif.rsplit("/", 1)[-1][:-4]
    text = re.sub(r"[^a-z0-9_]+", "_", stem).strip("_")
    return (text or "model")[:32]


def _file_for_form_id(files, form_id, game=None):
    slots = file_slots(files)
    prefix = owner_slot(form_id, slots, game)
    if prefix in slots:
        return slots[prefix]
    raise WorkerError("xedit_base", "no loaded file owns form prefix %s for %s" % (prefix, form_id))


def _resident_instance_id(form_id, full=False):
    form = form_id.upper().zfill(8)
    # The six-character legacy key drops the namespace byte: FE and FD can
    # collide with each other and with a large full plugin's object ID.
    return "refr-" + (form if full or form.startswith(("FE", "FD")) else form[-6:])


def read_view_record(pipe, files, file_name, form_id, game, *, winning=False):
    """Read one REFR's seven leaves, its base object and that base model filename through xEdit."""
    text = form_id[2:] if form_id[:2].lower() == "0x" else form_id
    if not (1 <= len(text) <= 8 and all(c in "0123456789abcdefABCDEF" for c in text)):
        raise WorkerError("record_form_id", "record form id must be 1..8 hex digits: %s" % form_id)
    text = text.upper().zfill(8)
    record_file = file_name
    if winning:
        resolved = _xedit_call(pipe, "records.winning_override", {"file": file_name, "formId": text},
                               "%s:%s winning override" % (file_name, text))
        winner = resolved.get("object") or {}
        locator = resolved.get("locator") or {}
        require(winner.get("signature") in {"REFR", "ACHR"} and not winner.get("isDeleted")
                and str(locator.get("formId", "")).upper() == text and bool(locator.get("file")),
                "record_rebind", "Cannot refresh deleted or replaced placement %s:%s" % (file_name, text))
        file_name = locator["file"]
        record_file = _file_for_form_id(files, text, game)
    fields = []
    bit_source = "payload-bits"
    for path in REFR_FIELDS:
        request = {"file": file_name, "formId": text, "path": path, "includeValueDetails": True}
        reply = pipe.call("elements.get", request)
        if reply.get("ok") is not True and path == "XSCL":
            # A REFR without its own XSCL subrecord inherits scale 1.0; the wire still wants 7 leaves.
            error = reply.get("error") or {}
            if error.get("code") == "element_not_found":
                fields.append({"path": path, "bits": "3F800000"})
                bit_source = "engine-default"
                continue
        result = _xedit_call(pipe, "elements.get", request, "%s:%s %s" % (file_name, text, path))
        details = result.get("valueDetails") or {}
        if details.get("valueType") == "f32" and isinstance(details.get("bitsHex"), str):
            fields.append({"path": path, "bits": details["bitsHex"]})
            continue
        # Older automation contracts (e.g. 0.21 SSE builds) expose only the displayed value; the
        # same 4-byte f32 payload is reconstructed from that text and the receipt records the source.
        object_row = result.get("object") or {}
        shown = object_row.get("value")
        try:
            value = float(shown)
        except (TypeError, ValueError):
            raise WorkerError("xedit_leaf", "%s carries neither f32 details nor a numeric value" % path) from None
        fields.append({"path": path, "bits": struct.pack(">f", value).hex().upper()})
        bit_source = "display-value"
    values, matrix = record_placement(fields, game)
    record = _xedit_call(pipe, "records.get", {"file": file_name, "formId": text}, "%s:%s" % (file_name, text))
    display = str((record.get("object") or {}).get("displayNameKey", ""))
    match = re.search(r"\[([A-Z]{4}):([0-9A-Fa-f]{8})\]", display)
    if not match:
        raise WorkerError("xedit_base", "%s:%s carries no base reference: %s" % (file_name, text, display[:120]))
    signature, base_id = match.group(1), match.group(2).upper()
    base_file = _file_for_form_id(files, base_id, game)
    nif = _logical_nif(_xedit_model_path(pipe, base_file, base_id))
    return {
        "record": {"file": record_file, "formId": text},
        "sourceFile": file_name,
        "bit_source": bit_source,
        "signature": signature,
        "base": {"file": base_file, "formId": base_id, "display": display[:200]},
        "nif": nif,
        "fields": fields,
        "values": values,
        "placement": matrix,
    }


#: The exporter names a dependency it could not open as `... Required resource is missing: <path>`.
MISSING_RESOURCE = re.compile(r"Required resource is missing:\s*(.+?)\s*$")


def _optional_texture_notes(payload):
    """Keep an admitted draw distinct from a skipped model, even on archive retry."""
    data = payload.get('data') or {}
    rows = [note.partition(':')[::2] for note in data.get('accepted_approximations', []) if isinstance(note, str)]
    rows.extend((item.get('logical_nif'), item.get('feature')) for item in data.get('unsupported_features', [])
                if isinstance(item, dict))
    result = []
    for nif, note in rows:
        if not isinstance(note, str) or not isinstance(nif, str):
            continue
        kind, _, payload_path = note.partition(':')
        if kind == 'optional_texture_missing':
            role, _, path = payload_path.partition(':')
        elif kind == 'missing_diffuse_placeholder':
            role, path = 'diffuse', payload_path
        else:
            continue
        if (role not in ('glow', 'roughness', 'metalness', 'occlusion', 'diffuse') or
                not path.startswith('textures/') or not path.endswith('.dds') or
                any(c in ':*?"<>|\\' or ord(c) < 32 for c in path) or
                any(part in ('', '.', '..') or part.endswith(('.', ' ')) for part in path.split('/'))):
            continue
        result.append({'logical_nif': nif, 'role': role, 'path': path, 'reason': kind})
    return result


def _missing_assets(payload, ledger):
    context = (payload.get("error") or {}).get("context") or {}
    data = payload.get("data") or {}
    candidates = data.get("missing_assets", context.get("missing_assets"))
    if not isinstance(candidates, list):
        candidates = [match.group(1) for line in ledger if (match := MISSING_RESOURCE.search(line))]
    # Optional FaceGen pages must participate in archive convergence without
    # making a character disappear when an authored lookup is actually absent.
    marker = ':facegen_optional_missing:'
    candidates = list(candidates) + [row.split(marker, 1)[1] for row in data.get('accepted_approximations', [])
                                     if isinstance(row, str) and marker in row]
    candidates.extend(row['path'] for row in _optional_texture_notes(payload))
    paths = set()
    for value in candidates:
        if not isinstance(value, str):
            continue
        value = value.strip().strip("\"'")
        if not value or any(ord(c) < 32 or c in ':*?"<>|' for c in value):
            continue
        path = value.replace("\\", "/")
        if all(part not in ("", ".", "..") and not part.endswith((".", " ")) for part in path.split("/")):
            paths.add(path)
    return paths


def _checked_missing_report(payload, report):
    rc = payload.get("_returncode")
    require(rc in (0, 3) and payload.get("ok") is True, "asset_scan",
            "missing-asset scan failed: " + json.dumps(payload.get("error") or payload.get("_stderr"))[:800])
    require(isinstance(report, dict) and report.get("schema") == "bgs-scene-missing-assets/v1"
            and report.get("complete") is (rc == 0) and isinstance(report.get("missing_assets"), list)
            and bool(report["missing_assets"]) is (rc == 3) and isinstance(report.get("skipped"), list),
            "asset_scan", "missing-asset scan exit code and report disagree")
    return {"ok": True, "data": report}


def materialize_until_complete(run, root, ensure_missing, attempts=24, after_round=None, *, deadline=None,
                               known_missing=()):
    """Return (payload, skip ledger, fetched paths), retaining usable output on a cap.

    The producer must retain its last successful output across attempts. `deadline`
    is a monotonic deadline; do not start another extraction or export past it.
    """
    root = Path(root)
    attempted = set()
    observed_missing = set()
    last_success = None
    for attempt in range(attempts):
        if deadline is not None and time.monotonic() >= deadline:
            break
        try:
            payload = run()
        except subprocess.TimeoutExpired:
            if deadline is None or time.monotonic() < deadline:
                raise
            break
        ledger = _skipped_ledger(payload)
        missing = {path for path in _missing_assets(payload, ledger) if not (root / path).is_file()}
        observed_missing.update(missing)
        # A negative entry from this very freeze is still reported as unresolved;
        # it does not warrant another profile scan and another full export.
        paths = sorted(p for p in missing - attempted if p.lower() not in known_missing)
        if payload.get("ok") is True:
            last_success = (payload, ledger, missing)
            if not paths:
                if missing:
                    payload = dict(payload, asset_convergence={"assets": {"unresolved": sorted(missing)}})
                return payload, ledger, {path for path in attempted if (root / path).is_file()}
        if attempt + 1 == attempts or (deadline is not None and time.monotonic() >= deadline):
            break
        if not paths:
            detail = payload.get("error") or payload.get("_stderr") or ""
            raise WorkerError("export", "exporter failed (%s): %s"
                              % (payload.get("_returncode"), json.dumps(detail)[:800]))
        ensure_missing(paths)
        attempted.update(paths)
        if after_round is not None:
            after_round()
    if last_success is None:
        raise WorkerError("asset_convergence_cap", "asset convergence reached its cap with no usable package")
    payload, ledger, missing_from_package = last_success
    # Assets fetched after the retained export are still unresolved in that package.
    unresolved = sorted(missing_from_package | {path for path in observed_missing if not (root / path).is_file()})
    payload = dict(payload, asset_convergence={"degraded": "asset_convergence_cap",
                                                "assets": {"unresolved": unresolved}})
    return payload, ledger, {path for path in attempted if (root / path).is_file()}


# Seconds. Keep in lockstep with the Starfield cell parent budget in the MCP.
# Asset work and package publication have separate deadlines: neither can
# consume the renderer's time. Freeze includes both initial NIFs and dependencies.
STARFIELD_CELL_BUDGET = {"preflight": 40, "archive_index": 20, "freeze": 60,
                         "scan": 25, "export": 135, "godot_ready": 120,
                         "capture": 15, "close": 15, "delivery": 15}
# Large sets require serial native exports and an independent validation/upload
# per part. Small CELLs keep their original phase budgets.
STARFIELD_SET_BUDGET = dict(STARFIELD_CELL_BUDGET, archive_index=30, freeze=120, scan=100,
                            export=400, godot_ready=480, capture=25, close=20)


def set_ready_seconds(parts, payload_bytes, elapsed, max_ready):
    """Leave the capture/close/delivery tail inside the cell parent's 1250 s."""
    reserve = sum(STARFIELD_SET_BUDGET[k] for k in ('capture', 'close', 'delivery'))
    requested = 120 + 15 * parts + math.ceil(100 * payload_bytes / 1_000_000_000)
    actual = min(requested, max_ready, math.floor(1250 - elapsed - reserve))
    require(actual > 0, 'godot_ready_budget', 'No time left for ready before capture/close/delivery reserve')
    return actual


def view_stage_timeout(name, started, budget, clock=time.monotonic):
    elapsed = max(0.0, clock() - started)
    return WorkerError(f"{name}_budget", f"{name} timed out: elapsed {elapsed:.2f}s, "
                       f"budget {budget:.2f}s, over by {max(0.0, elapsed - budget):.2f}s")


def _exporter_payload(exporter, argv, timeout=900, *, cancel=None):
    command = [str(exporter)] + argv
    if cancel is None:
        completed = subprocess.run(command, capture_output=True, text=True,
                                   encoding="utf-8", errors="replace", timeout=timeout)
    else:
        # A superseded cell owns only this private scan/export subprocess.
        # Drain it before the caller removes any partial package files.
        from concurrent.futures import CancelledError
        if cancel.is_set():
            raise CancelledError()
        deadline = time.monotonic() + timeout
        with subprocess.Popen(command, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                              encoding='utf-8', errors='replace',
                              creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0)) as child:
            while True:
                try:
                    out, err = child.communicate(timeout=.1)
                    break
                except subprocess.TimeoutExpired:
                    if cancel.is_set() or time.monotonic() >= deadline:
                        child.kill()
                        child.communicate()
                        if cancel.is_set():
                            raise CancelledError() from None
                        raise subprocess.TimeoutExpired(command, timeout) from None
            completed = subprocess.CompletedProcess(command, child.returncode, out, err)
    stdout = (completed.stdout or "").strip()
    payload = {}
    if stdout:
        try:
            payload = json.loads(stdout.splitlines()[-1])
        except json.JSONDecodeError:
            payload = {}
    payload["_returncode"] = completed.returncode
    payload["_stderr"] = (completed.stderr or "")[-800:]
    return payload


def _run_exporter(exporter, argv):
    payload = _exporter_payload(exporter, argv)
    if payload["_returncode"] != 0 or payload.get("ok") is not True:
        detail = payload.get("error") or payload.get("_stderr") or ""
        error = WorkerError("export", "exporter failed (%d): %s"
                            % (payload["_returncode"], json.dumps(detail)[:800]))
        error.payload = payload
        raise error
    return payload.get("data") or {}


def _find_key(node, key):
    """First value of `key` anywhere in an exporter error envelope."""
    if isinstance(node, dict):
        if key in node and isinstance(node[key], str):
            return node[key]
        for value in node.values():
            found = _find_key(value, key)
            if found is not None:
                return found
    elif isinstance(node, list):
        for item in node:
            found = _find_key(item, key)
            if found is not None:
                return found
    return None


#: Markers and planes have no visible surface in game; drawing them only adds stray geometry.
VIEW_MARKER_NIFS = ("markerx.nif", "markerxheading.nif", "markerxh.nif", "blackplane01.nif")


def _is_marker_nif(logical_nif):
    basename = logical_nif.rsplit("/", 1)[-1]
    return (basename in VIEW_MARKER_NIFS or "marker" in basename
            or logical_nif.startswith("meshes/markers/"))


def _is_effect_nif(logical_nif):
    """Ambient-FX meshes: mist/motes/smoke/spiderweb quads and anything named `fx*`.

    The exporter already refuses to project an effect-shader surface, and the frame has no
    blending to draw one with, so these rows are non-content for every roster path.
    """
    basename = logical_nif.rsplit("/", 1)[-1]
    return logical_nif.startswith("meshes/effects/") or basename.startswith("fx")


GAME_BY_MASTER = {"Starfield.esm": "starfield", "Fallout4.esm": "fallout4"}


def _plugin_hedr_version(path):
    """HEDR version of a plugin file (1.70 classic SE, 1.71 NG, 1.0 FO4, 0.96 Starfield)."""
    try:
        with open(path, "rb") as handle:
            header = handle.read(24)
            if header[0:4] != b"TES4":
                return None
            size = struct.unpack("<I", header[4:8])[0]
            body = handle.read(size)
    except OSError:
        return None
    offset = 0
    while offset + 6 <= len(body):
        signature = body[offset:offset + 4]
        length = struct.unpack("<H", body[offset + 4:offset + 6])[0]
        if signature == b"HEDR" and length >= 4:
            return struct.unpack("<f", body[offset + 6:offset + 10])[0]
        offset += 6 + length
    return None


def infer_game(pipe, files):
    """Name the game from the running daemon.

    `system.describe` names the app and its Data directory (contract 0.31); the Skyrim dialect then
    comes from the master's HEDR version, because 1.5.97 classic and 1.6.x NG both report gmSSE.
    """
    names = {str(row.get("name") or row.get("fileName") or row.get("file") or "").lower(): True
             for row in files}
    describe = {}
    try:
        describe = _xedit_call(pipe, "system.describe", {}, "game inference") or {}
    except WorkerError:
        describe = {}
    app = str(describe.get("appName") or "").lower()
    mode = str(describe.get("gameMode") or "").lower()
    if "fallout4" in app or "fo4" in app or "gmfo4" in mode:
        return "fallout4"
    if "starfield" in app or app in {"sF1".lower(), "sf1"} or "gmsf1" in mode:
        return "starfield"
    if "skyrim" in app or "sse" in app or "gmssse" in mode or "gmsse" in mode:
        data_path = str(describe.get("dataPath") or "")
        version = _plugin_hedr_version(Path(data_path) / "Skyrim.esm") if data_path else None
        if version is not None:
            return "skyrim-ng" if version > 1.705 else "skyrim-se-classic"
    for master, game in GAME_BY_MASTER.items():
        if master.lower() in names:
            return game
    if "skyrim.esm" in names:
        return "skyrim-se-classic"
    raise WorkerError("game_inference", "cannot name the game from the session's master files")

#: `cell.references` caps `limit` at 2000 per reply; page until the cell is exhausted.
CELL_REFERENCES_LIMIT = 2000


def read_cell_references(pipe, file_name, cell_form, grid=None, collect=None):
    """Read one CELL's REFR/ACHR rows through the native `cell.references` command.

    Contract 0.3x exposes the same facts the Pascal roster script computes, as a read-only
    command with paging, so a read-only xEdit session can render a cell without asking the
    daemon for script execution. Returns None when the daemon does not implement the command.

    `rotation` arrives in degrees (measured across TES5 classic/NG, FO4 and Starfield); rows keep
    that native unit and the radians conversion happens once, at the placement matrix. Deleted and
    initially-disabled references are not part of the visible scene and are skipped.
    """
    rows = []
    offset = 0
    request_lights = collect is not None and grid is None
    for _page in range(200):
        query = {"file": file_name, "formId": cell_form, "offset": offset,
                 "limit": CELL_REFERENCES_LIMIT, "maxRefs": 100000}
        if grid is not None:
            # A worldspace cell is addressed by WRLD + grid instead of a CELL record.
            query["grid"] = [int(grid[0]), int(grid[1])]
        if request_lights:
            query["includeLightRadius"] = True
        reply = pipe.call("cell.references", query)
        if request_lights and offset == 0 and not reply.get("ok") and (
                (reply.get("error") or {}).get("code") == "invalid_request"):
            # Older daemons understand the roster but reject the optional lighting field.
            request_lights = False
            del query["includeLightRadius"]
            reply = pipe.call("cell.references", query)
        if reply.get("ok") is not True:
            code = str((reply.get("error") or {}).get("code") or "")
            if code in {"unknown_command", "invalid_request"}:
                return None
            raise WorkerError("xedit_read", "cell.references failed: %s"
                              % json.dumps(reply.get("error"))[:200])
        result = reply.get("result") or {}
        if collect is not None:
            collect.append(result)
        references = result.get("references")
        require(isinstance(references, list), "cell_roster",
                "cell.references returned no references array")
        for entry in references:
            require(isinstance(entry, dict), "cell_roster",
                    "cell.references returned a non-object row")
            if entry.get("deleted") or entry.get("initiallyDisabled"):
                continue
            base = entry.get("base") if isinstance(entry.get("base"), dict) else {}
            position = entry.get("position") if isinstance(entry.get("position"), dict) else {}
            rotation = entry.get("rotation") if isinstance(entry.get("rotation"), dict) else {}
            try:
                translation = [float(position.get(axis, 0.0) or 0.0) for axis in ("x", "y", "z")]
                # cell.references reports degrees (labelled rotationUnit since contract 0.33);
                # the package and the exporter REFR list take radians, so convert exactly once here.
                angles = [math.radians(float(rotation.get(axis, 0.0) or 0.0))
                          for axis in ("x", "y", "z")]
                raw_scale = entry.get("scale")
                scale = float(raw_scale) if raw_scale not in (None, "", "-") else 1.0
            except (TypeError, ValueError):
                raise WorkerError("cell_roster",
                                  "unreadable cell.references row: %s"
                                  % json.dumps(entry)[:160]) from None
            if scale <= 0:
                scale = 1.0
            rows.append({"refr": str(entry.get("formId") or "").upper().zfill(8),
                         "base": str(base.get("formId") or "").upper().zfill(8),
                         "model": str(base.get("modelLogical") or base.get("model") or ""),
                         "translation": translation, "angles": angles, "scale": scale})
        offset += len(references)
        if not references or not result.get("hasMore"):
            break
    return rows


def read_cell_rows(pipe, file_name, cell_form, collect=None):
    """Read one CELL's roster through the native `cell.references` command.

    Contract 0.30 replaced the Pascal roster script: the command pages through the whole
    cell and reports the same facts, so this build requires it.
    """
    native = read_cell_references(pipe, file_name, cell_form, collect=collect)
    require(native is not None, "cell_roster",
            "the daemon does not implement cell.references; this build needs contract 0.30 or newer")
    return native, "cell.references"


def interior_actors(pipe, files, game, references, appearances=None):
    if game == 'skyrim-ng':
        import tes5_actor_preview
        return tes5_actor_preview.expand(pipe, lambda form: _file_for_form_id(files, form, game), references, appearances)
    if game == 'fallout4':
        import fo4_actor_preview
        return fo4_actor_preview.expand(pipe, lambda form: _file_for_form_id(files, form, game), references, appearances)
    if game == 'starfield':
        import starfield_actor_preview
        return starfield_actor_preview.expand(pipe, lambda form: _file_for_form_id(files, form, game), references)
    return [], []


def _actor_parts(pipe, files, game, pages, stats=None):
    if not pages or (pages[0].get('cell') or {}).get('exterior') is not False:
        return [], []
    refs = [r for page in pages for r in page.get('references', []) if r.get('signature') == 'ACHR']
    cache = os.environ.get('BGS_SCENE_ACTOR_CACHE')
    if not refs or not cache or game not in ('fallout4', 'skyrim-ng'):
        return interior_actors(pipe, files, game, refs)
    # The scene MCP owns this directory's lease from roster until capture. Never
    # persist NPC data across requests when a live daemon may accept mutations.
    supports = (pipe.call('system.capabilities', {}).get('result') or {}).get('supports') or {}
    if (supports.get('elementsMutation') or {}).get('iKnowWhatImDoing') is not False:
        return interior_actors(pipe, files, game, refs)
    path = ordinary_directory(cache) / 'appearances.json'
    appearances = {}
    if path.is_file() and not path.is_symlink():
        try:
            stored = read_json(path)
            if (isinstance(stored, dict) and stored.get('pid') == pipe.pid and stored.get('game') == game
                    and isinstance(stored.get('actors'), dict)):
                appearances = stored['actors']
        except (OSError, ValueError, WorkerError):
            pass  # A bad optional cache is a miss, never a reason to skip the room.
    needed = {str((ref.get('base') or {}).get('formId', '')).upper().zfill(8) for ref in refs
              if not ref.get('deleted') and not ref.get('initiallyDisabled')}
    before = set(appearances)
    result = interior_actors(pipe, files, game, refs, appearances)
    if stats is not None:
        stats.update(reused=len(before & needed), resolved=len(set(appearances) - before))
    try:
        if set(appearances) != before:
            write_atomic_json(path, dict(pid=pipe.pid, game=game, actors=appearances))
        # Keep the last-use marker separate from the read-only cached payload.
        write_atomic_json(path.parent / '.complete.json', dict(pid=pipe.pid, game=game))
    except OSError:
        pass
    return result


def build_cell_scene(rows, *, full_form_ids=False, water_deferred=None):
    """Collapse roster rows into the exporter's model/instance groups, skipping non-content.

    One filter for every roster source: a marker NIF, an ambient-FX mesh and a reference with no
    model are all things the frame must not draw. Interiors always worked this way through the
    marker rule; the exterior grid is the same roster, so the effect rule lives here too instead
    of being reimplemented per caller (a Riverwood grid otherwise floats FX quads in the sky).
    """
    models = {}
    instances = []
    markers = 0
    effects = 0
    for row in rows:
        if not row["model"]:
            continue
        logical = _logical_nif(row["model"])
        if water_deferred is not None and (logical.startswith("meshes/water/")
                                           or row.get("base_signature") == "WATR"):
            water_deferred.append({"refr": row["refr"], "base": row.get("base"), "model": logical})
            continue
        if _is_marker_nif(logical):
            markers += 1
            continue
        if _is_effect_nif(logical):
            effects += 1
            continue
        if logical not in models:
            models[logical] = "m%03d_%s" % (len(models), _model_id(logical))
        radians = row["angles"]
        form = row["refr"].upper().zfill(8)
        instances.append({"refr": row.get("instance_id") or _resident_instance_id(form, full=full_form_ids),
                          "logical": logical, "model": models[logical],
                          "translation": row["translation"], "angles": row["angles"],
                          "scale": row["scale"],
                          "matrix": package_placement_matrix(row["translation"], radians,
                                                             row["scale"])})
    return models, instances, markers, effects


def _raster_degradations(scene):
    """Surfaces the preview projects with a simpler raster state than the package authored.

    Only the explicit single-layer blend contract enters the transparent pass.
    Legacy raster flags retain their existing preview policy.
    """
    rows = []
    formats = {t['texture_id']: t.get('image_format') for t in scene.get('textures', [])}
    for surface in scene.get("surfaces") or []:
        material = surface.get("material") or {}
        raster = material.get("raster") or {}
        alpha = raster.get("alpha", 1)
        explicit_blend = raster.get("blend_mode") == "alpha_blend"
        notes = ["alpha_blend_preview_no_refraction"] if explicit_blend else []
        if not explicit_blend and isinstance(alpha, (int, float)) and float(alpha) < 1.0:
            notes.append("alpha->opaque")
        if not explicit_blend and raster.get("alpha_blend") is True:
            notes.append("alpha_blend->opaque")
        if raster.get("alpha_test") is True:
            color = (material.get('bindings') or [{}])[0]
            if (material.get('kind') != 'single-layer-v1' or color.get('kind') != 'texture'
                    or formats.get(color.get('texture_id')) not in ('DXT1', 'DXT5')):
                notes.append("alpha_test->opaque")
        if notes:
            rows.append({"surface_id": surface.get("surface_id"),
                         "logical_material": surface.get("logical_material"), "notes": notes})
    return rows


MO2_ASSETS_ENGINE = Path(__file__).resolve().parents[2] / "mo2-assets-engine" / "src"


CACHE_SCHEMA = "bgs-scene-view-cache/v1"


def _file_digest(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _tree_digest(root, limit=20000):
    """Cheap identity of an asset root: every path with its size and mtime."""
    digest = hashlib.sha256()
    count = 0
    for path in sorted(Path(root).rglob("*")):
        if not path.is_file():
            continue
        stat = path.stat()
        digest.update(("%s|%d|%d\n" % (path.relative_to(root), stat.st_size,
                                        int(stat.st_mtime))).encode("utf-8"))
        count += 1
        if count >= limit:
            break
    return digest.hexdigest()


CAMERA_LOGIC_VERSION = "7"


def cached_camera(cache_root, key, frame):
    path = Path(cache_root) / "cameras" / ("%s-%s-%s.json" % (key, frame, CAMERA_LOGIC_VERSION))
    if not path.is_file():
        return None
    try:
        value = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    return value if isinstance(value, dict) and {"eye", "look_at", "up", "span"} <= set(value) else None


def remember_camera(cache_root, key, frame, camera):
    if camera is None:
        return
    target = Path(cache_root) / "cameras" / ("%s-%s-%s.json" % (key, frame, CAMERA_LOGIC_VERSION))
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text(json.dumps(camera), encoding="utf-8")


def live_worker(cache_root, key, work_root):
    """A worker left alive by an earlier view of the same cached package, if it is still healthy."""
    record = Path(cache_root) / "workers" / (key + ".json")
    if not record.is_file():
        return None
    try:
        value = json.loads(record.read_text(encoding="utf-8"))
    except (OSError, ValueError):
        return None
    if not isinstance(value, dict) or not value.get("session_id") or not value.get("pid"):
        return None
    layout = _layout_paths(work_root, value["session_id"])
    if not pid_alive(int(value["pid"])) or not layout["session_dir"].is_dir():
        return None
    return value


def remember_worker(cache_root, key, started):
    record = Path(cache_root) / "workers" / (key + ".json")
    record.parent.mkdir(parents=True, exist_ok=True)
    record.write_text(json.dumps({"session_id": started["session_id"],
                                  "pid": int(started["pid"])}), encoding="utf-8")


def cached_idle_notes(cache_root, input_key, payload, *, publish=True):
    """Never put diagnostics inside a closed, hash-admitted scene package."""
    path = Path(cache_root) / 'idle-partial' / (input_key + '.json')
    if payload is None:
        return read_json(path) if path.is_file() else []
    notes = [s for s in (payload.get('data') or {}).get('accepted_approximations', [])
             if isinstance(s, str) and ':actor_idle_pose_partial:' in s]
    if publish and (notes or path.is_file()):
        path.parent.mkdir(parents=True, exist_ok=True)
        write_atomic_json(path, notes)
    return notes


def _cache_key(*parts):
    digest = hashlib.sha256()
    for part in parts:
        digest.update(repr(part).encode("utf-8"))
        digest.update(b"\0")
    return digest.hexdigest()[:24]


def materialize_mo2_assets(source, refr_list, destination):
    """Resolve the roster's assets through MO2 priority and lay them out as a virtual Data root.

    `source` is `mo2:<instance root>[:<profile>]`; the resolver reads modlist/plugins/BSA/BA2 and
    writes the winning bytes for every NIF and NIF-referenced texture. This is what makes
    `scene_view {session, cell}` zero-config: the caller only names the MO2 instance.
    """
    raw = source[len("mo2:"):]
    root, _, profile = raw.rpartition(":") if raw.count(":") > 1 else (raw, "", "Default")
    if not root:
        root, profile = raw, "Default"
    engine = Path(os.environ.get("BGS_MO2_ASSETS_ENGINE", str(MO2_ASSETS_ENGINE)))
    installed = shutil.which("mo2-assets")
    require(installed is not None or engine.is_dir(), "asset_source",
            "MO2 asset resolver not found (install mo2-assets or set BGS_MO2_ASSETS_ENGINE)")
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    launcher = [installed] if installed else [sys.executable, "-B", "-m", "mo2_assets_engine.cli.app"]
    argv = launcher + ["resolve-assets",
            "--root", root, "--profile", profile or "Default",
            "--paths-file", str(refr_list), "--include-nif-textures",
            "--materialize", str(destination),
            "--json-out", str(destination / "resolve.json")]
    cache_dir = os.environ.get("BGS_MO2_ASSETS_CACHE")
    if cache_dir:
        argv.extend(["--cache-dir", str(cache_dir)])
    resolved = subprocess.run(argv, capture_output=True, text=True, timeout=1800,
                              cwd=str(engine) if engine.is_dir() else None)
    require(resolved.returncode == 0, "asset_source",
            "MO2 asset resolution failed: " + (resolved.stdout[-1200:] + resolved.stderr[-1200:]))
    return destination


def asset_resolver_source_args(source):
    if source.startswith("data:"):
        data, _, plugins = source[len("data:"):].partition("|")
        return ["--data-dir", data] + (["--plugins", plugins] if plugins else [])
    require(source.startswith("mo2:"), "asset_source", "expected a data: or mo2: asset source")
    raw = source[len("mo2:"):]
    root, _, profile = raw.rpartition(":") if raw.count(":") > 1 else (raw, "", "Default")
    return ["--root", root or raw, "--profile", profile or "Default"]


class ExteriorProfileAssets:
    """One resolver and winner ledger per exterior job, including derived dependencies."""

    def __init__(self, source, destination, archive_tool, *, resolver=None):
        self.root = Path(destination)
        if resolver is None:
            engine = Path(os.environ.get('BGS_MO2_ASSETS_ENGINE', str(MO2_ASSETS_ENGINE)))
            if engine.is_dir() and str(engine) not in sys.path:
                sys.path.insert(0, str(engine))
            from mo2_assets_engine.asset_resolver import AssetResolver
            from mo2_assets_engine.bgs_archive import BgsArchiveReader
            opts = asset_resolver_source_args(source)
            require(len(opts) == 4 and opts[0] == '--root', 'asset_source', 'an identified MO2 profile is required')
            # The profile index is expensive on a large pack (hundreds of mods times their
            # archives); reuse the same instance-local cache the rest of the MO2 tooling keeps.
            cache_dir = Path(os.environ.get('BGS_MO2_ASSETS_CACHE')
                             or (Path(opts[1]) / '.mo2-mcp' / 'asset-index'))
            cache_dir.mkdir(parents=True, exist_ok=True)
            resolver = AssetResolver.from_instance(root=opts[1], profile=opts[3],
                                                   reader=BgsArchiveReader(archive_tool),
                                                   cache_dir=cache_dir)
        self.resolver = resolver
        self.rows = {}

    def freeze(self, paths):
        from mo2_assets_engine.bgs_archive import normalize_logical_path
        names = sorted({normalize_logical_path(p) for p in paths if isinstance(p, str)})
        pending = [p for p in names if p not in self.rows and '/' in p and not any(
            c in p for c in ':\x00\n\r') and not {'', '.', '..'}.intersection(p.split('/'))]
        created = []
        if pending:
            for item in self.resolver.materialize(self.resolver.resolve(pending), self.root):
                self.rows[item.logical] = item.to_wire()
                if item.materialized:
                    created.append(item.logical)
        return created, [p for p in names if not self.rows.get(p, {}).get('materialized')]

    def extract(self, path):
        from mo2_assets_engine.bgs_archive import normalize_logical_path
        self.freeze([path])
        return self.rows.get(normalize_logical_path(path), {}).get('materialized')


def materialize_mo2_paths(source, paths, destination, *, cache_dir=None):
    """Materialize explicit virtual paths through MO2 priority into an existing virtual Data root.

    Same resolver as `materialize_mo2_assets`, but driven by an explicit path list: this is how a
    missing dependency the exporter named (Starfield's external `geometries/<h>/<h>.mesh`, a texture
    a NIF names) is lifted into the root without re-listing the whole roster.
    """
    engine = Path(os.environ.get("BGS_MO2_ASSETS_ENGINE", str(MO2_ASSETS_ENGINE)))
    installed = shutil.which("mo2-assets")
    require(engine.is_dir() or installed is not None, "asset_source", "asset resolver not found")
    destination = Path(destination)
    destination.mkdir(parents=True, exist_ok=True)
    paths_file = destination.parent / (destination.name + ".extra-paths.txt")
    paths_file.write_text("\n".join(sorted(paths)) + "\n", encoding="utf-8")
    launcher = [sys.executable, "-B", "-m", "mo2_assets_engine.cli.app"] if engine.is_dir() else [installed]
    argv = launcher + ["resolve-assets", *asset_resolver_source_args(source),
                       "--paths-file", str(paths_file), "--materialize", str(destination)]
    # The scene MCP owns this profile lease through all dependency rounds.
    # Stock/standalone calls retain their original per-view cache policy.
    profile_index = os.environ.get('BGS_SCENE_MO2_INDEX') if source.startswith('mo2:') else None
    if profile_index:
        argv.append('--scene-cache')
    cache_dir = profile_index or cache_dir or os.environ.get("BGS_MO2_ASSETS_CACHE")
    if cache_dir:
        argv.extend(["--cache-dir", str(cache_dir)])
    resolved = subprocess.run(argv, capture_output=True, text=True, timeout=1800,
                              cwd=str(engine) if engine.is_dir() else None)
    require(resolved.returncode == 0, "asset_source",
            "MO2 extra-path materialization failed: "
            + (resolved.stdout[-1000:] + resolved.stderr[-1000:]))
    return destination


def _skipped_ledger(payload):
    """Skipped-model ledger lines from a success receipt or a fully-skipped error envelope."""
    data = payload.get("data") or {}
    skipped = data.get("skipped")
    if isinstance(skipped, list) and skipped:
        return [line for line in skipped if isinstance(line, str)]
    error = payload.get("error") or {}
    cause = error.get("context") or {}
    nested = cause.get("skipped")
    if isinstance(nested, list):
        return [line for line in nested if isinstance(line, str)]
    return []


def _split_skip(line):
    parts = line.split(":")
    if len(parts) < 3:
        return line, "skipped", ""
    logical, code = parts[0], parts[1]
    return logical, code, ":".join(parts[2:])


def _skip_dependency(line):
    """The logical path a skipped model named: the tail after the last colon, when it looks like one."""
    tail = line.rsplit(":", 1)[-1].strip()
    if "." not in tail or " " in tail:
        return None
    if not (tail.startswith("meshes/") or tail.startswith("textures/") or tail.startswith("materials/")):
        return None
    return tail


def can_scan_cell(exporter, game, *, managed):
    """Use the light dependency pass instead of building a package on each retry."""
    return (game == 'starfield' or managed) and b'--collect-missing' in exporter.read_bytes()


def plan_interior_by_bytes(game, interior, scan_supported, managed):
    """A few high-resolution replacements can fill a part before its last actor."""
    return bool(interior and scan_supported and (game == 'starfield' or managed))


def managed_mo2_root(source, root, work, session_id, matrix_input, profile_index):
    """Only a per-call MO2 snapshot may receive extra files directly.

    Explicit roots, shared Stock snapshots and legacy whitespace-delimited
    placement lists still need an independent mirror or space aliases.
    """
    return bool(profile_index and source and source.startswith('mo2:') and matrix_input
                and root and Path(root) == Path(work) / (session_id + '-frozen')
                and not os.path.islink(root))


def cell_asset_mirror(root, mirror):
    """Hardlink a frozen root into a session mirror and alias paths whose names carry spaces.

    The exporter's `--refr-list` is whitespace separated, so a NIF under a directory like
    `meshes/clutter/dining set/` cannot be named there. The mirror keeps the original layout and
    adds an underscore alias for exactly those files; NIF-internal texture names are unaffected.
    """
    root = Path(root)
    mirror = Path(mirror)
    if mirror.exists():
        shutil.rmtree(mirror)
    mirror.mkdir(parents=True)
    aliases = {}
    spaced = []
    for path in root.rglob("*"):
        if not path.is_file():
            continue
        relative = path.relative_to(root)
        target = mirror / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        _link_or_copy(path, target)
        logical = relative.as_posix()
        if " " in logical:
            spaced.append((logical, path))
    for logical, path in spaced:
        cleaned = logical.replace(" ", "_")
        alias = mirror / cleaned
        # A real file (or an alias on a previously frozen root) wins over a generated alias.
        if not alias.exists():
            alias.parent.mkdir(parents=True, exist_ok=True)
            _link_or_copy(path, alias)
            aliases[logical] = cleaned
        elif alias.is_file() and alias.samefile(path):
            aliases[logical] = cleaned
    return aliases


def _link_or_copy(source, target):
    try:
        os.link(source, target)
    except OSError:
        shutil.copy2(source, target)


def write_cell_refr_list(path, instances, aliases, angle_mode="degrees"):
    """One exporter REFR row per instance: id, logical NIF, position, rotation (radians), scale."""
    lines = ["# generated by bgs_scene_worker view --cell"]
    for instance in instances:
        logical = instance["logical"].replace(" ", "_") if instance["logical"] in aliases else instance["logical"]
        row = [instance["refr"], logical]
        row += ["%.17g" % value for value in instance["translation"]]
        row += ["%.17g" % value for value in instance["angles"]]
        row += ["%.17g" % instance["scale"]]
        lines.append(" ".join(row))
    Path(path).write_text("\n".join(lines) + "\n", encoding="utf-8")
    return path


def _diagnostic_bounds(diagnostic, game, root, nif, root_block):
    """Ask the product diagnostic scene command for one model's footer root and model-space bounds."""
    argv = [str(diagnostic), "inspect-diagnostic-scene", "--game", game, "--root", str(root),
            "--model", "probe", nif, str(root_block),
            "--place", "inst", "probe", "0", "0", "0", "0", "0", "0", "1", "--json"]
    completed = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8",
                               errors="replace", timeout=600)
    stdout = (completed.stdout or "").strip()
    try:
        reply = json.loads(stdout.splitlines()[-1]) if stdout else {}
    except json.JSONDecodeError:
        return None
    if completed.returncode != 0 or reply.get("ok") is not True:
        return None
    scene = ((reply.get("data") or {}).get("scene") or {})
    bounds = scene.get("preview_bounds") or {}
    lo, hi = bounds.get("min"), bounds.get("max")
    if not (isinstance(lo, list) and isinstance(hi, list) and len(lo) == 3 and len(hi) == 3):
        return None
    return {"min": lo, "max": hi}


def _resolve_root_block(diagnostic, game, root, nif, requested):
    """Pick the footer root the caller did not name; starfield needs an explicit one."""
    if requested is not None:
        return int(requested), None
    if game != "starfield":
        return 0, None
    if diagnostic is None or not Path(diagnostic).is_file():
        raise WorkerError("view_diagnostic",
                          "starfield needs --diagnostic (bgs-scene.exe) to discover the NIF footer root")
    bounds = _diagnostic_bounds(diagnostic, game, root, nif, 0)
    if bounds is not None:
        return 0, bounds
    for candidate in range(1, 32):
        bounds = _diagnostic_bounds(diagnostic, game, root, nif, candidate)
        if bounds is not None:
            return candidate, bounds
    raise WorkerError("view_root_block", f"no explicit footer root accepted for {nif}")


def _world_bounds(matrix_rows):
    """Union of model-space AABBs transformed by row-major column-vector placement matrices."""
    lo = [math.inf, math.inf, math.inf]
    hi = [-math.inf, -math.inf, -math.inf]
    for matrix, bounds in matrix_rows:
        corners = []
        for x in (bounds["min"][0], bounds["max"][0]):
            for y in (bounds["min"][1], bounds["max"][1]):
                for z in (bounds["min"][2], bounds["max"][2]):
                    corners.append((x, y, z))
        for x, y, z in corners:
            # Row-major rows with column vectors: translation sits at indices 3, 7 and 11.
            wx = matrix[0] * x + matrix[1] * y + matrix[2] * z + matrix[3]
            wy = matrix[4] * x + matrix[5] * y + matrix[6] * z + matrix[7]
            wz = matrix[8] * x + matrix[9] * y + matrix[10] * z + matrix[11]
            for axis, world in enumerate((wx, wy, wz)):
                lo[axis] = min(lo[axis], world)
                hi[axis] = max(hi[axis], world)
    if not all(math.isfinite(value) for value in lo + hi):
        return None
    return {"min": lo, "max": hi}


def room_floor_z(instances):
    """The storey's floor height: the most common rounded placement Z in the cell roster.

    A room's AABB is dominated by the roof and hanging props, and a cellar drags its minimum far
    below the hall, so the eye height has to come from where the furniture actually sits.
    """
    counts = {}
    for item in instances:
        z = round(item["translation"][2])
        counts[z] = counts.get(z, 0) + 1
    if not counts:
        return 0.0
    return float(max(counts.items(), key=lambda pair: (pair[1], -abs(pair[0])))[0])


FURNITURE_HINTS = ("furniture", "clutter", "barrel", "table", "bench", "counter")
FOCUS_HINTS = ("lhfirepit", "firepit", "hearth", "farmintinnbar")


def _median(values):
    ordered = sorted(values)
    if not ordered:
        return 0.0
    middle = len(ordered) // 2
    if len(ordered) % 2:
        return float(ordered[middle])
    return (ordered[middle - 1] + ordered[middle]) / 2.0


def interior_camera(bounds, instances, floor_z=0.0, fov_degrees=75.0):
    """A standing-in-the-room camera: furniture cluster centre, chest height, aimed at the hearth.

    An AABB centre is useless for a room whose bounds are dominated by the roof and the cellar; the
    furniture cluster is where a person actually stands. The look target prefers the hearth or the
    bar because that makes the hall readable, and falls back to the room's long axis.
    """
    near_floor = [item for item in instances
                  if abs(item["translation"][2] - floor_z) <= 96.0]
    furniture = [item for item in near_floor
                 if any(hint in item["logical"].lower() for hint in FURNITURE_HINTS)]
    points = furniture or near_floor or list(instances)
    center_x = _median([item["translation"][0] for item in points])
    center_y = _median([item["translation"][1] for item in points])

    focus = [item for item in near_floor
             if any(hint in item["logical"].lower() for hint in FOCUS_HINTS)]
    has_landmark = bool(focus)
    if focus:
        focus_x = _median([item["translation"][0] for item in focus])
        focus_y = _median([item["translation"][1] for item in focus])
    else:
        lo, hi = bounds["min"], bounds["max"]
        if hi[0] - lo[0] >= hi[1] - lo[1]:
            focus_x = center_x + max(hi[0] - lo[0], 1.0) * 0.35
            focus_y = center_y
        else:
            focus_x = center_x
            focus_y = center_y + max(hi[1] - lo[1], 1.0) * 0.35

    # With a landmark (a hearth, a bar) stand just short of the furniture cluster and look at it.
    # Without one — a house or a shop whose props name nothing we know — stand on the far side of
    # the cluster and look across the room, otherwise the camera ends up inside a wall.
    # A 75-degree perspective camera needs that distance to keep a whole room in frame.
    approach = 0.12 if has_landmark else -0.32
    eye = [center_x + (focus_x - center_x) * approach, center_y + (focus_y - center_y) * approach,
           floor_z + 155.0]
    look_at = [focus_x, focus_y, floor_z + 108.0]
    distance = max(((look_at[0] - eye[0]) ** 2 + (look_at[1] - eye[1]) ** 2) ** 0.5, 1.0)
    span = 2.0 * distance * math.tan(math.radians(fov_degrees) / 2.0)
    return {"eye": eye, "look_at": look_at, "up": [0.0, 0.0, 1.0],
            "span": max(span, 120.0)}


def starfield_cell_camera(instances, roster):
    """Choose a same-storey aisle and face the densest cone of placed props.

    These are authored navmesh seed REFRs, not decoded NAVM triangles. Keep
    them as pose evidence even though the exporter deliberately omits them.
    """
    seeds = sorted({tuple(row["translation"]) for row in roster
                    if "navmeshseedmarker" in row["model"].lower()})
    furniture = [item["translation"] for item in instances
                 if any(key in item["logical"] for key in ("/furniture/", "bench", "counter", "table", "stool"))]
    doors = [row["translation"] for row in roster
             if any(key in row["model"].lower() for key in ("doormarker", "teleportmarker"))]
    anchors = seeds or furniture or doors or [item["translation"] for item in instances]
    # Never average the height of two decks. Prefer the plane supported by the
    # most seeds (within 25 cm), and use its median height as the floor proxy.
    plane = max(anchors, key=lambda point: sum(abs(a[2] - point[2]) <= 0.25 for a in anchors))[2]
    level = [a for a in anchors if abs(a[2] - plane) <= 0.25]
    floor = _median([a[2] for a in level])
    centre = [(min(a[i] for a in level) + max(a[i] for a in level)) * 0.5 for i in (0, 1)]
    # With multiple anchors use the bounding-box centre; a single observed
    # seed is stronger evidence than a guessed offset into the nearest wall.
    eye = [*centre, floor + 1.65]
    def nearby_props():
        for item in instances:
            if not item["logical"].startswith(("meshes/items/", "meshes/furniture/", "meshes/setdressing/")):
                continue
            x, y, z = item["translation"]
            dx, dy = x - eye[0], y - eye[1]
            distance = math.hypot(dx, dy)
            if 0.8 <= distance <= 12 and floor - 0.25 <= z <= floor + 2.7:
                yield dx / distance, dy / distance, distance
    points = list(nearby_props())
    headings = [(math.cos(i * math.pi / 16), math.sin(i * math.pi / 16)) for i in range(32)]
    def sector(heading):
        return [distance for x, y, distance in points if heading[0] * x + heading[1] * y >= 0.69]
    heading = max(headings, key=lambda h: (len(sector(h)), sum(sector(h))))
    distance = min(7.0, max(2.5, _median(sector(heading)) if points else 4.0))
    aim = [eye[0] + heading[0] * distance, eye[1] + heading[1] * distance, floor + 0.95]
    return {"eye": eye, "look_at": aim, "up": [0.0, 0.0, 1.0],
            "span": 2.0 * math.dist(eye, aim) * math.tan(math.radians(35.0))}


def frame_camera(bounds, target_fill=1.0):
    """Three-quarter camera whose projected AABB fills the requested fraction of the frame."""
    if bounds is None:
        return None
    lo, hi = bounds["min"], bounds["max"]
    center = [(lo[i] + hi[i]) / 2.0 for i in range(3)]
    direction = [-0.36, -0.76, 0.54]
    length = math.sqrt(sum(value * value for value in direction))
    forward = [value / length for value in direction]
    world_up = [0.0, 0.0, 1.0]
    dot_up = sum(forward[i] * world_up[i] for i in range(3))
    cam_up = [world_up[i] - forward[i] * dot_up for i in range(3)]
    up_length = math.sqrt(sum(value * value for value in cam_up))
    cam_up = [value / up_length for value in cam_up]
    cam_right = [forward[1] * cam_up[2] - forward[2] * cam_up[1],
                 forward[2] * cam_up[0] - forward[0] * cam_up[2],
                 forward[0] * cam_up[1] - forward[1] * cam_up[0]]
    half_height = 0.0
    half_width = 0.0
    for x in (lo[0], hi[0]):
        for y in (lo[1], hi[1]):
            for z in (lo[2], hi[2]):
                offset = [x - center[0], y - center[1], z - center[2]]
                half_height = max(half_height, abs(sum(offset[i] * cam_up[i] for i in range(3))))
                half_width = max(half_width, abs(sum(offset[i] * cam_right[i] for i in range(3))))
    if not math.isfinite(half_height) or half_height <= 0:
        return None
    span = 2.0 * half_height / target_fill
    if half_width > 0:
        span = max(span, 2.0 * half_width / 1.0)
    distance = max(span, max(hi[i] - lo[i] for i in range(3)) * 2.0)
    eye = [center[i] + forward[i] * distance for i in range(3)]
    return {"eye": eye, "look_at": center, "up": [0.0, 0.0, 1.0], "span": span}


def interior_entry_camera(pages):
    """FO4/TES5 authored arrival marker, not the AABB centre of several disconnected rooms."""
    for page in pages:
        for ref in page.get("references", []):
            if (ref.get("deleted") or ref.get("initiallyDisabled") or
                    (ref.get("base") or {}).get("editorId") != "COCMarkerHeading"):
                continue
            position, rotation = ref.get("position") or {}, ref.get("rotation") or {}
            if not position.get("present") or not rotation.get("present"):
                continue
            if rotation.get("unit", page.get("rotationUnit")) != "degrees":
                continue
            x, y, z = (float(position[k]) for k in ("x", "y", "z"))
            yaw = math.radians(float(rotation["z"]))
            if not all(math.isfinite(v) for v in (x, y, z, yaw)):
                continue
            # Entry markers can be inside the loading-door plug. Step through
            # the threshold along the authored heading, towards the playable room.
            dx, dy = math.sin(yaw), math.cos(yaw)
            return {"eye": [x+152*dx, y+152*dy, z+100], "look_at": [x+664*dx, y+664*dy, z+76],
                    "up": [0.0, 0.0, 1.0], "span": 640.0}
    return None


def instance_bounds(instances):
    """Cheap room extent from REFR placements, for cameras that do not need model extents."""
    if not instances:
        return None
    lo = [min(item["translation"][axis] for item in instances) for axis in range(3)]
    hi = [max(item["translation"][axis] for item in instances) for axis in range(3)]
    pad = 256.0
    return {"min": [value - pad for value in lo], "max": [value + pad for value in hi]}


def exporter_accepts_light_list(exporter):
    try:
        return b"--light-list" in Path(exporter).read_bytes()
    except OSError:
        return False


def cell_children(pipe, file_name, form_id, path=""):
    reply = _xedit_call(pipe, "elements.children",
                        {"file": file_name, "formId": form_id, "path": path},
                        "elements.children for the cell light list")
    return reply.get("children") or []


def resolve_light_list(args, pipe, cell_file, cell_id, pages, game, exporter):
    """Return the exporter --light-list path for a cell, or None when it cannot be built.

    Order: explicit --light-list, then BGS_SCENE_LIGHT_LIST, then the product light module
    (cell_lights, fed by the roster reply already in memory). A package exported without one keeps
    the fixed preview lighting, so an older exporter still renders.
    """
    if not exporter_accepts_light_list(exporter):
        return None
    explicit = getattr(args, "light_list", None)
    if explicit:
        return Path(explicit)
    environment = os.environ.get("BGS_SCENE_LIGHT_LIST")
    if environment:
        return Path(environment)
    # This collector understands TES5/FO4 XCLL only. A live Starfield reply
    # can otherwise produce an empty default fog row (far=0), which the
    # Godot package consumer correctly refuses. Explicit Starfield lists remain opt-in.
    if game not in {"skyrim-ng", "skyrim-se-classic", "fallout4"} or not pages:
        return None
    try:
        import cell_lights
    except ImportError:
        return None
    cell_result = {**pages[0],
                   "references": [entry for page in pages
                                  for entry in (page or {}).get("references") or []]}
    output = Path(args.work_root) / (args.session_id + ".light-list.txt")
    try:
        document = cell_lights.collect(cell_result,
                                       lambda file_name, form_id, path="": cell_children(
                                           pipe, file_name, form_id, path),
                                       cell_file, game=game, cache={})
        if not document.get("lights"):
            # The exporter rejects metadata-only lists; keep the unlit package path.
            return None
        body = cell_lights.render_text(document)
        # The runtime keeps lights constant (flicker is not animated yet) and the 5ff0643 exporter
        # arm accepts 17 columns, so drop the optional flicker triples before handing the file over.
        trimmed = []
        for line in body.splitlines():
            if line.startswith("light "):
                line = " ".join(line.split()[:17])
            trimmed.append(line)
        output.write_text("\n".join(trimmed) + "\n", encoding="ascii", newline="\n")
    except Exception:
        return None
    return output if output.is_file() else None


def exporter_accepts_place_matrix_file(exporter):
    """Whether this exporter build consumes `--place-matrix-file` (fo4-world 15a10d7+).

    The option name appears in the binary's argument table; scanning for it is cheaper and more
    reliable than probing a real export, and a false positive would fail loudly on the next call.
    """
    try:
        raw = Path(exporter).read_bytes()
    except OSError:
        return False
    return b"--place-matrix-file" in raw


def write_place_matrix_file(path, models, instances, model_blocks=None, *, faces=None, poses=None,
                            rigs=None, sf_idle=None):
    """Model rows, FO4 faces, classic poses or Starfield rigs and AF poses, then placements."""
    blocks = model_blocks if isinstance(model_blocks, dict) else {}
    lines = ["# bgs-scene-export-input/v1"]
    for logical, model_id in models.items():
        lines.append("model %s %s %s" % (model_id, int(blocks.get(model_id, 0) or 0), logical))
        if rigs and logical in rigs:
            lines.append('rig %s %s' % (model_id, rigs[logical]))
        if faces and logical in faces:
            face = faces[logical]
            hair = face.get('hair') or {}
            value = ('rgb %d %d %d' % tuple(hair['rgb']) if 'rgb' in hair
                     else str(hair.get('index', 'none')))
            resources = [face.get('skeleton'), face.get('base'), hair.get('lut')]
            lines.append('facegen %s %s %d %s' % (model_id, value, int(face.get('hair_top_covered', False)),
                                                 ' '.join(json.dumps(asset or '', ensure_ascii=False)
                                                          for asset in resources)))
    groups = {}
    for logical, model_id in models.items():
        pose = (poses or {}).get(logical)
        if not pose:
            continue
        key = id(pose)
        if key not in groups:
            groups[key] = 'p%d' % len(groups)
            for i, (bone, delta) in enumerate(pose.items()):
                # Identity deltas can leave f64 round-off well below the f32 range.
                packed = struct.unpack('<12f', struct.pack('<12f', *delta))
                lines.append('idle_bone %s %d %s %s' % (groups[key], i, json.dumps(bone.lower()),
                                                       ' '.join('%.9g' % value for value in packed)))
        lines.append('idle %s %s' % (model_id, groups[key]))
    for skeleton in sorted({rigs[logical] for logical in models if rigs and logical in rigs}):
        for name, matrix in (sf_idle or {}).get(skeleton, {}).items():
            packed = struct.unpack('<12f', struct.pack('<12f', *matrix))
            lines.append('sf_idle %s %s %s' % (skeleton, json.dumps(name),
                                                ' '.join('%.9g' % value for value in packed)))
    for item in instances:
        lines.append("place %s %s %s" % (
            item["refr"], item["model"],
            " ".join("%.9g" % value for value in item["matrix"])))
    Path(path).write_text("\n".join(lines) + "\n", encoding="utf-8")


def cell_bounds_from_instances(instances, pad=128.0):
    """World AABB of a cell from its REFR placements, padded a little past the walls."""
    if not instances:
        return None
    lo = [min(item["translation"][axis] for item in instances) - pad for axis in range(3)]
    hi = [max(item["translation"][axis] for item in instances) + pad for axis in range(3)]
    return {"min": lo, "max": hi, "center": [(lo[i] + hi[i]) / 2.0 for i in range(3)],
            "size": [hi[i] - lo[i] for i in range(3)], "source": "instances"}


def floor_levels(instances, tolerance=16.0, minimum=3):
    """Placement heights that look like real floors: clusters of at least `minimum` references."""
    levels = []
    for item in sorted(instances, key=lambda row: row["translation"][2]):
        z = item["translation"][2]
        if levels and abs(z - levels[-1]["z"]) <= tolerance:
            levels[-1]["instances"] += 1
        else:
            levels.append({"z": round(z, 2), "instances": 1})
    floors = [level for level in levels if level["instances"] >= minimum]
    for floor in floors:
        floor["z"] = round(floor["z"], 1)
    return floors


def overview_camera(bounds, floors, instances, fov_degrees=90.0):
    """Wide interior camera that shows a room instead of a corner.

    An overview is shot from inside the busiest floor's own cluster, high under the rafters and
    wide (90 degrees): an outside camera only photographs the roof, and a near plane large enough
    to cut the roof away also cuts the near half of the room.
    """
    lo, hi = bounds["min"], bounds["max"]
    main_floor = max(floors, key=lambda level: level["instances"])["z"] if floors else lo[2]
    points = [item["translation"] for item in instances
              if abs(item["translation"][2] - main_floor) <= 64.0] or [bounds["center"]]
    xs = [point[0] for point in points]
    ys = [point[1] for point in points]
    extent_x = max(max(xs) - min(xs), 256.0)
    extent_y = max(max(ys) - min(ys), 256.0)
    center_x = sum(xs) / len(xs)
    center_y = sum(ys) / len(ys)
    height = max(hi[2] - main_floor, 128.0)
    eye_z = main_floor + min(max(height * 0.32, 160.0), 190.0)
    eye = [center_x - extent_x * 0.10, center_y - extent_y * 0.10, eye_z]
    look_at = [center_x, center_y, main_floor + 48.0]
    diagonal = math.sqrt(extent_x * extent_x + extent_y * extent_y)
    distance = math.sqrt((eye[0] - look_at[0]) ** 2 + (eye[1] - look_at[1]) ** 2
                         + (eye[2] - look_at[2]) ** 2)
    span = max(2.0 * distance * math.tan(math.radians(fov_degrees) / 2.0), diagonal * 1.1, 120.0)
    return {"eye": eye, "look_at": look_at, "up": [0.0, 0.0, 1.0], "span": span}


def camera_view_hint(camera, instances, bounds):
    """Cheap 'the camera is buried in geometry' estimate from REFR placements.

    A real pixel-depth ratio would need a depth pass; this counts the references standing within a
    near radius of the eye and in front of it, which is what a wall/roof collision looks like in the
    roster. The receipt always carries the numbers so a caller can judge the hint.
    """
    if not camera or not instances:
        return None
    eye = camera["eye"]
    look = camera["look_at"]
    forward = [look[i] - eye[i] for i in range(3)]
    length = math.sqrt(sum(value * value for value in forward)) or 1.0
    forward = [value / length for value in forward]
    diagonal = 1.0
    if bounds:
        diagonal = math.sqrt(sum(value * value for value in bounds["size"])) or 1.0
    near = max(diagonal * 0.12, 96.0)
    near_count = 0
    for item in instances:
        delta = [item["translation"][i] - eye[i] for i in range(3)]
        distance = math.sqrt(sum(value * value for value in delta)) or 0.0
        if distance > near:
            continue
        if sum(delta[i] * forward[i] for i in range(3)) <= 0:
            continue
        near_count += 1
    ratio = near_count / float(max(len(instances), 1))
    hint = None
    if ratio > 0.60:
        hint = "camera_against_geometry"
    return {"near_ratio": round(ratio, 3), "near_radius": round(near, 1),
            "near_instances": near_count, "instances": len(instances), "view_hint": hint}


def package_world_bounds(scene_path):
    """World-space AABB of every drawn surface, using each draw's effective world matrix.

    Each surface's vertex file is read once and reduced to a local AABB; a shared surface is
    transformed per draw by its eight corners. Reading the payload per draw made a 1500-draw
    room spend minutes here, which dominated every cold view.
    """
    value = read_json(scene_path)
    package_dir = Path(scene_path).parent
    files = {row["file_id"]: row["path"] for row in value.get("files") or []}
    surfaces = {row["surface_id"]: row for row in value.get("surfaces") or []}
    local_bounds = {}
    lo = [math.inf, math.inf, math.inf]
    hi = [-math.inf, -math.inf, -math.inf]
    for draw in value.get("draws") or []:
        surface_id = draw.get("surface_id")
        surface = surfaces.get(surface_id)
        matrix = draw.get("effective_world_source")
        if surface is None or not (isinstance(matrix, list) and len(matrix) == 16):
            continue
        if surface_id not in local_bounds:
            vertices = (surface.get("geometry") or {}).get("vertices") or {}
            file_id = vertices.get("file_id")
            if file_id is None or file_id not in files:
                local_bounds[surface_id] = None
            else:
                path = package_dir / files[file_id]
                raw = read_bounded(path, MAX_FILE) if path.is_file() else b""
                count = int(vertices.get("count", 0))
                if count <= 0 or len(raw) < count * 20:
                    local_bounds[surface_id] = None
                else:
                    sx = sy = sz = math.inf
                    bx = by = bz = -math.inf
                    for index in range(count):
                        x, y, z = struct.unpack_from("<3f", raw, index * 20)
                        sx = min(sx, x); sy = min(sy, y); sz = min(sz, z)
                        bx = max(bx, x); by = max(by, y); bz = max(bz, z)
                    local_bounds[surface_id] = ((sx, sy, sz), (bx, by, bz))
        corners = local_bounds.get(surface_id)
        if corners is None:
            continue
        (sx, sy, sz), (bx, by, bz) = corners
        for x, y, z in ((sx, sy, sz), (sx, sy, bz), (sx, by, sz), (sx, by, bz),
                        (bx, sy, sz), (bx, sy, bz), (bx, by, sz), (bx, by, bz)):
            # Row-major rows with column vectors: translation sits at indices 3, 7 and 11.
            wx = matrix[0] * x + matrix[1] * y + matrix[2] * z + matrix[3]
            wy = matrix[4] * x + matrix[5] * y + matrix[6] * z + matrix[7]
            wz = matrix[8] * x + matrix[9] * y + matrix[10] * z + matrix[11]
            for axis, world in enumerate((wx, wy, wz)):
                lo[axis] = min(lo[axis], world)
                hi[axis] = max(hi[axis], world)
    if not all(math.isfinite(coordinate) for coordinate in lo + hi):
        return None
    return {"min": lo, "max": hi}


def command_roster(args):
    """Read-only: report the logical NIFs one record or one whole cell needs, without exporting.

    A caller that must prepare an asset root (resolve NIFs plus their textures) needs the logical
    paths before the export runs; this keeps that read in the module that already owns the
    record/roster wire so the two never drift apart.
    """
    require(args.game in VIEW_GAMES, "view_game", "--game must be one of %s" % (list(VIEW_GAMES),))
    if not args.record and not args.cell:
        raise WorkerError("view_input", "give --record FILE:FORMID or --cell FORMID")
    if args.record and args.cell:
        raise WorkerError("view_input", "--record and --cell are alternatives; give only one")
    payload = {"ok": True, "game": args.game, "xedit": {"pid": int(args.xedit_pid)}}
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        _xedit_call(pipe, "system.ping", {}, "xEdit session")
        files = _xedit_call(pipe, "files.list", {}, "file list").get("files") or []
        require(isinstance(files, list) and files, "xedit_files", "daemon reports no loaded files")
        payload["xedit"]["files"] = len(files)
        if args.cell:
            cell_id = args.cell[2:] if args.cell[:2].lower() == "0x" else args.cell
            if not (1 <= len(cell_id) <= 8 and all(c in "0123456789abcdefABCDEF" for c in cell_id)):
                raise WorkerError("cell_form_id", "--cell must be a hex form id: " + args.cell)
            cell_id = cell_id.upper().zfill(8)
            cell_file = _file_for_form_id(files, cell_id)
            roster_pages = []
            rows, roster_source = read_cell_rows(pipe, cell_file, cell_id, roster_pages)
            require(bool(rows), "cell_roster",
                    "the cell roster found no REFR under %s:%s" % (cell_file, cell_id))
            actor_stats = {}
            actor_parts, actors = _actor_parts(pipe, files, args.game, roster_pages, actor_stats)
            models, instances, markers, effects = build_cell_scene(rows + actor_parts)
            payload["kind"] = "cell"
            payload["cell"] = {"file": cell_file, "formId": cell_id, "rows": len(rows),
                               "markers": markers, "effects": effects,
                               "instances": len(instances),
                               "rosterSource": roster_source}
            if actor_stats:
                payload["cell"]["actorCache"] = actor_stats
            if actors:
                payload["cell"]["actors"] = actors
            required = set(models)
            if args.game == 'starfield':
                required.update(a['skeleton'] for a in actors if a.get('skeleton'))
            payload["nifs"] = sorted(required)
        else:
            records = []
            nifs = []
            seen = []
            for item in args.record or []:
                if ":" not in item:
                    raise WorkerError("view_record", "--record must be FILE:FORMID, got %r" % (item,))
                file_name, form_id = item.rsplit(":", 1)
                key = (file_name.strip().lower(), form_id.strip().upper())
                if key in seen:
                    continue
                seen.append(key)
                row = read_view_record(pipe, files, file_name.strip(), form_id.strip(), args.game,
                                       winning=getattr(args, "winning", False))
                records.append({"file": row["record"]["file"], "formId": row["record"]["formId"],
                                "sourceFile": row["sourceFile"],
                                "signature": row["signature"], "nif": row["nif"],
                                "instance_id": _resident_instance_id(row["record"]["formId"]),
                                "fields": [{"path": field["path"], "bits": field["bits"]}
                                           for field in row["fields"]]})
                if row["nif"] not in nifs:
                    nifs.append(row["nif"])
            payload["kind"] = "records"
            payload["records"] = records
            payload["nifs"] = nifs
    return payload


# --- zero-config worldspace (exterior) view -------------------------------------------
#
# `view --worldspace <WRLD> --grid x0 y0 x1 y1` is one command for an exterior frame. The chain
# itself -- roster, land layers, layered ground pages, asset freeze, package export, LOD ring --
# is `exterior_job_build.py`, the builder the release smoke drives; a worker view owns only what
# belongs to a frame: the grid, the default camera, the `--ring` override and `out`.

WORLDSPACE_CELL_UNITS = 4096.0
WORLDSPACE_DEFAULT_FOV = 70.0
WORLDSPACE_EYE_HEIGHT = 180.0
# The user-facing exterior frame: a few hundred units up, looking slightly down, aimed at the
# side of the block that actually holds the objects (measured against Riverwood and Corvega).
WORLDSPACE_OVERVIEW_HEIGHT = 750.0
WORLDSPACE_OVERVIEW_DISTANCE = 2600.0
WORLDSPACE_OVERVIEW_PITCH = -5.0
WORLDSPACE_NEAR_SHARE_LIMIT = 0.25


def land_heights(document):
    """Absolute terrain heights per cell, decoded from the pinned VHGT grid.

    `base = offset * 8`; a row starts from the running cross-row total and every sample then
    adds its own delta, in 8-unit steps (docs/fo4-lod-rings.md; measured within 14 BU of the
    LOD4 tiles). Rows are Y (south to north), columns are X (west to east).
    """
    decoded = {}
    for cell in document.get("cells") or []:
        grid = cell.get("grid") or []
        height = cell.get("height") or {}
        rows = height.get("rows") or []
        if len(grid) != 2 or not rows:
            continue
        base = float(height.get("offset", 0.0) or 0.0) * 8.0
        row_start = 0.0
        table = []
        for row in rows:
            if not row:
                continue
            row_start += float(row[0] or 0.0)
            acc = row_start
            line = []
            for column, value in enumerate(row):
                if column:
                    acc += float(value or 0.0)
                line.append(base + acc * 8.0)
            table.append(line)
        decoded[(int(grid[0]), int(grid[1]))] = table
    return decoded


def land_height_at(decoded, x, y):
    """Nearest VHGT sample at one game-space point (grid origin at grid * 4096)."""
    grid = [int(math.floor(x / WORLDSPACE_CELL_UNITS)), int(math.floor(y / WORLDSPACE_CELL_UNITS))]
    table = decoded.get((grid[0], grid[1]))
    if not table or not table[0]:
        return None
    span_x = WORLDSPACE_CELL_UNITS / max(len(table[0]) - 1, 1)
    span_y = WORLDSPACE_CELL_UNITS / max(len(table) - 1, 1)
    column = min(max(int(round((x - grid[0] * WORLDSPACE_CELL_UNITS) / span_x)), 0), len(table[0]) - 1)
    row = min(max(int(round((y - grid[1] * WORLDSPACE_CELL_UNITS) / span_y)), 0), len(table) - 1)
    return table[row][column]


def exterior_camera_argument(value):
    """`--camera` for an exterior frame: eye/look_at/up/fov (span belongs to the room camera)."""
    if value is None:
        return None
    try:
        payload = json.loads(value) if isinstance(value, str) else value
    except ValueError:
        raise WorkerError("camera_json", "--camera must be one JSON object") from None
    require(isinstance(payload, dict), "camera_shape", "camera must be an object")
    require(set(payload).issubset({"eye", "look_at", "up", "fov", "span"}), "camera_keys",
            "exterior camera takes eye/look_at/up/fov")
    eye = parse_vector("eye", payload.get("eye"))
    look_at = parse_vector("look_at", payload.get("look_at"))
    up = parse_vector("up", payload.get("up") or [0.0, 1.0, 0.0])
    fov = payload.get("fov", WORLDSPACE_DEFAULT_FOV)
    require(isinstance(fov, (int, float)) and not isinstance(fov, bool) and math.isfinite(float(fov))
            and 10.0 <= float(fov) <= 140.0, "camera_fov", "fov must be between 10 and 140 degrees")
    require(eye != look_at, "camera_degenerate", "eye and look_at must differ")
    return {"eye": eye, "look_at": look_at, "up": up, "fov": float(fov)}


def _job_frame_instances(instances):
    """Placements in the job's own frame (x, height, -game_y), which is the camera's frame.

    Roster rows carry game coordinates (z up); the exterior camera and `camera_view_hint` both
    work in the y-up job frame, so the scoring pass converts once instead of mixing the two.
    """
    return [{"translation": [item["translation"][0], item["translation"][2],
                             -item["translation"][1]]} for item in instances]


def _overview_candidate(center_x, center_y, ground, height, distance, pitch_deg, yaw_deg):
    """One overview camera: grid centre, `height` above the ground, `pitch` down, bearing `yaw`."""
    pitch = math.radians(pitch_deg)
    yaw = math.radians(yaw_deg)
    horizontal = distance * math.cos(pitch)
    return {"eye": [center_x, ground + height, -center_y],
            "look_at": [center_x + horizontal * math.cos(yaw),
                        ground + height + distance * math.sin(pitch),
                        -center_y - horizontal * math.sin(yaw)],
            "up": [0.0, 1.0, 0.0], "fov": WORLDSPACE_DEFAULT_FOV}


def _instances_ahead(camera, instances):
    """Placements inside a 90-degree forward cone, the way a frame's content is counted."""
    eye, look = camera["eye"], camera["look_at"]
    forward = [look[i] - eye[i] for i in range(3)]
    length = math.sqrt(sum(value * value for value in forward)) or 1.0
    forward = [value / length for value in forward]
    ahead = 0
    for item in instances:
        delta = [item["translation"][i] - eye[i] for i in range(3)]
        distance = math.sqrt(sum(value * value for value in delta)) or 0.0
        if distance <= 0.0:
            continue
        if sum(delta[i] * forward[i] for i in range(3)) / distance >= math.cos(math.radians(45.0)):
            ahead += 1
    return ahead



def _water_overview(decoded, water, grid_min, grid_max, framed):
    """Preview visible wet LAND before selecting a shoreline camera; no per-game positions."""
    planes = {tuple(p['cell']): p['height_bu'] for p in water.get('planes', []) if p.get('scope') == 'near'}
    if not planes:
        return None
    unit = WORLDSPACE_CELL_UNITS
    def sample(x, y):
        land = land_height_at(decoded,x,y)
        level = planes.get((math.floor(x/unit),math.floor(y/unit)))
        return land, level
    x0,y0 = (v*unit for v in grid_min)
    x1,y1 = ((v+1)*unit for v in grid_max)
    # Sample the world independently of any object metadata or map name.
    targets = []
    for (gx,gy),level in sorted(planes.items()):
        for j in range(1,8,2):
            for i in range(1,8,2):
                point = ((gx+i/8)*unit,(gy+j/8)*unit)
                land,_ = sample(*point)
                if land is not None and land < level-22:
                    targets.append((*point,level))
    if len(targets) < 4:
        return None
    options = []
    for iy in range(1,12,2):
        for ix in range(1,12,2):
            x,y = x0+(x1-x0)*ix/12,y0+(y1-y0)*iy/12
            ground, wet = sample(x,y)
            if ground is None:
                continue
            for bearing in range(0,360,45):
                dx,dy = math.cos(math.radians(bearing)),math.sin(math.radians(bearing))
                neighbors = []
                for px,py,level in targets:
                    forward=(px-x)*dx+(py-y)*dy
                    lateral=abs((px-x)*dy-(py-y)*dx)
                    if 750 < forward < 5500 and lateral < 0.69*forward:
                        neighbors.append((px,py,level))
                if len(neighbors) < 3:
                    continue
                water_top = max(level for _,_,level in neighbors)
                eye = max(ground,wet if wet is not None else ground,water_top)+1050
                clear = []
                for px,py,level in neighbors:
                    ray = ((x+(px-x)*t,y+(py-y)*t,eye+(level-eye)*t) for t in (.16,.32,.48,.64,.8,.92))
                    if all((h := land_height_at(decoded,rx,ry)) is not None and h < rz-15 for rx,ry,rz in ray):
                        clear.append((px,py,level))
                if len(clear) < 3:
                    continue
                look = [sum(q[i] for q in clear)/len(clear) for i in range(3)]
                camera=dict(eye=[x,eye,-y],look_at=[look[0],look[2],-look[1]],up=[0.,1.,0.],fov=WORLDSPACE_DEFAULT_FOV)
                # Cap the water bonus so a broad river doesn't always beat populated shoreline.
                ahead = _instances_ahead(camera,framed)
                score = min(len(clear),36)+min(ahead,2000)/100
                options.append((score,len(clear),ahead,camera,ground,water_top,bearing))
    if not options:
        return None
    _,visible,ahead,camera,ground,level,bearing = max(options,key=lambda row:row[:3])
    return dict(camera,source='shoreline-overview',ground=round(ground,3),water_height=level,
                visible_wet_samples=visible,instances_ahead=ahead,yaw=bearing)

def near_window_for_camera(grid_min, grid_max, eye):
    """Keep an explicit camera cell one cell inside the near window (max 5x5).

    Object LOD may only draw outside the near window, so a camera on the window
    edge sees the LOD4 sheet of its own neighbours at a few hundred BU. Grow the
    window by at most one cell per side; a camera further than one cell outside
    the grid, or a window that would exceed 5x5, is left exactly as requested.
    """
    if not isinstance(eye, list) or len(eye) != 3 or not all(isinstance(v, (int, float)) and v == v for v in eye):
        return None
    cell = [int(eye[0] // WORLDSPACE_CELL_UNITS), int(-eye[2] // WORLDSPACE_CELL_UNITS)]
    if any(cell[i] - grid_min[i] < -1 or cell[i] - grid_max[i] > 1 for i in (0, 1)):
        return None
    applied = [[min(grid_min[0], cell[0] - 1), min(grid_min[1], cell[1] - 1)],
               [max(grid_max[0], cell[0] + 1), max(grid_max[1], cell[1] + 1)]]
    if applied == [list(grid_min), list(grid_max)] or any(applied[1][i] - applied[0][i] >= 5 for i in (0, 1)):
        return None
    return {"requested": [list(grid_min), list(grid_max)], "camera_cell": cell, "applied": applied,
            "reason": "camera_cell_kept_one_cell_inside_near_window"}


def worldspace_camera(document, grid_min, grid_max, instances, camera=None, *,
                      height=None, distance=None, yaw=None, water=None):
    """The default exterior frame: grid centre, `height` up, aimed down the busiest side.

    A user-facing exterior shot is not an eye-level walk-through: the eye sits several hundred
    units above the ground and looks a few degrees down, and the bearing is chosen rather than
    inherited from the placements' centroid. Four bearings are scored with the room camera's own
    `camera_view_hint` (how much geometry stands right in front of the eye) and the placement
    count inside the forward cone; the least-occluded busiest one wins. `height`, `distance` and
    `yaw` (degrees) are the caller's knobs; an explicit `camera` still wins over all of it, with
    only its height raised above the sampled ground.
    """
    center_x = (grid_min[0] + grid_max[0] + 1) * WORLDSPACE_CELL_UNITS / 2.0
    center_y = (grid_min[1] + grid_max[1] + 1) * WORLDSPACE_CELL_UNITS / 2.0
    decoded = land_heights(document)
    ground = land_height_at(decoded, center_x, center_y)
    if camera is not None:
        # In mesh-floored child worlds the requested cell may have a LAND
        # record but no VHGT. Zero is not its ground (Diamond City is below it).
        if ground is None:
            return dict(camera, source='explicit', ground=None)
        resolved = dict(camera)
        resolved["eye"] = [camera["eye"][0], max(float(camera["eye"][1]),
                                                 ground + WORLDSPACE_EYE_HEIGHT), camera["eye"][2]]
        resolved.setdefault("source", "explicit")
        resolved["ground"] = round(ground, 3)
        return resolved
    if ground is None:
        ground = 0.0
    resolved_height = WORLDSPACE_OVERVIEW_HEIGHT if height is None else float(height)
    resolved_distance = WORLDSPACE_OVERVIEW_DISTANCE if distance is None else float(distance)
    require(math.isfinite(resolved_height) and 0.0 <= resolved_height <= 40000.0, "camera_height",
            "--camera-height must be between 0 and 40000 game units")
    require(math.isfinite(resolved_distance) and 100.0 <= resolved_distance <= 40000.0,
            "camera_distance", "--camera-distance must be between 100 and 40000 game units")
    if yaw is not None:
        require(math.isfinite(float(yaw)), "camera_yaw", "--camera-yaw must be a finite angle")
        bearings = [float(yaw) % 360.0]
    else:
        bearings = [0.0, 90.0, 180.0, 270.0]
    framed = _job_frame_instances(instances)
    if water and height is None and distance is None and yaw is None:
        selected = _water_overview(decoded,water,grid_min,grid_max,framed)
        if selected is not None:
            return selected
    bounds = instance_bounds(framed) if framed else None
    if bounds is not None:
        bounds = dict(bounds, size=[bounds["max"][axis] - bounds["min"][axis] for axis in range(3)])
    candidates = []
    for bearing in bearings:
        trial = _overview_candidate(center_x, center_y, ground, resolved_height,
                                   resolved_distance, WORLDSPACE_OVERVIEW_PITCH, bearing)
        hint = camera_view_hint(trial, framed, bounds) or {}
        candidates.append({"yaw": bearing, "camera": trial,
                           "ahead": _instances_ahead(trial, framed),
                           "near_ratio": float(hint.get("near_ratio", 0.0)),
                           "view_hint": hint.get("view_hint")})
    ordered = sorted(candidates, key=lambda row: (row["near_ratio"] > WORLDSPACE_NEAR_SHARE_LIMIT,
                                                  -row["ahead"], row["near_ratio"]))
    chosen = ordered[0]
    camera_value = dict(chosen["camera"])
    camera_value.update({"source": "grid-centre-overview", "ground": round(ground, 3),
                         "height": resolved_height, "distance": resolved_distance,
                         "pitch": WORLDSPACE_OVERVIEW_PITCH, "yaw": chosen["yaw"],
                         "near_ratio": round(chosen["near_ratio"], 3),
                         "instances_ahead": chosen["ahead"],
                         "bearing_candidates": [{key: row[key] for key in
                                                 ("yaw", "ahead", "near_ratio", "view_hint")}
                                                for row in candidates]})
    return camera_value


def worldspace_data_dir(args):
    """The game Data directory the chain freezes its assets from."""
    explicit = getattr(args, "data_dir", None)
    if explicit is not None:
        path = Path(godot_session.ordinary_path(str(explicit)))
        require(path.is_dir(), "worldspace_data", "--data-dir must be the game's Data directory")
        return path
    source = str(getattr(args, "asset_source", None) or "")
    if source.startswith("data:"):
        data = source[len("data:"):].partition("|")[0]
        path = Path(godot_session.ordinary_path(data))
        require(path.is_dir(), "worldspace_data", "--asset-source data: must name the Data directory")
        return path
    raise WorkerError("worldspace_data",
                      "a worldspace view needs the game's Data directory: pass --data-dir (the MCP "
                      "session supplies it), or --asset-source data:<Data>")


def worldspace_terrain(exporter, explicit=None):
    """`bgs-scene-terrain` beside the exporter; the release ships both in one bin directory."""
    candidates = [explicit, Path(exporter).with_name("bgs-scene-terrain.exe"),
                  os.environ.get("BGS_SCENE_TERRAIN")]
    for candidate in candidates:
        if not candidate:
            continue
        path = Path(godot_session.ordinary_path(str(candidate)))
        if path.is_file():
            return path
    return _terrain_cli(None)


def run_worldspace_build(args, *, data_dir, terrain, game, file_name, worldspace_id, build_dir, consume=None):
    """Run `exterior_job_build.py` for this grid and return its build summary.

    The builder is the chain's owner: this call passes the daemon, the game, the archive set and
    the grid, and gets back a frozen root, a package, pages and the ring. Its full output is kept
    in the error surface on purpose -- a one-line `str(e)` from this stage is unactionable.
    """
    builder = Path(__file__).resolve().parent / "exterior_job_build.py"
    require(builder.is_file(), "worldspace_builder",
            "exterior_job_build.py is missing beside the worker")
    argv = [sys.executable, "-X", "utf8", "-B", str(builder),
            "--xedit-pid", str(args.xedit_pid), "--data-dir", str(data_dir),
            "--bgs-archive", str(args.bgs_archive), "--exporter", str(args.exporter),
            "--terrain", str(terrain), "--out", str(build_dir),
            "--game", game, "--file", file_name, "--worldspace", worldspace_id,
            "--grid-min", str(args.grid[0]), str(args.grid[1]),
            "--grid-max", str(args.grid[2]), str(args.grid[3]),
            "--fov", str(getattr(args, "fov", None) or WORLDSPACE_DEFAULT_FOV)]
    ring = getattr(args, "ring", None) or []
    asset_source = getattr(args, 'asset_source', None)
    if asset_source:
        argv.extend(['--asset-source', asset_source])
    if ring:
        argv.append("--no-ring")
    else:
        argv.extend(["--ring-levels", str(getattr(args, "ring_levels", None) or "4,16")])
    if not ring:
        if getattr(args,"overview",False):
            argv.append("--world-overview")
        if getattr(args,"grass",False):
            argv.append("--grass")
        object_lod = getattr(args,"object_lod",None)
        if object_lod is True or (object_lod is None and getattr(args,"overview",False)):
            argv.append("--object-lod")
    members = getattr(args, "frozen_members", None)
    if members:
        argv.extend(["--frozen-members", str(ordinary_directory(members))])
    if game == "starfield":
        if getattr(args, "diagnostic", None):
            argv.extend(["--diagnostic", str(args.diagnostic)])
        if args.cdb:
            argv.extend(["--cdb", str(args.cdb)])
    budget = args.job_timeout if game == "starfield" else args.job_timeout + 600
    if consume is not None:
        control = build_dir.parent / "package-control"
        control.mkdir()
        argv.extend(["--package-stream", str(control), "--stream-timeout", str(budget)])
        log = build_dir.parent / "package-builder.log"
        deadline = time.monotonic() + budget
        with log.open("wb") as output:
            producer = subprocess.Popen(argv, stdout=output, stderr=subprocess.STDOUT,
                                        creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            try:
                plan = build_dir / "job.json"
                while not plan.is_file() and producer.poll() is None and time.monotonic() < deadline:
                    time.sleep(.05)
                require(plan.is_file() and producer.poll() is None, "worldspace_build",
                        "package producer did not publish a render plan: " + "\n".join(_last_lines(log)))
                result = consume(read_json(plan), producer, deadline, log)
                code = producer.wait(timeout=max(0, deadline - time.monotonic()))
                require(code == 0, "worldspace_build", "package producer failed: " + "\n".join(_last_lines(log)))
                return read_json(build_dir / "build.json"), result
            except subprocess.TimeoutExpired as error:
                raise WorkerError("worldspace_build_timeout", "Package handoff exceeded job budget") from error
            finally:
                if producer.poll() is None:
                    producer.kill()
                    producer.wait()

    try:
        completed = subprocess.run(argv, capture_output=True, text=True, encoding="utf-8",
                                   errors="replace", timeout=budget)
    except subprocess.TimeoutExpired as error:
        tail = error.stdout or b""
        if isinstance(tail, bytes):
            tail = tail.decode("utf-8", errors="replace")
        raise WorkerError("worldspace_build_timeout", "exterior build exceeded %s s\n%s" %
                          (budget, tail[-2000:])) from None
    if completed.returncode != 0:
        raise WorkerError("worldspace_build",
                          "the exterior chain failed (exit %d)\n%s\n%s"
                          % (completed.returncode, (completed.stdout or "")[-4000:],
                             (completed.stderr or "")[-4000:]))
    summary = read_json(build_dir / "build.json")
    return summary


def ring_bands_from_documents(paths, grid_min, grid_max):
    """`--ring` documents as `lod_ring.levels`: one band per `bgs-scene-lod-tiles/v1` manifest.

    Documents are given innermost first. The innermost band is cut outside the near block's own
    bbox; every outer band is cut outside the previous level's tile rectangle, so the bands never
    draw the same ground twice. Tile `logical_path` values are passed through untouched -- the
    loader's origin parser reads the `<level>.<x>.<y>` in that name.
    """
    footprint = [grid_min[0] * WORLDSPACE_CELL_UNITS, (grid_max[0] + 1) * WORLDSPACE_CELL_UNITS,
                 grid_min[1] * WORLDSPACE_CELL_UNITS, (grid_max[1] + 1) * WORLDSPACE_CELL_UNITS]
    bands = []
    for path in paths:
        document = read_json(Path(godot_session.ordinary_path(str(path))))
        require(isinstance(document.get("tiles"), list) and document["tiles"], "worldspace_ring",
                "--ring document %s has no tiles array" % (path,))
        for entry in list(document["tiles"]) + list(document.get("textures") or []):
            require(isinstance(entry, dict) and entry.get("path"), "worldspace_ring",
                    "--ring entry in %s has no path" % (path,))
            target = Path(str(entry["path"]))
            require(target.is_absolute() and target.is_file(), "worldspace_ring",
                    "ring entry %r is not an absolute existing file" % (entry.get("path"),))
            raw = read_bounded(target, 268435456)
            require(len(raw) == int(entry.get("bytes", -1))
                    and hashlib.sha256(raw).hexdigest() == str(entry.get("sha256")),
                    "worldspace_ring",
                    "ring entry %r does not match its pin" % (entry.get("path"),))
        rectangle = document.get("world_rect") or []
        require(len(rectangle) == 4 and float(rectangle[0]) <= footprint[0] + 1.0
                and float(rectangle[1]) >= footprint[1] - 1.0
                and float(rectangle[2]) <= footprint[2] + 1.0
                and float(rectangle[3]) >= footprint[3] - 1.0,
                "worldspace_ring",
                "%s covers %r, which does not contain the band footprint %r"
                % (path, rectangle, footprint))
        bands.append({"level": int(document.get("level") or 0),
                      "footprint": [float(value) for value in footprint],
                      "tiles": document["tiles"],
                      "textures": document.get("textures") or []})
        footprint = [float(value) for value in rectangle]
    return {"levels": bands}


def exterior_ring_pins(ring):
    """Every pinned entry of a `lod_ring`, flat or multi-level."""
    if not isinstance(ring, dict):
        return []
    bands = ring.get("levels")
    if not isinstance(bands, list):
        bands = [ring]
    pins = []
    for band in bands:
        if not isinstance(band, dict):
            continue
        pins.extend(entry for entry in (band.get("tiles") or []) if isinstance(entry, dict))
        pins.extend(entry for entry in (band.get("textures") or []) if isinstance(entry, dict))
    return pins

def fill_unresolved_pages(page_table_path):
    """Give every unresolved land layer a real page instead of letting the frame paint it white.

    A `terrain.land_layers` cell names a texture set per quadrant; when that set's diffuse cannot
    be resolved (an FO4 material BGSM that is not on disk, a missing stock page) the renderer's
    own fallback name is not in the frozen root either, so the quadrant renders blank. The
    nearest honest thing a frame can do is reuse the page the rest of the block actually uses --
    that is what a degraded bake looks like, and the receipt says how many keys were filled.
    """
    path = Path(page_table_path)
    if not path.is_file():
        return None
    table = read_json(path)
    rows = table.get("pages")
    if not isinstance(rows, dict) or not rows:
        return None
    counts = {}
    for row in rows.values():
        page = (row or {}).get("page")
        if (row or {}).get("status") == "resolved" and page:
            counts[str(page)] = counts.get(str(page), 0) + 1
    if not counts:
        return {"resolved": 0, "filled": 0}
    first = {}
    for row in rows.values():
        page = (row or {}).get("page")
        if (row or {}).get("status") == "resolved" and page and page not in first:
            first[page] = row
    fallback_page = sorted(counts.items(), key=lambda item: (-item[1], item[0]))[0][0]
    template = first[fallback_page]
    filled = 0
    for row in rows.values():
        if (row or {}).get("status") == "resolved" and row.get("page"):
            continue
        # Same page name, same pinned file: the frame samples one real texture instead of a
        # missing one, and the receipt says how many keys were filled.
        for key in ("page", "path", "bytes", "format"):
            if key in template:
                row[key] = template[key]
        row["status"] = "resolved"
        row["source"] = "block-fallback"
        filled += 1
    if filled:
        write_atomic_json(path, table)
    return {"resolved": len(counts), "filled": filled, "fallback": fallback_page}


def worldspace_selector(value):
    file, sep, form = value.strip().rpartition(":")
    if not sep:
        file = None
    else:
        require(bool(re.fullmatch(r"[^:/\\]+\.(?:esm|esp|esl)", file, re.I)),
                "worldspace_form_id", "Invalid WRLD plugin name: " + file)
    if form[:2].lower() == "0x":
        form = form[2:]
    require(bool(re.fullmatch(r"[a-fA-F0-9]{1,8}", form)), "worldspace_form_id",
            "--worldspace needs a hex form id, optionally FILE:FORMID")
    return file, form.upper().zfill(8)


def command_worldspace_view(args):
    """One command for a zero-config exterior frame: the chain in, a pinned job and one PNG out."""
    if args.game is not None and args.game not in VIEW_GAMES:
        raise WorkerError("view_game", "--game must be one of %s" % (list(VIEW_GAMES),))
    if not isinstance(args.grid, list) or len(args.grid) != 4:
        raise WorkerError("worldspace_grid",
                          "--worldspace needs --grid x0 y0 x1 y1 (inclusive cell grid)")
    grid_min = [int(args.grid[0]), int(args.grid[1])]
    grid_max = [int(args.grid[2]), int(args.grid[3])]
    if grid_min[0] > grid_max[0] or grid_min[1] > grid_max[1]:
        raise WorkerError("worldspace_grid", "--grid needs x0 <= x1 and y0 <= y1")
    selected_file, worldspace_id = worldspace_selector(args.worldspace)
    data_dir = worldspace_data_dir(args)
    exporter = Path(godot_session.ordinary_path(str(args.exporter)))
    require(exporter.is_file(), "view_exporter", "--exporter must be an existing executable")
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        _xedit_call(pipe, "system.ping", {}, "xEdit session")
        files = _xedit_call(pipe, "files.list", {}, "file list").get("files") or []
        require(isinstance(files, list) and files, "xedit_files", "daemon reports no loaded files")
        game = args.game or infer_game(pipe, files)
        starfield = game == "starfield"
        require(starfield or not args.cdb, "view_cdb", "--cdb is starfield-only")
        if selected_file:
            worldspace_file = next((f["fileName"] for f in files
                                    if str(f.get("fileName", "")).casefold() == selected_file.casefold()), None)
        else:
            worldspace_file = _file_for_form_id(files, worldspace_id)
        require(worldspace_file is not None, "worldspace_form_id", "WRLD plugin is not loaded")
        identity = _xedit_call(pipe, "records.get",
                               {"file": worldspace_file, "formId": worldspace_id},
                               "worldspace identity")
    ring = getattr(args, "ring", None) or []
    overview = getattr(args,"overview",False)
    object_lod_requested = getattr(args,"object_lod",None)
    require(not (ring and (overview or object_lod_requested is not None)),
            "worldspace_lod", "Custom rings cannot select overview or object LOD")
    require(not getattr(args,"grass",False) or (not starfield and not ring and not overview),"worldspace_grass",
            "Grass preview uses the native finite Fallout 4/Skyrim LAND pipeline")
    near_window = None
    explicit_camera = exterior_camera_argument(getattr(args, "camera", None))
    if explicit_camera and not starfield and not overview and not ring:
        grown = near_window_for_camera(grid_min, grid_max, explicit_camera.get("eye"))
        if grown:
            near_window = grown
            grid_min, grid_max = grown["applied"]
            args.grid = [*grid_min, *grid_max]
    if overview:
        require(all(grid_max[i]-grid_min[i]<5 for i in (0,1)),"worldspace_grid","Overview near grid must fit 5x5 cells")
        require(not any(getattr(args,k,None) is not None for k in ("camera_height","camera_distance","camera_yaw")),
                "worldspace_lod","Overview accepts an explicit camera, not the local camera knobs")
    if starfield:
        require(not ring, "worldspace_ring", "Starfield BTD has no classic LOD ring")
        terrain = Path(getattr(args, "terrain", None) or os.environ.get("BGS_SCENE_BTD")
                       or exporter.with_name("bgs-scene-btd.exe"))
        require(terrain.is_file(), "worldspace_terrain",
                "Starfield needs bgs-scene-btd beside the exporter or BGS_SCENE_BTD")
    else:
        terrain = worldspace_terrain(exporter, getattr(args, "terrain", None))
    layout = new_session_layout(args.work_root, args.session_id)
    session_dir = layout["session_dir"]
    session_dir.mkdir(parents=True, exist_ok=True)
    build_dir = session_dir / "build"
    require(not build_dir.exists(), "worldspace_build",
            "this session already holds a build; use a new session id")
    clock0 = time.time()
    override = explicit_camera
    godot = Path(os.fspath(args.godot or os.environ.get("BGS_SCENE_GODOT") or ""))
    require(str(godot) not in ("", ".") and godot.is_file(), "godot",
            "--godot or BGS_SCENE_GODOT must name the qualified Godot executable")
    product_root = Path(args.product_root).resolve() if args.product_root else Path(__file__).resolve().parent.parent
    def starfield_camera(plan):
        if overview and override is None:
            from starfield_overview import map_camera
            return map_camera(plan['world_overview']['cell_bounds'], args.width or 1280, args.height or 720)
        camera = dict(override or plan['poses'][0]['camera'])
        camera['fov'] = camera.get('fov') or args.fov or WORLDSPACE_DEFAULT_FOV
        return camera

    stream = starfield and not args.keep_package
    if stream:
        page_summary = None
        def consume(plan, producer, deadline, log):
            camera = starfield_camera(plan)
            plan["poses"] = [{"id": args.session_id, "camera": camera}]
            plan["resolution"] = {"width": args.width or 1280, "height": args.height or 720}
            plan["device"] = {"kind": args.device}
            plan["device_name"] = args.device_name
            runner = argparse.Namespace(**{**vars(args), "dry_run": False})
            return run_exterior_job(runner, plan, layout, godot, product_root,
                                    producer=(producer, deadline, log))
        built, result = run_worldspace_build(args, data_dir=data_dir, terrain=terrain, game=game,
            file_name=worldspace_file, worldspace_id=worldspace_id, build_dir=build_dir, consume=consume)
        job = read_json(build_dir / "job.json")
        camera = starfield_camera(job)
        built_seconds = round(time.time() - clock0, 2)
        package = built.get("package") or {}
        parts = package.get("parts", [package] if package.get("part") else [])
        require(result["objects"]["package_count"] == len(parts) and
                all(part.get("handoff", {}).get("released") is True for part in parts),
                "exterior_stream_receipt", "Capture and producer package receipts disagree")
        result["released_packages"] = len(parts)
    else:
        built = run_worldspace_build(args, data_dir=data_dir, terrain=terrain, game=game,
                                     file_name=worldspace_file, worldspace_id=worldspace_id,
                                     build_dir=build_dir)
        built_seconds = round(time.time() - clock0, 2)
        job = read_json(build_dir / "job.json")
        page_summary = None
        if starfield:
            camera = starfield_camera(job)
        else:
            land = read_json(build_dir / "land.json")
            rows = read_json(build_dir / "roster.json")
            require(bool(land.get("cells")), "worldspace_terrain",
                    "the chain returned no land cell for %s:%s" % (worldspace_file, worldspace_id))
            page_summary = fill_unresolved_pages(build_dir / "pages.json")
            water = read_json(build_dir / "water-planes.json") if job.get("water_planes") else None
            camera = worldspace_camera(land, grid_min, grid_max,
                                       [row for row in rows if row.get("model")], override,
                                       height=getattr(args, "camera_height", None),
                                       distance=getattr(args, "camera_distance", None),
                                       yaw=getattr(args, "camera_yaw", None), water=water)
            if overview and override is None:
                camera = dict(job["poses"][-1]["camera"], source="worldspace-overview")
                if args.width and args.height:
                    bounds = job["world_overview"]["render_cell_bounds"]
                    camera["span"] = 1.08*WORLDSPACE_CELL_UNITS*max(bounds[3]-bounds[1]+1,
                        (bounds[2]-bounds[0]+1)*args.height/args.width)
            if override is None and camera.get("bearing_candidates") and all(getattr(args, key, None) is None
                                        for key in ("camera_height", "camera_distance", "camera_yaw")):
                # The worker can test the actual staged geometry after renderer transforms
                # and ground contact have been applied. Explicit caller poses stay fixed.
                bearing = sorted(camera["bearing_candidates"], key=lambda row: (
                    row["near_ratio"] > WORLDSPACE_NEAR_SHARE_LIMIT, -row["ahead"], row["near_ratio"]))[1]
                eye = camera["eye"]
                alternate = dict(camera, **_overview_candidate(
                    eye[0], -eye[2], eye[1] - camera["height"], camera["height"],
                    camera["distance"], camera["pitch"], bearing["yaw"]))
                alternate.update(yaw=bearing["yaw"], near_ratio=bearing["near_ratio"], instances_ahead=bearing["ahead"])
                job["overview_clearance"] = {"alternate": alternate}
        job["resolution"] = {"width": args.width or 1280, "height": args.height or 720}
        job["device"] = {"kind": args.device}
        job["device_name"] = args.device_name
        job["poses"] = [{"id": args.session_id, "camera": camera}]
        if starfield and not args.keep_package:
            job["release_packages_on_load"] = True
        if page_summary and page_summary.get("filled"):
            # The table was rewritten after the chain pinned it: re-pin, or the job's own pin check
            # (and the renderer) would read a stale byte count.
            job["terrain_pages"] = pin(build_dir / "pages.json")
        ring = getattr(args, "ring", None) or []
        if ring:
            job["lod_ring"] = ring_bands_from_documents(ring, grid_min, grid_max)
        job_path = session_dir / "worldspace-job.json"
        write_new_json(job_path, job)
        runner = argparse.Namespace(**{**vars(args), "config": job_path, "dry_run": False})
        result = run_exterior_job(runner, job, layout, godot, product_root)
    camera = result["frames"][0].get("camera", camera)
    out = Path(godot_session.ordinary_path(str(args.out)))
    out.mkdir(parents=True, exist_ok=True)
    png = out / (args.session_id + "-worldspace.png")
    shutil.copy2(Path(result["frames"][0]["path"]), png)
    receipt = {
        "ok": True, "status": "captured", "session_id": args.session_id, "game": game,
        "worldspace": {"file": worldspace_file, "formId": worldspace_id,
                       "grid": {"min": grid_min, "max": grid_max},
                       "identity": identity.get("object")},
        "camera": camera,
        "overview": job.get("world_overview"),
        "near_window": near_window,
        "object_lod": {"requested":object_lod_requested,"enabled":bool(job.get("object_lod")),
                        **((result.get("terrain") or {}).get("object_lod") or {})},
        "roster": built.get("roster") or {},
        "land": built.get("land") or {},
        "pages": dict(built.get("pages") or {}, **({"fallback": page_summary}
                                                    if page_summary else {})),
        "package": {**(built.get("package") or {}), "releasedAfterLoad": result.get("released_packages", 0)},
        "ring": built.get("lod_ring") or job.get("lod_ring") or {},
        "png": {"path": str(png), "bytes": png.stat().st_size},
        "frames": [{k: frame[k] for k in ("id", "path", "bytes", "frame_readbacks", "unstable_frames",
                                          "warmup_shot", "warmup_readbacks", "matching_readbacks", "readback_errors")
                    if k in frame} for frame in result["frames"]],
        "timings": {**built.get("timings", {}), "build_s": built_seconds,
                    "render_s": result.get("elapsed_s"),
                    "godot_ready_ms": result.get("ready_ms"),
                    "first_frame_ms": result["frames"][0].get("elapsed_ms"),
                    "gpu_viewport_ms": result["frames"][0].get("gpu_viewport_ms"),
                    "cpu_viewport_ms": result["frames"][0].get("cpu_viewport_ms")},
        "btd": built.get("btd"), "water": built.get("water"),
        "frozen_cache": built.get("frozen_cache"),
        "lighting": result["frames"][0].get("lighting"),
        "video_memory_bytes": result["frames"][0].get("video_memory_bytes"),
        "terrain": result.get("terrain"), "objects": result.get("objects"),
        "data_dir": str(data_dir), "root": str(build_dir / "root"),
        # Which source the frame's bytes actually came from, and the MO2 winner ledger when the
        # source is a profile (stock keeps reporting "stock" and no ledger).
        "asset_source": built.get("asset_source") or "stock",
        "asset_resolutions": built.get("asset_resolutions"),
        # A profile whose LOD tiles the native decoder rejects keeps its near terrain and objects
        # from the profile but takes the ring/object LOD from stock; the reason travels with the
        # frame instead of living only in the build log.
        "lod_degradation": built.get("lod_degradation"),
    }
    write_view_receipt(args, out, receipt, worldspace=True)
    return receipt


def write_view_receipt(args, out, receipt, *, worldspace=False):
    if getattr(args, "inline_receipt", False):
        return
    if worldspace:
        write_new_json(out / (args.session_id + "-worldspace.json"), receipt)
    else:
        (out / (args.session_id + "-view.json")).write_text(
            json.dumps(receipt, indent=1, sort_keys=True) + "\n", encoding="utf-8")


def command_view(args):
    """Read records from a live xEdit daemon, export their package, render one camera, return the PNG."""
    if getattr(args, "worldspace", None):
        # A whole WRLD grid is its own pipeline (roster -> terrain -> pages -> job); the
        # record/cell arms below stay exactly as they were.
        return command_worldspace_view(args)
    if args.game is not None and args.game not in VIEW_GAMES:
        raise WorkerError("view_game", "--game must be one of %s" % (list(VIEW_GAMES),))
    root = None
    if args.root is not None:
        root = Path(godot_session.ordinary_path(str(args.root)))
        require(root.is_dir(), "view_root", "--root must be the frozen asset root directory")
    elif args.asset_archive and args.cell:
        # A CELL view materializes its dependencies below; this is only a source location.
        root = Path(godot_session.ordinary_path(str(args.asset_archive[0]))).parent
    elif not args.asset_source:
        raise WorkerError("view_root", "give --root, --asset-archive or --asset-source")
    exporter = Path(godot_session.ordinary_path(str(args.exporter)))
    require(exporter.is_file(), "view_exporter", "--exporter must be an existing executable")
    if not args.record and not args.cell:
        raise WorkerError("view_input", "give --record FILE:FORMID or --cell FORMID")
    if args.record and args.cell:
        raise WorkerError("view_input", "--record and --cell are alternatives; give only one")
    records = []
    for item in args.record or []:
        if ":" not in item:
            raise WorkerError("view_record", "--record must be FILE:FORMID, got %r" % (item,))
        file_name, form_id = item.rsplit(":", 1)
        if not file_name.strip() or not form_id.strip():
            raise WorkerError("view_record", "--record must be FILE:FORMID, got %r" % (item,))
        records.append((file_name.strip(), form_id.strip()))
    layout = _layout_paths(args.work_root, args.session_id)
    require(not layout["session_dir"].exists(), "session_exists",
            "session directory already exists; use a new session id")
    package_dir = layout["work_root"] / (args.session_id + "-pkg")
    require(not package_dir.exists(), "package_exists", "export directory already exists; use a new session id")
    manifest = layout["work_root"] / (args.session_id + ".manifest.json")
    require(not manifest.exists(), "manifest_exists", "view manifest already exists; use a new session id")
    cache_root = Path(os.environ.get("BGS_SCENE_VIEW_CACHE") or (layout["work_root"] / "view-cache"))
    cache_root.mkdir(parents=True, exist_ok=True)
    timings = {"cache_hit_package": False, "cache_hit_materialize": False, "cache_hit_mo2": False}
    clock0 = time.time()
    def timed(name):
        timings[name] = round(time.time() - clock0, 2)
    cell_view = None
    starfield_lights = None
    native_shadow_roles = {}
    models = {}
    instances = []
    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        _xedit_call(pipe, "system.ping", {}, "xEdit session")
        files = _xedit_call(pipe, "files.list", {}, "file list").get("files") or []
        require(isinstance(files, list) and files, "xedit_files", "daemon reports no loaded files")
        if args.game is None:
            args.game = infer_game(pipe, files)
        if args.game == "starfield" and args.cdb is None:
            raise WorkerError("view_cdb", "starfield packages require --cdb")
        if args.game != "starfield" and args.cdb is not None:
            raise WorkerError("view_cdb", "--cdb is starfield-only")
        if args.cell:
            cell_id = args.cell[2:] if args.cell[:2].lower() == "0x" else args.cell
            if not (1 <= len(cell_id) <= 8 and all(c in "0123456789abcdefABCDEF" for c in cell_id)):
                raise WorkerError("cell_form_id", "--cell must be a hex form id: " + args.cell)
            cell_id = cell_id.upper().zfill(8)
            cell_file = _file_for_form_id(files, cell_id)
            roster_pages = []
            rows, roster_source = read_cell_rows(pipe, cell_file, cell_id, roster_pages)
            require(bool(rows), "cell_roster",
                    "the cell roster found no REFR under %s:%s" % (cell_file, cell_id))
            actor_stats = {}
            actor_parts, actors = _actor_parts(pipe, files, args.game, roster_pages, actor_stats)
            models, instances, markers, effects = build_cell_scene(rows + actor_parts)
            require(bool(models), "cell_roster", "every REFR under the cell is a marker or an effect")
            identity = _xedit_call(pipe, "records.get", {"file": cell_file, "formId": cell_id},
                                   "cell identity")
            import cell_lights
            native_shadow_roles = cell_lights.native_interior_shadow_roles(roster_pages, args.game)
            if args.game == "starfield" and roster_pages and roster_pages[0].get("cell", {}).get("exterior") is False:
                starfield_lights = cell_lights.collect_starfield_preview(
                    {**roster_pages[0], "references": [ref for page in roster_pages for ref in page.get("references", [])]},
                    lambda file, form, path: cell_children(pipe, file, form, path))
            cell_view = {"file": cell_file, "formId": cell_id, "rows": len(rows),
                         "rosterSource": roster_source,
                         "markers": markers, "models": len(models), "instances": len(instances),
                         "rosterSource": roster_source,
                         "identity": identity.get("object")}
            if actor_stats:
                cell_view["actorCache"] = actor_stats
            if actors:
                cell_view["actors"] = actors
            read = []
            timed("roster")
        else:
            seen = []
            for file_name, form_id in records:
                if (file_name, form_id) not in seen:
                    seen.append((file_name, form_id))
            read = [read_view_record(pipe, files, file_name, form_id, args.game) for file_name, form_id in seen]
            identity = _xedit_call(pipe, "records.get",
                                   {"file": read[0]["record"]["file"], "formId": read[0]["record"]["formId"]},
                                   "record identity")
    camera = camera_from_arguments(args)
    automatic_camera = camera is None
    manifest_value = {
        "schema": SCHEMA_VIEW_MANIFEST,
        "game": args.game,
        "view": {"session_id": args.session_id, "camera": camera,
                 "root": str(root) if root is not None else "", "asset_source": args.asset_source},
        "xedit": {"pid": int(args.xedit_pid), "files": files, "identity": identity.get("object")},
        "records": [{"file": row["record"]["file"], "formId": row["record"]["formId"],
                     "signature": row["signature"], "base": row["base"], "nif": row["nif"],
                     "fields": row["fields"]} for row in read],
        "cell": cell_view,
    }
    manifest.write_text(json.dumps(manifest_value, indent=1, sort_keys=True) + "\n", encoding="utf-8")
    argv = ["export-scene-package", "--game", args.game, "--root", str(root)]
    if args.cdb is not None:
        argv.extend(["--cdb", godot_session.ordinary_path(str(args.cdb))])
    diagnostic = Path(godot_session.ordinary_path(str(args.diagnostic))) if args.diagnostic else None
    model_ids = {}
    model_blocks = {}
    model_bounds = {}
    refr_list = None
    asset_mirror = None
    export_root = root
    freezer = None
    convergence: dict = {}
    convergence_rounds = getattr(args, "asset_max_rounds", 24)
    convergence_seconds = getattr(args, "asset_time_budget", 240.0)
    require(1 <= convergence_rounds <= 100 and 0 < convergence_seconds <= 1800,
            "asset_convergence", "asset limits must be 1..100 rounds and 0..1800 seconds (exclusive zero)")
    convergence_deadline = time.monotonic() + convergence_seconds
    matrix_input = cell_view is not None and exporter_accepts_place_matrix_file(exporter)
    managed = cell_view is not None and managed_mo2_root(
        args.asset_source, root, layout['work_root'], args.session_id,
        matrix_input, os.environ.get('BGS_SCENE_MO2_INDEX'))
    scan_supported = cell_view is not None and can_scan_cell(exporter, args.game, managed=managed)
    profile = STARFIELD_CELL_BUDGET if scan_supported and args.game == 'starfield' and getattr(args, "bounded_starfield_cell", False) else None
    if profile and (len(models) > 512 or len(instances) > 1024):
        profile = STARFIELD_SET_BUDGET
    require(not getattr(args, "bounded_starfield_cell", False) or profile, "asset_scan",
            "The bounded Starfield cell route requires a dependency-scan-capable exporter")
    stage_times = {}

    def run_stage(name, task, *pos, **kw):
        started = time.monotonic()
        try:
            return task(*pos, **kw)
        except subprocess.TimeoutExpired as error:
            raise view_stage_timeout(name, started, float(error.timeout)) from None
        except WorkerError as error:
            if profile and error.code == "timeout":
                raise view_stage_timeout(name, started, profile[name]) from error
            raise
        finally:
            stage_times[name] = stage_times.get(name, 0.0) + time.monotonic() - started

    def remaining(stage):
        return max(0.0, profile[stage] - stage_times.get(stage, 0.0))

    def freeze_deadline():
        return min(extraction_deadline, time.monotonic() + remaining("freeze")) if profile else extraction_deadline

    def freeze_paths(target, paths):
        indexed = all(archive in freezer.searched for archive in freezer.archives)
        extract = freezer.ensure_grouped if args.game == "starfield" and indexed else freezer.ensure
        # A prefilled index knows the archive spelling, not the embedded logical path: a
        # declared dependency resolves through the de-doubled prefix or the role suffix,
        # so filter with the alias-aware lookup instead of dropping it silently.
        wanted = paths if not indexed else [p for p in paths if freezer.known(p)]
        return run_stage("freeze", extract, target, wanted,
                         workers=6 if args.game == "starfield" else 1, deadline=freeze_deadline())

    # A scan publishes names, not a package. In the bounded route, publication
    # receives its own budget irrespective of the time archive reads consumed.
    scan_deadline = (time.monotonic() + sum(profile[key] for key in ("archive_index", "freeze", "scan"))
                     if profile else convergence_deadline - min(35.0, convergence_seconds * 0.20))
    extraction_deadline = scan_deadline if scan_supported else convergence_deadline
    rigs, sf_idle = {}, {}
    if cell_view is not None and args.game == 'starfield' and actors:
        if b'starfield_rig_v1' in exporter.read_bytes():
            import starfield_actor_preview
            rigs = starfield_actor_preview.rig_map(actors)
        else:
            for actor in actors:
                actor['degradations'].append('starfield_actor_rig_export_unavailable')
    if cell_view is not None and args.asset_archive:
        import scene_asset_freeze
        if rigs and b'starfield_idle_v1' in exporter.read_bytes():
            # Stock discovery only supplies the mesh/material archive set.
            # Never reach past a frozen root or a MO2 source to a stock clip.
            animations = Path(args.asset_archive[0]).parent / 'Starfield - Animations.ba2'
            if animations.is_file() and animations not in args.asset_archive:
                args.asset_archive = [*args.asset_archive, animations]
        freezer = scene_asset_freeze.ArchiveIndex(args.bgs_archive, args.asset_archive)
        if profile:
            run_stage("archive_index", freezer.prefill, deadline=time.monotonic() + remaining("archive_index"))
        else:
            run_stage("archive_index", freezer.prefill)
        assets_root = layout["work_root"] / (args.session_id + "-assets")
        assets_root.mkdir(parents=True, exist_ok=True)
        freeze_paths(assets_root, [*models, *sorted(set(rigs.values()))] if rigs else models)
        root = assets_root
        cell_view["asset_archives"] = [str(path) for path in args.asset_archive]
    if cell_view is not None and args.asset_source and args.root is None and not args.asset_source.startswith("data:"):
        root = layout["work_root"] / (args.session_id + "-assets")
        root.mkdir(parents=True, exist_ok=True)
    known_missing = set()
    if cell_view is not None:
        if managed:
            aliases = {}
            timings['direct_mo2_freeze'] = True
            # Only trust the current call's resolver report, never an earlier session.
            report = layout['work_root'] / (args.session_id + '-frozen-resolve.json')
            if report.is_file():
                try:
                    resolved = read_json(report, cap=32 * 1024 * 1024)
                    if resolved.get('schema') == 'mo2-assets-resolve/v1':
                        known_missing = {p.lower() for p in resolved.get('missing', []) if isinstance(p, str)}
                except (ValueError, OSError, WorkerError, godot_session.SessionError):
                    pass  # The normal dependency lookup still works without the optimization.
            timings['known_missing'] = len(known_missing)
        else:
            asset_mirror = layout["work_root"] / (args.session_id + "-root")
            aliases = cell_asset_mirror(root, asset_mirror)
            export_root = asset_mirror
        refr_list = write_cell_refr_list(layout["work_root"] / (args.session_id + ".refr-list"),
                                         instances, aliases)
        argv[argv.index("--root") + 1] = str(export_root)
        light_list = resolve_light_list(args, pipe, cell_file, cell_id, roster_pages,
                                        args.game or infer_game(pipe), exporter)
        if light_list is not None:
            argv.extend(["--light-list", str(light_list)])
        poses = {}
        if matrix_input:
            # One input path for every game: a whole cell does not fit in a Windows command line,
            # and the matrix form keeps the radians conversion in this worker only.
            input_path = layout["work_root"] / (args.session_id + ".scene-input.txt")
            faces = {}
            if args.game == 'fallout4' and actors and b'fo4_facegen_v1' in exporter.read_bytes():
                faces = {part['model']: actor['appearance'] for actor in actors if actor.get('appearance')
                         for part in actor['parts'] if part['part'] == 'facegen'}
            write_place_matrix_file(input_path, models, instances, model_blocks, faces=faces, rigs=rigs)
            argv.extend(["--place-matrix-file", str(input_path)])
            cell_view["scene_input"] = str(input_path)
        elif args.game == "starfield":
            raise WorkerError("export_input",
                              "this exporter cannot take a Starfield cell: it needs "
                              "--place-matrix-file; use fo4-world 15a10d7 or newer")
        else:
            # `--refr-list` carries the roster's native degrees; exporters from scene-data a870a14
            # convert there. Older builds want radians, selected with BGS_SCENE_REFR_LIST_ANGLES.
            angle_mode = os.environ.get("BGS_SCENE_REFR_LIST_ANGLES", "radians")
            write_cell_refr_list(refr_list, instances, aliases, angle_mode)
            argv.extend(["--refr-list", str(refr_list)])
        if args.asset_source and args.root is None and not args.asset_source.startswith("data:"):
            roster_digest = _file_digest(refr_list)
            source_key = _cache_key("materialize", args.asset_source, roster_digest)
            materialized = cache_root / "materialized" / source_key
            if (materialized / "scene-assets.json").is_file() or any(materialized.rglob("*.nif")):
                timings["cache_hit_materialize"] = True
            else:
                materialized.mkdir(parents=True, exist_ok=True)
                previous = os.environ.get("BGS_MO2_ASSETS_CACHE")
                os.environ["BGS_MO2_ASSETS_CACHE"] = str(cache_root / "mo2-assets")
                try:
                    root = materialize_mo2_assets(args.asset_source, refr_list, materialized)
                finally:
                    if previous is None:
                        os.environ.pop("BGS_MO2_ASSETS_CACHE", None)
                    else:
                        os.environ["BGS_MO2_ASSETS_CACHE"] = previous
                (materialized / "scene-assets.json").write_text(
                    json.dumps({"schema": CACHE_SCHEMA, "source": args.asset_source,
                                "roster": roster_digest}), encoding="utf-8")
            timings["mo2_assets"] = round(time.time() - clock0, 2)
            root = materialized
            export_root = root
            argv[argv.index("--root") + 1] = str(export_root)
        if args.asset_source:
            cell_view["asset_source"] = args.asset_source
        idle_feature = {'fallout4': b'fo4_idle_v1', 'skyrim-ng': b'tes5_idle_v1',
                        'skyrim-se-classic': b'tes5_idle_v1',
                        'starfield': b'starfield_idle_v1' if rigs else None}.get(args.game)
        if idle_feature and actors and '--place-matrix-file' in argv and idle_feature in exporter.read_bytes():
            def freeze_idle(paths):
                missing = [p for p in paths if not (Path(export_root)/p).is_file()]
                if missing and freezer is not None:
                    freeze_paths(export_root, missing)
                elif missing and args.asset_source:
                    materialize_mo2_paths(args.asset_source, missing, export_root, cache_dir=cache_root / 'dependency-index')
                return Path(export_root)
            if args.game == 'starfield':
                import starfield_idle_pose
                sf_idle = starfield_idle_pose.prepare(actors, freeze_idle)
            else:
                import fo4_idle_pose
                poses = fo4_idle_pose.prepare(actors, freeze_idle, game=args.game)
            if poses or sf_idle:
                write_place_matrix_file(input_path, models, instances, model_blocks, faces=faces,
                                        poses=poses, rigs=rigs, sf_idle=sf_idle)
    for row in read:
        if row["nif"] not in model_ids:
            model_ids[row["nif"]] = _model_id(row["nif"])
            block, bounds = _resolve_root_block(diagnostic, args.game, root, row["nif"], args.root_block)
            model_blocks[row["nif"]] = block
            if bounds is not None:
                model_bounds[model_ids[row["nif"]]] = bounds  # reported only
            argv.extend(["--model", model_ids[row["nif"]], row["nif"], str(block)])
        instance_id = _resident_instance_id(row["record"]["formId"])
        argv.extend(["--place-matrix", instance_id, model_ids[row["nif"]]])
        argv.extend("%.17g" % value for value in row["placement"])
    max_part = min(4096, getattr(args, "max_instances", None) or 4096)
    interior = (cell_view is not None and roster_pages and
                roster_pages[0].get("cell", {}).get("exterior") is False)
    by_bytes = plan_interior_by_bytes(args.game, interior, scan_supported, managed)
    split_cell = interior and (len(instances) > max_part or
                              (by_bytes and len(models) > (args.max_models or 512)))
    # The old single-room defaults (512 models, 8192 draws) are smaller than
    # one spatial part of a large CELL. The native package limits still apply;
    # always honour an explicitly supplied, more restrictive caller limit.
    max_models = args.max_models if args.max_models is not None else (4096 if split_cell else 512)
    max_draws = args.max_draws if args.max_draws is not None else (65536 if split_cell else 8192)
    argv.extend(["--out", str(package_dir), "--work-root", str(layout["work_root"]),
                 "--dataset-id", args.session_id[:48], "--revision", "1",
                 "--source-manifest", str(manifest), "--json",
                 "--max-scene-models", str(max_models),
                 "--max-scene-instances", str(getattr(args, "max_instances", None) or 4096),
                 "--max-scene-draws", str(max_draws)])
    degraded = []
    combined_document = None
    if split_cell or by_bytes:
        import starfield_interior_parts as parts
        require("--place-matrix-file" in argv and b"--collect-missing" in exporter.read_bytes(), "cell_parts_exporter",
                "Interior part set needs a dependency-scan-capable matrix-file exporter")
        def ensure_part_dependencies(paths):
            if freezer is not None:
                freeze_paths(export_root, paths)
            elif args.asset_source:
                run_stage('dependencies', materialize_mo2_paths, args.asset_source, paths, export_root,
                          cache_dir=cache_root / 'dependency-index')
        def part_command(i, batch, label):
            part = package_dir / f"part-{i}"
            path = layout['work_root'] / f'{args.session_id}-{label}-{i}.txt'
            write_place_matrix_file(path, {r["logical"]:models[r["logical"]] for r in batch}, batch, model_blocks,
                                    faces=faces, poses=poses, rigs=rigs, sf_idle=sf_idle)
            command = list(argv)
            command[command.index("--out")+1] = str(part)
            command[command.index("--place-matrix-file")+1] = str(path)
            command[command.index("--max-scene-instances")+1] = str(max_part)
            if i and "--light-list" in command:
                at = command.index("--light-list"); del command[at:at+2]
            return command

        def discover(i, batch):
            command = part_command(i, batch, 'discover')
            sequence = 0
            def scan_part():
                nonlocal sequence
                sequence += 1
                report = layout['work_root'] / f'{args.session_id}-scan-{i}-{sequence}.json'
                timeout = remaining('scan') if profile else convergence_deadline - time.monotonic()
                reply = run_stage('scan', _exporter_payload, exporter, command + ['--collect-missing', str(report)],
                                  timeout=max(.001, timeout))
                return _checked_missing_report(reply, read_json(report) if report.is_file() else None)
            if freezer is not None or args.asset_source:
                result, _, frozen = materialize_until_complete(scan_part, export_root, ensure_part_dependencies,
                    attempts=convergence_rounds, deadline=convergence_deadline, known_missing=known_missing)
                cell_view.setdefault('frozen_dependencies', []).extend(sorted(frozen))
            else:
                result = scan_part()
            return result['data']

        try:
            batches = parts.discover_batches(instances, discover, export_root,
                cdb_bytes=Path(args.cdb).stat().st_size if args.cdb else 0,
                max_instances=max_part, max_models=max_models)
        except ValueError as exc:
            raise WorkerError('cell_parts_limit', str(exc)) from None
        split_cell = len(batches) > 1
        if split_cell and profile:
            profile = STARFIELD_SET_BUDGET

    if split_cell or by_bytes:
        # A single planned part can still overflow the serialized manifest.
        # Commit a set only after at least two parts were actually published.
        package_dir.mkdir()
        part_pins, part_receipts = [], []
        combined_document = {'counts': {}, 'surfaces': [], 'draws': []}
        part_raster_notes = []
        part_idle_notes = []
        aggregate = {'payload_bytes': 0, 'working_set_estimate_bytes': 0}
        def export_part(i, batch, fallback):
            command = part_command(i, batch, 'part')
            if fallback:
                command.append('--oversize-model-lod')
            timeout = remaining('export') if profile else convergence_deadline - time.monotonic()
            return run_stage('export', _exporter_payload, exporter, command, timeout=max(.001, timeout))
        def published():
            try:
                yield from parts.publish(batches, export_part, degraded=degraded)
            except ValueError as exc:
                raise WorkerError('cell_part_export', str(exc)) from None
        for i, batch, payload, fallback in published():
            part = package_dir / f'part-{i}'
            require(payload.get("ok") is True, "cell_part_export", "Interior part %d failed: %s" % (i, json.dumps(payload.get("error"))[:900]))
            doc_path = part / "scene.json"
            doc = read_json(doc_path, cap=MAX_SCENE_JSON)
            part_pins.append({'bytes': doc_path.stat().st_size, 'sha256': _file_digest(doc_path)})
            try:
                usage = parts.account(doc, part_pins[-1]['bytes'], aggregate)
            except ValueError as exc:
                raise WorkerError('aggregate_budget', str(exc)) from None
            part_receipts.append({'index': i, 'entered': len(batch), 'manifest_sha256': part_pins[-1]['sha256'],
                                  'counts': doc['counts'], **usage})
            if fallback:
                degraded.append({'logical_nif': batch[0]['logical'], 'reason': 'oversize_model_lod_fallback',
                                 'instances': len(batch)})
            # Texture and surface identifiers are only unique inside a part.
            # Classify before namespacing and retain only the actor membership keys.
            part_raster_notes.extend(dict(note, part=i) for note in _raster_degradations(doc))
            for note in _optional_texture_notes(payload):
                cell_view.setdefault('texture_degraded', []).append(dict(note, part=i))
            if actors:
                combined_document['draws'].extend({'instance_id': key} for key in sorted({
                    draw['instance_id'] for draw in doc['draws'] if draw['instance_id'].startswith('actor-')}))
                part_idle_notes.extend((payload.get('data') or {}).get('accepted_approximations', []))
            for k,v in doc["counts"].items():
                combined_document["counts"][k] = combined_document["counts"].get(k,0)+v
            if i == 0 and doc.get("cell_lighting"):
                combined_document["cell_lighting"] = doc["cell_lighting"]
            for line in _skipped_ledger(payload):
                logical, code, detail = _split_skip(line)
                degraded.append({"logical_nif":logical,"reason":code,"detail":detail[:200],"instances":sum(1 for r in batch if r["logical"]==logical)})
        split_cell = len(part_pins) > 1
        if split_cell:
            (package_dir / 'scene-set.json').write_text(json.dumps({'schema': 'bgs-scene-cell-parts/v1',
                'dataset_id': args.session_id[:48], 'revision': 1, 'game': args.game, 'parts': part_pins}) + '\n', encoding='utf-8')
            cell_view['package_parts'] = part_receipts
            cell_view['aggregate_budget'] = aggregate
        else:
            package_dir = package_dir / 'part-0'
        cell_view["degraded"] = degraded
    elif cell_view is not None:
        # The roster export reports every skipped model as `<nif>:<code>:<message>` and a missing
        # dependency appends its logical path, so freeze those paths and re-export until the
        # skipped set stops naming anything new.
        # Package cache: identical roster + asset bytes + exporter mean an identical package, so
        # a second view of the same room must not spend a minute re-exporting it.
        roster_digest = _file_digest(refr_list)
        if rigs:
            roster_digest = _cache_key('starfield-rig-v2', roster_digest, rigs, sf_idle)
        elif actors and (args.game == 'fallout4' or any('idle' in actor for actor in actors)):
            # Appearance and idle edits do not change the placement list.
            roster_digest = _cache_key('facegen-idle-v1', roster_digest,
                                       [(actor.get('appearance'),actor.get('idle')) for actor in actors],
                                       _file_digest(input_path) if '--place-matrix-file' in argv else None)
        input_key = _cache_key("package-v2", args.game, _file_digest(exporter), roster_digest,
                               _file_digest(light_list) if light_list is not None else None,
                               _tree_digest(export_root),
                               getattr(args, "max_scene_models", None),
                               getattr(args, "max_scene_instances", None),
                               getattr(args, "max_scene_draws", None))
        cached_package = cache_root / "packages" / input_key
        hit = (cached_package / "scene.json").is_file()
        texture_log = cache_root / 'packages' / (input_key + '.texture-degraded.json')
        if hit and texture_log.is_file():
            cell_view['texture_degraded'] = read_json(texture_log)
        timings["cache_hit_package"] = hit
        skipped = []
        if hit:
            package_dir = cached_package
        else:
            cached_package.parent.mkdir(parents=True, exist_ok=True)
            out_slot = argv.index("--out") + 1
            candidate_paths = (package_dir, package_dir.with_name(package_dir.name + "-retry"))
            require(not any(path.exists() for path in candidate_paths), "package_exists",
                    "use a new session id for asset convergence")
            last_package = None

            def ensure_missing(paths):
                if freezer is not None:
                    # A missing member in a fully indexed archive set is an asset gap,
                    # not permission to abort a package with otherwise usable models.
                    freeze_paths(export_root, paths)
                elif args.asset_source:
                    # Use the call-owned cache, never the resolver's game-root default.
                    run_stage('dependencies', materialize_mo2_paths, args.asset_source, paths, export_root,
                              cache_dir=cache_root / 'dependency-index')
                else:
                    raise WorkerError("export",
                                      "the cell needs %s but no --asset-archive/--asset-source was "
                                      "given" % paths[0])

            def run_export():
                nonlocal last_package
                candidate = candidate_paths[0] if last_package != candidate_paths[0] else candidate_paths[1]
                if candidate.exists():
                    shutil.rmtree(candidate)
                argv[out_slot] = str(candidate)
                timeout = remaining("export") if profile else convergence_deadline - time.monotonic()
                payload = run_stage("export", _exporter_payload, exporter, argv, timeout=max(0.001, timeout))
                if payload.get("ok") is True:
                    require((candidate / "scene.json").is_file(), "export",
                            "exporter reported success without scene.json")
                    last_package = candidate
                return payload

            if scan_supported:
                scans = 0
                # Keep a share of the pre-render budget for the one actual export.
                def run_scan():
                    nonlocal scans
                    scans += 1
                    report = layout["work_root"] / f"{args.session_id}.asset-scan-{scans}.json"
                    require(not report.exists(), "asset_scan", "missing-assets report must be fresh")
                    timeout = scan_deadline - time.monotonic()
                    if profile:
                        timeout = min(timeout, remaining("scan"))
                    reply = run_stage("scan", _exporter_payload, exporter,
                                      argv + ["--collect-missing", str(report)], timeout=max(0.001, timeout))
                    return _checked_missing_report(reply, read_json(report) if report.is_file() else None)

                try:
                    scan, _, frozen_paths = materialize_until_complete(
                        run_scan, export_root, ensure_missing, attempts=convergence_rounds,
                        deadline=scan_deadline, known_missing=known_missing)
                except WorkerError as error:
                    if error.code not in {"asset_convergence_cap", "scan_budget"}:
                        raise
                    scan = {"asset_convergence": {"degraded": "asset_convergence_cap", "assets": {"unresolved": []},
                                                        "asset_budget_reason": str(error)}}
                    frozen_paths = set()
                convergence = scan.get("asset_convergence") or {}
                # A scan cannot publish a package. Even on a scan cap try the current
                # frozen root once, letting the exporter skip its unavailable models.
                convergence_deadline = max(convergence_deadline, time.monotonic() + 1.0)
                payload = run_export()
                require(payload.get("ok") is True, "export",
                        "final export did not produce a usable package: " + json.dumps(payload.get("error"))[:800])
                skipped = _skipped_ledger(payload)
                unresolved = _missing_assets(payload, skipped) | set((convergence.get("assets") or {}).get("unresolved", []))
                if unresolved:
                    convergence["assets"] = {"unresolved": sorted(path for path in unresolved if not (Path(export_root) / path).is_file())}
            else:
                payload, skipped, frozen_paths = materialize_until_complete(
                    run_export, export_root, ensure_missing, attempts=convergence_rounds,
                    deadline=convergence_deadline, known_missing=known_missing)
                convergence = payload.get("asset_convergence") or {}
            package_dir = last_package
            texture_notes = _optional_texture_notes(payload)
            if texture_notes:
                cell_view['texture_degraded'] = texture_notes
            if not convergence:
                if texture_notes:
                    write_atomic_json(texture_log, texture_notes)
                last_package.rename(cached_package)
                package_dir = cached_package
            for candidate in candidate_paths:
                if candidate != package_dir and candidate.exists():
                    shutil.rmtree(candidate)
            for line in skipped:
                logical, code, detail = _split_skip(line)
                degraded.append({"logical_nif": logical, "reason": code, "detail": detail[:200],
                                 "instances": sum(1 for item in instances
                                                  if item["logical"] == logical)})
            cell_view["degraded"] = degraded
            cell_view["frozen_dependencies"] = sorted(frozen_paths)
    else:
        _run_exporter(exporter, argv)
    timings["export"] = round(time.time() - clock0, 2)
    if args.asset_source and args.asset_source.startswith('mo2:'):
        timings['mo2_dependencies_s'] = round(stage_times.get('dependencies', 0), 3)
        timings['native_scan_s'] = round(stage_times.get('scan', 0), 3)
        timings['native_export_s'] = round(stage_times.get('export', 0), 3)
    scene = package_dir / ("scene-set.json" if split_cell else "scene.json")
    _scene_document = combined_document if split_cell else json.loads(scene.read_text(encoding="utf-8"))
    if cell_view is not None and cell_view.get("actors"):
        import tes5_actor_preview
        tes5_actor_preview.mark_exported(cell_view["actors"], _scene_document)
        if args.game != 'starfield' and any('idle' in a for a in actors):
            import fo4_idle_pose
            if combined_document is not None:
                fo4_idle_pose.mark_partial(actors, part_idle_notes)
            else:
                notes = cached_idle_notes(cache_root, input_key, None if hit else payload,
                                          publish=package_dir == cached_package)
                fo4_idle_pose.mark_partial(actors, notes)
    timings["scene_read"] = round(time.time() - clock0, 2)
    raster_degraded = part_raster_notes if split_cell else _raster_degradations(_scene_document)
    if raster_degraded and cell_view is not None:
        cell_view["raster_degraded"] = raster_degraded
    require(scene.is_file(), "export", "exporter reported success without scene.json")
    frame = args.frame
    if args.preset:
        frame = "cell" if args.preset == "overview" else args.preset
    cell_bounds = cell_bounds_from_instances(instances) if cell_view is not None else None
    floors = floor_levels(instances) if cell_view is not None else []
    if camera is None and cell_view is not None:
        if args.game == "starfield" and frame == "interior":
            camera = starfield_cell_camera(instances, rows)
        elif split_cell and frame == "interior":
            camera = interior_entry_camera(roster_pages)
        else:
            camera = cached_camera(cache_root, package_dir.name, frame)
    if camera is None:
        timings["camera_start"] = round(time.time() - clock0, 2)
        inside = cell_view is not None and frame == "interior"
        overview = cell_view is not None and frame == "cell"
        # An interior camera only needs the room's extent, and the roster's REFR placements
        # already carry it; reading every geometry buffer for bounds cost ~100 s on a big cell.
        bounds = instance_bounds(instances) if inside else None
        if overview and cell_bounds is not None:
            camera = overview_camera(cell_bounds, floors, instances)
        elif bounds is None:
            bounds = instance_bounds(instances) if split_cell else package_world_bounds(scene)
            camera = frame_camera(bounds) if not inside else None
        if inside and camera is None:
            camera = interior_camera(bounds, instances, room_floor_z(instances))
        if camera is not None:
            remember_camera(cache_root, package_dir.name, frame, camera)
    if automatic_camera and cell_view is not None and frame == 'interior' and camera is not None:
        import interior_clearance
        started_clearance = time.monotonic()
        try:
            camera, cell_view['clearance'] = interior_clearance.choose(scene, args.game, camera, instances, rows)
        except (IndexError, KeyError, OSError, ValueError, struct.error) as error:
            # The camera is advisory. The actual package is still validated by
            # Godot before any GPU work; do not report a miss as a clear ray.
            cell_view['clearance'] = {'unavailable': str(error)[:256]}
        timings['clearance_seconds'] = round(time.monotonic() - started_clearance, 3)
    overview_near_value = 72.0 if frame == "cell" else None
    timings["camera"] = round(time.time() - clock0, 2)
    interior_frame = cell_view is not None and args.frame == "interior"
    projection = args.projection or ("perspective" if interior_frame else "orthogonal")
    default_fov = 90.0 if frame == "cell" else (70.0 if args.game == "starfield" else 75.0)
    fov = args.fov if args.fov is not None else (default_fov if projection == "perspective" else None)
    if cell_view is not None:
        scene_document = _scene_document
        scene_counts = scene_document.get("counts") or {}
        if scene_document.get("cell_lighting"):
            cell_view["cell_lighting"] = "package"
        if "lights" in scene_counts:
            cell_view["lights"] = int(scene_counts["lights"])
        cell_view["projection"] = projection
        cell_view["fov"] = fov
        if cell_bounds is not None:
            cell_view["bounds"] = cell_bounds
            cell_view["floors"] = floors
    height_source = getattr(args, "fo4_height_fog", None)
    height_fog = (fo4_height_fog(read_json(height_source, cap=1024 * 1024), _scene_document)
                  if height_source is not None else None)
    if height_fog is not None:
        require(cell_view is not None, "fo4_height_fog", "--fo4-height-fog requires --cell in view")
        cell_view["height_fog"] = height_fog
    worker_key = (_cache_key("worker-height-fog", package_dir.name, height_fog)
                  if height_fog is not None else package_dir.name)
    if starfield_lights is not None or _scene_document.get('cell_lighting'):
        worker_key = _cache_key('room-reflections-v1', worker_key,
                                os.environ.get('BGS_SCENE_LEGACY_ROOM_REFLECTIONS', ''))
    if starfield_lights is not None:
        cell_view["starfield_lighting"] = starfield_lights
        worker_key = _cache_key("worker-starfield-lights", worker_key, starfield_lights)
    if native_shadow_roles:
        worker_key = _cache_key("worker-native-shadows", worker_key, native_shadow_roles)
    start_args = argparse.Namespace(
        work_root=args.work_root, session_id=args.session_id, timeout=args.timeout, scene=scene,
        device=args.device, adapter_index=args.adapter_index, expected_device_name=args.device_name,
        godot=args.godot, product_root=args.product_root, width=args.width, height=args.height,
        msaa=args.msaa, capture_config=None, ready_timeout=args.ready_timeout,
        projection=projection, fov=fov, near=overview_near_value, height_fog=height_fog,
        starfield_lights=starfield_lights, native_shadow_roles=native_shadow_roles,
        detachable=args.keep_session or getattr(args, "reuse_worker", False),
        camera=json.dumps(camera) if camera is not None else None,
        eye=None, look_at=None, up=None, span=None)
    if split_cell:
        start_args.gpu_payload = gpu_memory.payload_bytes(_scene_document.get('counts'))
    view_hint = camera_view_hint(camera, instances, cell_bounds)
    if view_hint is not None and cell_view is not None:
        measured = (cell_view.get('clearance') or {}).get('after')
        if measured is not None:
            # Do not contradict a verified clear ray with the old, unitless
            # count of origins in front of the viewer (96 m on Starfield).
            view_hint['view_hint'] = ('camera_against_geometry' if measured['blocked_2m'] else
                                      'camera_outside_room' if not measured['visible_instances'] else None)
        cell_view["view"] = view_hint
    timings["package_ready"] = round(time.time() - clock0, 2)
    reusable = (live_worker(cache_root, worker_key, args.work_root)
                if getattr(args, "reuse_worker", False) else None)
    if reusable is not None:
        reused = reusable["session_id"]
        try:
            command_camera(argparse.Namespace(work_root=args.work_root, session_id=reused,
                                             timeout=args.timeout, camera=json.dumps(camera),
                                             eye=None, look_at=None, up=None, span=None))
            shot = command_capture(argparse.Namespace(work_root=args.work_root, session_id=reused,
                                                      timeout=args.timeout))
        except WorkerError as error:
            if error.code == gpu_memory.CODE:
                raise  # A fresh worker would add pressure, not repair readback.
            reusable = None
        if reusable is not None:
            timings["capture"] = round(time.time() - clock0, 2)
            out_dir = Path(godot_session.ordinary_path(str(args.out)))
            out_dir.mkdir(parents=True, exist_ok=True)
            source = _layout_paths(args.work_root, reused)["worker"] / shot["png"]
            target = out_dir / (args.session_id + "-view.png")
            shutil.copyfile(source, target)
            receipt = {"schema": SCHEMA_VIEW, "ok": True, "game": args.game,
                       "session_id": args.session_id, "reused_worker": reused,
                       "png": {"path": str(target), "bytes": target.stat().st_size,
                               "sha256": pin(target)["sha256"], "size": shot.get("size")},
                       "records": [], "cell": cell_view, "camera": camera,
                       "view_hint": (view_hint or {}).get("view_hint") if view_hint else None,
                       "diagnostic": shot.get("diagnostic"), **convergence,
                       "timings": dict(timings, total=round(time.time() - clock0, 2))}
            write_view_receipt(args, out_dir, receipt)
            return receipt
    if profile:
        if profile is STARFIELD_SET_BUDGET:
            part_count = len(cell_view.get('package_parts') or []) or 1
            payload_bytes = _scene_document['counts']['payload_bytes']
            allowance = set_ready_seconds(part_count, payload_bytes, time.time() - clock0, start_args.ready_timeout)
            profile = dict(profile, godot_ready=allowance)
            cell_view['ready_policy'] = {'parts': part_count, 'payload_bytes': payload_bytes,
                                         'base_s': 120, 'per_part_s': 15, 'per_GB_s': 100,
                                         'parent_s': 1250, 'budget_s': allowance}
        start_args.ready_timeout = min(start_args.ready_timeout, profile["godot_ready"])
    if args.keep_session and cell_view is not None and asset_mirror is not None:
        import cell_record_edits
        start_args.room_source = cell_record_edits.source(args,cell_view,export_root,cache_root,rows)
    started = run_stage("godot_ready", command_start, start_args)
    timings["worker_start"] = round(time.time() - clock0, 2)
    if getattr(args, "reuse_worker", False):
        remember_worker(cache_root, worker_key, started)
    shot = None
    closed = None
    try:
        if camera is not None and not profile:
            command_camera(argparse.Namespace(work_root=args.work_root, session_id=args.session_id,
                                              timeout=args.timeout, camera=json.dumps(camera),
                                              eye=None, look_at=None, up=None, span=None))
        shot = run_stage("capture", command_capture, argparse.Namespace(
            work_root=args.work_root, session_id=args.session_id,
            timeout=min(args.timeout, profile["capture"]) if profile else args.timeout))
        timings["capture"] = round(time.time() - clock0, 2)
    finally:
        if not args.keep_session and not getattr(args, "reuse_worker", False):
            close_part = profile["close"] / 2 if profile else None
            primary = sys.exc_info()[1]
            try:
                closed = run_stage("close", command_close, argparse.Namespace(
                    work_root=args.work_root, session_id=args.session_id,
                    timeout=min(args.timeout, close_part) if close_part else args.timeout,
                    exit_timeout=min(args.exit_timeout, close_part) if close_part else args.exit_timeout))
            except (WorkerError, godot_session.SessionError, OSError):
                if getattr(primary, 'code', None) != gpu_memory.CODE:
                    raise
                primary.detail['cleanupUnconfirmed'] = True
    out_dir = Path(godot_session.ordinary_path(str(args.out)))
    out_dir.mkdir(parents=True, exist_ok=True)
    if 'ready_details' in started and not (args.keep_session or getattr(args, 'reuse_worker', False)):
        # A one-shot MCP view removes the worker directory. Keep the pinned
        # roster beside the PNG rather than returning a stale temporary path.
        detail = started['ready_details']
        source_detail = layout['worker'] / 'ready-details.json'
        target_detail = out_dir / (args.session_id + '-ready-details.json')
        godot_session.guarded(source_detail, 'file')
        with source_detail.open('rb') as src, target_detail.open('xb') as dst:
            shutil.copyfileobj(src, dst)
        require(target_detail.stat().st_size == detail['bytes'] and _file_digest(target_detail) == detail['sha256'],
                'ready_details', 'published ready detail length/hash mismatch')
        started['ready_details'] = dict(detail, path=str(target_detail))
    source = layout["worker"] / shot["png"]
    target = out_dir / (args.session_id + "-view.png")
    if source.resolve() != target.resolve():
        shutil.copyfile(source, target)
    receipt = {
        "schema": SCHEMA_VIEW,
        "ok": True,
        "game": args.game,
        "session_id": args.session_id,
        "png": {"path": str(target), "bytes": target.stat().st_size, "sha256": pin(target)["sha256"],
                "size": shot.get("size")},
        "records": [{"file": row["record"]["file"], "formId": row["record"]["formId"],
                     "signature": row["signature"], "nif": row["nif"],
                     "bits": {field["path"]: field["bits"] for field in row["fields"]}} for row in read],
        "cell": cell_view,
        "package": {"path": str(scene), "sha256": pin(scene)["sha256"], "bytes": scene.stat().st_size,
                    "exporter": pin(exporter)["sha256"], "counts": _scene_document.get("counts")},
        "manifest": pin(manifest),
        "root_blocks": {nif: block for nif, block in model_blocks.items()},
        "refr_list": pin(refr_list) if refr_list is not None else None,
        "asset_mirror": str(asset_mirror) if asset_mirror is not None else None,
        "camera": camera,
        "view_hint": (view_hint or {}).get("view_hint") if view_hint else None,
        "diagnostic": shot.get("diagnostic"),
        "worker": {"start": started, "capture": shot, "close": closed},
        **convergence,
        **({"budget_seconds": profile, "stage_seconds": {k: round(v, 3) for k, v in stage_times.items()}}
           if profile else {}),
        "timings": dict(timings, total=round(time.time() - clock0, 2)),
    }
    write_view_receipt(args, out_dir, receipt)
    if not args.keep_package:
        # The cached package is shared by every later view of this room; only the session-local
        # export directory may be removed here.
        inside_cache = cache_root in Path(package_dir).parents
        if not inside_cache:
            shutil.rmtree(package_dir, ignore_errors=True)
        manifest.unlink(missing_ok=True)
        # Resident record edits reuse this session-private frozen mirror.
        # Whole-session cleanup removes it after the worker has exited.
        if asset_mirror is not None and not args.keep_session:
            shutil.rmtree(asset_mirror, ignore_errors=True)
        if args.asset_archive:
            shutil.rmtree(layout["work_root"] / (args.session_id + "-assets"), ignore_errors=True)
        if refr_list is not None:
            Path(refr_list).unlink(missing_ok=True)
    return receipt


def _png_from_uncompressed_dds(raw):
    """Re-encode an uncompressed DDS surface as PNG bytes, or return None.

    Godot's `load_dds_from_buffer` decodes the block-compressed variants only, and the TES5 LOD
    atlases are plain A8R8G8B8, so the ring loader cannot bind them as DDS. The header tells us
    the channel order; only mip 0 is needed because the renderer regenerates its own chain.
    """
    import struct
    import zlib

    if len(raw) < 128 or not raw.startswith(b"DDS "):
        return None
    height, width = struct.unpack_from("<II", raw, 12)
    mip_count = struct.unpack_from("<I", raw, 28)[0]
    fourcc = raw[84:88]
    rgb_bits = struct.unpack_from("<I", raw, 88)[0]
    if height == 0 or width == 0 or fourcc != b"\x00\x00\x00\x00" or rgb_bits != 32:
        return None
    alpha_mask = struct.unpack_from("<I", raw, 104)[0]
    payload = raw[128:]
    stride = width * 4
    if len(payload) < stride * height:
        return None
    rows = []
    for y in range(height):
        row = bytearray(payload[y * stride:(y + 1) * stride])
        for x in range(width):
            offset = x * 4
            blue, green, red, alpha = row[offset:offset + 4]
            row[offset] = red
            row[offset + 1] = green
            row[offset + 2] = blue
            row[offset + 3] = alpha if alpha_mask else 255
        rows.append(bytes([0]) + bytes(row))
    def chunk(tag, data):
        body = tag + data
        return struct.pack(">I", len(data)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)
    header = struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", header)
            + chunk(b"IDAT", zlib.compress(b"".join(rows), 6)) + chunk(b"IEND", b""))


def _terrain_cli(explicit=None):
    """Resolve the native terrain CLI the way the exporter is resolved."""

    candidates = []
    if explicit is not None:
        candidates.append(Path(godot_session.ordinary_path(explicit)))
    if os.environ.get("BGS_SCENE_TERRAIN"):
        candidates.append(Path(os.environ["BGS_SCENE_TERRAIN"]))
    exporter = os.environ.get("BGS_SCENE_EXPORTER")
    if exporter:
        candidates.append(Path(exporter).with_name("bgs-scene-terrain.exe"))
    product = os.environ.get("BGS_SCENE_PRODUCT_ROOT")
    if product:
        candidates.append(Path(product) / "bin" / "bgs-scene-terrain.exe")
    for candidate in candidates:
        if candidate.is_file():
            return candidate
    require(False, "lod_tiles", "no bgs-scene-terrain executable; pass --terrain or set BGS_SCENE_TERRAIN")


def command_lod_tiles(args, *, extract_page=None):
    """BTR -> flagged LOD ring tile envelopes (`bgs-scene-lod-tiles/v1`) plus their pages.

    One subcommand covers every game and level: TES5 levels 4/8/16/32 and the FO4 rings all read
    a frozen BTR through `inspect-land`, pin the envelope the ring loader consumes, and pin the
    diffuse page that envelope names. A tile's logical path keeps the `<level>.<x>.<y>` cell
    coordinates, which is what the loader's origin parser reads, so producing the tile here is
    what keeps a ring block from failing with `:no_origin` at render time.
    """
    level = int(args.level)
    require(level in (4, 8, 16, 32), "lod_tiles", "level must be 4, 8, 16 or 32")
    coords = []
    if args.tile:
        for row in args.tile:
            parts = str(row).split(":")
            require(len(parts) == 2, "lod_tiles", "--tile expects X:Y")
            coords.append((int(parts[0]), int(parts[1])))
    else:
        require(args.x0 is not None and args.y0 is not None, "lod_tiles",
                "give --tile X:Y (repeatable) or --x0/--y0")
        x1 = int(args.x1 if args.x1 is not None else args.x0)
        y1 = int(args.y1 if args.y1 is not None else args.y0)
        require(x1 >= args.x0 and y1 >= args.y0, "lod_tiles", "x1/y1 must not precede x0/y0")
        coords = [(gx, gy) for gx in range(int(args.x0), x1 + 1, level)
                  for gy in range(int(args.y0), y1 + 1, level)]
    for gx, gy in coords:
        require(gx % level == 0 and gy % level == 0, "lod_tiles",
            "tile coordinates must be multiples of the level")
    x1 = max(gx for gx, _ in coords)
    y1 = max(gy for _, gy in coords)
    x0 = min(gx for gx, _ in coords)
    y0 = min(gy for _, gy in coords)
    root = Path(godot_session.ordinary_path(args.root))
    require(root.is_dir(), "lod_tiles", "--root must be a frozen root directory")
    out = Path(godot_session.ordinary_path(args.out))
    require(not out.exists(), "lod_tiles", "--out must not exist; one job owns one fresh directory")
    tiles_dir = out / "tiles"
    pages_dir = out / "pages"
    tiles_dir.mkdir(parents=True)
    pages_dir.mkdir(parents=True)
    terrain = _terrain_cli(args.terrain)
    tiles = []
    textures = {}
    skipped = []
    page_index = None
    cache = getattr(args,'decoded_cache',None)
    decoder = None
    cache_hits = 0
    if cache:
        cache.mkdir(parents=True,exist_ok=True)
        # Native decoder and this file jointly define the wire/output conversion.
        decoder = hashlib.sha256(terrain.read_bytes()+Path(__file__).read_bytes()).hexdigest()[:24]
    for gx, gy in coords:
        name = "%s.%d.%d.%d" % (args.worldspace, level, gx, gy)
        logical = "meshes/terrain/%s/%s.btr" % (args.worldspace, name)
        target = tiles_dir / (name + ".json")
        entry = cache/args.game/decoder/name if cache else None
        cached_tile = entry/'tile.json' if entry else None
        cached_meta = entry/'page.json' if entry else None
        if cached_tile is not None and cached_tile.is_file() and cached_meta.is_file():
            stored = read_json(cached_meta)
            src = entry/('diffuse.'+stored['format'])
            if stored['format'] in ('dds','png') and src.is_file():
                os.link(cached_tile,target)
                tiles.append({"tile":name,"logical_path":logical,**pin(target)})
                page = stored['page']
                if page not in textures:
                    target_page = pages_dir / (Path(page).stem+'.'+stored['format'])
                    os.link(src,target_page)
                    textures[page] = {"page":page,"format":stored['format'],**pin(target_page)}
                touch_cache_entry(cached_meta)
                cache_hits += 1
                continue
        proc = subprocess.run([str(terrain), "inspect-land", "--game", args.game,
                               "--root", str(root), "--input", logical],
                              capture_output=True, timeout=1800)
        text = proc.stdout.decode("utf-8", "replace").strip()
        document = None
        try:
            document = json.loads(text) if text else None
        except ValueError:
            document = None
        if proc.returncode != 0 or not document or not document.get("ok"):
            skipped.append({"tile": name, "logical_path": logical, "reason": "inspect_failed",
                            "detail": text[-300:]})
            continue
        target.write_text(json.dumps(document, separators=(",", ":")) + "\n", encoding="utf-8")
        tiles.append({"tile": name, "logical_path": logical, **pin(target)})
        data = document.get("data") or {}
        keys = data.get("texture_keys") or []
        page = str(keys[0]) if keys and keys[0] else ""
        if not page:
            skipped.append({"tile": name, "reason": "no_page"})
            continue
        if page in textures:
            continue
        source = root / page
        page_format = "dds"
        if not source.is_file() and extract_page:
            materialized = extract_page(page)
            if materialized:
                source = Path(materialized)
        if not source.is_file() and page.lower().endswith(".dds"):
            # A page that Godot cannot decode straight from DDS (uncompressed surfaces) is
            # shipped as its PNG sibling by the terrain-pages step; accept either form.
            sibling = root / (page[:-4] + ".png")
            if sibling.is_file():
                source = sibling
                page_format = "png"
        if not source.is_file() and args.bgs_archive and args.archive:
            # The frozen root often carries the BTRs but not their atlases. Pull the page out
            # of the stock archives here so the ring is self-contained either way. The archive's
            # own spelling decides the match (`bgs-archive --filter` is case-sensitive, and FO4
            # ships `Textures/Terrain/Commonwealth/Commonwealth.<L>.<x>.<y>.DDS`), so the shared
            # freezer index resolves the lower-cased logical path for us.
            if page_index is None:
                import scene_asset_freeze
                page_index = scene_asset_freeze.ArchiveIndex(args.bgs_archive, list(args.archive))
                page_index.prefill()
            try:
                extracted = page_index.extract(out / "extracted", page)
            except RuntimeError:
                extracted = None
            if extracted is not None and Path(extracted).is_file():
                source = Path(extracted)
                page_format = "dds"
        if not source.is_file():
            skipped.append({"tile": name, "reason": "page_missing", "page": page})
            continue
        if page_format == "dds" and args.page_format == "png":
            converted = _png_from_uncompressed_dds(source.read_bytes())
            if converted is None:
                # Not an uncompressed surface: a shipped BC1/BC3 page is something Godot's own
                # `load_dds_from_buffer` reads, so ship the DDS rather than dropping the band's
                # texture (FO4 LOD atlases are compressed; TES5's are not).
                target_page = pages_dir / (Path(page).stem + Path(source).suffix)
                shutil.copyfile(source, target_page)
                page_format = "dds"
            else:
                target_page = pages_dir / (Path(page).stem + ".png")
                target_page.write_bytes(converted)
                page_format = "png"
        else:
            target_page = pages_dir / (Path(page).stem + Path(source).suffix)
            shutil.copyfile(source, target_page)
        textures[page] = {"page": page, "format": page_format, **pin(target_page)}
        if entry is not None and not cached_meta.exists():
            entry.mkdir(parents=True,exist_ok=True)
            try:
                if not cached_tile.exists(): os.link(target,cached_tile)
                saved_page = entry/('diffuse.'+page_format)
                if not saved_page.exists(): os.link(target_page,saved_page)
                write_new_json(cached_meta,dict(page=page,format=page_format))
            except OSError:
                pass  # Cross-volume is a cold path, not permission to duplicate the cache.

    require(tiles, "lod_tiles", "no tile could be produced; the frozen root has no matching BTRs",
            {"skipped": skipped[:5]})
    manifest = {
        "schema": "bgs-scene-lod-tiles/v1",
        "game": args.game,
        "worldspace": args.worldspace,
        "level": level,
        "cell_rect": [x0, x1 + level, y0, y1 + level],
        "world_rect": [x0 * 4096, (x1 + level) * 4096, y0 * 4096, (y1 + level) * 4096],
        "tiles": tiles,
        "textures": [textures[key] for key in sorted(textures)],
        "skipped": skipped,
        "cache_hits":cache_hits,
    }
    manifest_path = out / "lod-tiles.json"
    write_new_json(manifest_path, manifest)
    return {"ok": True, "schema": manifest["schema"], "game": args.game,
            "worldspace": args.worldspace, "level": level,
            "tiles": len(tiles), "textures": len(textures), "skipped": len(skipped),
            "cell_rect": manifest["cell_rect"], "world_rect": manifest["world_rect"],
            "manifest": str(manifest_path), "pin": pin(manifest_path)}


def command_terrain_pages(args, *, extract_page=None):
    """Resolve the document's LTEX ids to pinned DDS pages (the exterior job's page pin)."""
    import terrain_pages
    document = read_json(Path(godot_session.ordinary_path(args.land)))
    file_name = args.file
    if not file_name:
        for cell in document.get("cells", []):
            locator = cell.get("locator") or {}
            if locator.get("file"):
                file_name = str(locator["file"])
                break
    require(bool(file_name), "terrain_pages", "the document names no plugin and --file is unset")
    assets = Path(godot_session.ordinary_path(args.assets_out))
    assets.mkdir(parents=True, exist_ok=True)
    freezer = None
    if args.asset_archive:
        require(args.bgs_archive is not None, "terrain_pages",
                "--asset-archive needs --bgs-archive to read the archives")
        import scene_asset_freeze
        freezer = scene_asset_freeze.ArchiveIndex(args.bgs_archive, [str(path) for path in args.asset_archive])
        freezer.prefill()
    loose_root = Path(godot_session.ordinary_path(str(args.data_dir))) if args.data_dir else None

    cache = getattr(args,'archive_member_cache',None)
    metrics = dict(hits=0,extracted=0)

    def extract(logical):
        """A material/texture the layer needs: the archives first, then the game's loose files.

        FO4 ships its landscape `.bgsm` materials loose under `Data\\Materials`, and a TXST's
        diffuse is only reachable through that material (`MNAM`), so archive-only extraction
        leaves most Commonwealth layers unresolved.
        """
        if freezer is not None:
            path = logical.replace('\\','/').lower()
            if path in freezer.found:
                cached = cache/path if cache is not None else None
                target = assets/path
                if not target.is_file() and cached is not None and cached.is_file():
                    target.parent.mkdir(parents=True,exist_ok=True)
                    try:
                        touch_cache_entry(cached)
                        os.link(cached,target)
                        metrics['hits'] += 1
                    except OSError:
                        pass
                if target.is_file():
                    return str(target)
                try:
                    actual = freezer.extract(assets,path)
                    metrics['extracted'] += 1
                    if cached is not None:
                        cached.parent.mkdir(parents=True,exist_ok=True)
                        try: os.link(actual,cached)
                        except OSError: pass
                    return str(actual)
                except RuntimeError:
                    pass
        if loose_root is not None:
            source = loose_root / logical.replace("\\", "/")
            if source.is_file():
                target = assets / logical.replace("\\", "/")
                target.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(source, target)
                return str(target)
        return None

    with xedit_pipe.XeditPipe(args.xedit_pid) as pipe:
        _xedit_call(pipe, "system.ping", {}, "xEdit session")
        table = terrain_pages.resolve_pages(caller=_xedit_call, pipe=pipe, file_name=file_name,
                                            document=document, extract=extract_page or extract, assets_root=assets)
    out = Path(godot_session.ordinary_path(args.out))
    out.parent.mkdir(parents=True, exist_ok=True)
    write_new_json(out, table)
    rows = table["pages"]
    resolved = [row for row in rows.values() if row.get("status") == "resolved"]
    unresolved = {key: row.get("status") for key, row in rows.items() if row.get("status") != "resolved"}
    return {"ok": True, "status": "resolved", "file": file_name, "pages": len(rows),
            "resolved": len(resolved), "unresolved": unresolved, "out": str(out), "archive_members":metrics,
            "pin": pin(out)}


def command_status(args):
    layout = existing_session_layout(args.work_root, args.session_id)
    control = load_control(layout)
    status = make_client(control).status()
    state_path = layout["session_dir"] / "reconnect.json"
    reconnect_state = read_json(state_path) if os.path.lexists(state_path) else None
    return {
        "ok": True,
        "session_id": control["session_id"],
        "pid": control["pid"],
        "alive": pid_alive(control["pid"]),
        "file_status": status["status"],
        "roomEdits": bool(control.get('room_source')),
        "record_overlays": control.get('record_overlays',{}),
        "scene": control["scene"],
        "state_revision": int(control["state_revision"]),
        "next_sequence": int(control["next_sequence"]),
        "device": control["ready_device"],
        "ready_state_revision": int(status["ready"]["state_revision"]),
        "closed": status["closed"] is not None,
        "close_reason": (status["closed"] or {}).get("reason"),
        "last": control.get("last"),
        "last_capture": control.get("last_capture"),
        "reconnect": None if reconnect_state is None else {
            "generation": reconnect_state.get("generation"),
            "binding": reconnect_state.get("binding"),
            "last_decision": reconnect_state.get("last_decision"),
        },
    }


def command_close(args):
    layout = existing_session_layout(args.work_root, args.session_id)
    control = load_control(layout)
    closed_path = layout["worker"] / "closed.json"
    if not os.path.lexists(closed_path):
        exchange(control, layout, "session.close", {}, args.timeout)
    deadline = time.monotonic() + args.timeout
    while not os.path.lexists(closed_path):
        if time.monotonic() > deadline:
            raise WorkerError("timeout", "session.close published no closed.json", exit_code=EXIT_TIMEOUT)
        time.sleep(0.1)
    closed = read_json(closed_path)
    require(closed.get("schema") == CLOSED_SCHEMA, "closed_schema", "closed record schema mismatch")
    code = process_exit_code(control["pid"], args.exit_timeout)
    receipt = {
        "ok": code == 0,
        "session_id": control["session_id"],
        "pid": control["pid"],
        "exit_code": code,
        "closed_pin": pin(closed_path),
        "closed": {
            "reason": closed.get("reason"),
            "exit_code_intent": closed.get("exit_code_intent"),
            "captures": closed.get("captures"),
            "state_revision": closed.get("state_revision"),
            "sequence": closed.get("sequence"),
            "manual_draw_count": closed.get("manual_draw_count"),
        },
    }
    write_atomic_json(layout["close"], receipt)
    require(code is not None, "process", f"worker pid {control['pid']} still running after close", exit_code=EXIT_PROCESS)
    require(code == 0, "process", f"worker exited with {code} instead of 0", exit_code=EXIT_PROCESS)
    return receipt


def command_demo(args):
    layout = new_session_layout(args.work_root, args.session_id)
    camera_a = parse_camera(json.loads(args.camera_a))
    camera_b = parse_camera(json.loads(args.camera_b))
    args.camera = json.dumps(camera_a)
    started = command_start(args)
    shots = []
    try:
        first = exchange(load_control(layout), layout, "state.apply", {"expected_state_revision": 0, "camera": camera_b}, args.timeout)
        first_shot = verify_capture(
            exchange(load_control(layout), layout, "capture", {"expected_state_revision": int(first["state_revision"])}, args.timeout),
            layout,
            load_control(layout).get("capture_size"),
        )
        shots.append({"label": "camera-b", "apply_sequence": int(first["sequence"]), **first_shot})
        remember_shot(layout, "camera-b", {"apply_sequence": int(first["sequence"]), **first_shot})
        second = exchange(load_control(layout), layout, "state.apply",
                          {"expected_state_revision": int(first["state_revision"]), "camera": camera_a}, args.timeout)
        second_shot = verify_capture(
            exchange(load_control(layout), layout, "capture", {"expected_state_revision": int(second["state_revision"])}, args.timeout),
            layout,
            load_control(layout).get("capture_size"),
        )
        shots.append({"label": "camera-a", "apply_sequence": int(second["sequence"]), **second_shot})
        remember_shot(layout, "camera-a", {"apply_sequence": int(second["sequence"]), **second_shot})
    finally:
        closed = command_close(args)
    return {"ok": True, "session_id": args.session_id, "start": started, "shots": shots, "close": closed}


def _add_session_arguments(sub, *, start_only=False):
    sub.add_argument("--work-root", required=True, type=Path, help="existing owned work root")
    sub.add_argument("--session-id", required=True, help="new session subdirectory name")
    sub.add_argument("--timeout", type=float, default=DEFAULT_REQUEST_TIMEOUT, help="per-request response budget (s)")


def _add_launch_arguments(sub):
    sub.add_argument("--scene", required=True, type=Path, help="final scene.json package entry")
    sub.add_argument("--device", default="hardware", choices=DEVICE_KINDS,
                     help="hardware (product default) or software-regression (explicit regression)")
    sub.add_argument("--adapter-index", required=True, type=int, help="qualified GPU ordinal from a fresh adapter inventory")
    sub.add_argument("--device-name", required=True, dest="expected_device_name", help="exact qualified adapter name")
    sub.add_argument("--godot", type=Path, help="qualified Godot GUI executable (else BGS_SCENE_GODOT)")
    sub.add_argument("--product-root", type=Path, help="product tools/bgs-scene root (default: this checkout)")
    sub.add_argument("--width", type=int)
    sub.add_argument("--height", type=int)
    sub.add_argument("--msaa", type=int)
    sub.add_argument("--capture-config", type=Path, help="existing capture settings file instead of generating one")
    sub.add_argument("--ready-timeout", type=float, default=DEFAULT_READY_TIMEOUT)
    sub.add_argument("--owner-pid", type=int, help="long-lived resident owner (else BGS_SCENE_OWNER_PID)")
    sub.add_argument("--idle-timeout-seconds", type=float,
                     help="resident inactivity limit (else BGS_SCENE_IDLE_TIMEOUT_SECONDS, default 1800)")


def exterior_lighting(args, job):
    """Resolve one optional, scale-specific exterior rig. Missing means legacy."""
    supplied = job.get('lighting', {})
    require(isinstance(supplied,dict), 'exterior_lighting', 'lighting must be an object')
    preset = getattr(args,'lighting',None) or supplied.get('preset', 'quality' if supplied else 'legacy')
    require(preset in ('legacy','quality'), 'exterior_lighting', 'expected legacy or quality')
    if preset=='legacy':
        return None
    metres = (job.get('terrain') or {}).get('source')=='btd_surface'
    values = dict(preset=preset, shadows=True, shadow_size=4096, shadow_distance=160.0 if metres else 11000.,
                  shadow_bias=.045, normal_bias=1.2, ssao=True, ao_radius=.75 if metres else 52.,
                  ao_intensity=2.2, tonemap='aces', exposure=1.0)
    require(supplied.keys() <= values.keys(), 'exterior_lighting', 'unknown light setting')
    values.update(supplied, preset=preset)
    require(all(type(values[k]) is bool for k in ('ssao','shadows')) and
            type(values['shadow_size']) is int and values['shadow_size'] in (1024,2048,4096,8192) and
            values['tonemap'] in ('aces','filmic','linear'), 'exterior_lighting', 'invalid light settings')
    for key,lo,hi in [('shadow_distance',1,2000 if metres else 140000),('shadow_bias',0,2),
                      ('normal_bias',0,5),('ao_radius',.01,8 if metres else 560),
                      ('ao_intensity',0,8),('exposure',.1,4)]:
        value = values[key]
        require(type(value) in (int,float) and lo<=value<=hi, 'exterior_lighting', f'invalid {key}')
    return values


def exterior_job_argv(godot, stage, adapter_index, log_path, config_path, config_pin, lighting=None):
    """Finite exterior-view argv: normal render loop, its own entry script."""
    return [
        str(godot), "--path", str(stage), "--rendering-driver", "d3d12",
        "--rendering-method", "forward_plus" if lighting and lighting['ssao'] else "mobile",
        "--gpu-index", str(adapter_index),
        "--audio-driver", "Dummy", "--xr-mode", "off", "--accessibility", "disabled",
        "--script", "res://exterior_view.gd", "--log-file", str(log_path), "--",
        "--exterior-view", str(config_path), str(config_pin["bytes"]), config_pin["sha256"],
    ]


def exterior_package_pins(job):
    """Normalize legacy single-package and ordered multi-package configs without ambiguity."""
    require(not ("package" in job and "packages" in job), "exterior_package",
            "Use package or packages, not both")
    if "packages" in job:
        pins = job["packages"]
        require(isinstance(pins, list) and bool(pins), "exterior_package",
                "packages must be a nonempty array of package pins")
    else:
        pins = [job["package"]] if "package" in job else []
    seen = set()
    for item in pins:
        require(isinstance(item, dict) and isinstance(item.get("path"), str)
                and bool(item["path"]) and type(item.get("bytes")) is int and item["bytes"] > 0
                and isinstance(item.get("sha256"), str) and re.fullmatch(r"[0-9a-f]{64}", item["sha256"]),
                "exterior_package", "Every package needs a path, byte count, and SHA-256")
        path = os.path.normcase(os.path.normpath(item["path"]))
        require(path not in seen, "exterior_package", "Duplicate package path: " + item["path"])
        seen.add(path)
    return pins


def validate_exterior_poses(job):
    poses = job.get("poses")
    require(isinstance(poses, list) and 1 <= len(poses) <= world_contract.MAX_POSES,
            "exterior_poses", f"poses must hold 1..{world_contract.MAX_POSES} entries")
    seen = set()
    for pose in poses:
        pose_id = pose.get("id") if isinstance(pose, dict) else None
        require(isinstance(pose_id, str) and 1 <= len(pose_id) <= 64 and pose_id.isascii()
                and all(char.isalnum() or char in "_-" for char in pose_id) and pose_id not in seen, "exterior_poses", "pose identifiers must be safe and unique")
        seen.add(pose_id)
        try:
            normalized = world_contract.normalize_camera(pose.get("camera"))
        except world_contract.ContractError as error:
            raise WorkerError("exterior_poses", f"{pose_id}: {error}") from None
        require(normalized["projection"] == "perspective" or isinstance(job.get("world_overview"), dict),
                "exterior_poses", f"{pose_id}: provide fov (orthographic is for world_overview jobs)")
        limit = pose.get("object_layer_limit", 3)
        require(type(limit) is int and 1 <= limit <= 3, "exterior_poses", f"{pose_id}: object_layer_limit must be in 1..3")
        offset = pose.get("ground_offset_bu")
        if "ground_offset_bu" in pose:
            require(isinstance(offset, (int, float)) and not isinstance(offset, bool) and 5 < offset <= 5000,
                    "exterior_poses", f"{pose_id}: ground_offset_bu must be in (5, 5000]")


def exterior_exit_failure(layout, output, exit_code, out=None):
    """Godot can terminate below GDScript. Persist the last observed state in the parent."""
    path = output / 'failed.json'
    failure = {'schema': 'bgs-scene-exterior-view-result/v1', 'ok': False, 'code': 'renderer_exit'}
    if path.is_file():
        try:
            original = read_json(path, 1024 * 1024)
            if isinstance(original, dict) and original.get('ok') is False:
                failure.update(original)
        except (OSError, ValueError, godot_session.SessionError):
            failure['detail'] = 'renderer failure receipt unreadable'
    peak = None
    def last_line(file):
        nonlocal peak
        last = None
        try:
            with file.open('rb') as source:
                for line in source:
                    sample = re.fullmatch(rb'BGS_EXTERIOR_MEMORY ([0-9]{1,19})', line.strip())
                    if sample:
                        peak = max(peak or 0, int(sample[1])) or None
                    elif line.strip():
                        last = line.strip()[-600:].decode('utf-8', 'replace')
        except OSError:
            pass
        return last
    failure.update(exit_code=ctypes.c_int32(exit_code).value, last_log=last_line(layout['log']),
                   last_stderr=last_line(layout['stderr']), last_stdout=last_line(layout['stdout']),
                   vram_peak_bytes=peak, vram_source='Godot RenderingServer video memory; sampled')
    # Keep the diagnostic in the error reply even if no writable output survives.
    try:
        write_atomic_json(path, failure)
        if out is not None:
            dest = Path(godot_session.ordinary_path(str(out)))
            dest.mkdir(parents=True, exist_ok=True)
            write_new_json(dest / (layout['session_dir'].name + '-failed.json'), failure)
    except (OSError, ValueError, godot_session.SessionError) as error:
        failure['publication_error'] = str(error)[:240]
    return failure


def run_exterior_job(args, job, layout, godot, product_root, *, producer=None):
    """Stage and launch one exterior job shared by exterior-view, view and world-capture."""
    validate_exterior_poses(job)
    exterior_package_pins(job)
    # A worldspace view creates its session directory (and its chain output) before the job
    # reaches this point, so this must not insist on creating it fresh.
    layout["session_dir"].mkdir(parents=True, exist_ok=True)
    output = layout["job"] / "output"
    output.mkdir(parents=True, exist_ok=True)
    staged = dict(job)
    lighting = exterior_lighting(args,job)
    if lighting:
        staged['lighting'] = lighting
    else:
        staged.pop('lighting',None)
    staged["output"] = str(output)
    staged_pin = write_new_json(layout["staged_config"], staged)
    stage_pins = stage_project(product_root, layout["stage"], EXTERIOR_CLOSURE)
    prepare_profile(layout)
    argv = exterior_job_argv(godot, layout["stage"], args.adapter_index, layout["log"],
                             layout["staged_config"], staged_pin, lighting)
    if args.dry_run:
        return {"ok": True, "status": "validated", "dry_run": True,
                "poses": [pose["id"] for pose in job.get("poses", [])],
                "resolution": job.get("resolution"), "argv": argv, "stage_pins": stage_pins}
    release_after_load = bool(job.get("release_packages_on_load"))
    owned = []
    require(producer is not None or not job.get("package_stream"), "exterior_stream", "Package stream requires an owned producer")
    if release_after_load:
        pinned = exterior_package_pins(job)
        build = (layout["session_dir"] / "build").resolve()
        owned = [Path(pin["path"]).resolve() for pin in pinned]
        require(all(p.name == "scene.json" and p.parent.parent == build and
                    re.fullmatch(r"package-[0-9]+(?:-spill-[0-9]+)?", p.parent.name) for p in owned),
                "exterior_package_owner", "Refusing to release packages outside the owned build")
    gpu = gpu_preflight(layout, args, staged, gpu_memory.exterior_payload(staged),
                        streaming=bool(staged.get('package_stream')))
    started = time.time()
    process = spawn_worker(argv, layout["session_dir"], child_environment(layout), layout["stdout"], layout["stderr"])
    hide_process_windows(process.pid)
    released = 0
    try:
        if producer is not None:
            building, deadline, build_log = producer
            while process.poll() is None and time.monotonic() < deadline:
                code = building.poll()
                if code not in (None, 0):
                    raise WorkerError("worldspace_build", "package producer failed: " + "\n".join(_last_lines(build_log)))
                time.sleep(.05)
            exit_code = process.wait(timeout=max(0, deadline - time.monotonic()))
        elif release_after_load:
            deadline = time.monotonic() + args.job_timeout
            while (not (output / "packages-loaded").is_file() and process.poll() is None
                   and time.monotonic() < deadline):
                time.sleep(0.1)
            if (output / "packages-loaded").is_file():
                for pin in owned:
                    shutil.rmtree(pin.parent)
                    released += 1
            exit_code = process.wait(timeout=max(0, deadline - time.monotonic()))
        else:
            exit_code = process.wait(timeout=args.job_timeout)
    except subprocess.TimeoutExpired:
        process.kill()
        detail = exterior_exit_failure(layout, output, process.wait(), getattr(args, 'out', None))
        raise WorkerError("timeout", f"exterior job still running after {args.job_timeout:.0f}s; "
                                     f"detail {detail}", exit_code=EXIT_TIMEOUT)
    except BaseException:
        if process.poll() is None:
            process.kill()
            process.wait()
        raise
    elapsed = time.time() - started
    if exit_code != 0:
        detail = exterior_exit_failure(layout, output, exit_code, getattr(args, 'out', None))
        check_gpu_readback(layout, gpu, detail)
        raise WorkerError("exterior_failed", f"exterior job exited {detail['exit_code']}; detail {detail}",
                          exit_code=EXIT_PROCESS)
    receipt_path = output / "capture.json"
    require(receipt_path.is_file(), "exterior_receipt", "exterior job wrote no capture.json")
    receipt = read_json(receipt_path)
    require(receipt.get("ok") is True, "exterior_receipt", "capture.json is not ok")
    require(receipt.get("worker_pid") == process.pid, "exterior_receipt", "worker PID differs from the receipt")
    frames = receipt.get("frames", [])
    require([frame.get("id") for frame in frames] == [pose["id"] for pose in job["poses"]],
            "exterior_frame", "frames do not match the requested pose order")
    expected_size = (job["resolution"]["width"], job["resolution"]["height"])
    for frame in frames:
        path = Path(str(frame["path"]))
        require(path.resolve() == (output / (frame["id"] + ".png")).resolve() and path.is_file(),
                "exterior_frame", f"frame {frame['id']} is missing or outside job output")
        data = path.read_bytes()
        require(len(data) == int(frame["bytes"]) and hashlib.sha256(data).hexdigest() == frame["sha256"],
                "exterior_frame", f"frame {frame['id']} does not match its PNG pin")
        require(world_contract.png_size(data) == expected_size, "exterior_frame", f"frame {frame['id']} has wrong dimensions")
    return {"ok": True, "status": "captured", "session_id": args.session_id, "elapsed_s": round(elapsed, 3),
            "worker_pid": process.pid, "worker_exit_code": exit_code,
            "ready_ms": receipt.get("ready_ms"), "viewport": receipt.get("viewport"), "device": receipt.get("device"),
            "receipt": str(receipt_path), "frames": frames,
            "terrain": receipt.get("terrain"), "objects": receipt.get("objects"), "released_packages": released}

def command_exterior_view(args, job=None):
    """Run the finite exterior-view job: stage, launch, wait for exit, verify the receipt."""
    layout = new_session_layout(args.work_root, args.session_id)
    require(isinstance(args.adapter_index, int) and args.adapter_index >= 0, "adapter",
            "--adapter-index must be a non-negative integer")
    godot = Path(os.fspath(args.godot or os.environ.get("BGS_SCENE_GODOT") or ""))
    require(str(godot) not in ("", ".") and godot.is_file(), "godot",
            "--godot or BGS_SCENE_GODOT must name the qualified Godot executable")
    product_root = Path(args.product_root).resolve() if args.product_root else Path(__file__).resolve().parent.parent
    if job is None:
        job = read_json(Path(godot_session.ordinary_path(args.config)))
    require(isinstance(job, dict) and job.get("schema") == "bgs-scene-exterior-view/v1", "exterior_schema",
            "config schema must be bgs-scene-exterior-view/v1")
    require(str(job.get("device_name")) == args.device_name, "exterior_device",
            f"config device_name != --device-name {args.device_name!r}")
    def check_pin(label, pin):
        path = Path(str(pin["path"]))
        require(path.is_absolute() and path.is_file(), "exterior_pin", f"{label} pin is not an absolute file")
        data = read_bounded(path, 268435456)
        require(len(data) == int(pin["bytes"]) and hashlib.sha256(data).hexdigest() == str(pin["sha256"]),
                "exterior_pin", f"{label} pin does not match the file bytes")

    for key in ("land", "terrain_page", "terrain_pages", "water_planes", "object_lod", "grass", "tree_lod", "weather"):
        pin = job.get(key)
        if pin is not None:
            check_pin(key, pin)
    for index, package_pin in enumerate(exterior_package_pins(job)):
        check_pin(f"packages[{index}]", package_pin)
    # Far LOD ring -- one band per level, or the flat single-band shape older jobs use. Every
    # tile envelope and every page is pinned like the near block.
    for entry in exterior_ring_pins(job.get("lod_ring")):
        check_pin("lod_ring %s" % (entry.get("tile") or entry.get("page") or "?",), entry)
    # The Starfield BTD grid is a second terrain source: {source, mesh, index, heights,
    # materials[], grid}. Its pins are checked here exactly like the land document so a
    # stale terrain cannot reach the viewer.
    terrain = job.get("terrain")
    if isinstance(terrain, dict):
        for key in ("mesh", "index", "heights"):
            pin = terrain.get(key)
            if isinstance(pin, dict):
                check_pin("terrain." + key, pin)
        for index, pin in enumerate(terrain.get("materials") or []):
            if isinstance(pin, dict):
                check_pin(f"terrain.materials[{index}]", pin)
    return run_exterior_job(args, job, layout, godot, product_root)


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)

    start = commands.add_parser("start", help="stage sources and launch the worker in the background")
    _add_session_arguments(start)
    _add_launch_arguments(start)
    start.add_argument("--camera", help="initial camera as one JSON object")
    start.add_argument("--fo4-height-fog", type=Path,
                       help="matching Fallout 4 bgs-scene-lights/v1 JSON for height fog")
    start.add_argument("--projection", choices=("orthogonal", "perspective"),
                       help="preview camera projection; orthogonal is the accepted default")
    start.add_argument("--fov", type=float,
                       help="perspective vertical field of view in degrees (default 75)")
    start.add_argument("--eye", help="x,y,z (initial camera)")
    start.add_argument("--look-at", dest="look_at", help="x,y,z (initial camera)")
    start.add_argument("--up", help="x,y,z (initial camera, default 0,0,1)")
    start.add_argument("--span", help="vertical span (initial camera)")

    camera = commands.add_parser("camera", help="apply one absolute camera to the running worker")
    _add_session_arguments(camera)
    camera.add_argument("--camera", help="one JSON object with eye/look_at/up/span")
    camera.add_argument("--eye")
    camera.add_argument("--look-at", dest="look_at")
    camera.add_argument("--up")
    camera.add_argument("--span")

    capture = commands.add_parser("capture", help="capture one frame of the current worker state")
    capture.add_argument("--fast", action="store_true", help="single colour draw and lossless level-1 PNG; omit for full diagnostic audit")
    capture.add_argument("--poses", help="JSON list of up to eight absolute poses; requires --fast")
    _add_session_arguments(capture)

    records = commands.add_parser("apply-records", help="apply one batch of xEdit record updates to the running worker")
    _add_session_arguments(records)
    selection = records.add_mutually_exclusive_group(required=True)
    selection.add_argument("--batch", type=Path, help="bgs-scene-record-updates/v1 JSON file")
    selection.add_argument('--record', action='append', help='Refresh a winning interior REFR')
    records.add_argument('--xedit-pid', type=int)

    reconnect_parser = commands.add_parser(
        "reconnect", help="attach/refresh/reconnect the resident worker to the current xEdit session")
    _add_session_arguments(reconnect_parser)
    reconnect_parser.add_argument("--observation", required=True, type=Path,
                                  help="bgs-scene-xedit-session/v1 session observation JSON")
    reconnect_parser.add_argument("--dry-run", action="store_true",
                                  help="decide only; submit nothing and persist nothing")

    exterior = commands.add_parser("exterior-view",
                                   help="run the finite near-LAND plus object-package exterior capture job")
    _add_session_arguments(exterior)
    exterior.add_argument("--config", required=True, type=Path, help="bgs-scene-exterior-view/v1 job config")
    exterior.add_argument("--device-name", required=True, type=str, help="exact qualified adapter name")
    exterior.add_argument("--adapter-index", required=True, type=int,
                          help="qualified GPU ordinal from a fresh adapter inventory")
    exterior.add_argument("--godot", type=Path)
    exterior.add_argument("--product-root", type=Path)
    exterior.add_argument("--job-timeout", type=float, default=DEFAULT_JOB_TIMEOUT)
    exterior.add_argument("--dry-run", action="store_true")

    pages = commands.add_parser(
        "terrain-pages",
        help="resolve terrain.land_layers LTEX ids to pinned DDS pages (LTEX->TXST->TX00)")
    pages.add_argument("--xedit-pid", required=True, type=int, help="automation daemon process id")
    pages.add_argument("--land", required=True, type=Path, help="terrain.land_layers document")
    pages.add_argument("--out", required=True, type=Path, help="new page-table JSON path")
    pages.add_argument("--assets-out", required=True, type=Path,
                       help="directory the resolved DDS pages are materialised into")
    pages.add_argument("--file", help="plugin holding the LTEX records (default: the document's own)")
    pages.add_argument("--bgs-archive", type=Path, help="bgs-archive executable for --asset-archive")
    pages.add_argument("--data-dir", type=Path,
                       help="game Data directory: loose materials (FO4 .bgsm) the archives do not hold")
    pages.add_argument("--archive-member-cache",type=Path)
    pages.add_argument("--asset-archive", action="append", type=Path,
                       help="archive searched for the resolved DDS pages (repeatable)")

    lod_tiles = commands.add_parser(
        "lod-tiles",
        help="turn BTR tiles into flagged LOD ring tile envelopes plus their pinned pages")
    lod_tiles.add_argument("--decoded-cache",type=Path)
    lod_tiles.add_argument("--game", required=True,
                           choices=["fallout4", "skyrim-se-classic", "skyrim-ng"])
    lod_tiles.add_argument("--worldspace", required=True,
                           help="terrain directory name, e.g. tamriel or commonwealth")
    lod_tiles.add_argument("--level", required=True, type=int,
                           help="LOD level; a tile covers level x level cells")
    lod_tiles.add_argument("--x0", type=int, help="first tile column (with --y0)")
    lod_tiles.add_argument("--y0", type=int, help="first tile row (with --x0)")
    lod_tiles.add_argument("--x1", type=int, help="last tile column (default: --x0)")
    lod_tiles.add_argument("--y1", type=int, help="last tile row (default: --y0)")
    lod_tiles.add_argument("--tile", action="append", metavar="X:Y",
                           help="explicit tile instead of a range (repeatable)")
    lod_tiles.add_argument("--root", required=True, type=Path,
                           help="frozen root holding the terrain BTRs and their pages")
    lod_tiles.add_argument("--out", required=True, type=Path,
                           help="new directory for tile envelopes, pages and the manifest")
    lod_tiles.add_argument("--terrain", type=Path,
                           help="bgs-scene-terrain executable (else BGS_SCENE_TERRAIN, else next to "
                                "the exporter)")
    lod_tiles.add_argument("--bgs-archive", type=Path,
                           help="bgs-archive executable used to pull pages that are missing from --root")
    lod_tiles.add_argument("--archive", action="append", type=Path,
                           help="archive searched for a missing page (repeatable)")
    lod_tiles.add_argument("--page-format", choices=("png", "dds"), default="png",
                           help="png re-encodes an uncompressed DDS page because Godot cannot "
                                "decode one; dds copies the page unchanged (default png)")
    lod_tiles.add_argument("--json", action="store_true", help="machine-readable summary")

    world = commands.add_parser("world-capture",
                                help="capture up to 16 poses of one pinned portable world or native exterior")
    _add_session_arguments(world)
    world.add_argument("--config", required=True, type=Path, help="bgs-scene-world-capture/v1 or bgs-scene-exterior-view/v1 job config")
    world.add_argument("--device-name", required=True, help="exact qualified adapter name")
    world.add_argument("--adapter-index", required=True, type=int,
                       help="qualified GPU ordinal from a fresh adapter inventory")
    world.add_argument("--godot", type=Path, help="qualified Godot GUI executable (else BGS_SCENE_GODOT)")
    world.add_argument("--product-root", type=Path)
    world.add_argument("--job-timeout", type=float, default=DEFAULT_JOB_TIMEOUT, help="whole-job budget (s)")
    world.add_argument("--dry-run", action="store_true", help="validate config/world/stage only; launch nothing")

    stream = commands.add_parser("stream-exterior", help="capture from one resident native exterior with a moving near window")
    stream.add_argument("--object-lod", action=argparse.BooleanOptionalAction, default=None)
    stream.add_argument("--grass", action="store_true")
    _add_session_arguments(stream)
    stream.add_argument("--config", type=Path, required=True)
    stream.add_argument("--interactive", action="store_true", help="serve camera and capture on stdin until close/EOF")
    stream.add_argument("--game", choices=("fallout4", "skyrim-se-classic", "skyrim-ng", "starfield"), default="fallout4")
    stream.add_argument("--frozen-members", type=Path, help=argparse.SUPPRESS)
    stream.add_argument("--file")
    stream.add_argument("--worldspace", default="0000003C", help="WRLD FormID, optionally FILE:FORMID")
    stream.add_argument("--worldspace-name", help="BTR asset stem; defaults to the WRLD EditorID")
    stream.add_argument("--asset-source", help="Use MO2 profile assets (mo2:<instance-root>:<profile>)")
    stream.add_argument("--xedit-pid", type=int, required=True)
    stream.add_argument("--data-dir", type=Path, required=True)
    stream.add_argument("--bgs-archive", type=Path, required=True)
    stream.add_argument("--exporter", type=Path, required=True)
    stream.add_argument("--terrain", type=Path, required=True)
    stream.add_argument("--godot", type=Path, required=True)
    stream.add_argument("--product-root", type=Path, default=Path(__file__).resolve().parent.parent)
    stream.add_argument("--device-name", required=True)
    stream.add_argument("--adapter-index", type=int, required=True)
    stream.add_argument("--width", type=int, default=1280)
    stream.add_argument("--height", type=int, default=720)

    status = commands.add_parser("status", help="read session state without changing it")
    _add_session_arguments(status)

    close = commands.add_parser("close", help="orderly close and prove the process exit code")
    _add_session_arguments(close)
    close.add_argument("--exit-timeout", type=float, default=DEFAULT_EXIT_TIMEOUT)

    roster = commands.add_parser("roster", help="read-only: logical NIFs one record or cell needs")
    roster.add_argument("--game", required=True, choices=VIEW_GAMES)
    roster.add_argument("--xedit-pid", required=True, type=int, help="automation daemon process id")
    roster.add_argument("--record", action="append", metavar="FILE:FORMID")
    roster.add_argument("--winning", action="store_true", help="read placement leaves from winning overrides")
    roster.add_argument("--cell", help="CELL form id; the command reads that cell's own REFR roster")
    view = commands.add_parser("view", help="read xEdit records, export their package and render one frame")
    _add_session_arguments(view)
    view.add_argument("--game", default=None, choices=VIEW_GAMES)
    view.add_argument("--xedit-pid", required=True, type=int, help="automation daemon process id")
    view.add_argument("--record", action="append", metavar="FILE:FORMID",
                      help="REFR to include; repeat for several instances")
    view.add_argument("--cell", help="CELL form id; the command reads that cell's own REFR roster")
    view.add_argument("--worldspace", help="WRLD form id: render an inclusive cell grid of that exterior")
    view.add_argument("--grid", nargs=4, type=int, metavar=("X0", "Y0", "X1", "Y1"),
                      help="inclusive cell grid for --worldspace, e.g. 4 -12 6 -10")
    view.add_argument("--job-timeout", type=float, default=DEFAULT_JOB_TIMEOUT,
                        help="whole exterior-job budget (s) for --worldspace")
    view.add_argument("--ring", type=Path, action="append",
                      help="pinned bgs-scene-lod-tiles/v1 document for one far-LOD band, innermost "
                           "first; repeat for several levels (default: the chain builds levels 4,16)")
    view.add_argument("--ring-levels", default="4,16",
                      help="far-LOD levels the chain builds when --ring is not given (default 4,16)")
    view.add_argument("--overview", action="store_true", help="Expand the native terrain to the WRLD map bounds")
    for cmd in (exterior, stream, view):
        cmd.add_argument('--lighting', choices=('legacy','quality'),
                         help='Exterior lighting preset; default legacy, or use the job lighting object')
    view.add_argument("--object-lod", action=argparse.BooleanOptionalAction, default=None)
    view.add_argument("--grass", action="store_true")
    view.add_argument("--camera-height", type=float,
                      help="exterior overview eye height above the sampled ground (default 750)")
    view.add_argument("--camera-distance", type=float,
                      help="exterior overview aim distance (default 2600 game units)")
    view.add_argument("--camera-yaw", type=float,
                      help="exterior overview bearing in degrees; default picks the least occluded "
                           "of 0/90/180/270 by camera_view_hint")
    view.add_argument("--data-dir", type=Path,
                      help="game Data directory the exterior chain freezes assets from "
                           "(the MCP session supplies it; --asset-source data:<Data> also works)")
    view.add_argument("--frozen-members", type=Path, help=argparse.SUPPRESS)
    view.add_argument("--terrain", type=Path,
                      help="bgs-scene-terrain executable (else next to --exporter)")
    view.add_argument("--max-models", type=int,
                      help="model ceiling per package (default 512; large-room parts: 4096)")
    view.add_argument("--max-instances", type=int, default=4096,
                      help="instance ceiling handed to the exporter (default: 4096)")
    view.add_argument("--max-draws", type=int,
                      help="draw ceiling per package (default 8192; large-room parts: 65536)")
    view.add_argument("--asset-archive", action="append", type=Path,
                      help="game archive to freeze the cell's assets from; repeat for several")
    view.add_argument("--bounded-starfield-cell", action="store_true",
                      help="apply the stock Starfield MCP phase budgets")
    view.add_argument("--asset-max-rounds", type=int, default=24,
                      help="maximum interior asset export rounds (default: 24)")
    view.add_argument("--asset-time-budget", type=float, default=240.0,
                      help="interior freeze/export time budget in seconds (default: 240)")
    view.add_argument("--bgs-archive", type=Path,
                      default=os.environ.get("BGS_ARCHIVE_EXE", "").strip() or "bgs-archive",
                      help="bgs-archive executable for --asset-archive (default: BGS_ARCHIVE_EXE or PATH)")
    view.add_argument("--preset", choices=("auto", "interior", "overview"),
                      help="camera preset; overview == --frame cell (whole room, oblique top-down)")
    view.add_argument("--frame", choices=("auto", "interior", "cell"), default="interior",
                      help="auto = exterior three-quarter camera; interior = eye-height room camera "
                           "(default, used by --cell)")
    view.add_argument("--root", type=Path, help="frozen asset root the exporter reads")
    view.add_argument("--cdb", type=Path, help="explicit CDB (starfield only)")
    view.add_argument("--light-list", type=Path,
                      help="authored light/XCLL text for the exporter (else BGS_SCENE_LIGHT_LIST, "
                           "else generated from the session when that module exists)")
    view.add_argument("--fo4-height-fog", type=Path,
                      help="matching Fallout 4 bgs-scene-lights/v1 JSON for height fog")
    view.add_argument("--exporter", required=True, type=Path, help="bgs-scene-export executable")
    view.add_argument("--root-block", type=int,
                      help="explicit NIF footer root; omitted = auto (starfield discovers it with --diagnostic)")
    view.add_argument("--diagnostic", type=Path,
                      help="bgs-scene.exe used to discover starfield footer roots and model bounds")
    view.add_argument("--camera", help="one JSON object with eye/look_at/up/span")
    view.add_argument("--asset-source",
                      help="mo2:<MO2 instance root>[:<profile>] to resolve the cell's assets from")
    view.add_argument("--reuse-worker", action="store_true",
                      help="keep this package's worker alive and reuse it on the next view")
    view.add_argument("--projection", choices=("orthogonal", "perspective"),
                      help="preview camera projection; orthogonal is the accepted default")
    view.add_argument("--fov", type=float,
                      help="perspective vertical field of view in degrees (default 75)")
    view.add_argument("--eye")
    view.add_argument("--look-at", dest="look_at")
    view.add_argument("--up")
    view.add_argument("--span")
    view.add_argument("--out", required=True, type=Path, help="directory receiving the PNG and view receipt")
    view.add_argument("--device", default="hardware", choices=DEVICE_KINDS)
    view.add_argument("--adapter-index", required=True, type=int)
    view.add_argument("--device-name", required=True, dest="device_name")
    view.add_argument("--godot", type=Path)
    view.add_argument("--product-root", type=Path)
    view.add_argument("--width", type=int)
    view.add_argument("--height", type=int)
    view.add_argument("--msaa", type=int)
    view.add_argument("--ready-timeout", type=float, default=DEFAULT_READY_TIMEOUT)
    view.add_argument("--exit-timeout", type=float, default=DEFAULT_EXIT_TIMEOUT)
    view.add_argument("--keep-session", action="store_true", help="leave the worker running")
    view.add_argument("--inline-receipt", action="store_true", help="return the view receipt without writing a JSON sidecar to --out")
    view.add_argument("--keep-package", action="store_true", help="keep the exported package and manifest")

    demo = commands.add_parser("demo", help="start, capture two cameras and close in one run")
    _add_session_arguments(demo)
    _add_launch_arguments(demo)
    demo.add_argument("--camera-a", required=True, help="initial camera JSON")
    demo.add_argument("--camera-b", required=True, help="first changed camera JSON")
    demo.add_argument("--exit-timeout", type=float, default=DEFAULT_EXIT_TIMEOUT)
    return parser


def command_stream_exterior(args):
    from exterior_stream import run
    try:
        return run(args)
    except (ValueError, RuntimeError) as error:
        if getattr(error, 'code', None) == gpu_memory.CODE:
            # The stream imports this script by module name, which can give its
            # WorkerError a different identity than the CLI's __main__ class.
            raise WorkerError(error.code, str(error).removeprefix(error.code + ': '),
                              exit_code=error.exit_code, detail=error.detail) from None
        raise WorkerError("exterior_stream", str(error)) from None


HANDLERS = {
    "stream-exterior": command_stream_exterior,
    "start": command_start,
    "camera": command_camera,
    "capture": command_capture,
    "apply-records": command_apply_records,
    "reconnect": command_reconnect,
    "world-capture": command_world_capture,
    "exterior-view": command_exterior_view,
    "lod-tiles": command_lod_tiles,
    "terrain-pages": command_terrain_pages,
    "status": command_status,
    "close": command_close,
    "demo": command_demo,
    "view": command_view,
    "roster": command_roster,
}


def serve_interaction():
    """Private stdio channel, launched by the MCP, not a plugin or network listener."""
    global _interactive_stdio
    _interactive_stdio = True
    parser = build_parser()
    while raw := sys.stdin.buffer.readline(65537):
        if len(raw) > 65536 or not raw.endswith(b"\n"):
            return EXIT_USAGE  # framing lost: never continue from a partial message
        try:
            request = godot_session.strict_json(raw)
            require(isinstance(request, dict) and set(request) == {"id", "argv"} and
                    godot_session.integer(request["id"], 1), "worker_protocol", "Invalid interaction request")
            argv = request["argv"]
            require(isinstance(argv, list) and 1 <= len(argv) <= 20 and all(isinstance(x, str) for x in argv)
                    and argv[0] in {"camera", "capture"}, "worker_protocol", "Unsupported interaction operation")
            args = parser.parse_args(argv)
        except (SystemExit, WorkerError, godot_session.SessionError, ValueError):
            return EXIT_USAGE  # malformed framing is a transport failure, not a retry
        try:
            reply = {"ok": True, "data": {**HANDLERS[args.command](args), "python_client_pid": os.getpid()}}
        except WorkerError as error:
            reply = {"ok": False, "code": error.code, "message": str(error), "exitCode": error.exit_code}
            if error.detail is not None:
                reply['detail'] = error.detail
        except godot_session.SessionError as error:
            reply = {"ok": False, "code": "session", "message": f"session: {error}", "exitCode": EXIT_USAGE}
        print(json.dumps({"id": request["id"], **reply}, ensure_ascii=True, allow_nan=False), flush=True)
    return EXIT_OK


def main(argv=None):
    if (sys.argv[1:] if argv is None else argv) == ["--interactive-stdio"]:
        return serve_interaction()
    args = build_parser().parse_args(argv)
    try:
        result = HANDLERS[args.command](args)
    except WorkerError as error:
        envelope = {"ok": False, "error": str(error), "code": error.code}
        if error.detail is not None:
            envelope['detail'] = error.detail
        print(json.dumps(envelope, ensure_ascii=True), file=sys.stderr)
        return error.exit_code
    except godot_session.SessionError as error:
        print(json.dumps({"ok": False, "error": f"session: {error}", "code": "session"}, ensure_ascii=True), file=sys.stderr)
        return EXIT_USAGE
    print(json.dumps(result, ensure_ascii=True, allow_nan=False, sort_keys=True))
    return EXIT_OK


if __name__ == "__main__":
    raise SystemExit(main())
