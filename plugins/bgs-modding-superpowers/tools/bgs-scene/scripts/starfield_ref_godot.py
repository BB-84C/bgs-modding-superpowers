"""Read-only Starfield source -> CPU export -> Godot caller bindings.

No process, MCP, submission, waiting, or output creation. Submit PreparedRequest
with the existing godot_session.SessionClient.submit(raw, sequence=...). Read
its result once and pass result['response'] to the appropriate binder.

Caller declarations are NOT authentication. An explicit admission_head only
compares snapshot descriptors; it cannot establish live xEdit freshness or
atomicity. A single caller must serialize head/prepare/submit, invalidate old
prepared requests when its head advances, and retain the returned new binding.
Neither hidden later responses nor deliberate rollback of caller state can be
detected here. The worker remains the full package/matrix-product validator.
"""
from copy import deepcopy
from dataclasses import dataclass, replace
import hashlib
import json
import os
from pathlib import Path
from typing import Any

import godot_session as session
import starfield_ref_packet as packet
from starfield_ref_math import f32

JSON = dict[str, Any]
MAX_JSON = 16 * 1024 * 1024
LIMITS = {
    "--max-scene-models": 64, "--max-scene-instances": 64, "--max-scene-draws": 4096,
    "--max-object-surfaces": 4096,
    **{key: session.MAX_U for key in ("--max-source-file-bytes", "--max-scene-input-bytes", "--max-scene-geometry-bytes",
       "--max-object-input-bytes", "--max-object-geometry-bytes", "--max-textures", "--max-decoded-texture-bytes",
       "--max-decode-scratch-bytes", "--max-manifest-bytes", "--max-output-bytes", "--max-working-set-estimate-bytes",
       "--working-set-headroom-bytes")},
}
TRUST = ("Matches explicit caller admission head only; not live freshness, source/process authentication, "
         "atomic acquisition, or protection against bypassing this adapter. PNG/raw bytes require independent readback.")


@dataclass(frozen=True)
class ExportPlan:
    """In-memory CPU intent. argv is never executed by this module."""
    source: JSON
    argv: list[str]
    producer: JSON
    exporter_pin: JSON
    source_manifest_pin: JSON
    out: str
    dataset_id: str
    revision: int


@dataclass(frozen=True)
class SceneBinding:
    """Caller-owned fixed scene plus last bound adoption/sequence watermark."""
    source_fixed: JSON
    scene: JSON
    scene_pin: JSON
    sources: list[JSON]
    provider: JSON
    producer: JSON
    session_id: str
    worker_pid: int
    resource_identity: JSON
    adopted_state: JSON
    members: JSON
    next_sequence: int
    state_revision: int
    max_request_bytes: int
    provenance: JSON


@dataclass(frozen=True)
class PreparedRequest:
    """Original wire bytes, their parsed request, and separate caller evidence."""
    raw: bytes
    request: JSON
    provenance: JSON
    binding: SceneBinding
    expected_state: JSON


def _check(condition, message):
    packet.require(condition, "ref_godot", message)


def _json(value):
    try:
        raw = json.dumps(value, ensure_ascii=True, allow_nan=False, sort_keys=True, separators=(",", ":")).encode("utf-8")
        _check(len(raw) <= MAX_JSON, "JSON exceeds caller evidence bound")
        session.strict_json(raw)
        return raw
    except (TypeError, OverflowError, RecursionError) as exc:
        raise ValueError("ref_godot: invalid bounded JSON") from exc


def _same(left, right):
    return _json(left) == _json(right)


def _pin(value):
    path = packet.descriptor(value, Path.cwd(), "descriptor")
    return dict(path=str(path), bytes=value["bytes"], sha256=value["sha256"].lower())


def _role(source, name):
    values = [p for p in source["input_pins"] if p.get("role") == name]
    _check(len(values) == 1, "missing/duplicate source pin role " + name)
    return _pin({k: values[0][k] for k in ("path", "bytes", "sha256")})


