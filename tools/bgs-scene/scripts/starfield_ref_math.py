"""The single REFR payload-to-placement conversion; no NIF or process IO."""
import math
import struct


def f32(value):
    try:
        result = struct.unpack("<f", struct.pack("<f", value))[0]
    except (OverflowError, struct.error) as exc:
        raise ValueError("matrix: value does not fit finite f32") from exc
    if not math.isfinite(result):
        raise ValueError("matrix: nonfinite f32")
    return result


def bits_hex(value):
    return struct.pack(">f", value).hex().upper()


def matrix_text(matrix):
    result = [format(value, ".9g") for value in matrix]
    for value, text in zip(matrix, result):
        if bits_hex(value) != bits_hex(float(text)):
            raise ValueError("matrix: nine-digit text did not round-trip")
    return result


def decode_f32(details, context):
    """Validate the entire native current-element-payload f32 observation."""
    def fail(message):
        raise ValueError(f"{context}: {message}")

    keys = {"schemaVersion", "authority", "originalFileBytesClaim", "valueType", "payloadByteCount",
            "payloadHex", "bitsHex", "classification", "signBit", "roundTripText"}
    if not isinstance(details, dict) or set(details) != keys:
        fail("valueDetails requires the exact f32 schema fields")
    for key, expected in (("schemaVersion", 1), ("payloadByteCount", 4)):
        if type(details[key]) is not int or details[key] != expected:
            fail(f"{key} must be integer {expected}, not bool")
    if (details["authority"] != "current-element-payload" or details["originalFileBytesClaim"] is not False
            or details["valueType"] != "f32"):
        fail("requires current-element-payload f32, not getter/display/original-file claims")
    raw, bits = details["payloadHex"], details["bitsHex"]
    for key, text in (("payloadHex", raw), ("bitsHex", bits)):
        if not isinstance(text, str) or len(text) != 8 or any(c not in "0123456789abcdefABCDEF" for c in text):
            fail(f"{key} must contain exactly four hex bytes")
    raw = bytes.fromhex(raw)
    word = int.from_bytes(raw, "little")
    if word != int(bits, 16):
        fail("payloadHex little-endian / bitsHex mismatch")
    exponent, fraction = (word >> 23) & 255, word & 0x7fffff
    if exponent == 255:
        fail("NaN/Inf payload is not finite")
    classification = "zero" if exponent == 0 and fraction == 0 else "subnormal" if exponent == 0 else "normal"
    if details["classification"] != classification:
        fail("classification does not match payload bits")
    if type(details["signBit"]) is not int or details["signBit"] != word >> 31:
        fail("signBit does not match payload bits (bool is not an integer)")
    text = details["roundTripText"]
    if not isinstance(text, str) or not text or text.strip() != text:
        fail("roundTripText must be a numeric string")
    # Restrict to the decimal spelling accepted by the native CLI, not Python's
    # extra whitespace/underscore/NaN spellings. This is numeric syntax, not a
    # parser for structured metadata.
    if any(c not in "0123456789.eE+-" for c in text):
        fail("roundTripText is not decimal numeric text")
    try:
        number = float(text)
        if not math.isfinite(number) or struct.pack("<f", number) != raw:
            fail("roundTripText does not round-trip to payload bits")
    except (ValueError, OverflowError, struct.error) as exc:
        fail(f"invalid roundTripText: {exc}")
    return struct.unpack("<f", raw)[0]


