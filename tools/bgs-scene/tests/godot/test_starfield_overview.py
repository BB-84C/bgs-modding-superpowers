"""Snapshot identity, multi-CELL coverage, and BTD overview framing."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import Mock

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'scripts'))
import starfield_overview as overview


def snapshot(folder):
    buf = bytearray()
    def emit(row):
        buf.extend(json.dumps(row).encode() + b'\n')
    emit(dict(type='header', schema=overview.SCHEMA, file='Starfield.esm', worldspace='0001251B',
              cellSize=100, rotationUnit='degrees', editorId='NewAtlantis', plugins=[]))
    cells = []
    def entry(form, x):
        return dict(formId=form, signature='REFR', base=dict(modelLogical='meshes/test.nif', signature='STAT'),
                    position=dict(present=True, x=x, y=25, z=15))
    for i in range(3):
        start = len(buf)
        marker = dict(type='cell', formId='%08X' % (16+i), persistent=i==2, deleted=False)
        if i != 2:
            marker['grid'] = [0,0]
        emit(marker)
        emit(entry('%08X' % (1+i), [50,75,-.5][i]))
        cells.append(dict(marker, byteOffset=start, byteLength=len(buf)-start, count=1))
    rnam = len(buf)
    for form, x in [('00000001',0),('00000003',-1),('00000003',0)]:
        emit(dict(type='rnam', coverage=[x,0], ref=dict(formId=form), winner=dict(deleted=False,initiallyDisabled=False)))
    offset = len(buf)
    emit(dict(type='index', cells=cells, rnamOffset=rnam, rnamLength=offset-rnam, rnamCount=3,extraCount=0))
    emit(dict(type='end', indexOffset=offset, cells=3, placements=3))
    path = folder/'placements-00000000-0000-0000-0000-000000000001.ndjson'
    path.write_bytes(buf)
    return dict(schema=overview.SCHEMA, path=str(path), sha256=hashlib.sha256(buf).hexdigest(), bytes=len(buf),
                cells=3, placements=3, rnam=3, extra=0, indexOffset=offset)


class OverviewTests(unittest.TestCase):
    def test_full_snapshot_never_loses_an_overlapping_cell_or_double_counts_rnam(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp)
            doc = snapshot(path)
            rows, stats = overview.read_snapshot(path, doc, 'Starfield.esm','0001251B')
            self.assertEqual(set(rows), {'00000001','00000002','00000003'})
            self.assertEqual(stats['grid_cells'], 1)
            self.assertEqual(stats['persistent_segments'], 1)
            selected, summary = overview.select(rows, stats, (-1,0,0,0))
            self.assertEqual({r['formId'] for r in selected}, {'00000001','00000003'})
            self.assertEqual(summary['placement_cells'],2)
            self.assertEqual(summary['authored_cells'],2)
            self.assertEqual(summary['rnam_coverages'],3)

    def test_wrong_world_truncation_and_outside_root_fail(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            doc=snapshot(root)
            for args in [(root,doc,'00000001'),(root,dict(doc,bytes=doc['bytes']-1),'0001251B'),
                         (root/'elsewhere',doc,'0001251B'),(root,dict(doc,sha256='0'*64),'0001251B')]:
                with self.assertRaises(ValueError):
                    overview.read_snapshot(args[0],args[1],'Starfield.esm',args[2])

    def test_all_eligible_far_ids_survive_the_full_detail_split(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=Path(tmp)
            entries, stats = overview.read_snapshot(root, snapshot(root), 'Starfield.esm','0001251B')
            for i in range(4, 901):
                form = '%08X' % i
                entries[form] = dict(entries['00000001'],formId=form)
                stats['coverage'].append((form,(0,0)))
            selected, summary = overview.select(entries,stats,(-1,0,0,0))
            self.assertEqual(len(selected),899)
            self.assertEqual(summary['selected_large'],899)
            self.assertEqual(summary['omitted_by_budget'],0)
            self.assertEqual(selected[0]['formId'],'00000003')  # more covered cells

    def test_native_budget_promotes_bounds_only_leaves_even_outside_the_cutoff(self):
        unique = [{'logical':'near'} for _ in range(overview.MAX_NATIVE_REFERENCES)]
        far = [{'logical':key} for key in ('slot3','rock','broken','near')]
        models = {'slot3':{'lod_faces':48},'rock':{'lod_faces':0,'bound_faces':12},'near':{'lod_faces':24}}
        self.assertEqual(overview.native_candidates(unique+far,models), unique+far[1:])

    def test_proxy_uses_model_transform_once_and_bounds_when_mesh_is_bad(self):
        import struct
        shape = dict(matrix=[1,0,0,12,0,1,0,-18,0,0,1,-43.5,0,0,0,1],
                     positions=[[0,0,0],[1,0,0],[0,1,0]],indices=[0,1,2],slot=3,
                     bounds=[0,0,0,1,1,1])
        proxy = overview.model_proxy([shape])
        self.assertEqual(proxy['faces'],1)
        self.assertEqual(proxy['lod_faces'],1)
        self.assertEqual(struct.unpack_from('<3f',proxy['blob']), (12.,-18.,-43.5))
        box = overview.model_proxy([dict(shape, positions=[],indices=[])])
        self.assertEqual(box['faces'],12)
        self.assertEqual(box['lod_faces'],0)
        self.assertEqual(box['vertices'],8)
        # Some shipped shapes mark an unset bounding box with FLT_MAX.
        missing = dict(shape, positions=[], indices=[], bounds=[3.402823466e38]*6)
        fallback = overview.model_proxy([missing, dict(shape,positions=[],indices=[])])
        self.assertEqual(fallback['vertices'],8)
        self.assertEqual(overview.model_proxy([dict(shape,bounds=missing['bounds'])])['lod_faces'],1)
        self.assertIsNone(overview.model_proxy([missing]))

    def test_north_up_camera_fits_portrait_and_landscape_in_metres(self):
        for width,height in [(1280,720),(720,1280)]:
            cam = overview.map_camera([-7,-7,6,6],width,height)
            self.assertEqual(cam['up'],[0,0,-1])
            self.assertEqual(cam['look_at'][::2],[0,0])
            self.assertGreaterEqual(cam['span']*min(1,width/height),1400)
            self.assertNotIn('fov',cam)

    def test_only_a_fresh_export_child_is_removed_on_success_or_bad_pin(self):
        import os
        from unittest.mock import patch
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, BGS_XEDIT_EXPORT_ROOT=tmp):
            root = Path(tmp)
            other = root/'other-session'
            other.mkdir()
            children = set()
            def call(command, args, **kwargs):
                if command == 'system.capabilities':
                    return {'ok':True, 'result':{'supports':{'worldExportPlacements':True}}}
                self.assertEqual(command,'world.export_placements')
                self.assertNotIn('grid',args)
                child=Path(args['out'])
                self.assertTrue(child.is_dir())
                self.assertEqual(child.parent,root)
                children.add(child)
                doc=snapshot(child)
                if len(children)==2:
                    doc['sha256']='0'*64
                return {'ok':True,'result':doc}
            pipe=Mock()
            pipe.call.side_effect=call
            overview.export(pipe,'Starfield.esm','0001251B')
            self.assertEqual(list(root.iterdir()),[other])
            with self.assertRaisesRegex(ValueError,'SHA mismatch'):
                overview.export(pipe,'Starfield.esm','0001251B')
            self.assertEqual(list(root.iterdir()),[other])
            self.assertEqual(len(children),2)

    def test_overview_opens_coarse_only_for_absent_or_failed_fine_families(self):
        import starfield_object_lod as lod
        from unittest.mock import patch
        prefix = 'meshes/lod/generated/composite/demo/'
        fine = prefix+'a_0_0_lod_2_cell0.nif'
        not_needed = prefix+'a_0_0_lod_3_cell0.nif'
        broken = prefix+'b_0_0_lod_2_cell0.nif'
        fallback = prefix+'b_0_0_lod_3_cell0.nif'
        far_only = prefix+'c_0_0_lod_3_cell0.nif'
        names = [fine,not_needed,broken,fallback,far_only]
        def decode(_exe,_root,name):
            if name == broken:
                raise ValueError('unreadable')
            return [dict(bounds=[0,0,1,1],z=[1,2],vertices=3,triangles=1,blob=bytes(72))]
        with tempfile.TemporaryDirectory() as tmp, patch.object(lod,'_decode',side_effect=decode) as calls:
            root = Path(tmp)
            pin = lod.build(root,root,'terrain/demo.btd',(0,0,0,0),names,lambda _:None,None,
                            overview_bounds=(-4,-4,4,4))
            doc=json.loads(Path(pin['path']).read_bytes())
            self.assertEqual({x.args[-1] for x in calls.call_args_list},set(names)-{not_needed})
            self.assertEqual({row['name'] for row in doc['rows']},{fine,fallback,far_only})
            self.assertEqual(doc['stats']['decodeFailures'],1)

    def test_independent_map_stages_overlap_and_join_on_failure(self):
        from threading import Event, get_ident
        main = get_ident()
        pending, complete = Event(), Event()
        def background():
            self.assertNotEqual(main, get_ident())
            pending.set()
            self.assertTrue(complete.wait(3))
            return 'index'
        def snapshot():
            self.assertEqual(main, get_ident())  # xEdit remains on the calling thread.
            self.assertTrue(pending.wait(3))
            complete.set()
            return 'placements'
        self.assertEqual(overview.overlap(snapshot, background), ('placements', 'index'))
        def broken_index():
            raise ValueError('composite decode failed')
        with self.assertRaisesRegex(ValueError, 'composite decode failed'):
            overview.overlap(lambda: 'snapshot', broken_index)
        done = Event()
        with self.assertRaisesRegex(ValueError, 'composite decode failed'):
            overview.overlap(broken_index, done.set)
        self.assertTrue(done.is_set())

    def test_unsupported_daemon_fails_before_file_write(self):
        pipe=Mock()
        pipe.call.return_value={'ok':True, 'result':{'supports':{}}}
        with self.assertRaisesRegex(ValueError,'world.export_placements'):
            overview.export(pipe,'Starfield.esm','0001251B')
        self.assertEqual(pipe.call.call_count,1)