def _source(source):
    """Re-use A's complete admission, never invent a second raw/identity parser."""
    _check(isinstance(source, dict) and source.get("schema") == "bgs-scene-starfield-ref-data-v1", "expected complete Task A source")
    _json(source)
    snapshot, bindings = _role(source, "snapshot"), _role(source, "bindings")
    # This nonexistent leaf is only the existing pure API's output guard input;
    # no directory is created. Collision fails closed rather than deleting it.
    out = Path(snapshot["path"]).parent / ".ref-godot-admission-output"
    import starfield_ref_source as source_api
    budgets = {k: v["value"] for k, v in source["budgets"].items() if v["source"] == "caller"}
    actual = source_api.prepare(snapshot["path"], bindings["path"], out, budgets=budgets)
    _check(_same(actual, source), "source differs from freshly qualified snapshot/bindings; re-run source.prepare")
    return actual


def _fixed(source):
    # Transform payloads and their capture hashes may change. All metadata,
    # selection, base/resource qualification and daemon epoch must not change.
    return deepcopy(dict(provenance=source["provenance"], metadata=source["metadata"], selected=source["selected"],
                         membership=source["membership"], models=source["models"], resources=source["resources"],
                         budgets=source["budgets"], exporter_member_budget=source["exporter_member_budget"],
                         bindings=_role(source, "bindings"), cdb=_role(source, "cdb"),
                         assets=[_role(source, m["id"]) for m in source["models"]],
                         instances=[{k: v for k, v in i.items() if k not in ("raw_fields", "matrix", "matrix_text", "matrix_bits")}
                                    for i in source["instances"]]))


def export_arguments(options):
    """Only existing CPU exporter budget flags; source/output/groups are owned."""
    _check(isinstance(options, (list, tuple)) and len(options) % 2 == 0, "CPU options require flag/value pairs")
    seen = set()
    for flag, value in zip(options[::2], options[1::2]):
        _check(isinstance(flag, str) and flag in LIMITS and flag not in seen, "unknown/duplicate CPU budget option")
        _check(isinstance(value, str) and value.isascii() and value.isdigit(), "CPU budget requires decimal integer text")
        packet.integer(int(value), flag, 1, LIMITS[flag])
        seen.add(flag)
    return list(options)


def _hash_file(path, maximum=session.MAX_U):
    """Bounded streaming identity; never load executable/asset contents as code."""
    path = session.guarded(path, "file")
    size = path.stat().st_size
    _check(size <= maximum, "file exceeds byte budget")
    # Reuse A's streaming descriptor verification after computing an untrusted
    # producer pin is not possible without an expected digest; stream once here.
    with path.open("rb") as stream:
        before = os.fstat(stream.fileno())
        digest, count = hashlib.sha256(), 0
        while True:
            block = stream.read(min(1024 * 1024, maximum - count + 1))
            if not block:
                break
            count += len(block)
            _check(count <= maximum and count <= size, "file changed/exceeds byte budget")
            digest.update(block)
        after = os.fstat(stream.fileno())
    _check(count == size == before.st_size == after.st_size and before.st_mtime_ns == after.st_mtime_ns, "file changed during read")
    return dict(path=str(path), bytes=count, sha256=digest.hexdigest())


def _verify_file(pin):
    from starfield_ref_source import verify_asset
    expected = _pin(pin)
    return verify_asset(expected, Path(expected["path"]), "source closure")


