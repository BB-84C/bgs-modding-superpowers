"""Scene path regression: exact archive groups, reuse and invalidation."""

from __future__ import annotations

import json
from pathlib import Path

from typer.testing import CliRunner

from mo2_assets_engine import asset_resolver
from mo2_assets_engine.asset_resolver import AssetResolver
from mo2_assets_engine.bgs_archive import BgsArchiveReader
from mo2_assets_engine.cli.app import app


def profile(tmp_path: Path) -> Path:
    root = tmp_path / "instance"
    p = root / "profiles" / "Default"
    p.mkdir(parents=True)
    (root / "game" / "Data").mkdir(parents=True)
    (root / "ModOrganizer.ini").write_text(
        "[General]\ngameName=Fallout 4\nselected_profile=Default\ngamePath="
        + str(root / "game")
        + "\n",
        encoding="utf-8",
    )
    (p / "modlist.txt").write_text("+P\n", encoding="utf-8")
    (p / "plugins.txt").write_text("*P.esp\n", encoding="utf-8")
    (root / "mods" / "P" / "meshes" / "test").mkdir(parents=True)
    (root / "mods" / "P" / "P - Main.ba2").write_bytes(b"old")
    return root


def test_materialize_groups_exact_winners_and_reuses_derived_bytes(tmp_path, monkeypatch):
    root = profile(tmp_path)
    stored = {
        "Meshes/Test/One.nif": b"materials/test/a.bgsm\x00",
        "Meshes/Test/Two.nif": b"materials/test/b.bgsm\x00",
        "Materials/Test/A.bgsm": b"textures/test/a.dds\x00",
        "Materials/Test/B.bgsm": b"textures/test/b.dds\x00",
        "Textures/Test/A.dds": b"a",
        "Textures/Test/B.dds": b"b",
        "Textures/Test/Other.dds": b"other",
    }
    calls = []

    def run(cmd):
        if cmd[1] == "list":
            calls.append("list")
            return json.dumps(
                {"ok": True, "data": [{"path": k, "size": len(v)} for k, v in stored.items()]}
            )
        pattern = cmd[cmd.index("--filter") + 1]
        names = pattern.strip("{}").split(",")
        calls.append(names)
        for name in names:
            p = Path(cmd[cmd.index("--out") + 1]) / name
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(stored[name])
        return json.dumps({"ok": True, "data": {"extracted_count": len(names), "paths": names}})

    monkeypatch.setattr(asset_resolver, "BgsArchiveReader", lambda: BgsArchiveReader(runner=run))
    for i in range(2):
        calls.clear()
        out = tmp_path / f"out{i}"
        reply = CliRunner().invoke(
            app,
            [
                "resolve-assets",
                "--root",
                str(root),
                "--include-nif-textures",
                "--path",
                "meshes/test/one.nif",
                "--path",
                "meshes/test/two.nif",
                "--materialize",
                str(out),
                "--cache-dir",
                str(tmp_path / "cache"),
            ],
        )
        assert reply.exit_code == 0, (reply.output, reply.exception)
        assert json.loads(reply.output)["stats"]["materialized"] == 6
        assert calls.count("list") == (1 if i == 0 else 0), (
            "cached archive spelling must survive a fresh reader"
        )
        assert [c for c in calls if c != "list"] == [
            list(stored)[0:2],
            list(stored)[2:4],
            list(stored)[4:6],
        ]
        for k, data in list(stored.items())[:6]:
            assert (out / k.lower()).read_bytes() == data
        assert not (out / "textures/test/other.dds").exists()


def test_nested_loose_override_and_archive_revision_invalidate_cached_winners(tmp_path):
    root = profile(tmp_path)
    archive = root / "mods" / "P" / "P - Main.ba2"
    target = root / "mods" / "P" / "meshes" / "test" / "one.nif"
    reader = BgsArchiveReader(
        runner=lambda cmd: json.dumps(
            {"ok": True, "data": [{"path": "Meshes/Test/One.nif", "size": archive.stat().st_size}]}
        )
    )

    def resolve():
        r = AssetResolver.from_instance(root=root, reader=reader, cache_dir=tmp_path / "cache")
        return r.resolve(["meshes/test/one.nif"])[0].winner

    assert resolve().size == 3
    target.write_bytes(b"override")
    assert resolve().kind == "loose"
    target.unlink()
    archive.write_bytes(b"repacked")
    assert resolve().kind == "archive" and resolve().size == 8


