"""Reader adapter for the team's Rust `bgs-archive` CLI.

Archive member enumeration and extraction go through `bgs-archive` rather than a
second in-repo BA2/BSA parser: it is the maintained reader for every Bethesda
archive generation we need (TES4 BSA v103/104/105, FO4 BA2 v1 GNRL/DX10,
Starfield BA2 v2/v3), and the team rule is "one archive tool".

The CLI is JSON-first:

    bgs-archive list --json <archive>
      -> {"ok": true, "data": [{"path": "meshes/clutter/common/x.nif", "size": 123}, ...]}

    bgs-archive extract --json --out <dir> --filter <glob> <archive>
      -> {"ok": true, "data": {"extracted_count": 1, "paths": ["meshes\\..."], "output_dir": "..."}}

`--filter` is a globset pattern matched against the archive's internal path, so an
exact logical path works as a filter. Extraction reproduces the internal directory
layout under `--out` (backslash separators on Windows).
"""

from __future__ import annotations

import json
import os
import re
import shutil
import subprocess
from collections.abc import Callable
from dataclasses import dataclass
from pathlib import Path
from typing import Any

_EXECUTABLE_ENV = "BGS_ARCHIVE_EXE"

if os.name == 'nt':
    import ctypes
    import msvcrt
    from ctypes import wintypes

    _basic_info = ctypes.WinDLL('kernel32', use_last_error=True).GetFileInformationByHandleEx
    _basic_info.argtypes = [wintypes.HANDLE, ctypes.c_int, ctypes.c_void_p, wintypes.DWORD]
    _basic_info.restype = wintypes.BOOL


def archive_stamp(path: Path) -> tuple[int, int, int, int]:
    """Detect repacks even when an installer restores size and mtime.

    Windows stat().st_ctime is creation time, not NTFS ChangeTime. FileBasicInfo
    exposes the latter without reading the archive payload. Use one revision for
    directory tables, spelling and the extracted bytes.
    """
    stat = path.stat()
    changed = stat.st_ctime_ns
    if os.name == 'nt':
        with path.open('rb') as stream:
            handle = msvcrt.get_osfhandle(stream.fileno())
            info = (ctypes.c_int64 * 5)()  # four LARGE_INTEGER times + attributes/padding
            if not _basic_info(handle, 0, info, ctypes.sizeof(info)):
                raise ctypes.WinError(ctypes.get_last_error())
            changed = info[3]
    return stat.st_size, stat.st_mtime_ns, stat.st_ino, changed


class ArchiveToolError(RuntimeError):
    """bgs-archive was missing, failed, or answered something unusable."""


class ArchiveExecutableUnavailable(ArchiveToolError):
    """Archive lookup cannot run without the configured executable."""


@dataclass(frozen=True)
class ArchiveMember:
    path: str  # normalized: lowercase, forward slashes, no leading data/
    size: int | None
    # The archive's own spelling. `bgs-archive extract --filter` matches the stored
    # path case-sensitively, and FO4 BA2s store mixed case
    # (`Meshes/Landscape/Grass/GSCrackedMudGrass01.nif`), so extraction has to use
    # this rather than the normalized key.
    original_path: str | None = None


def normalize_logical_path(path: str) -> str:
    """Canonical virtual Data path: lowercase, forward slashes, no `Data/` prefix.

    Repeated separators are collapsed too: NIF texture strings and hand-written lists
    both show up with `\\\\` or `//` runs, and they must not create distinct keys.
    """
    normalized = re.sub(r"[\\/]+", "/", path)
    while normalized.startswith("/"):
        normalized = normalized[1:]
    if normalized[:5].lower() == "data/":
        normalized = normalized[5:]
        while normalized.startswith("/"):
            normalized = normalized[1:]
    return normalized.lower()


