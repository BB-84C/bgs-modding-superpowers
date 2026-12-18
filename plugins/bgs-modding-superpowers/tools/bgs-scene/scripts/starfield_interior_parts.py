"""Byte-aware parts for Starfield interiors; no plugin parsing or GPU state here."""
from collections import deque
import json

from exterior_job_build import (STARFIELD_INPUT_SPILL, STARFIELD_PACKAGE_INPUT_BYTES,
                                manifest_overflow, route_starfield_spill, split_manifest_batch)

# Individual packages retain the native 512 MiB input limit. Only the set can
# exceed the ordinary one-package totals. The worker loads the parts serially.
MAX_PARTS = 16
MAX_PAYLOAD = 5 * 1024**3
MAX_WORKING = 16 * 1024**3


def plan(instances, assets, sizes, *, cdb_bytes, byte_cap=STARFIELD_PACKAGE_INPUT_BYTES,
         max_instances=4096, max_models=4096):
    """Count each actual source once per part, including the shared explicit CDB.

    Keep all repeated placements of a model together where possible. A model
    larger than half the net input allowance gets an isolated part, so its
    textures cannot evict the room shell or any characters sharing that room.
    """
    if not 0 <= cdb_bytes < byte_cap or not 1 <= max_instances <= 4096 or not 1 <= max_models <= 4096:
        raise ValueError('Invalid interior part budget')
    groups, identities = {}, set()
    for instance in instances:
        key = instance['refr'].casefold()
        if key in identities:
            raise ValueError('Duplicate interior instance: ' + key)
        identities.add(key)
        groups.setdefault(instance['logical'], []).append(instance)
    batches, current, files = [], [], set()
    used, models = cdb_bytes, 0

    def flush():
        nonlocal current, files, used, models
        if current:
            batches.append(current)
        current, files, used, models = [], set(), cdb_bytes, 0

    for logical, rows in groups.items():
        edges = assets[logical]
        size = sum(sizes.get(path, 0) for path in edges)
        private = size > (byte_cap - cdb_bytes) // 2
        extra = sum(sizes.get(path, 0) for path in edges - files)
        if current and (private or models >= max_models or used + extra > byte_cap
                        or len(current) + len(rows) > max_instances):
            flush()
            extra = size
        for start in range(0, len(rows), max_instances):
            if start:
                flush()
                extra = size
            current.extend(rows[start:start + max_instances])
            used += extra
            files.update(edges)
            models += 1
        if private:
            flush()
    flush()
    return batches


def discover_batches(instances, discover, root, *, cdb_bytes, max_instances, max_models):
    """Read one representative of each model; no per-placement asset rescans."""
    unique = {r['logical']: r for r in instances}
    span = min(max_models, max_instances)
    if span < 1:
        raise ValueError('Invalid interior discovery limit')
    items = list(unique.values())
    inventory = {}
    for i, start in enumerate(range(0, len(items), span)):
        report = discover(i, items[start:start + span])
        for model, paths in report.get('model_assets', {}).items():
            inventory[model] = set(paths)
    if unique.keys() != inventory.keys():
        raise ValueError('Incomplete model dependency inventory')
    sizes = {}
    for edges in inventory.values():
        for path in edges:
            if path in sizes:
                continue
            if ('\\' in path or ':' in path or any(p in ('', '.', '..') for p in path.split('/'))):
                raise ValueError('Invalid interior dependency path')
            file = root / path
            sizes[path] = file.stat().st_size if file.is_file() else 0
    return plan(instances, inventory, sizes, cdb_bytes=cdb_bytes,
                max_instances=max_instances, max_models=max_models)


