"""Optional, read-only GPU diagnostics for the already selected Godot device."""
import csv
import json
import ntpath
import os
from pathlib import Path
import re
import shutil
import subprocess
import uuid


CODE = 'gpu_memory_unavailable'
MIB = 1024 * 1024
# Use the bundled read-only DXGI inventory, never a binary relative to a scene
# or an untrusted --product-root. Godot's ordinal is NOT an NVML ordinal.
INVENTORY = Path(__file__).resolve().parents[1] / 'bin' / 'bgs-scene-worker-native.exe'
_RUN = dict(stdin=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=True,
            creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0), timeout=2)
_PROBE_ERRORS = (OSError, subprocess.SubprocessError, ValueError, TypeError, KeyError, csv.Error)


def _selected_adapter(layout, index, name):
    if not INVENTORY.is_file():
        return None
    root = layout['session_dir']
    output = root / ('gpu-' + uuid.uuid4().hex + '.json')
    try:
        subprocess.run([str(INVENTORY), '--mode', 'inventory', '--owned-root', str(root), '--out', str(output)],
                       stdout=subprocess.DEVNULL, **_RUN)
        orders = json.loads(output.read_bytes())['data']['orders']
    finally:
        output.unlink(missing_ok=True)
    order = orders['high_performance']
    if not order['available']:
        order = orders['enum_adapters1']
    if not order['complete']:
        return None
    return next((a for a in order['adapters'] if a['index'] == index and a['name'] == name
                 and a['flags'] == 0 and a['vendor_id'] == 0x10de), None)


def _smi(query):
    executable = shutil.which('nvidia-smi')
    if not executable:
        raise FileNotFoundError('nvidia-smi')
    return subprocess.run([executable, query, '--format=csv,noheader,nounits'], stdout=subprocess.PIPE,
                          encoding='utf-8', errors='replace', **_RUN).stdout


def _processes(device_uuid):
    rows = _smi('--query-compute-apps=gpu_uuid,pid,process_name')
    found = {}
    for row in csv.reader(rows.splitlines(), skipinitialspace=True):
        if len(row) < 3 or row[0].strip() != device_uuid or not row[1].strip().isdecimal():
            continue
        pid = int(row[1])
        # Some drivers do not quote commas in an executable's parent path.
        name = ntpath.basename(','.join(row[2:]).strip().strip('"'))[:128]
        if 0 < pid <= 0xffffffff and name and name.isprintable():
            found[pid] = name
    # The stream controller retains only 8 KiB of stderr. Keep this sample
    # bounded even when ensure_ascii expands non-ASCII process names.
    result, budget = [], 3072
    for pid, name in sorted(found.items())[:32]:
        row = {'name': name, 'pid': pid}
        budget -= len(json.dumps(row, ensure_ascii=True)) + 2
        if budget < 0:
            break
        result.append(row)
    return result


def _snapshot(layout, request, *, readback):
    try:
        adapter = _selected_adapter(layout, request['adapterIndex'], request['deviceName'])
        if not adapter:
            return {}
        text = _smi('--query-gpu=index,uuid,pci.bus_id,name,memory.free,pci.device_id,pci.sub_device_id')
        matches = []
        for row in csv.reader(text.splitlines(), skipinitialspace=True):
            if len(row) != 7 or row[3].strip() != adapter['name']:
                continue
            if int(row[5], 16) == (adapter['device_id'] << 16 | adapter['vendor_id']) and int(row[6], 16) == adapter['subsystem_id']:
                matches.append(row)
        # Identical physical tuples, unreadable or mixed inventories: no guess.
        if len(matches) != 1:
            return {}
        _, device_uuid, pci, _, free, _, _ = (v.strip() for v in matches[0])
        if not (free.isdecimal() and re.fullmatch(r'GPU-[\da-f-]+', device_uuid, re.I)
                and re.fullmatch(r'[\da-f]{4,8}:[\da-f]{2}:[\da-f]{2}\.\d', pci, re.I)):
            return {}
        free = int(free)
    except _PROBE_ERRORS:
        return {}
    sample = {'pciBusId': pci, 'freeMiB': free}
    if readback or free < request['requiredMiB']:
        try:
            sample['processes'] = _processes(device_uuid)
        except _PROBE_ERRORS:
            pass  # A missing process table does not erase a measured shortage.
    return sample