def test_partial_index_or_invalid_text_recovers_from_archive(tmp_path):
    root = profile(tmp_path)
    name = "meshes/test/one.nif"
    cache = tmp_path / "cache"

    def resolve():
        reader = BgsArchiveReader(
            runner=lambda cmd: json.dumps({"ok": True, "data": [{"path": name, "size": 3}]})
        )
        r = AssetResolver.from_instance(root=root, reader=reader, cache_dir=cache)
        assert r.resolve([name])[0].winner is not None
        return r.cache_stats.archives_relisted

    assert resolve() == 1
    index = next(cache.glob("mo2-assets-index-*.json"))
    index.write_bytes(b"\xff\xff")
    assert resolve() == 1
    obj = json.loads(index.read_text(encoding="utf-8"))
    next(iter(obj["archives"].values()))["members"].pop(name)
    index.write_text(json.dumps(obj), encoding="utf-8")
    assert resolve() == 1
    assert resolve() == 0


def test_scene_cache_keeps_a_compact_revalidated_index_separate_from_cli(tmp_path):
    import gzip

    from mo2_assets_engine.index_cache import cache_file_for

    root = profile(tmp_path)
    cache = tmp_path / "cache"
    index = cache_file_for(cache, root, root / "profiles" / "Default")
    compressed = index.with_suffix(".json.gz")
    name = "meshes/test/one.nif"
    def resolve(scene):
        reader = BgsArchiveReader(runner=lambda cmd: json.dumps({"ok": True, "data": [{"path": name, "size": 3}]}))
        r = AssetResolver.from_instance(root=root, reader=reader, cache_dir=cache, compact_index=scene)
        assert r.resolve([name])[0].winner.kind == "archive"
        return r.cache_stats.archives_relisted

    assert resolve(False) == 1
    plain = index.read_bytes()
    assert resolve(True) == 1
    managed = json.loads(gzip.decompress(compressed.read_bytes()))
    original = json.loads(plain)
    assert managed.pop("built_at") >= original.pop("built_at")
    assert managed == original
    assert resolve(True) == 0
    compressed.write_bytes(compressed.read_bytes()[:20])
    assert resolve(True) == 1
    assert resolve(False) == 0
    assert index.read_bytes() == plain


def test_new_nested_data_file_invalidates_archive_winner(tmp_path):
    root = profile(tmp_path)
    subdir = root / "game" / "Data" / "meshes" / "test"
    subdir.mkdir(parents=True)
    name = "meshes/test/one.nif"
    reader = BgsArchiveReader(
        runner=lambda cmd: json.dumps({"ok": True, "data": [{"path": name, "size": 3}]})
    )

    def winner():
        r = AssetResolver.from_instance(root=root, reader=reader, cache_dir=tmp_path / "cache")
        return r.resolve([name])[0].winner.kind

    assert winner() == "archive"
    (subdir / "one.nif").write_bytes(b"fixture")
    assert winner() == "loose"


def test_managed_member_store_reuses_bytes_but_rechecks_precedence(tmp_path):
    root = profile(tmp_path)
    archive = root / "mods" / "P" / "P - Main.ba2"
    loose = root / "mods" / "P" / "meshes" / "test" / "one.nif"
    name = "meshes/test/one.nif"
    calls = []

    def run(cmd):
        calls.append(cmd[1])
        if cmd[1] == "list":
            return json.dumps(
                {"ok": True, "data": [{"path": name, "size": archive.stat().st_size}]}
            )
        path = Path(cmd[cmd.index("--out") + 1]) / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(archive.read_bytes())
        return json.dumps({"ok": True, "data": {"extracted_count": 1, "paths": [name]}})

    def freeze(label):
        r = AssetResolver.from_instance(
            root=root, cache_dir=tmp_path / "cache", reader=BgsArchiveReader(runner=run)
        )
        r.member_store = tmp_path / "store"
        [row] = r.materialize(r.resolve([name]), tmp_path / label)
        return Path(row.materialized).read_bytes(), r.members_reused

    import os

    assert freeze("cold") == (b"old", 0)
    member = next((tmp_path / "store").iterdir())
    os.utime(member, (1000, 1000))
    assert freeze("warm") == (b"old", 1)
    assert member.stat().st_mtime > 1000
    assert calls == ["list", "extract"]
    loose.write_bytes(b"now loose")
    assert freeze("overridden") == (b"now loose", 0)
    replacement = AssetResolver.from_instance(
        root=root, cache_dir=tmp_path / "cache", reader=BgsArchiveReader(runner=run)
    )
    replacement.materialize(replacement.resolve([name]), tmp_path / "warm", overwrite=True)
    assert (tmp_path / "warm" / name).read_bytes() == b"now loose"
    loose.unlink()
    assert freeze("after overwrite") == (b"old", 1)
    assert (tmp_path / "cold" / name).read_bytes() == b"old"
    archive.write_bytes(b"repacked")
    assert freeze("new archive") == (b"repacked", 0)
    assert calls == ["list", "extract", "list", "extract"]
    # An external write through an earlier output must never be accepted as a
    # cache hit, including corruption that preserves the length.
    (tmp_path / "new archive" / name).write_bytes(b"tampered")
    assert freeze("repaired") == (b"repacked", 0)
    assert freeze("reused repair") == (b"repacked", 1)
    assert calls[-1] == "extract"
    # Some mod installers restore a download's timestamps after replacing it.
    import time

    before = archive.stat()
    time.sleep(0.02)
    archive.write_bytes(b"repacked".upper())
    os.utime(archive, ns=(before.st_atime_ns, before.st_mtime_ns))
    assert freeze("same size and mtime") == (b"REPACKED", 0)