def account(doc, manifest_bytes, totals):
    """Mirror the validator's conservative producer/consumer maximum per part."""
    counts = doc['counts']
    meters = {b['name']: b['observed'] for b in doc['budgets']}
    payload = counts['payload_bytes'] + manifest_bytes
    consumer = (2 * counts['geometry_bytes'] + 3 * counts['texture_bytes'] + 8 * manifest_bytes
                + meters['working_set_headroom_bytes'])
    working = max(consumer, meters['working_set_estimate_bytes'])
    totals['payload_bytes'] += payload
    totals['working_set_estimate_bytes'] += working
    totals.update(payload_limit=MAX_PAYLOAD, working_set_limit=MAX_WORKING)
    if totals['payload_bytes'] > MAX_PAYLOAD or totals['working_set_estimate_bytes'] > MAX_WORKING:
        raise ValueError('Interior aggregate exceeds the resident budget: ' + json.dumps(totals))
    return dict(input_bytes=meters['unique_input_bytes'], manifest_bytes=manifest_bytes,
                payload_bytes=payload, working_set_estimate_bytes=working)


def publish(batches, export, *, degraded=None):
    """Retry only manifest refusals and actual source-byte spill. Publish once.

    A failed native preflight leaves no output. Successful input-byte spill
    keeps the package and requeues only its skipped models under a new index.
    """
    pending = deque((b, False) for b in batches)
    index = 0
    while pending:
        if index + len(pending) > MAX_PARTS:
            raise ValueError(f'Starfield interior needs more than {MAX_PARTS} parts')
        batch, fallback = pending.popleft()
        payload = export(index, batch, fallback)
        if not payload.get('ok'):
            error = payload.get('error') or {}
            overflow = manifest_overflow(payload)
            context = error.get('context') or {}
            # Native draw admission reports the number already charged and
            # the next model's demand, not the eventual total. Bisect rather
            # than treating that partial count as a manifest measurement.
            if (len(batch) > 1 and error.get('code') == 'resource_limit'
                    and error.get('message') == 'Scene aggregate draw budget exceeded'
                    and all(type(context.get(k)) is int for k in ('used', 'requested', 'limit'))
                    and 0 <= context['used'] <= context['limit'] < context['used'] + context['requested']):
                cut = len(batch) // 2
                pending.appendleft((batch[cut:], False))
                pending.appendleft((batch[:cut], False))
                continue
            if overflow and len(batch) > 1:
                split = split_manifest_batch(batch, overflow)
                pending.extendleft((part, False) for part in reversed(split))
                continue
            skipped = (error.get('context') or {}).get('skipped') or []
            budget_skip = any(s.partition(':')[2].startswith((STARFIELD_INPUT_SPILL, 'resource_limit:Lit object'))
                              for s in skipped)
            if not fallback and (budget_skip or overflow) and len({r['logical'] for r in batch}) == 1:
                pending.appendleft((batch, True))
                continue
            # An isolated unsupported model can occupy a whole planned part.
            # No package exists in that case: retain the native skip evidence,
            # then reuse this index (and the first part's light list). Never
            # suppress a partial ledger, a budget refusal or an empty room.
            if (degraded is not None and (index or pending) and skipped
                    and error.get('code') == 'unsupported_feature'
                    and error.get('message') == 'Every model in the roster was skipped'):
                notes = [s.split(':', 2) for s in skipped]
                if (all(len(row) == 3 and row[1] in ('unsupported_format', 'unsupported_feature',
                                                    'missing_asset', 'malformed_input') for row in notes)
                        and {row[0] for row in notes} == {r['logical'] for r in batch}):
                    degraded.extend(dict(logical_nif=path, reason=reason, detail=detail[:200],
                                         instances=sum(r['logical'] == path for r in batch))
                                    for path, reason, detail in notes)
                    continue
            raise ValueError(f'Interior part {index} failed: ' + json.dumps(error)[:850])
        data = payload['data']
        budget = next((b for b in data.get('budgets', []) if b['name'] == 'unique_input_bytes'), None)
        owned, carry, skipped = route_starfield_spill(batch, data.get('skipped', []), budget)
        if carry:
            pending.appendleft((carry, False))
            data['skipped'] = skipped
        yield index, owned, payload, fallback
        index += 1