def payload_bytes(counts):
    if not isinstance(counts, dict):
        return 0
    def size(key):
        n = counts.get(key)
        return n if type(n) is int and 0 < n < 2**53 else 0
    return size('texture_bytes') + size('geometry_bytes') or size('payload_bytes')


def exterior_payload(job):
    # Only use the already declared package manifests. Never traverse the
    # paths or resources referenced by their contents for a memory estimate.
    pins = job.get('packages') or ([job['package']] if 'package' in job else [])
    total = 0
    for pin in pins:
        try:
            path = Path(pin['path'])
            if path.name != 'scene.json' or not path.is_absolute() or not 0 < pin['bytes'] <= 64 * MIB:
                continue
            with path.open('rb') as source:
                raw = source.read(pin['bytes'] + 1)
            if len(raw) == pin['bytes']:
                doc = json.loads(raw)
                if isinstance(doc, dict):
                    total += payload_bytes(doc.get('counts'))
        except (OSError, ValueError, KeyError, TypeError, RecursionError):
            continue
    return total


def request(index, name, config, payload=0, *, streaming=False):
    if type(index) is not int or index < 0 or not name:
        return None
    resolution = config.get('resolution') or {}
    aa = config.get('antialiasing') or {}
    if not isinstance(resolution, dict) or not isinstance(aa, dict):
        return None
    samples = aa.get('msaa_samples', 0)
    width, height = resolution.get('width'), resolution.get('height')
    if not all(type(n) is int and 0 < n <= 8192 for n in (width, height)) or samples not in (0, 2, 4, 8):
        return None
    # Mirror scene_capture_config.gd's capture estimate. Add one copy of the
    # known geometry and texture payload, NOT the CPU working-set budget.
    capture = 256 * MIB + (16 * max(1, samples) + 32) * width * height
    # Streaming packages do not exist yet. Reserve a modest near-window working
    # set (below the ~2 GiB seen on the first populated Starfield frame).
    if streaming:
        payload = max(payload, 1024 * MIB)
    return dict(adapterIndex=index, deviceName=name, requiredMiB=(capture + payload + MIB - 1) // MIB)


def diagnostic(layout, plan, phase):
    if not plan:
        return None
    sample = _snapshot(layout, plan, readback=phase == 'readback')
    if phase == 'preflight' and sample.get('freeMiB', plan['requiredMiB']) >= plan['requiredMiB']:
        return None
    detail = dict(plan, phase=phase, freeMiB=None, processes=None)
    detail.update(sample)
    return detail


def describe(detail):
    device = f"GPU {detail['adapterIndex']} ({detail['deviceName']}"
    if detail.get('pciBusId'):
        device += ', PCI ' + detail['pciBusId']
    why = ('insufficient free video memory' if detail['phase'] == 'preflight' else
           'Godot frame readback failed; video memory may be exhausted')
    free = str(detail['freeMiB']) + ' MiB' if detail['freeMiB'] is not None else 'unknown'
    message = f"{device}): {why}. Free: {free}; estimated need: {detail['requiredMiB']} MiB."
    if detail.get('processes'):
        message += ' GPU processes: ' + ', '.join(f"{p['name']} (PID {p['pid']})" for p in detail['processes']) + '.'
    return message + ' Retry when more memory is available on this adapter.'


def readback_failed(reason, layout):
    # Exit 74 is shared by unrelated PNG, drawing and publication failures.
    # A resident log can contain *previous* recoverable readback failures:
    # a current explicit non-image rejection takes precedence over those.
    if isinstance(reason, dict) and reason.get('code') not in (
            None, 'renderer_exit', 'image', 'capture_image', 'viewport_readback_empty'):
        return False
    evidence = [str(reason)]
    for key in ('log', 'stderr', 'stdout'):
        if key not in layout:
            continue
        try:
            with layout[key].open('rb') as stream:
                stream.seek(max(0, stream.seek(0, os.SEEK_END) - 16384))
                evidence.append(stream.read(16384).decode('utf-8', 'replace'))
        except OSError:
            pass
    text = '\n'.join(evidence)
    return (('!tmp_buffer' in text and 'texture_get_data' in text)
            or 'viewport_readback_empty' in text or 'Empty/wrong real viewport image' in text
            or 'exterior view failed: image' in text or 'capture_image' in text
            or bool(re.search(r'''["']code["']\s*:\s*["']image["']''', text)))