def prepare_export(source: JSON, exporter, out, work_root, dataset_id: str, revision: int, source_manifest,
                   *, protected_roots=(), export_options=()) -> ExportPlan:
    """Validate CPU intent; return argv/pins without executing or writing."""
    options = export_arguments(export_options)
    _check(session.identifier(dataset_id), "invalid dataset ID")
    packet.integer(revision, "revision", 1, session.MAX_U)
    root = session.guarded(work_root, "directory")
    output = packet.safe_path(out, Path.cwd(), "out")
    _check(root != Path(root.anchor) and output != root and output.is_relative_to(root), "output must be beneath owned work root")
    exe = packet.safe_path(exporter, Path.cwd(), "exporter")
    manifest = packet.safe_path(source_manifest, Path.cwd(), "source_manifest")
    protected = [packet.safe_path(p, Path.cwd(), "protected_root") for p in protected_roots]
    protected.append(Path(__file__).resolve().parent.parent)
    local = os.environ.get("LOCALAPPDATA")
    if local:
        protected.append(Path(local) / "Temp")
    for key in ("OneDrive", "OneDriveConsumer", "OneDriveCommercial"):
        if os.environ.get(key): protected.append(Path(os.environ[key]))
    for key in ("TEMP", "TMP"):
        if os.environ.get(key):
            _check(not root.is_relative_to(Path(os.environ[key])), "process temp is not an owned work root")
    packet.protect_output(output, [exe, manifest, *protected])
    source = _source(source)
    inputs = [_role(source, "snapshot"), _role(source, "bindings"), _role(source, "cdb"),
              *[_role(source, m["id"]) for m in source["models"]]]
    resource_root = packet.safe_path(source["resources"]["resource_root"], Path(_role(source, "bindings")["path"]).parent, "resource_root")
    packet.protect_output(output, [resource_root, *[Path(p["path"]) for p in inputs]])
    for path in [resource_root, exe, manifest, *protected, *[Path(p["path"]) for p in inputs]]:
        _check(not root.is_relative_to(path), "owned work root is inside a protected input")
    argv = [str(exe), "export-scene-package", "--game", "starfield", "--root", str(resource_root), "--cdb", _role(source, "cdb")["path"]]
    for model in source["models"]:
        packet.integer(model["root_block"], "root_block", 0, 0xfffffffe)
        argv.extend(["--model", model["id"], model["logical_nif"], str(model["root_block"])])
    for instance in source["instances"]:
        argv.extend(["--place-matrix", instance["id"], instance["model_id"], *instance["matrix_text"]])
    argv.extend(["--out", str(output), "--work-root", str(root), "--dataset-id", dataset_id,
                 "--revision", str(revision), "--source-manifest", str(manifest)])
    for path in protected_roots:
        argv.extend(["--protected-root", str(packet.safe_path(path, Path.cwd(), "protected_root"))])
    argv.extend([*options, "--json"])
    # Quoting only; this existing helper does not inspect/run a WARP renderer.
    from starfield_ref_preview import windows_command_line
    windows_command_line(argv)
    exe_pin = _hash_file(exe)
    manifest_limit = int(options[options.index("--max-manifest-bytes") + 1]) if "--max-manifest-bytes" in options else MAX_JSON
    manifest_pin = _hash_file(manifest, manifest_limit)
    return ExportPlan(deepcopy(source), argv, dict(executable_sha256=exe_pin["sha256"], source_manifest_sha256=manifest_pin["sha256"]),
                      exe_pin, manifest_pin, str(output), dataset_id, revision)


def _table(rows, key):
    _check(isinstance(rows, list), "expected table " + key)
    table = {}
    for row in rows:
        _check(isinstance(row, dict) and session.identifier(row.get(key)), "invalid table ID " + key)
        _check(row[key] not in table, "duplicate table ID " + key)
        table[row[key]] = row
    return table


def _placements(source):
    return {i["id"]: deepcopy(i["matrix"]) for i in source["instances"]}


def _matrix(value):
    _check(isinstance(value, list) and len(value) == 16 and all(type(n) in (int, float) for n in value), "expected 16 numeric matrix values")
    return [f32(n) for n in value]


