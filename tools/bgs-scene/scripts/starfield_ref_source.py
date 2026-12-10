"""Offline Starfield REFR source preparation, independent of any renderer.

prepare(snapshot, bindings, out, *, budgets=None) returns qualified data in
memory. It neither executes commands nor creates output. Metadata is the full
before/after-equal packet, selected contains the original explicit locators,
and resources contains the absolute resource_root and original CDB descriptor.
Relative asset descriptors remain relative to input_pins' bindings path.
"""
import hashlib
import json
import os
from pathlib import Path, PureWindowsPath
import stat

import starfield_ref_packet as packet
from starfield_ref_math import bits_hex, matrix_text, placement_matrix


def normalized_model(raw, context):
    packet.text(raw, context)
    win = PureWindowsPath(raw)
    packet.require(not win.drive and not win.root and not raw.startswith(("/", "\\")), context, "absolute MODL/model path forbidden")
    parts = raw.replace("\\", "/").split("/")
    packet.require(all(part and part not in (".", "..") for part in parts), context, "model traversal/empty component forbidden")
    for part in parts:
        packet.require(not any(c in part for c in '<>:"|?*') and not part.endswith((" ", ".")), context, "unsafe model path component")
        stem = part.split(".", 1)[0].rstrip(" ").upper()
        packet.require(stem not in {"CON", "PRN", "AUX", "NUL", "CONIN$", "CONOUT$"}
                       and stem not in {f"{p}{n}" for p in ("COM", "LPT") for n in (*range(1, 10), "¹", "²", "³")},
                       context, "reserved model device name")
    parts = [p.lower() for p in parts]
    if parts[0] != "meshes":
        parts.insert(0, "meshes")
    packet.require(parts[-1].endswith(".nif"), context, "model must name a NIF")
    return "/".join(parts)


def verify_asset(desc, path, context):
    """Hash a regular asset as a stream; no container/NIF interpretation."""
    try:
        with path.open("rb") as stream:
            before = os.fstat(stream.fileno())
            packet.require(stat.S_ISREG(before.st_mode) and before.st_size == desc["bytes"], context, "asset bytes mismatch/not regular file")
            digest, count = hashlib.sha256(), 0
            while True:
                block = stream.read(1024*1024)
                if not block:
                    break
                count += len(block)
                packet.require(count <= desc["bytes"], context, "asset changed while hashing")
                digest.update(block)
            after = os.fstat(stream.fileno())
        packet.require(count == desc["bytes"] and before.st_size == after.st_size and before.st_mtime_ns == after.st_mtime_ns,
                       context, "asset changed while hashing")
        packet.require(digest.hexdigest() == desc["sha256"].lower(), context, "asset sha256 mismatch")
        return dict(path=str(path), bytes=count, sha256=digest.hexdigest())
    except OSError as exc:
        raise ValueError(f"{context}: asset unavailable {path}: {exc}") from exc


def effective_budgets(overrides):
    overrides = {} if overrides is None else overrides
    packet.require(isinstance(overrides, dict) and set(overrides) <= set(packet.DEFAULT_BUDGETS), "budgets", "unknown instance budget")
    values = {**packet.DEFAULT_BUDGETS, **overrides}
    for key, value in values.items():
        packet.integer(value, key, 1)
    return values, {key: dict(value=value, source="caller" if key in overrides else "default") for key, value in values.items()}


