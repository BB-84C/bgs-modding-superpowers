from configparser import ParsingError
from pathlib import Path

import pytest

from mo2_assets_engine.archive_ini import read_archive_lists


def test_reads_sresource_archive_lists_from_archive_section(tmp_path: Path) -> None:
    ini = tmp_path / "StarfieldCustom.ini"
    ini.write_text(
        "[Archive]\n"
        "sResourceArchive2List=Foo - Main.ba2, Foo - Textures01.ba2\n"
        "sResourceIndexFileList=Foo.ba2\n",
        encoding="utf-8",
    )

    lists = read_archive_lists([ini])

    assert lists.explicit_archives == [
        "Foo - Main.ba2",
        "Foo - Textures01.ba2",
        "Foo.ba2",
    ]


def test_skips_comments_and_unions_multiple_keys_and_files(tmp_path: Path) -> None:
    first = tmp_path / "Fallout4Custom.ini"
    second = tmp_path / "Fallout4.ini"
    first.write_text(
        "; comment\n"
        "[Archive]\n"
        "sResourceArchiveList=Base - Main.ba2\n"
        "# comment\n"
        "sResourceArchiveList2=Base - Textures.ba2\n",
        encoding="utf-8",
    )
    second.write_text(
        "[Archive]\n"
        "sResourceArchive2List=Base - Textures.ba2, Other.ba2\n",
        encoding="utf-8",
    )

    lists = read_archive_lists([first, second])

    assert lists.explicit_archives == [
        "Base - Main.ba2",
        "Base - Textures.ba2",
        "Other.ba2",
    ]


@pytest.mark.parametrize("encoding", ["utf-16", "utf-8-sig"])
def test_reads_bom_and_ignores_unrelated_malformed_section(tmp_path: Path, encoding: str) -> None:
    ini = tmp_path / "profile.ini"
    ini.write_text(
        "[Display]\nbroken_unrelated_setting\n"
        "[Archive]\nsResourceArchiveList=First.ba2\n"
        "[Audio]\nother_unrelated_line\n"
        "[archive]\nsResourceArchiveList2=First.ba2, Second.ba2\n",
        encoding=encoding,
    )
    assert read_archive_lists([ini]).explicit_archives == ["First.ba2", "Second.ba2"]


def test_refuses_malformed_archive_key(tmp_path: Path) -> None:
    ini = tmp_path / "profile.ini"
    ini.write_text("[Archive]\nsResourceArchiveList Archive.ba2\n", encoding="utf-8")
    with pytest.raises(ParsingError):
        read_archive_lists([ini])


def test_missing_or_archive_less_ini_returns_empty(tmp_path: Path) -> None:
    ini = tmp_path / "SkyrimCustom.ini"
    ini.write_text("[General]\nfoo=bar\n", encoding="utf-8")

    lists = read_archive_lists([tmp_path / "missing.ini", ini])


    assert lists.explicit_archives == []