def _state(value, expected):
    packet.shape(value, ("camera", "placements"), "adopted_state")
    _check(_same(value["camera"], expected["camera"]), "camera changed on placement-only route")
    _check(isinstance(value["placements"], dict) and set(value["placements"]) == set(expected["placements"]), "adopted instance set differs")
    for key in expected["placements"]:
        # Numeric f32 comparison deliberately does not promise negative-zero bits.
        _check(_matrix(value["placements"][key]) == _matrix(expected["placements"][key]), "actual adopted placement differs")


def _resources(members):
    keys = ("viewport_instance_id", "viewport_rid", "world_rid", "surface_resources", "texture_resources",
            "scene_pin", "dataset_id", "revision")
    _check(isinstance(members, dict) and set(keys) | {"nodes", "camera_observed"} <= set(members), "missing actual members")
    result = {k: deepcopy(members[k]) for k in keys}
    _check(session.integer(members["viewport_instance_id"], 1), "missing actual viewport identity")
    for key in ("viewport_rid", "world_rid"):
        packet.text(members[key], key)
    _check(isinstance(members["nodes"], dict) and members["nodes"], "missing actual draw nodes")
    result["nodes"] = {}
    for key, node in members["nodes"].items():
        fields = ("node", "instance_id", "surface_id", "model_id")
        _check(isinstance(node, dict) and set(fields) | {"applied_source_world", "applied_godot_matrix"} <= set(node), "incomplete actual node")
        for field in fields: packet.text(node[field], field)
        _matrix(node["applied_source_world"])
        _check(isinstance(node["applied_godot_matrix"], dict) and node["applied_godot_matrix"], "missing Godot node readback")
        result["nodes"][key] = {k: node[k] for k in fields}
    for resource in members["surface_resources"].values():
        packet.shape(resource, ("mesh_rid", "material_rid"), "surface resource")
        for value in resource.values(): packet.text(value, "RID")
    for value in members["texture_resources"].values(): packet.text(value, "texture RID")
    return result


def _closure(sources, provider):
    _table(sources, "source_id")
    root = packet.safe_path(provider["root"], Path.cwd(), "provider.root")
    for row in sources:
        packet.shape(row, ("source_id", "origin", "logical_path", "physical_path", "bytes", "sha256"), "package source")
        _check(row["origin"] in ("frozen-root", "explicit-cdb"), "unknown source provider")
        path = packet.safe_path(row["physical_path"], Path.cwd(), "source path")
        if row["origin"] == "frozen-root":
            _check(path.is_relative_to(root), "source outside frozen root")
            _check(path.relative_to(root).as_posix().casefold() == row["logical_path"].replace("\\", "/").casefold(), "source logical/physical path mismatch")
        _verify_file(dict(path=str(path), bytes=row["bytes"], sha256=row["sha256"]))


def _source_rows_for_comparison(rows):
    """Project only schema-qualified sources.bytes across Godot's JSON float read.

    Native source counts are integers; Godot reserializes parsed counts as N.0.
    Normalize a fresh comparison copy, never the original ready or its evidence
    hash. Every other field and row order retain exact comparison semantics.
    """
    _table(rows, "source_id")
    projected = []
    for row in rows:
        packet.shape(row, ("source_id", "origin", "logical_path", "physical_path", "bytes", "sha256"), "package source")
        _check(row["origin"] in ("frozen-root", "explicit-cdb"), "unknown source provider")
        for field in ("logical_path", "physical_path"):
            packet.text(row[field], "source " + field)
        _check(session.digest(row["sha256"]), "invalid source SHA-256")
        # session.integer excludes bool, nonfinite/fractional values, and values
        # outside the package's JSON-exact uint domain [0, 2**53 - 1].
        _check(session.integer(row["bytes"]), "invalid source byte count")
        projected.append(dict(row, bytes=int(row["bytes"])))
    return projected