def _prepare_data(snapshot_path, binding_path, out, limits, budget_report):
    """Private shared validation stage. Paths/budgets have been checked by caller.

    No asset content is read here. The legacy adapter must qualify its complete
    command line before calling _asset_pins, preserving its original IO order.
    """
    snapshot_raw = packet.read_bytes(snapshot_path, limits["max_snapshot_bytes"], "snapshot")
    source = packet.parse_json(snapshot_raw, str(snapshot_path))
    packet.shape(source, ("schema", "session", "metadata_before", "metadata_after", "fields", "selected"), "snapshot")
    packet.require(source["schema"] == "bgs-scene-starfield-ref-snapshot-v1", "snapshot.schema", "unknown schema")
    binding_raw = packet.read_bytes(binding_path, limits["max_snapshot_bytes"], "bindings")
    resources = packet.parse_json(binding_raw, str(binding_path))
    packet.shape(resources, ("schema", "resource_root", "cdb", "models"), "bindings")
    packet.require(resources["schema"] == "bgs-scene-starfield-ref-bindings-v1", "bindings.schema", "unknown schema")
    root = packet.safe_path(resources["resource_root"], binding_path.parent, "resource_root")
    cdb_path = packet.descriptor(resources["cdb"], binding_path.parent, "cdb")
    packet.protect_output(out, [root, cdb_path])
    packet.require(isinstance(source["selected"], list) and 1 <= len(source["selected"]) <= min(64, limits["max_selected"]),
                   "selected", "explicit selection requires 1..64 entries within instance budget")
    selected_keys = [packet.locator(s, f"selected[{i}]") for i, s in enumerate(source["selected"])]
    packet.require(len(set(selected_keys)) == len(selected_keys), "selected", "duplicate selection")
    packet.require(isinstance(source["fields"], list) and len(source["fields"]) == len(selected_keys)*7, "fields", "exactly seven fields per selected winner required")
    packet.require(len(source["fields"]) + 6 <= limits["max_captures"], "captures", "capture count budget exceeded")
    captures = packet.CaptureReader(snapshot_path.parent, limits, out)
    session = packet.shape(source["session"], ("before", "after"), "session")
    endpoints = []
    for endpoint in ("before", "after"):
        pair = packet.shape(session[endpoint], ("status", "session"), "session." + endpoint)
        status_args, status, _ = captures.read(pair["status"], "xedit_status", None, f"session.{endpoint}.status")
        session_args, session_data, _ = captures.read(pair["session"], "xedit_session", None, f"session.{endpoint}.session")
        packet.shape(status, ("status", "readySince"), "session." + endpoint + ".status.data",
                     ("pid", "daemonPid", "lastFlush", "previousSessionFlush"))
        packet.shape(session_data, ("gameMode", "contractVersion", "loadOrderSize", "consentEnabled", "mcpModeActive", "dirty"),
                     "session." + endpoint + ".session.data")
        packet.integer(session_data["loadOrderSize"], "session.loadOrderSize")
        packet.text(session_data["contractVersion"], "session.contractVersion")
        # Frozen to the actual inspected daemon contract providing these payload
        # and script-result shapes. A future version needs explicit qualification.
        packet.require(session_data["contractVersion"] == "0.26", "session.contractVersion", "unqualified daemon contractVersion")
        for field in ("consentEnabled", "mcpModeActive", "dirty"):
            packet.require(type(session_data[field]) is bool, "session." + field, "requires boolean")
        packet.require(status_args == {} and session_args == {}, "session", "status/session args must be empty")
        packet.require(status.get("status") == "ready", "session", f"{endpoint} daemon is not ready")
        pid = status.get("pid", status.get("daemonPid"))
        packet.integer(pid, "session.pid", 1)
        if "pid" in status and "daemonPid" in status:
            packet.require(type(status["daemonPid"]) is int and status["daemonPid"] == pid, "session", "conflicting daemon PID fields")
        ready_since = status.get("readySince")
        packet.integer(ready_since, "session.readySince", 1)
        packet.require(session_data.get("gameMode") == "Starfield", "session.gameMode", "requires Starfield")
        endpoints.append(dict(pid=pid, readySince=ready_since, gameMode=session_data["gameMode"]))
    packet.require(endpoints[0] == endpoints[1], "session", "daemon PID/readySince/gameMode changed between captures")
    metadata = []
    for endpoint in ("before", "after"):
        context = "metadata_" + endpoint
        args, data, _ = captures.read(source[context], "xedit_call", "scripts.run", context)
        metadata.append(packet.metadata_packet(data, args, context, limits))
    packet.require(metadata[0] == metadata[1], "metadata", "before/after packet changed")
    members = metadata[0]["rows"]
    by_member = {packet.observed_identity(r["member"], "member"): r for r in members if r["member"]["status"] == "resolved"}
    selected_rows, wanted_winners = [], set()
    for i, key in enumerate(selected_keys):
        packet.require(key in by_member, f"selected[{i}]", "not a physical member of captured CELL")
        row = by_member[key]
        winner, base, raw_model = packet.selected_row(row, metadata[0], f"selected[{i}]")
        packet.require(winner not in wanted_winners, "selected", "multiple members map to one winner")
        wanted_winners.add(winner)
        selected_rows.append((row, winner, base, raw_model, normalized_model(raw_model, f"selected[{i}].MODL")))
    raw_fields = {}
    for i, desc in enumerate(source["fields"]):
        context = f"fields[{i}]"
        args, data, capture = captures.read(desc, "xedit_call", "elements.get", context)
        winner, path, value = packet.raw_field(data, args, context)
        packet.require(winner in wanted_winners, context, "field locator is not a selected winning REFR")
        key = winner, path
        packet.require(key not in raw_fields, context, "duplicate selected field locator/path")
        raw_fields[key] = dict(value=value, request=capture["request"], locator=data["locator"],
                               valueDetails=data["valueDetails"], capture_pin=captures.pins[-1])
    packet.require(isinstance(resources["models"], list) and 1 <= len(resources["models"]) <= 64, "bindings.models", "requires 1..64 model bindings")
    model_bindings = {}
    for i, model in enumerate(resources["models"]):
        ctx = f"bindings.models[{i}]"
        packet.shape(model, ("base", "logical_nif", "root_block", "nif", "provider_claim"), ctx)
        base = packet.locator(model["base"], ctx + ".base")
        packet.require(base not in model_bindings, ctx, "duplicate base binding")
        packet.require(model["provider_claim"] == "explicit-frozen-provider-not-runtime-winner", ctx, "unknown provider claim")
        packet.integer(model["root_block"], ctx + ".root_block", 0, 0xffffffff)
        logical = normalized_model(model["logical_nif"], ctx + ".logical_nif")
        nif = packet.descriptor(model["nif"], binding_path.parent, ctx + ".nif")
        packet.protect_output(out, [nif])
        try:
            relative = nif.relative_to(root).as_posix().lower()
        except ValueError as exc:
            raise ValueError(f"{ctx}: physical NIF is outside resource_root") from exc
        packet.require(relative == logical, ctx, "physical NIF path / normalized logical NIF mismatch")
        model_bindings[base] = model, logical, nif
    needed = {base for _, _, base, _, _ in selected_rows}
    packet.require(set(model_bindings) == needed, "bindings.models", "exactly one binding for each selected native base; no unused bindings")
    models, instances = [], []
    ids = {}
    # Keep the original tuple JSON (including default separators), casefolded
    # file and full runtime FormID. fileFormId is metadata, not this ID's input.
    for base in sorted(needed):
        model, logical, nif = model_bindings[base]
        model_id = "model-" + hashlib.sha256(json.dumps(base, ensure_ascii=True).encode("utf-8")).hexdigest()
        ids[base] = model_id
        models.append(dict(id=model_id, base=model["base"], logical_nif=logical, root_block=model["root_block"],
                           root_authority="explicit-caller-qualification-not-CELL", provider_claim=model["provider_claim"], nif=model["nif"]))
    for row, winner, base, raw_model, logical in selected_rows:
        packet.require(model_bindings[base][1] == logical, "bindings.models", "normalized raw MODL does not match binding")
        fields = []
        for path in packet.FIELD_PATHS:
            packet.require((winner, path) in raw_fields, f"{winner}:{path}", "missing field payload")
            fields.append(raw_fields[winner, path])
        values = [field["value"] for field in fields]
        matrix = placement_matrix(values[:3], values[3:6], values[6])
        strings = matrix_text(matrix)
        instance_id = "ref-" + hashlib.sha256(json.dumps(winner, ensure_ascii=True).encode("utf-8")).hexdigest()
        instances.append(dict(id=instance_id, model_id=ids[base], member=row["member"], winner=row["winner"],
                              raw_modl=raw_model, normalized_modl=logical, raw_fields=dict(zip(packet.FIELD_PATHS, fields)),
                              matrix=matrix, matrix_text=strings, matrix_bits=[bits_hex(v) for v in matrix],
                              matrix_layout="row-major-f32", translation_units="raw-position-1:1",
                              expression="placement * serialized-NIF-source-world (root consumed once by native loader)"))
    return dict(schema="bgs-scene-starfield-ref-data-v1", scope="REFR-native-node-affine-preview",
                provenance=dict(atomic=False, readOnlyGuaranteed=False, session=endpoints[0],
                    authority="status/session-bracketed current-element-payload stitch",
                    limitations=["Not per-call process authentication or an atomic snapshot; caller-supplied captures are not authenticated.",
                        "NAME LinksTo/BaseRecord agreement is the exporter observation, not an independently remapped file-local FormID.",
                        "No game-world, complete-CELL, visibility, resource-runtime-winner or engine instruction-bit-exact claim.",
                        "No missing XSCL default; no selected XLMS; unsupported unselected members are retained.",
                        "Native loader must qualify each explicit root; no NIF transform interpretation is performed here."]),
                input_pins=[dict(role="snapshot", **packet.pin(snapshot_path, snapshot_raw)),
                            dict(role="bindings", **packet.pin(binding_path, binding_raw)), *captures.pins],
                membership=dict(cell=metadata[0]["cell"], cellWinner=metadata[0]["cellWinner"], total=len(members),
                    selected_count=len(selected_keys), unselected_count=len(members)-len(selected_keys),
                    rows=[dict(source_index=index, selected=packet.observed_identity(r["member"], "member") in selected_keys,
                               metadata=r) for index, r in enumerate(members)]), models=models, instances=instances,
                budgets=budget_report, exporter_member_budget=metadata[0]["memberBudget"],
                expected_frame_mapping=[dict(instance_id=i["id"], model_id=i["model_id"], winner=i["winner"],
                                              matrix_bits=i["matrix_bits"]) for i in instances],
                native_invoked=False, output_created=False,
                metadata=metadata[0], selected=source["selected"],
                resources=dict(resource_root=str(root), cdb=resources["cdb"]))


