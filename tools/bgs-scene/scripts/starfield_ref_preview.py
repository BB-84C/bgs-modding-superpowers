"""Offline Starfield capture adapter. Prints a request; never executes it.

No MCP client, subprocess, renderer invocation, asset extraction or output writer
is part of this module. Source validation completes before asset content IO.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path, PureWindowsPath
import stat
import sys

import starfield_ref_packet as packet
import starfield_ref_source as ref_source
from starfield_ref_math import bits_hex, f32, matrix_text, placement_matrix

# Preserve the legacy import/helper surface, including verify_asset's patch seam.
from starfield_ref_source import effective_budgets, normalized_model, verify_asset


def windows_command_line(argv):
    """MS CRT quoting without importing subprocess, including trailing slashes.

    CreateProcessW's 32767 UTF-16 code-unit maximum includes its terminating NUL.
    This string is audit information; callers should pass the exact argv list to
    their existing managed runner, not invoke a shell with this text.
    """
    result = []
    for arg in argv:
        packet.require(isinstance(arg, str) and "\0" not in arg, "argv", "argument must be a string without NUL")
        quote = not arg or any(c in arg for c in ' \t')
        token, slashes = ('"' if quote else ''), 0
        for c in arg:
            if c == "\\":
                slashes += 1
                continue
            if c == '"':
                token += "\\" * (2*slashes+1) + '"'
            else:
                token += "\\" * slashes + c
            slashes = 0
        token += "\\" * (slashes * (2 if quote else 1))
        token += '"' if quote else ''
        result.append(token)
    command_line = " ".join(result)
    try:
        units = len(command_line.encode("utf-16-le")) // 2 + 1
    except UnicodeError as exc:
        raise ValueError("argv: invalid Unicode") from exc
    packet.require(units <= 32767, "argv", f"Windows command line exceeds 32767 UTF16 code units including NUL ({units})")
    return command_line


# Only existing lit-scene options. The adapter owns --model/--place-matrix and
# all source/output paths; arbitrary trailing native arguments are not allowed.
INTEGER_OPTIONS = {
    "--width": (1, 4096), "--height": (1, 4096), "--environment-samples": (1, 512),
    "--max-object-surfaces": (1, 0xffffffff), "--max-object-input-bytes": (1, 2**64-1),
    "--max-object-geometry-bytes": (1, 2**64-1), "--max-scene-models": (1, 64),
    "--max-scene-instances": (1, 64), "--max-scene-draws": (1, 0xffffffff),
    "--max-scene-input-bytes": (1, 2**64-1), "--max-scene-geometry-bytes": (1, 2**64-1),
    "--max-environment-evaluations": (1, 2**64-1), "--max-upload-bytes": (1, 2**64-1),
    "--max-target-readback-bytes": (1, 2**64-1),
}
FLOAT_OPTIONS = {"--yaw-deg", "--pitch-deg", "--target-x", "--target-y", "--target-z", "--span",
                 "--direct-strength", "--environment-strength", "--environment-yaw-deg", "--exposure-ev",
                 "--normal-strength", "--roughness", "--metalness", "--occlusion"}
VECTOR_OPTIONS = {"--light-direction", "--light-radiance"}
ENUM_OPTIONS = {"--device": {"warp"}, "--view": {"final", "base-color", "world-normal", "roughness", "metalness"}}


def render_arguments(options):
    packet.require(isinstance(options, (tuple, list)), "render_options", "expected argv list")
    seen, i = {}, 0
    while i < len(options):
        flag = options[i]
        packet.require(flag in INTEGER_OPTIONS or flag in FLOAT_OPTIONS or flag in VECTOR_OPTIONS or flag in ENUM_OPTIONS,
                       "render_options", f"unknown or adapter-owned option {flag!r}")
        packet.require(flag not in seen, "render_options", f"duplicate option {flag}")
        count = 3 if flag in VECTOR_OPTIONS else 1
        values = options[i+1:i+1+count]
        packet.require(len(values) == count and all(isinstance(v, str) and v and not v.startswith("--") for v in values),
                       flag, "missing value(s)")
        if flag in INTEGER_OPTIONS:
            packet.require(values[0].isascii() and values[0].isdigit(), flag, "requires decimal integer")
            packet.integer(int(values[0]), flag, *INTEGER_OPTIONS[flag])
        elif flag in ENUM_OPTIONS:
            packet.require(values[0] in ENUM_OPTIONS[flag], flag, "unsupported value")
        else:
            numbers = []
            for value in values:
                packet.require(all(c in "0123456789.eE+-" for c in value), flag, "requires decimal float text")
                try:
                    numbers.append(f32(float(value)))
                except (ValueError, OverflowError) as exc:
                    raise ValueError(f"{flag}: invalid finite f32 {value!r}") from exc
            if flag in {"--normal-strength", "--roughness", "--metalness", "--occlusion"}:
                packet.require(0 <= numbers[0] <= 1, flag, "requires [0,1]")
            if flag in {"--direct-strength", "--environment-strength", "--light-radiance"}:
                packet.require(all(n >= 0 for n in numbers), flag, "requires nonnegative values")
            if flag == "--span":
                packet.require(numbers[0] > 0, flag, "requires positive span")
            if flag == "--light-direction":
                packet.require(any(n != 0 for n in numbers), flag, "requires nonzero direction")
        seen[flag] = values
        i += 1 + count
    targets = {"--target-x", "--target-y", "--target-z"} & set(seen)
    packet.require(not targets or len(targets) == 3, "camera", "provide all three target coordinates or none")
    return list(options)


def prepare(snapshot, bindings, renderer, out, *, budgets=None, render_options=()):
    """Legacy WARP projection over shared source validation; never executes it."""
    limits, budget_report = effective_budgets(budgets)
    cwd = Path.cwd()
    snapshot_path = packet.safe_path(snapshot, cwd, "snapshot")
    binding_path = packet.safe_path(bindings, cwd, "bindings")
    renderer_path = packet.safe_path(renderer, cwd, "renderer")
    out = packet.safe_path(out, cwd, "out")
    packet.protect_output(out, [snapshot_path, binding_path, renderer_path])
    options = render_arguments(render_options)
    data = ref_source._prepare_data(snapshot_path, binding_path, out, limits, budget_report)
    root = Path(data["resources"]["resource_root"])
    cdb_path = Path(data["resources"]["cdb"]["path"])
    if not cdb_path.is_absolute():
        cdb_path = binding_path.parent / cdb_path
    argv = [str(renderer_path), "render-lit-scene", "--game", "starfield", "--root", str(root), "--cdb", str(cdb_path)]
    for model in data["models"]:
        argv.extend(["--model", model["id"], model["logical_nif"], str(model["root_block"])])
    for instance in data["instances"]:
        argv.extend(["--place-matrix", instance["id"], instance["model_id"], *instance["matrix_text"]])
    argv.extend(["--out", str(out), *options, "--json"])
    command_line = windows_command_line(argv)
    # Preserve qualification-before-IO and CDB -> NIF -> renderer read order.
    asset_pins = ref_source._asset_pins(data, binding_path.parent, verify_asset)
    try:
        # Renderer has no descriptor in the frozen input schema; compute a pin,
        # never claim that this executable was independently qualified or run.
        with renderer_path.open("rb") as stream:
            before = os.fstat(stream.fileno())
            packet.require(stat.S_ISREG(before.st_mode), "renderer", "regular executable required")
            digest, count = hashlib.sha256(), 0
            while True:
                block = stream.read(1024*1024)
                if not block:
                    break
                count += len(block)
                packet.require(count <= before.st_size, "renderer", "renderer grew while hashing")
                digest.update(block)
            after = os.fstat(stream.fileno())
        packet.require(count == before.st_size == after.st_size and before.st_mtime_ns == after.st_mtime_ns, "renderer", "renderer changed while hashing")
        renderer_pin = dict(path=str(renderer_path), bytes=before.st_size, sha256=digest.hexdigest())
    except OSError as exc:
        raise ValueError(f"renderer: cannot hash executable: {exc}") from exc
    return dict(schema="bgs-scene-starfield-ref-prepared-v1", scope=data["scope"],
                provenance=data["provenance"], input_pins=[*data["input_pins"], renderer_pin, *asset_pins],
                membership=data["membership"], models=data["models"], instances=data["instances"],
                budgets=data["budgets"], exporter_member_budget=data["exporter_member_budget"],
                native_argv=argv, windows_command_line=command_line,
                windows_command_line_utf16_units_including_nul=len(command_line.encode("utf-16-le"))//2+1,
                expected_frame_mapping=data["expected_frame_mapping"], native_invoked=False, output_created=False)


def exporter_source(max_members=4096):
    packet.integer(max_members, "max_members", 1, 2147483647)
    template = Path(__file__).resolve().parent / "xedit" / "starfield_ref_metadata_v1.pas.in"
    try:
        source = template.read_text(encoding="utf-8")
    except OSError as exc:
        raise ValueError(f"exporter template unavailable: {template}: {exc}") from exc
    packet.require(source.count("@@MAX_MEMBERS@@") == 1, "exporter template", "requires unique @@MAX_MEMBERS@@ config marker")
    return source.replace("@@MAX_MEMBERS@@", str(max_members))


class ArgumentParser(argparse.ArgumentParser):
    def error(self, message):
        raise ValueError("arguments: " + message)

    def _parse_optional(self, arg_string):
        # argparse otherwise treats -2e-2 as an option, breaking native negative
        # scientific f32 arguments. Let the decimal numeric parser decide it.
        if arg_string.startswith("-") and not arg_string.startswith("--") and all(c in "0123456789.eE+-" for c in arg_string):
            try:
                float(arg_string)
            except ValueError:
                pass
            else:
                return None
        return super()._parse_optional(arg_string)


def main(argv=None):
    parser = ArgumentParser(description=__doc__, allow_abbrev=False)
    sub = parser.add_subparsers(dest="command", required=True)
    exporter = sub.add_parser("exporter-source", allow_abbrev=False, help="print configured Pascal; do not register or execute it")
    exporter.add_argument("--max-members", type=int, default=4096)
    command = sub.add_parser("prepare", allow_abbrev=False, help="validate offline captures and print JSON; never execute/render/write output")
    for flag in ("snapshot", "bindings", "renderer", "out"):
        command.add_argument("--" + flag, required=True)
    for key in packet.DEFAULT_BUDGETS:
        command.add_argument("--" + key.replace("_", "-"), type=int, default=None)
    for flag in sorted(set(INTEGER_OPTIONS) | FLOAT_OPTIONS | VECTOR_OPTIONS | set(ENUM_OPTIONS)):
        command.add_argument(flag, nargs=3 if flag in VECTOR_OPTIONS else None, default=None)
    try:
        raw = list(sys.argv[1:] if argv is None else argv)
        observed_flags = set()
        for token in raw:
            if token.startswith("--"):
                flag = token.split("=", 1)[0]
                packet.require(flag not in observed_flags, flag, "duplicate option")
                observed_flags.add(flag)
        args = parser.parse_args(raw)
        if args.command == "exporter-source":
            print(exporter_source(args.max_members), end="")
        else:
            budget = {k: getattr(args, k) for k in packet.DEFAULT_BUDGETS if getattr(args, k) is not None}
            options = []
            flags = set(INTEGER_OPTIONS) | FLOAT_OPTIONS | VECTOR_OPTIONS | set(ENUM_OPTIONS)
            for flag in sorted(flags):
                value = getattr(args, flag[2:].replace("-", "_"))
                if value is not None:
                    options.extend([flag, *(value if isinstance(value, list) else [value])])
            result = prepare(args.snapshot, args.bindings, args.renderer, args.out, budgets=budget, render_options=options)
            print(json.dumps(result, ensure_ascii=True, allow_nan=False, indent=2))
        return 0
    except (ValueError, OSError) as exc:
        print(json.dumps(dict(ok=False, error=dict(code="invalid_source_or_request", message=str(exc))), ensure_ascii=True), file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