class BgsArchiveReader:
    """Thin cached wrapper over the `bgs-archive` executable."""

    def __init__(
        self,
        executable: str | Path | None = None,
        *,
        timeout_seconds: float = 300.0,
        runner: Callable[[list[str]], str] | None = None,
    ) -> None:
        resolved = executable or os.environ.get(_EXECUTABLE_ENV) or shutil.which("bgs-archive")
        # Keep loose-file resolution usable even when the optional archive CLI is absent.
        self.executable = Path(resolved) if resolved else None
        self.timeout_seconds = timeout_seconds
        self._runner = runner
        self.extract_calls_count = 0
        self._list_cache: dict[tuple[str, int, int, int, int], list[ArchiveMember]] = {}
        # Keep only spellings that differ from the normalized key. The disk index
        # seeds these too, so a warm extract never has to re-list a large archive.
        self._original_names: dict[tuple[str, int, int, int, int], dict[str, str]] = {}

    # -- public API -----------------------------------------------------
    def list_members(self, archive_path: Path) -> list[ArchiveMember]:
        archive_path = Path(archive_path)
        try:
            key = (str(archive_path).lower(), *archive_stamp(archive_path))
        except FileNotFoundError as error:
            raise ArchiveToolError(f"archive not found: {archive_path}") from error
        cached = self._list_cache.get(key)
        if cached is not None:
            return cached
        payload = self._invoke(["list", "--json", str(archive_path)])
        rows = payload.get("data")
        if not isinstance(rows, list):
            raise ArchiveToolError(f"bgs-archive list returned no data for {archive_path}")
        members: list[ArchiveMember] = []
        originals: dict[str, str] = {}
        for row in rows:
            if not isinstance(row, dict):
                continue
            raw_path = row.get("path")
            if not isinstance(raw_path, str) or not raw_path:
                continue
            size = row.get("size")
            normalized = normalize_logical_path(raw_path)
            originals.setdefault(normalized, raw_path)
            members.append(
                ArchiveMember(
                    path=normalized,
                    size=size if isinstance(size, int) else None,
                    original_path=raw_path,
                )
            )
        self._original_names[key] = {k: v for k, v in originals.items() if k != v}
        self._list_cache[key] = members
        return members

    def seed_spellings(self, path: Path, stamp: list[int], names: dict[str, str]) -> None:
        self._original_names[(str(path).lower(), stamp[0], stamp[1], stamp[2], stamp[3])] = names

    def _spellings(self, archive_path: Path) -> dict[str, str]:
        key = (str(archive_path).lower(), *archive_stamp(archive_path))
        if key not in self._original_names:
            self.list_members(archive_path)
        return self._original_names.get(key, {})

    def original_path_for(self, archive_path: Path, logical_path: str) -> str:
        """Stored spelling of a member (what `extract --filter` matches)."""
        normalized = normalize_logical_path(logical_path)
        return self._spellings(archive_path).get(normalized, normalized)

    def extract_members(self, archive_path: Path, paths: list[str], out_dir: Path) -> dict[str, Path]:
        """Extract literal alternatives only, into an empty, caller-owned staging directory."""
        originals = self._spellings(archive_path)
        spellings = [originals.get(p, p) for p in paths]
        if not paths or any(normalize_logical_path(name) != p
                            for p, name in zip(paths, spellings, strict=True)):
            raise ArchiveToolError('not a literal archive group')
        # globset on Windows treats backslashes as separators, not escapes.
        # A singleton character class quotes even the brackets in '[a].nif'.
        literals = [re.sub(r'[*?\[\]{},]', lambda m: '[' + m[0] + ']', s.replace('\\', '/'))
                    for s in spellings]
        pattern = literals[0] if len(paths) == 1 else '{' + ','.join(literals) + '}'
        payload = self._invoke(['extract', '--json', '--out', str(out_dir), '--filter', pattern, str(archive_path)])
        data = payload.get('data') or {}
        returned = {normalize_logical_path(p) for p in data.get('paths', [])}
        files = {normalize_logical_path(p.relative_to(out_dir).as_posix()): p
                 for p in out_dir.rglob('*') if p.is_file()}
        if data.get('extracted_count') != len(paths) or returned != set(paths) or files.keys() != returned:
            raise ArchiveToolError('archive group did not return exactly the requested members')
        return files

    def extract_member(self, archive_path: Path, logical_path: str, out_dir: Path) -> Path:
        """Extract one member into `out_dir` and return the written file path."""
        archive_path = Path(archive_path)
        out_dir = Path(out_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        wanted = normalize_logical_path(logical_path)
        return self.extract_members(archive_path, [wanted], out_dir)[wanted]

    # -- internals ------------------------------------------------------
    def _invoke(self, arguments: list[str]) -> dict[str, Any]:
        if arguments[0] == 'extract':
            self.extract_calls_count += 1
        stdout = self._run([str(self.executable) if self.executable else "bgs-archive", *arguments])
        try:
            payload = json.loads(stdout)
        except json.JSONDecodeError as error:
            raise ArchiveToolError(f"bgs-archive produced non-JSON output: {stdout[:400]!r}") from error
        if not isinstance(payload, dict) or payload.get("ok") is not True:
            message = payload.get("error") if isinstance(payload, dict) else None
            raise ArchiveToolError(f"bgs-archive refused {arguments[:1]}: {message or payload}")
        return payload

    def _run(self, command: list[str]) -> str:
        if self._runner is not None:
            return self._runner(command)
        if self.executable is None:
            raise ArchiveExecutableUnavailable(f"bgs-archive not found on PATH; set {_EXECUTABLE_ENV} to its executable path")
        if not self.executable.is_file():
            raise ArchiveExecutableUnavailable(
                f"bgs-archive not found at {self.executable}; set {_EXECUTABLE_ENV} to its path"
            )
        try:
            completed = subprocess.run(
                command,
                capture_output=True,
                text=True,
                encoding="utf-8",
                errors="replace",
                timeout=self.timeout_seconds,
                creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0),
                check=False,
            )
        except OSError as error:
            raise ArchiveToolError(f"could not run bgs-archive: {error}") from error
        except subprocess.TimeoutExpired as error:
            raise ArchiveToolError(
                f"bgs-archive timed out after {self.timeout_seconds}s: {' '.join(command[1:])}"
            ) from error
        if completed.returncode != 0:
            raise ArchiveToolError(
                f"bgs-archive exited {completed.returncode}: "
                f"{(completed.stderr or completed.stdout or '').strip()[:400]}"
            )
        return completed.stdout