def package_placement_matrix(translation, rotation_radians, scale):
    """Package-contract row-major placement: Rz*Ry*Rx with column vectors, no transpose.

    placement_matrix above is the validated REFR-ingress (engine) reading, which stores the
    inverse rotation. Scene packages store the directive matrix (
ow-major-column-vector-
    root-once-source-v1) that the exporter emits from the same REFR DATA angles with plain
    Rz(theta); record batches must reproduce that matrix exactly or a restored edit would render
    differently from the baseline. Values are rounded to f32 like the manifest.
    """
    if len(translation) != 3 or len(rotation_radians) != 3:
        raise ValueError("matrix: requires three raw positions and three raw radian angles")
    if any(type(v) not in (int, float) or not math.isfinite(v) for v in [*translation, *rotation_radians, scale]):
        raise ValueError("matrix: finite numeric inputs required")
    if scale <= 0:
        raise ValueError("XSCL: explicit finite positive scale required")
    x, y, z = rotation_radians
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    rx = [[1.0, 0.0, 0.0], [0.0, cx, -sx], [0.0, sx, cx]]
    ry = [[cy, 0.0, sy], [0.0, 1.0, 0.0], [-sy, 0.0, cy]]
    rz = [[cz, -sz, 0.0], [sz, cz, 0.0], [0.0, 0.0, 1.0]]

    def multiply(a, b):
        return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]

    rotation = multiply(multiply(rz, ry), rx)
    result = []
    for i in range(3):
        result.extend(f32(scale * rotation[i][j]) for j in range(3))
        result.append(f32(translation[i]))
    result.extend([0.0, 0.0, 0.0, 1.0])
    determinant = (result[0]*(result[5]*result[10]-result[6]*result[9])
                   - result[1]*(result[4]*result[10]-result[6]*result[8])
                   + result[2]*(result[4]*result[9]-result[5]*result[8]))
    if not math.isfinite(determinant) or determinant <= 0:
        raise ValueError("matrix: final f32 affine requires a positive finite determinant")
    return result


def placement_matrix(translation, rotation_radians, scale, native_dialect=False):
    """binary64 Rz*Ry*Rx, transpose only the 3x3, scale, then round to f32.

    Starfield serializes the rotation as the engine inverse, so its 3x3 is
    transposed into row-major storage. The native dialects (Skyrim classic / NG,
    Fallout 4) store the rotation directly: the same matrix that record places
    with, and the one the package exporter writes.
    Translation is raw f32 with no unit conversion. Serialized NIF root remains
    the native loader's responsibility. This is not engine instruction parity.
    """
    if len(translation) != 3 or len(rotation_radians) != 3:
        raise ValueError("matrix: requires three raw positions and three raw radian angles")
    if any(type(v) not in (int, float) or not math.isfinite(v) for v in [*translation, *rotation_radians, scale]):
        raise ValueError("matrix: finite numeric inputs required")
    if scale <= 0:
        raise ValueError("XSCL: explicit finite positive scale required")
    x, y, z = rotation_radians
    cx, sx, cy, sy, cz, sz = math.cos(x), math.sin(x), math.cos(y), math.sin(y), math.cos(z), math.sin(z)
    rx = [[1.0, 0.0, 0.0], [0.0, cx, -sx], [0.0, sx, cx]]
    ry = [[cy, 0.0, sy], [0.0, 1.0, 0.0], [-sy, 0.0, cy]]
    rz = [[cz, -sz, 0.0], [sz, cz, 0.0], [0.0, 0.0, 1.0]]

    def multiply(a, b):
        return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(3)] for i in range(3)]

    rotation = multiply(multiply(rz, ry), rx)
    result = []
    for i in range(3):
        if native_dialect:
            result.extend(f32(scale * rotation[i][j]) for j in range(3))
        else:
            result.extend(f32(scale * rotation[j][i]) for j in range(3))
        result.append(f32(translation[i]))
    result.extend([0.0, 0.0, 0.0, 1.0])
    determinant = (result[0]*(result[5]*result[10]-result[6]*result[9])
                   - result[1]*(result[4]*result[10]-result[6]*result[8])
                   + result[2]*(result[4]*result[9]-result[5]*result[8]))
    if not math.isfinite(determinant) or determinant <= 0:
        raise ValueError("matrix: final f32 affine requires a positive finite determinant")
    return result