def bind_scene(source: JSON, scene: JSON, export_receipt: JSON, ready: JSON, *, export_plan: ExportPlan) -> SceneBinding:
    """Read pinned scene JSON; join source/CPU receipt/actual ready by IDs.

scene is a path/bytes/sha256 descriptor. receipt and ready are full parsed
original records (not SessionClient status wrappers). export_plan is required
because the native receipt itself does not contain producer EXE/manifest pins.
"""
    source = _source(source)
    _check(isinstance(export_plan, ExportPlan) and _same(source, export_plan.source), "export intent source differs")
    for pin in (export_plan.exporter_pin, export_plan.source_manifest_pin): _verify_file(pin)
    scene_pin = _pin(scene)
    _check(Path(scene_pin["path"]) == Path(export_plan.out) / "scene.json", "scene is not requested export output")
    raw = packet.read_bytes(Path(scene_pin["path"]), MAX_JSON, "scene")
    packet.verify_pin(scene_pin, Path(scene_pin["path"]), raw, "scene")
    document = session.strict_json(raw)
    _check(isinstance(document, dict) and session.integer(document.get("revision"), 1), "invalid package revision")
    for key, value in dict(schema="bgs-scene-cpu-package/v1", artifact_kind="native_export", game="starfield",
                           coordinate_contract="row-major-column-vector-root-once-source-v1",
                           dataset_id=export_plan.dataset_id, revision=export_plan.revision, producer=export_plan.producer).items():
        _check(document.get(key) == value, "scene " + key + " differs from export contract")
    _check(export_receipt.get("ok") is True and export_receipt.get("command") == "export-scene-package" and export_receipt.get("error") is None, "export receipt is not successful CPU publication")
    data = export_receipt["data"]
    _check(_pin(data["scene"]) == scene_pin and data["dataset_id"] == document["dataset_id"] and data["revision"] == document["revision"], "export receipt identity differs")
    _check(data["counts"] == document["counts"] and data["budgets"] == document["budgets"], "export receipt package summary differs")
    provider = document["provider"]
    packet.shape(provider, ("scope", "root"), "provider")
    root = packet.safe_path(source["resources"]["resource_root"], Path(_role(source, "bindings")["path"]).parent, "resource root")
    _check(provider["scope"] == "frozen-root" and packet.safe_path(provider["root"], Path.cwd(), "provider") == root, "provider/root differs")
    sources = _table(document["sources"], "source_id")
    assets = _table(document["assets"], "asset_id")
    models = _table(document["models"], "model_id")
    instances = _table(document["instances"], "instance_id")
    draws = _table(document["draws"], "draw_id")
    _check(set(models) == {m["id"] for m in source["models"]} and set(instances) == set(_placements(source)), "scene model/instance selection differs")
    _check({m["asset_id"] for m in models.values()} == set(assets), "unused/missing model assets")
    for model in source["models"]:
        asset = assets[models[model["id"]]["asset_id"]]
        _check(asset["root_block"] == model["root_block"], "NIF root block differs")
        for key, pin, origin in (("nif_source_id", _role(source, model["id"]), "frozen-root"), ("cdb_source_id", _role(source, "cdb"), "explicit-cdb")):
            row = sources[asset[key]]
            _check(_pin(dict(path=row["physical_path"], bytes=row["bytes"], sha256=row["sha256"])) == pin and row["origin"] == origin, "asset source differs from qualified NIF/CDB")
        _check(sources[asset["nif_source_id"]]["logical_path"] == model["logical_nif"], "NIF logical identity differs")
    for item in source["instances"]:
        row = instances[item["id"]]
        _check(row["model_id"] == item["model_id"] and _matrix(row["placement_source"]) == _matrix(item["matrix"]), "initial scene placement/model differs")
    identity = dict(dataset_id=document["dataset_id"], revision=document["revision"], entry_sha256=scene_pin["sha256"])
    _check(ready.get("schema") == session.READY_SCHEMA and session.identifier(ready.get("session_id")) and session.integer(ready.get("worker_pid"), 1), "invalid ready identity")
    _check(ready.get("scene") == identity and _pin(ready["scene_pin"]) == scene_pin and ready.get("dataset_id") == identity["dataset_id"] and ready.get("package_revision") == identity["revision"], "ready scene mismatch")
    _check(session.integer(ready.get("state_revision")) and session.integer(ready.get("next_sequence"), 1) and
           ready["state_revision"] == 0 and ready["next_sequence"] == 1, "ready is not initial adoption")
    _check(_same(_source_rows_for_comparison(ready["sources"]), _source_rows_for_comparison(document["sources"])),
           "ready sources differs from package")
    for key in ("producer", "provider"):
        _check(_same(ready[key], document[key]), "ready " + key + " differs from package")
    _check(isinstance(ready.get("consumer_pins"), dict) and ready["consumer_pins"] and ready["consumer_pins"] == ready.get("dependency_pins"), "missing/different consumer dependency closure")
    for pin in ready["consumer_pins"].values():
        packet.shape(pin, ("bytes", "sha256"), "consumer pin")
        _check(session.integer(pin["bytes"], 1) and session.digest(pin["sha256"]), "invalid consumer pin")
    expected = dict(camera=ready["initial_state"]["camera"], placements=_placements(source))
    _state(ready["initial_state"], expected)
    resources = _resources(ready["members"])
    _check(_pin(resources["scene_pin"]) == scene_pin and resources["dataset_id"] == identity["dataset_id"] and resources["revision"] == identity["revision"], "member scene identity differs")
    _check(set(resources["nodes"]) == set(draws), "actual draw membership differs")
    _check(set(resources["surface_resources"]) == {s["surface_id"] for s in document["surfaces"]} and set(resources["texture_resources"]) == {t["texture_id"] for t in document["textures"]}, "actual resource roster differs")
    for key, draw in draws.items():
        for field in ("instance_id", "model_id", "surface_id"):
            _check(resources["nodes"][key][field] == draw[field], "actual draw ID join differs")
        _check(draw["instance_id"] in instances and draw["model_id"] == instances[draw["instance_id"]]["model_id"], "draw/instance/model join differs")
        asset = assets[models[draw["model_id"]]["asset_id"]]
        _check(draw["surface_id"] in asset["surface_ids"], "draw surface is not owned by its model asset")
    _check({d["instance_id"] for d in draws.values()} == set(instances), "selected instance missing from actual draws")
    cap = ready["control_limits"]["max_request_bytes"]
    _check(session.integer(cap, 1, 1048576), "invalid request byte bound")
    _closure(document["sources"], provider)
    return SceneBinding(_fixed(source), identity, scene_pin, deepcopy(document["sources"]), deepcopy(provider), deepcopy(document["producer"]),
                        ready["session_id"], int(ready["worker_pid"]), resources, deepcopy(expected), deepcopy(ready["members"]), 1, 0, int(cap),
                        dict(scene_binding=dict(initial_source_pins=deepcopy(source["input_pins"]), export_scene_pin=scene_pin,
                             export_receipt_sha256=hashlib.sha256(_json(export_receipt)).hexdigest(),
                             exporter_pin=deepcopy(export_plan.exporter_pin), source_manifest_pin=deepcopy(export_plan.source_manifest_pin),
                             ready_sha256=hashlib.sha256(_json(ready)).hexdigest(), consumer_pins=deepcopy(ready["consumer_pins"]), trust=TRUST))
                        )


