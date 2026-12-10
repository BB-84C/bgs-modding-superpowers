"""Read BGS archive lists from game INI files."""

from __future__ import annotations

import codecs
import configparser
from dataclasses import dataclass, field
from pathlib import Path

_ARCHIVE_KEYS = {
    "sresourcearchive2list",
    "sresourceindexfilelist",
    "sresourcearchivelist",
    "sresourcearchivelist2",
}


@dataclass(frozen=True)
class IniArchiveLists:
    explicit_archives: list[str] = field(default_factory=list)


def read_archive_lists(ini_paths: list[Path]) -> IniArchiveLists:
    """Read all provided INIs and union archive names from [Archive]."""
    explicit: list[str] = []
    seen: set[str] = set()
    for ini_path in ini_paths:
        try:
            data = ini_path.read_bytes()
        except FileNotFoundError:
            continue
        # Windows profile INIs may be UTF-16 with a BOM. An undecodable file
        # remains an error: replacement characters could invent archive names.
        encoding = "utf-16" if data.startswith((codecs.BOM_UTF16_LE, codecs.BOM_UTF16_BE)) else "utf-8-sig"
        parser = configparser.ConfigParser(strict=False, interpolation=None)
        parser.optionxform = str.lower  # type: ignore[method-assign]
        # Feed only the section this reader owns. Keep original line offsets
        # so a malformed line within [Archive] still produces a precise error.
        in_archive = False
        lines = []
        for line in data.decode(encoding).splitlines(keepends=True):
            header = parser.SECTCRE.match(line.strip())
            if header:
                in_archive = header.group("header").casefold() == "archive"
                lines.append("[Archive]\n" if in_archive else "\n")
            else:
                lines.append(line if in_archive else "\n")
        parser.read_file(lines, source=str(ini_path))
        if not parser.has_section("Archive"):
            continue
        for key, value in parser.items("Archive"):
            if key.lower() not in _ARCHIVE_KEYS:
                continue
            for archive_name in _split_archive_list(value):
                normalized = archive_name.lower()
                if normalized in seen:
                    continue
                seen.add(normalized)
                explicit.append(archive_name)
    return IniArchiveLists(explicit_archives=explicit)


def _split_archive_list(value: str) -> list[str]:
    return [part.strip().strip('"') for part in value.split(",") if part.strip()]
