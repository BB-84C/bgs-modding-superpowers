"""Finite package delivery over the exterior stream request/ACK mailbox.

Like the moving LAND window, each request is written atomically under a
call-owned directory and names the next positive sequence. The renderer owns
admission and ACK; only the producer can release its native package directory.
"""
import os
from pathlib import Path
import re
import shutil
import time


class PackageDelivery:
    def __init__(self, control, build, timeout):
        self.control = Path(control)
        self.build = Path(build).resolve()
        self.timeout = timeout
        self.seq = 0

    def request(self, **message):
        # Import lazily so the product worker can also use the path checks.
        import bgs_scene_worker as W
        self.seq += 1
        W.write_atomic_json(self.control / f'request-{self.seq}.json', dict(seq=self.seq, **message))
        ack = self.control / f'{self.seq}.json'
        deadline = time.monotonic() + self.timeout
        while time.monotonic() < deadline:
            if ack.is_file():
                result = W.read_json(ack)
                if result.get('ok') is not True or result.get('seq') != self.seq:
                    raise ValueError(f'Invalid exterior package acknowledgement: {result}')
                return result
            time.sleep(.05)
        raise TimeoutError(f'Exterior renderer did not acknowledge package sequence {self.seq}')

    def mount(self, pin):
        scene = Path(pin['path']).resolve(strict=True)
        if (scene.parent.parent != self.build or scene.name != 'scene.json'
                or not re.fullmatch(r'package-[0-9]+(?:-spill-[0-9]+)?', scene.parent.name)):
            raise ValueError('Refusing to release a package outside the owned build')
        # The exporter has exited this native publication, so the sampler cannot
        # open a staging-directory handle and race Windows' atomic rename.
        total = sum(entry.stat().st_size for directory, _, files in os.walk(scene.parent)
                    for name in files if (entry := Path(directory) / name).is_file())
        part = scene.parent.name
        acknowledged = self.request(op='update', mount={part: {'packages': [pin]}})
        if acknowledged.get('mounted') != part or acknowledged.get('sha256') != pin['sha256']:
            raise ValueError(f'Exterior consumer did not acknowledge exact package {part}')
        shutil.rmtree(scene.parent)
        return {'sequence': self.seq, 'released': True, 'packageBytes': total,
                'mountedPlacements': acknowledged['placements']}

    def finish(self):
        self.request(op='frame', mounted_packages=self.seq)