def _response(response, binding):
    _json(response)
    _check(response.get("schema") == session.RESULT_SCHEMA and response.get("session_id") == binding.session_id and response.get("scene") == binding.scene, "actual response session/scene differs; ready is not current response")
    _check(response.get("ok") is True and response.get("status") in ("completed", "applied") and response.get("error") == {}, "response is not successful actual state")
    _check(session.digest(response.get("request_sha256")) and session.identifier(response.get("request_id")), "response lacks request identity/hash")
    sequence, revision = response.get("sequence"), response.get("state_revision")
    _check(session.integer(sequence, 1, 100000) and session.integer(revision) and session.integer(response.get("next_sequence"), 2, 100001), "invalid response counters")
    _check(response["next_sequence"] == sequence + 1 and response["next_sequence"] >= binding.next_sequence and revision >= binding.state_revision, "stale response/sequence/revision")
    result = response.get("result")
    _check(isinstance(result, dict) and "adopted_state" in result and "members" in result, "missing actual adoption readback")
    _check(_same(_resources(result["members"]), binding.resource_identity), "actual resources/members drifted")
    _check(_same(result["members"]["camera_observed"], binding.members["camera_observed"]), "actual camera drifted")
    return result


def _request(binding, current_response, request_id, op, payload, expected, provenance):
    _check(session.identifier(request_id), "invalid request ID")
    request = dict(schema="bgs-scene-godot-control/v1", session_id=binding.session_id, scene=deepcopy(binding.scene),
                   sequence=int(current_response["next_sequence"]), request_id=request_id, op=op, payload=payload)
    _check(request["sequence"] <= 100000, "session sequence exhausted")
    raw = _json(request)
    _check(len(raw) <= binding.max_request_bytes, "request exceeds actual worker byte bound")
    provenance = deepcopy(provenance)
    provenance.update(request_sha256=hashlib.sha256(raw).hexdigest(), session_id=binding.session_id, scene=deepcopy(binding.scene),
                      sequence=request["sequence"], expected_state_revision=payload["expected_state_revision"],
                      current_response_sha256=hashlib.sha256(_json(current_response)).hexdigest(), trust=TRUST)
    return PreparedRequest(raw, request, provenance, binding, deepcopy(expected))


