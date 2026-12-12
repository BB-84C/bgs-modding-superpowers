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
from dataclasses import dataclass
from pathlib import Path
from typing import Any, Callable

_EXECUTABLE_ENV = "BGS_ARCHIVE_EXE"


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
        self._list_cache: dict[tuple[str, int, int], list[ArchiveMember]] = {}
        # archive key -> {normalized path: stored path}, pruned to keep memory bounded
        self._original_names: dict[str, dict[str, str]] = {}

    # -- public API -----------------------------------------------------
    def list_members(self, archive_path: Path) -> list[ArchiveMember]:
        archive_path = Path(archive_path)
        try:
            stat = archive_path.stat()
        except FileNotFoundError as error:
            raise ArchiveToolError(f"archive not found: {archive_path}") from error
        key = (str(archive_path).lower(), stat.st_size, stat.st_mtime_ns)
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
        self._remember_originals(str(archive_path).lower(), originals)
        self._list_cache[key] = members
        return members

    def _remember_originals(self, key: str, originals: dict[str, str]) -> None:
        while len(self._original_names) >= 8:
            self._original_names.pop(next(iter(self._original_names)))
        self._original_names[key] = originals

    def original_path_for(self, archive_path: Path, logical_path: str) -> str:
        """Stored spelling of a member (what `extract --filter` matches)."""
        key = str(archive_path).lower()
        normalized = normalize_logical_path(logical_path)
        mapping = self._original_names.get(key)
        if mapping is None:
            mapping = {}
            for member in self.list_members(archive_path):
                mapping.setdefault(member.path, member.original_path or member.path)
            self._remember_originals(key, mapping)
        return mapping.get(normalized, logical_path)

    def extract_member(self, archive_path: Path, logical_path: str, out_dir: Path) -> Path:
        """Extract one member into `out_dir` and return the written file path."""
        archive_path = Path(archive_path)
        out_dir = Path(out_dir)
        out_dir.mkdir(parents=True, exist_ok=True)
        # The stored spelling matters: `extract --filter` is case-sensitive and FO4
        # BA2s keep the original case.
        stored_path = self.original_path_for(archive_path, logical_path)
        payload = self._invoke(
            ["extract", "--json", "--out", str(out_dir), "--filter", stored_path, str(archive_path)]
        )
        data = payload.get("data")
        count = data.get("extracted_count") if isinstance(data, dict) else None
        if not isinstance(count, int) or count < 1:
            raise ArchiveToolError(
                f"bgs-archive extracted nothing for {logical_path!r} from {archive_path.name}"
            )
        wanted = normalize_logical_path(logical_path)
        for candidate in out_dir.rglob("*"):
            if not candidate.is_file():
                continue
            relative = normalize_logical_path(candidate.relative_to(out_dir).as_posix())
            if relative == wanted:
                return candidate
        # The filter is a glob, so a pattern match may produce a differently-cased
        # path than requested; fall back to the first extracted file.
        extracted = [path for path in out_dir.rglob("*") if path.is_file()]
        if extracted:
            return extracted[0]
        raise ArchiveToolError(f"bgs-archive reported {count} extracted file(s) but wrote none")

    # -- internals ------------------------------------------------------
    def _invoke(self, arguments: list[str]) -> dict[str, Any]:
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
