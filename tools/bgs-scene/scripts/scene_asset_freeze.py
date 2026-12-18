"""Fill a frozen asset root from the game's BSA/BA2 archives.

The scene exporter only reads loose files under a frozen root, so a package that needs an asset the
root does not carry fails with a structured `missing_asset` error that names the logical path. This
module turns that path into a real file by asking `bgs-archive` to list and extract the owning
archive; it is also the freezer used by `view --cell` when a whole cell's assets are still in the
game archives.

Usage as a library:

    index = ArchiveIndex(bgs_archive, archives)
    index.ensure(root, "meshes/architecture/farmhouse/...nif")

Usage from the command line:

    python scene_asset_freeze.py index --bgs-archive PATH --archive ARCHIVE [--archive ...] --out FILE
    python scene_asset_freeze.py ensure --bgs-archive PATH --archive PATH --root ROOT \
        --path meshes/...nif [--path ...]
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path


def resolve_archive_executable(executable=None):
    requested = str(executable or "").strip() or os.environ.get("BGS_ARCHIVE_EXE", "").strip() or "bgs-archive"
    resolved = shutil.which(requested)
    if not resolved:
        raise ValueError("bgs-archive executable not found; set BGS_ARCHIVE_EXE to the executable path or put bgs-archive on PATH")
    return resolved


def _run(argv, timeout=1800):
    completed = subprocess.run([resolve_archive_executable(argv[0]), *argv[1:]], capture_output=True, text=True, encoding="utf-8",
                               errors="replace", timeout=timeout)
    return completed


def _ci_glob(text):
    """Case-insensitive glob spelling for one path segment.

    bgs-archive matches a filter literally, and Fallout 4 texture members are
    CamelCase (``0002268A_d.DDS``) while logical paths are lower case. A bracket
    class per ASCII letter keeps one lazy ``list --filter`` lookup instead of
    probing every case variant.
    """
    out = []
    for character in text:
        if character.isascii() and character.isalpha():
            out.append("[" + character.lower() + character.upper() + "]")
        else:
            out.append(character)
    return "".join(out)


class ArchiveIndex:
    """Find and extract logical paths from a set of archives, using list --filter lookups."""

    def __init__(self, bgs_archive, archives):
        self.bgs_archive = str(bgs_archive)
        self.archives = [str(Path(archive)) for archive in archives]
        self.found = {}
        # The archive's own entry spelling for each lower-cased logical path. The
        # extract filter is matched against the archive listing, which is not always
        # lower case, so extracting the lower-cased request can report success while
        # writing nothing.
        self.spelling = {}
        self.searched = set()

    @staticmethod
    def _member_aliases(wanted):
        """Archive member spellings for a logical path.

        Fallout 4 character NIFs write embedded texture paths as ``Data\\Textures\\...``,
        which normalize to a doubled ``textures/data/textures/`` prefix while the archive
        member omits the leading segment. Try the exact spelling first, then the
        de-doubled one; the caller still writes the byte at the logical path the
        exporter asks for.
        """
        yield wanted
        for prefix in ("textures/data/", "data/"):
            if wanted.startswith(prefix) and len(wanted) > len(prefix):
                yield wanted[len(prefix):]
        # Embedded NIF texture sets name the cover page without its role suffix
        # (Actors\Character\Eyes\EyeBlue.dds), while the shipped file carries _d.
        if wanted.endswith(".dds"):
            stem = wanted[:-4]
            if not stem.endswith(("_d", "_n", "_s", "_g", "_m", "_msn", "_e", "_f", "_p")):
                yield stem + "_d.dds"
                for prefix in ("textures/data/", "data/"):
                    if stem.startswith(prefix) and len(stem) > len(prefix):
                        yield stem[len(prefix):] + "_d.dds"

    def _locate_with_alias(self, wanted):
        for candidate in self._member_aliases(wanted):
            archive = self.locate(candidate)
            if archive is not None:
                return candidate, archive
        return None, None

    def known(self, logical_path):
        """True when the index carries this path under its own or an alias spelling.

        A prefilled index lists archive spellings, so a logical path that only resolves
        through the de-doubled prefix or the role suffix must still count as known: the
        caller uses this to skip lookups, not to refuse the request.
        """
        wanted = logical_path.replace("\\", "/").lower()
        return any(alias in self.found for alias in self._member_aliases(wanted))

    def locate(self, logical_path):
        wanted = logical_path.replace("\\", "/").lower()
        if wanted in self.found:
            return self.found[wanted]
        basename = wanted.rsplit("/", 1)[-1]
        pattern = "*" + (_ci_glob(basename) if not any(c in basename for c in "*?[]{}") else basename) + "*"
        for archive in self.archives:
            key = (archive, basename)
            if key in self.searched:
                continue
            completed = _run([self.bgs_archive, "list", archive, "--filter", pattern,
                              "--json", "--allow-game-data"])
            if completed.returncode != 0:
                self.searched.add(key)
                continue
            payload = _parse_envelope(completed.stdout)
            for row in payload:
                original = str(row.get("path") or "").replace("\\", "/")
                path = original.lower()
                if path:
                    self.found[path] = archive
                    self.spelling.setdefault(path, original)
            self.searched.add(key)
            if wanted in self.found:
                return self.found[wanted]
        return None

    def extract(self, root, logical_path, *, timeout=1800):
        """Extract one logical path into root, returning the absolute target path."""
        wanted = logical_path.replace("\\", "/").lower()
        member, archive = self._locate_with_alias(wanted)
        if archive is None:
            raise RuntimeError("no archive under the configured set carries " + logical_path)
        filter_path = self.spelling.get(member, member)
        completed = _run([self.bgs_archive, "extract", archive, "--filter", filter_path,
                          "--out", str(root), "--allow-game-data"], timeout=timeout)
        if completed.returncode != 0:
            raise RuntimeError("extract failed for " + logical_path + ": " +
                               (completed.stderr or completed.stdout)[:300])
        target = Path(root) / logical_path.replace("\\", "/")
        if not target.is_file() and member != wanted:
            # The bytes landed under the archive spelling; the exporter looks them up
            # under its own embedded logical path, so mirror them there.
            source = Path(root) / member
            if source.is_file():
                target.parent.mkdir(parents=True, exist_ok=True)
                source.replace(target)
        if not target.is_file():
            raise RuntimeError("extract reported success but " + str(target) + " is missing")
        return target

    def extract_prefix(self, root, prefix):
        """Extract every archive member under prefix in one call; True when anything landed.

        A cell that names a thousand sibling dependencies costs one process per file through
        xtract, which dominates the wall clock. --filter <prefix> pulls a whole directory
        in one call, so nsure groups by parent directory before falling back to single files.
        """
        wanted = prefix.replace("\\", "/").lower()
        archives = []
        for path, archive in self.found.items():
            if path.startswith(wanted) and archive not in archives:
                archives.append(archive)
        if not archives:
            return False
        landed = False
        for archive in archives:
            completed = _run([self.bgs_archive, "extract", archive, "--filter", wanted,
                              "--out", str(root), "--allow-game-data"])
            if completed.returncode == 0:
                landed = True
        return landed

    def ensure(self, root, logical_paths, *, workers=1, deadline=None):
        """Extract distinct outputs; use parallel reads only with an already populated index."""
        missing = {}
        root = Path(root)
        for logical in logical_paths:
            logical = logical.replace("\\", "/")
            if not (root / logical).is_file():
                missing.setdefault(logical.lower(), logical)
        def pull(path):
            remaining = None if deadline is None else deadline - time.monotonic()
            if remaining is not None and remaining <= 0:
                return None
            try:
                if remaining is None or path.lower() not in self.found:
                    self.extract(root, path)
                else:
                    self.extract(root, path, timeout=remaining)
            except subprocess.TimeoutExpired:
                # Extraction may leave an incomplete file; never expose it to the exporter.
                (root / path).unlink(missing_ok=True)
                return None
            return path

        if workers > 1 and len(missing) > 1 and all(path in self.found for path in missing):
            with ThreadPoolExecutor(max_workers=min(workers, len(missing))) as pool:
                return [path for path in pool.map(pull, missing.values()) if path is not None]
        return [created for path in missing.values() if (created := pull(path)) is not None]


    def ensure_grouped(self, root, logical_paths, *, workers=1, deadline=None):
        """One archive read per bounded group of exact winning-member names."""
        root = Path(root)
        by_archive = {}
        for key in sorted({path.replace('\\', '/').lower() for path in logical_paths}):
            if (root / key).is_file():
                continue
            archive = self.found.get(key)
            if archive is None:
                raise RuntimeError('Group extraction requires a prefilled index: ' + key)
            spelling = self.spelling.get(key, key)
            # Group predicates are literal alternatives, never broad prefix matches.
            if any(c in spelling for c in '*?[]{},\\'):
                raise RuntimeError('Invalid literal archive filter: ' + spelling)
            by_archive.setdefault(archive, []).append((key, spelling))

        work = []
        for archive, paths in by_archive.items():
            group, chars = [], 0
            for item in paths:
                # Leave room for Windows argv escaping, the executable, archive and destination.
                count = len(item[1].encode('utf-16-le')) // 2 + 1
                if group and (chars + count > 12000 or len(group) == 160):
                    work.append((archive, group))
                    group, chars = [], 0
                group.append(item)
                chars += count
            if group:
                work.append((archive, group))

        def pull(task):
            archive, members = task
            spellings = [s for _, s in members]
            pattern = spellings[0] if len(spellings) == 1 else '{' + ','.join(spellings) + '}'
            remaining = None if deadline is None else deadline - time.monotonic()
            if remaining is not None and remaining <= 0:
                return []
            argv = [self.bgs_archive, '--json', 'extract', archive, '--filter', pattern,
                    '--out', str(root), '--allow-game-data']
            try:
                result = _run(argv) if remaining is None else _run(argv, timeout=remaining)
            except subprocess.TimeoutExpired:
                # Do not leave partial files for a later export pass.
                for key, _ in members:
                    (root / key).unlink(missing_ok=True)
                return []
            try:
                payload = json.loads(result.stdout)
            except ValueError:
                payload = {}
            requested = {key for key, _ in members}
            extracted = {p.replace('\\', '/').lower() for p in (payload.get('data') or {}).get('paths', [])}
            if (result.returncode or not payload.get('ok') or requested != extracted or
                    any(not (root / key).is_file() for key in requested)):
                raise RuntimeError('Archive group did not extract exactly its pinned members: %s (%s)' %
                                   (archive, (result.stderr or result.stdout)[:350]))
            return sorted(requested)

        if not work:
            return []
        with ThreadPoolExecutor(max_workers=min(workers, len(work))) as pool:
            return [name for batch in pool.map(pull, work) for name in batch]

    def prefill(self, *, deadline=None):
        """List every archive once so later lookups are dictionary hits.

        A whole cell asks for several hundred logical paths; one filtered `list` per path and
        archive would cost minutes, while one full listing per archive costs seconds.
        """
        for archive in self.archives:
            if archive in self.searched:
                continue
            remaining = 1800 if deadline is None else max(0.001, deadline - time.monotonic())
            completed = _run([self.bgs_archive, "list", archive, "--json", "--allow-game-data"], timeout=remaining)
            if completed.returncode != 0:
                continue
            for row in _parse_envelope(completed.stdout):
                original = str(row.get("path") or "").replace("\\", "/")
                path = original.lower()
                if path:
                    self.found.setdefault(path, archive)
                    self.spelling.setdefault(path, original)
            self.searched.add(archive)


def _parse_envelope(stdout):
    text = (stdout or "").strip()
    if not text:
        return []
    try:
        envelope = json.loads(text.splitlines()[-1])
    except json.JSONDecodeError:
        return []
    if isinstance(envelope, dict) and envelope.get("ok") is True:
        data = envelope.get("data")
        return data if isinstance(data, list) else []
    return []


def missing_logical_paths(error):
    """Collect `logical_path` / `required_dependency` values from an exporter error envelope."""
    found = []

    def walk(node):
        if isinstance(node, dict):
            for key, value in node.items():
                if key in ("logical_path", "required_dependency") and isinstance(value, str):
                    found.append(value)
                else:
                    walk(value)
        elif isinstance(node, list):
            for item in node:
                walk(item)

    walk(error)
    ordered = []
    for value in found:
        if value not in ordered:
            ordered.append(value)
    return ordered


def command_ensure(options):
    index = ArchiveIndex(options.bgs_archive, options.archive)
    created = index.ensure(options.root, options.path)
    print(json.dumps({"ok": True, "created": created, "root": str(options.root)}, sort_keys=True))
    return 0


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    ensure_parser = commands.add_parser("ensure", help="extract missing logical paths into a root")
    ensure_parser.add_argument("--bgs-archive", required=True, type=Path)
    ensure_parser.add_argument("--archive", required=True, action="append", type=Path)
    ensure_parser.add_argument("--root", required=True, type=Path)
    ensure_parser.add_argument("--path", required=True, action="append")
    ensure_parser.set_defaults(handler=command_ensure)
    return parser


def main(argv=None):
    options = build_parser().parse_args(argv)
    return options.handler(options)


if __name__ == "__main__":
    sys.exit(main())