def prepare_apply(source: JSON, admission_head: JSON, binding: SceneBinding, current_response: JSON, request_id: str) -> PreparedRequest:
    """All selected absolute placements; caller head required; no camera update."""
    _check(_pin(admission_head) == _role(source, "snapshot"), "snapshot does not match explicit admission head")
    source = _source(source)
    _check(_same(_fixed(source), binding.source_fixed), "fixed source epoch/metadata/selection/binding qualification changed")
    actual = _response(current_response, binding)
    _state(actual["adopted_state"], binding.adopted_state)
    _check(current_response["state_revision"] == binding.state_revision, "unbound revision change; bind actual apply first")
    _check(_same(actual["members"], binding.members), "same-revision current members differ from bound adoption")
    _closure(binding.sources, binding.provider)
    expected = dict(camera=deepcopy(binding.adopted_state["camera"]), placements=_placements(source))
    return _request(binding, current_response, request_id, "state.apply",
                    dict(expected_state_revision=int(current_response["state_revision"]), placements=expected["placements"]), expected,
                    dict(source_pins=source["input_pins"], admission_head=_pin(admission_head), scene_binding=binding.provenance["scene_binding"],
                         sources=binding.sources, provider=binding.provider, producer=binding.producer))


def _bound_result(prepared, response, op, status, delta):
    _check(isinstance(prepared, PreparedRequest) and prepared.request["op"] == op, "wrong prepared operation")
    _check(_same(session.strict_json(prepared.raw), prepared.request), "prepared object differs from exact wire bytes")
    result = _response(response, prepared.binding)
    request = prepared.request
    _check(response["request_sha256"] == hashlib.sha256(prepared.raw).hexdigest() == prepared.provenance["request_sha256"] and
           response["sequence"] == request["sequence"] and response["request_id"] == request["request_id"], "response does not bind exact request bytes/ID/sequence")
    _check(response["status"] == status and response["state_revision"] == request["payload"]["expected_state_revision"] + delta, "actual status/revision is not expected adoption")
    _state(result["adopted_state"], prepared.expected_state)
    return result


def _advanced(prepared, response, result):
    provenance = deepcopy(prepared.provenance)
    # scene_binding is an immutable baseline capsule, not a recursive history.
    provenance["actual_response_sha256"] = hashlib.sha256(_json(response)).hexdigest()
    return replace(prepared.binding, adopted_state=deepcopy(result["adopted_state"]), members=deepcopy(result["members"]),
                   state_revision=int(response["state_revision"]), next_sequence=int(response["next_sequence"]), provenance=provenance)


