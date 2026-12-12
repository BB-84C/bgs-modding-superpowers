"""Read a ModOrganizer.ini to locate a portable MO2 instance's parts.

Qt writes several values as `@ByteArray(...)` (a serialized QByteArray), so the
raw value has to be unwrapped before it can be used as a path. Values observed on
a portable 2.4.2 / 2.5.x instance:

    [General]
    gameName=Skyrim Special Edition
    gamePath=@ByteArray(<APPLICATIONS_ROOT>\\\\...\\\\Stock Game\\\\Skyrim Special Edition)
    selected_profile=@ByteArray(BGS Classic 342 Isolation)
"""

from __future__ import annotations

import configparser
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class MO2Instance:
    root: Path
    game_name: str | None
    game_path: Path | None
    selected_profile: str | None
    mods_root: Path

    def profile_dir(self, profile: str | None = None) -> Path:
        name = profile or self.selected_profile
        if not name:
            raise ValueError(
                f"no profile given and {self.root / 'ModOrganizer.ini'} has no selected_profile"
            )
        return self.root / "profiles" / name


def read_instance(root: Path) -> MO2Instance:
    root = Path(root)
    ini_path = root / "ModOrganizer.ini"
    if not ini_path.exists():
        raise FileNotFoundError(f"not a portable MO2 instance (no ModOrganizer.ini): {root}")
    parser = configparser.RawConfigParser(strict=False, interpolation=None)
    parser.optionxform = str.lower  # type: ignore[method-assign]
    parser.read_string(_decode_text(ini_path.read_text(encoding="utf-8-sig", errors="replace")))

    general = parser["General"] if parser.has_section("General") else {}
    game_name = _clean(general.get("gamename"))
    game_path_raw = _clean(general.get("gamepath"))
    selected_profile = _clean(general.get("selected_profile"))
    mods_dir = _clean(general.get("moddirectory")) or "mods"
    return MO2Instance(
        root=root,
        game_name=game_name,
        game_path=Path(game_path_raw) if game_path_raw else None,
        selected_profile=selected_profile,
        mods_root=root / mods_dir,
    )


def _decode_text(text: str) -> str:
    # QSettings escapes backslashes inside @ByteArray payloads; normalise once so
    # the value can go straight into configparser.
    return text.replace("\r\n", "\n")


def _clean(raw: str | None) -> str | None:
    if raw is None:
        return None
    value = raw.strip()
    if not value:
        return None
    if value.startswith("@ByteArray(") and value.endswith(")"):
        value = _decode_byte_array(value[len("@ByteArray(") : -1])
    value = value.strip().strip('"')
    return value or None


def _decode_byte_array(payload: str) -> str:
    """Decode a QSettings `@ByteArray(...)` payload.

    QT escapes a QByteArray byte-by-byte: printable ASCII stays literal, everything
    else becomes `\\xNN`. A profile name like 测试 therefore arrives as
    `\\xe6\\xb5\\x8b\\xe8\\xaf\\x95` and must be reassembled into bytes and decoded as
    UTF-8, otherwise the profile directory lookup fails.
    """
    buffer = bytearray()
    index = 0
    while index < len(payload):
        char = payload[index]
        if char == "\\" and index + 3 < len(payload) and payload[index + 1] == "x":
            hex_pair = payload[index + 2 : index + 4]
            try:
                buffer.append(int(hex_pair, 16))
                index += 4
                continue
            except ValueError:
                pass
        if char == "\\" and index + 1 < len(payload) and payload[index + 1] == "\\":
            buffer.append(ord("\\"))
            index += 2
            continue
        buffer.extend(char.encode("utf-8"))
        index += 1
    return buffer.decode("utf-8", errors="replace")
