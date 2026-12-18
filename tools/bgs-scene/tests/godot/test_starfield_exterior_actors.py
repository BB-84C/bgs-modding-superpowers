import sys
from pathlib import Path
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[2]/'scripts'))
import exterior_job_build as B


class StarfieldExteriorActors(unittest.TestCase):
    def test_resident_and_finite_do_not_duplicate_or_ground_actor_parts(self):
        import starfield_exterior_actors as actors
        ref=dict(formId='00112233',signature='ACHR',base=dict(signature='NPC_',formId='00334455'),
                 position=dict(present=True,x=105.,y=301.,z=25.),rotation=dict(x=0.,y=0.,z=90.))
        rows=[ref,dict(ref,formId='00000012',initiallyDisabled=True),dict(ref,formId='00000013',deleted=True),
              dict(ref,formId='00000014',position=dict(x=-1.,y=99.,z=34.)),
              dict(ref,formId='00000015',signature='REFR')]
        class Wire:
            def call(self,command,args):
                return dict(ok=True,result=dict(references=rows))
        captured=[]
        static=B.roster_from_pipe(Wire(),'Starfield.esm','0001251B',(1,2),(1,3),actor_refs=captured,actor_cell_units=100)
        self.assertTrue(all(r['refr']=='00000015' for r in static))
        self.assertEqual(captured,[ref])
        self.assertEqual(actors.in_grid(captured+captured,(1,2,1,3)),[ref])
        self.assertEqual(actors.in_grid(rows,(-1,0,-1,0)),[rows[3]])
        self.assertEqual(actors.in_grid(captured,(1,2,1,2)),[])