def bind_apply(prepared: PreparedRequest, response: JSON) -> SceneBinding:
    """Require applied + actual adopted values, not ACK or an existing image."""
    result = _bound_result(prepared, response, "state.apply", "applied", 1)
    for key, before in prepared.binding.members["nodes"].items():
        instance = before["instance_id"]
        if _matrix(prepared.binding.adopted_state["placements"][instance]) == _matrix(prepared.expected_state["placements"][instance]):
            _check(_same(before, result["members"]["nodes"][key]), "unchanged placement node readback drifted")
    return _advanced(prepared, response, result)


def prepare_capture(binding: SceneBinding, current_response: JSON, request_id: str) -> PreparedRequest:
    """Capture only an actually bound adopted revision; no implicit state apply."""
    result = _response(current_response, binding)
    _check(current_response["state_revision"] == binding.state_revision, "capture revision was not bound as adopted")
    _state(result["adopted_state"], binding.adopted_state)
    _check(_same(result["members"], binding.members), "capture current member readback differs from bound adoption")
    _closure(binding.sources, binding.provider)
    return _request(binding, current_response, request_id, "capture", dict(expected_state_revision=int(current_response["state_revision"])),
                    binding.adopted_state, dict(scene_binding=binding.provenance["scene_binding"],
                        adoption_response_sha256=binding.provenance.get("actual_response_sha256"),
                        source_pins=binding.provenance.get("source_pins", binding.provenance["scene_binding"]["initial_source_pins"]),
                        admission_head=binding.provenance.get("admission_head"),
                        sources=binding.sources, provider=binding.provider, producer=binding.producer))


def bind_capture(prepared: PreparedRequest, response: JSON) -> JSON:
    """Return frame descriptors + advanced binding, NOT a pixel-integrity verdict."""
    result = _bound_result(prepared, response, "capture", "completed", 0)
    capture = result.get("capture")
    _check(isinstance(capture, dict), "missing actual capture")
    for key in ("sequence", "request_id", "state_revision", "scene"):
        _check(capture.get(key) == response[key], "capture " + key + " differs from response")
    _check(session.integer(capture.get("capture_sequence"), 1), "missing capture ordinal")
    for members in (capture.get("members_before"), capture.get("members_after"), result["members"]):
        _check(_same(members, prepared.binding.members), "capture members differ from actual bound adoption")
    for key in ("raw", "png"):
        desc = capture.get(key)
        packet.shape(desc, ("path", "bytes", "sha256"), "capture descriptor")
        _check(session.integer(desc["bytes"], 1) and session.digest(desc["sha256"]), "invalid image descriptor")
        expected_path = "captures/%08d/colour.%s" % (capture["capture_sequence"], "rgba8" if key == "raw" else "png")
        _check(desc["path"] == expected_path, "capture descriptor not the worker-owned ordinal leaf")
    size = capture.get("size")
    _check(isinstance(size, list) and len(size) == 2 and all(session.integer(n, 1) for n in size), "invalid capture dimensions")
    _check(capture.get("png_decoded_size") == size and capture["raw"]["bytes"] == size[0]*size[1]*4 and capture.get("png_decoded_raw_sha256") == capture["raw"]["sha256"], "capture raw/PNG readback facts disagree")
    binding = _advanced(prepared, response, result)
    return dict(binding=binding, frame=deepcopy(capture), provenance=dict(request=prepared.provenance,
                actual_response_sha256=binding.provenance["actual_response_sha256"], actual_state_revision=binding.state_revision,
                adopted_state=deepcopy(binding.adopted_state), members=deepcopy(binding.members), sources=deepcopy(binding.sources),
                trust=TRUST, pixel_bytes_verified=False))
