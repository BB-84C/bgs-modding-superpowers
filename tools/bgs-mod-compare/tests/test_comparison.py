import unittest
from pathlib import Path
import tempfile
import numpy as np
from PIL import Image

from comparison import decode_ids, compare, references, read_frame


def encoded(values, flip=0):
    labels = np.array(values, dtype=np.int32)
    return np.stack([(((labels >> shift) & 63) ^ flip) * 3 + 60 for shift in (0, 6, 12)], axis=-1).astype('uint8')


def checksum(first):
    return (((first - 60) // 3) ^ 32) * 3 + 60


class ComparisonTests(unittest.TestCase):
    def test_ids_reject_unmarked_background_and_blend(self):
        first = encoded([[1, 8, 9000, 102501, 20, 3]])
        other = checksum(first)
        other[0, 4] = first[0, 4]
        other[0, 5, 2] = 0
        self.assertEqual(decode_ids(first, other, 102501).tolist(), [[1, 8, 9000, 102501, 0, 0]])

    def test_dynamic_slots_are_not_record_edits(self):
        def roster(form, slot):
            return references([{'fileName':'Trees.esp', 'loadOrderFileId':slot}], [
                {'signature':'REFR', 'formId':form, 'position':{'x':3}, 'base':{}, 'sourceFile':'Trees.esp'}])
        self.assertEqual(set(roster('FE00188A', 'FE:001')), set(roster('FE00588A', 'FE:005')))
        self.assertEqual(set(roster('0300088A', '03')), set(roster('0500088A', '05')))

    def test_surface_pixel_union_and_attribution(self):
        off = {'pixels':np.zeros((1, 7, 3), dtype=np.uint8), 'ids':np.array([[1,1,2,3,3,0,0]]),
               'draws':{1:('a', ['x.nif']), 2:('b', []), 3:('c', ['p.dds','x.nif'])},
               'refs':{'a':{'position':[0]}, 'b':{}, 'c':{}},
               'assets':{'x.nif':{'mod':'base','sha256':'1'},'p.dds':{'mod':'base','sha256':'0'}}}
        on = {'pixels':np.full_like(off['pixels'], 50), 'ids':np.array([[1,2,3,4,4,0,0]]),
              'draws':{1:('a', ['x.nif']),2:('a', ['x.nif']),3:('d',[]),4:('c',['x.nif','p.dds'])},
              'refs':{'a':{'position':[5]}, 'd':{},'c':{}},
              'assets':{'x.nif':{'mod':'M','sha256':'2'},'p.dds':{'mod':'M','sha256':'3'}}}
        on['pixels'][0,-1] = 1
        report, heat = compare(off, on, 'M', 8)
        self.assertEqual(report['changed_pixels'], 6)
        self.assertEqual(report['unattributed_pixels'], 1)
        self.assertEqual([(x['path'],x['pixels']) for x in report['assets']], [('x.nif',4), ('p.dds',2)])
        self.assertEqual({x['record']:x['change'] for x in report['records']}, {'a':'moved','b':'removed','d':'added'})
        self.assertEqual(report['records'][0]['pixels'],2)
        self.assertEqual(heat.shape,(1,7,3))
        self.assertEqual(heat[0,-1].tolist(), [0,0,0])

    def test_mismatched_frames_rejected(self):
        with self.assertRaisesRegex(ValueError,'resolution'):
            compare({'pixels':np.zeros((1,2,3))},{'pixels':np.zeros((2,1,3))},'M',8)

    def test_colliding_short_form_ids_never_guessed(self):
        with tempfile.TemporaryDirectory() as tmp:
            import json
            folder = Path(tmp)
            Image.new('RGB', (2,1)).save(folder/'colour.png')
            first = encoded([[1,2]])
            Image.fromarray(first).save(folder/'ids.png');Image.fromarray(checksum(first)).save(folder/'check.png')
            (folder/'draws.json').write_text(json.dumps([['refr-000123',[]],['refr-01000123',[]]]))
            refs = {'A:000123':{'form':'00000123'}, 'B:000123':{'form':'01000123'}}
            result = read_frame(folder,refs,{})
            self.assertIsNone(result['draws'][1][0]); self.assertEqual(result['draws'][2][0],'B:000123')


if __name__ == '__main__':
    unittest.main()