def _asset_pins(data, binding_parent, verify):
    """Private final IO stage, also used by the legacy verifier hook."""
    root = Path(data["resources"]["resource_root"])
    packet.require(root.is_dir(), "resource_root", "resource root must be an existing directory")
    cdb = data["resources"]["cdb"]
    cdb_path = Path(cdb["path"])
    if not cdb_path.is_absolute():
        cdb_path = binding_parent / cdb_path
    pins = [dict(role="cdb", **verify(cdb, cdb_path, "cdb"))]
    for model in data["models"]:
        nif = Path(model["nif"]["path"])
        if not nif.is_absolute():
            nif = binding_parent / nif
        pins.append(dict(role=model["id"], **verify(model["nif"], nif, "nif")))
    return pins


def prepare(snapshot, bindings, out, *, budgets=None):
    """Validate all source data and paths before hashing CDB/NIF; write nothing."""
    limits, budget_report = effective_budgets(budgets)
    cwd = Path.cwd()
    snapshot_path = packet.safe_path(snapshot, cwd, "snapshot")
    binding_path = packet.safe_path(bindings, cwd, "bindings")
    out = packet.safe_path(out, cwd, "out")
    packet.protect_output(out, [snapshot_path, binding_path])
    data = _prepare_data(snapshot_path, binding_path, out, limits, budget_report)
    data["input_pins"].extend(_asset_pins(data, binding_path.parent, verify_asset))
    return data