def test_literal_glob_names_and_wrong_singleton_never_cache_the_wrong_file(tmp_path):
    import fnmatch

    root = profile(tmp_path)
    names = ["meshes/test/a.nif", "meshes/test/[a].nif"]

    def run(cmd):
        if cmd[1] == "list":
            return json.dumps({"ok": True, "data": [{"path": k, "size": 4} for k in names]})
        pattern = cmd[cmd.index("--filter") + 1]
        requested = [k for k in names if fnmatch.fnmatchcase(k, pattern)]
        for k in requested:
            path = Path(cmd[cmd.index("--out") + 1]) / k
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(k.encode())
        return json.dumps(
            {"ok": True, "data": {"extracted_count": len(requested), "paths": requested}}
        )

    r = AssetResolver.from_instance(root=root, reader=BgsArchiveReader(runner=run))
    r.member_store = tmp_path / "store"
    for label in ["cold", "warm"]:
        [row] = r.materialize(r.resolve([names[1]]), tmp_path / label)
        assert Path(row.materialized).read_bytes() == names[1].encode()
    r.reader = BgsArchiveReader(
        runner=lambda cmd: run(
            cmd if cmd[1] == "list" else [*cmd[: cmd.index("--filter") + 1], names[0]]
        )
    )
    r.member_store = tmp_path / "wrong-store"
    [wrong] = r.materialize(r.resolve([names[1]]), tmp_path / "wrong")
    assert wrong.error and wrong.materialized is None
    assert not list(r.member_store.iterdir())


def test_nested_directory_stamp_uses_the_same_source_as_warm_validation(tmp_path, monkeypatch):
    from contextlib import contextmanager
    from types import SimpleNamespace

    from mo2_assets_engine import mod_enumerator
    from mo2_assets_engine.index_cache import _directories_unchanged

    child = tmp_path / 'textures'
    child.mkdir()
    (child / 'leaf.dds').write_bytes(b'DDS')
    original = mod_enumerator.os.scandir

    @contextmanager
    def stale_listing(path):
        with original(path) as entries:
            if Path(path) == tmp_path:
                # NTFS can return the parent's cached listing just before the
                # child's own last-write timestamp advances on a new leaf.
                entry = next(entries)
                yield [SimpleNamespace(name=entry.name, path=entry.path, is_dir=entry.is_dir,
                                       is_symlink=entry.is_symlink, stat=lambda: SimpleNamespace(st_mtime_ns=0))]
            else:
                yield entries

    stamps = {}
    with monkeypatch.context() as patch:
        patch.setattr(mod_enumerator.os, 'scandir', stale_listing)
        assert mod_enumerator.enumerate_data_loose_paths(tmp_path, stamps) == ['textures/leaf.dds']
    assert stamps == {'textures': child.stat().st_mtime_ns}
    assert _directories_unchanged(tmp_path, stamps)


def test_partial_group_discards_unexpected_files_before_retry(tmp_path):
    root = profile(tmp_path)
    names = ["meshes/test/a.nif", "meshes/test/b.nif"]

    def run(cmd):
        if cmd[1] == "list":
            return json.dumps({"ok": True, "data": [{"path": k, "size": 4} for k in names]})
        pattern = cmd[cmd.index("--filter") + 1]
        name = "meshes/test/extra.nif" if pattern.startswith("{") else pattern
        path = Path(cmd[cmd.index("--out") + 1]) / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(b"GOOD")
        return json.dumps({"ok": True, "data": {"extracted_count": 1, "paths": [name]}})

    r = AssetResolver.from_instance(root=root, reader=BgsArchiveReader(runner=run))
    out = tmp_path / "out"
    rows = r.materialize(r.resolve(names), out)
    assert [Path(row.materialized).read_bytes() for row in rows] == [b"GOOD", b"GOOD"]
    assert r.reader.extract_calls_count == 3
    assert not (out / "meshes/test/extra.nif").exists()
