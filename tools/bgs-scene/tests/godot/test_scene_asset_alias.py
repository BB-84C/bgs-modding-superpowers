"""Fallout 4 character NIFs spell embedded texture paths Data\\Textures\\... .

The archive member drops the leading segment, so the freezer must resolve the
de-doubled spelling while still writing the byte at the logical path the exporter
asks for. This is a pure path test; the real freeze is exercised by the render run.
"""
import sys
from pathlib import Path
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import scene_asset_freeze as F


class MemberAliasTests(unittest.TestCase):
    def test_doubled_texture_prefix_resolves_to_member_spelling(self):
        wanted = 'textures/data/textures/actors/character/facecustomization/fallout4.esm/0002268a_d.dds'
        self.assertEqual(list(F.ArchiveIndex._member_aliases(wanted)), [
            wanted,
            'textures/actors/character/facecustomization/fallout4.esm/0002268a_d.dds',
        ])

    def test_ordinary_paths_keep_one_candidate(self):
        for wanted in ('textures/actors/character/hair/hairlong01_d.dds',
                       'meshes/actors/character/characterassets/malebody.nif'):
            self.assertEqual(list(F.ArchiveIndex._member_aliases(wanted)), [wanted])

    def test_alias_never_yields_an_empty_path(self):
        for wanted in ('textures/data/', 'data/'):
            self.assertEqual(list(F.ArchiveIndex._member_aliases(wanted)), [wanted])

    def test_basename_glob_folds_case_for_camel_case_members(self):
        # Fallout 4 texture members are CamelCase; bgs-archive matches filters literally.
        self.assertEqual(F._ci_glob('0002268a_d.dds'),
                         '0002268[aA]_[dD].[dD][dD][sS]')
        self.assertEqual(F._ci_glob('hairlong01_d.dds'),
                         '[hH][aA][iI][rR][lL][oO][nN][gG]01_[dD].[dD][dD][sS]')
        self.assertEqual(F._ci_glob('0002268a-01.nif'), '0002268[aA]-01.[nN][iI][fF]')

    def test_known_accepts_alias_spellings_only(self):
        # A prefilled index lists archive spellings; the worker must not drop a declared
        # dependency that only resolves through the de-doubled prefix or the _d suffix.
        index = F.ArchiveIndex('bgs-archive', [])
        index.found = {
            self.MEMBER.lower(): 'archive',
            'textures/actors/character/eyes/eyeblue_d.dds': 'archive',
        }
        self.assertTrue(index.known(self.DOUBLED))
        self.assertTrue(index.known('textures/actors/character/eyes/eyeblue.dds'))
        self.assertFalse(index.known('textures/actors/character/eyes/eyegreen.dds'))

    MEMBER = 'textures/actors/character/facecustomization/fallout4.esm/0002268A_d.DDS'
    DOUBLED = 'textures/data/textures/actors/character/facecustomization/fallout4.esm/0002268a_d.dds'


if __name__ == '__main__':
    unittest.main()
