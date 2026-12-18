"""Exercise the stock dependency scan, publication and hit path on real files."""
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import exterior_job_build as build


class ClassicCacheTests(unittest.TestCase):
    def test_package_is_the_only_persistent_copy_of_its_texture(self):
        with tempfile.TemporaryDirectory() as tmp:
            base = Path(tmp)
            store = base / 'members'
            root = base / 'root'
            mirror = base / 'mirror'
            root.mkdir()
            exe = base / 'exporter'; exe.write_bytes(b'exporter')
            args = SimpleNamespace(game='fallout4', worldspace_name='commonwealth',
                                   can_scan=True, exporter=exe, data_dir=base / 'Data',
                                   frozen_members=store, cache_stats=dict(asset_hits=0, extracted=0,
                                                                         package_hits=0, ba2_ms=0))
            roster = base / 'roster'; roster.write_bytes(b'refr-00000001 example.nif')
            texture = 'textures/example.dds'
            material = 'materials/example.bgsm'
            payload = b'compressed payload'

            def extract(dest, names, workers):
                for name in names:
                    target = dest / name
                    target.parent.mkdir(parents=True, exist_ok=True)
                    target.write_bytes(b'DDS ' + payload if name == texture else b'BGSM')

            def native(_exe, argv):
                if '--collect-missing' in argv:
                    missing = [n for n in (texture, material) if not (mirror / n).is_file()]
                    Path(argv[argv.index('--collect-missing')+1]).write_text(json.dumps(dict(
                        schema='bgs-scene-missing-assets/v1', complete=not missing,
                        skipped=[], missing_assets=missing)))
                    return {'ok': True, '_returncode': 3 if missing else 0}
                package = Path(argv[argv.index('--out')+1]); package.mkdir()
                (package / 'scene.json').write_bytes(b'{}')
                (package / 'surface.bc').write_bytes((mirror / texture).read_bytes()[4:])
                return {'ok': True}

            index = SimpleNamespace(found={texture, material}, ensure_grouped=extract)
            with patch.object(build, 'FREEZE_INDEX', index, create=True), \
                    patch.object(build.W, '_exporter_payload', side_effect=native) as export:
                for step in ('cold', 'warm'):
                    work = base / step; work.mkdir()
                    scene, skipped = build.export_package(args, work, work, root, mirror, roster, base / 'source')
                    self.assertEqual((scene.parent / 'surface.bc').read_bytes(), payload)
                    self.assertFalse(skipped)
                    self.assertTrue((store / material).is_file())
                    self.assertFalse((store / texture).exists())
                    if step == 'cold':
                        marker = next((store / 'classic-packages').glob('*/complete.json'))
                        os.utime(marker, (1, 1))
                        export.reset_mock()
            self.assertGreater(marker.stat().st_mtime, 1)
            self.assertEqual(args.cache_stats['package_hits'], 1)
            export.assert_not_called()


if __name__ == '__main__':
    unittest.main()
