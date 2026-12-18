import hashlib
import json
import sys
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import starfield_cache as cache


class StarfieldCacheTests(unittest.TestCase):
    def setUp(self):
        owner = tempfile.TemporaryDirectory()
        self.addCleanup(owner.cleanup)
        self.root = Path(owner.name)
        self.data = self.root / 'Data'; self.data.mkdir()
        self.store = self.root / 'members'; self.store.mkdir()
        self.file = self.data / 'Test.esm'; self.file.write_bytes(b'first')
        self.exe = self.root / 'export.exe'; self.exe.write_bytes(b'first executable')
        self.args = SimpleNamespace(frozen_members=self.store, data_dir=self.data, file='Test.esm',
                                    worldspace='00000123', xedit_pid=99, exporter=self.exe)
        self.files = [dict(name='Test.esm',loadOrder=0,modified=False,isEditable=False)]

    def test_record_stamp_rejects_edits_and_discriminates_plugin_and_wrld_revision(self):
        state = lambda: cache.record_stamp(self.args,self.files,{'file':'Test.esm','formId':self.args.worldspace})
        one = state(); self.assertIsNotNone(one)
        self.files[0]['modified']=True; self.assertIsNone(state())
        self.files[0]['modified']=False; self.files[0]['isEditable']=True; self.assertIsNone(state())
        self.files[0]['isEditable']=False; self.file.write_bytes(b'second revision'); self.assertNotEqual(state(),one)
        two = state(); self.args.worldspace='00000456'; self.assertNotEqual(state(),two)

    def test_geometry_and_dds_recipe_roundtrip_then_corruption_misses(self):
        source = self.root/'source'; source.mkdir()
        path = source/'textures/a.dds'; path.parent.mkdir(); path.write_bytes(b'HEADpayload')
        package = self.root/'package'; package.mkdir(); (package/'geometry').mkdir();(package/'textures').mkdir()
        files=[]
        for file_id, rel, data in [('s0-vertices','geometry/s0.vertices.bin',b'example'),('tex-t0','textures/t0.bc',b'payload')]:
            (package/rel).write_bytes(data)
            files.append(dict(file_id=file_id,path=rel,bytes=len(data),sha256=hashlib.sha256(data).hexdigest()))
        scene=dict(files=files,sources=[dict(source_id='src0',logical_path='textures/a.dds')],
                   textures=[dict(file_id='tex-t0',source_id='src0',mips=[dict(source_offset_bytes=4,bytes=7)])])
        (package/'scene.json').write_text(json.dumps(scene))
        key=cache.digest('batch'); archive=self.store/key
        cache.save_part(archive,package,dict(native_export_s=17.0),[])
        self.assertFalse((archive/'textures/t0.bc').exists())
        restored=self.root/'restored'
        self.assertIsNotNone(cache.load_part(archive,source,restored))
        for row in files:self.assertEqual((package/row['path']).read_bytes(),(restored/row['path']).read_bytes())
        path.write_bytes(b'HEADchanged')
        self.assertIsNone(cache.load_part(archive,source,self.root/'invalid'))
        self.assertFalse((self.root/'invalid').exists())

    def test_loose_replacement_invalidates_missing_and_existing_inputs(self):
        one=cache.loose_stamp(self.data,['meshes/a.nif']); p=self.data/'meshes/a.nif';p.parent.mkdir();p.write_bytes(b'1')
        two=cache.loose_stamp(self.data,['meshes/a.nif']);self.assertNotEqual(one,two)
        p.write_bytes(b'2'); self.assertNotEqual(two,cache.loose_stamp(self.data,['meshes/a.nif']))
        with self.assertRaises(ValueError):cache.loose_stamp(self.data,['../export.exe'])


if __name__ == '__main__':unittest.main()
