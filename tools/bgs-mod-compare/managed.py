"""Temporary-profile lifecycle for one comparison. No source-profile writes."""
from contextlib import asynccontextmanager
import hashlib
import os
from pathlib import Path
import re
import secrets
import shutil
import stat
import subprocess
import sys


def _selection(root):
    # Match the supervisor's exact-byte restore, not the MCP's current binding.
    # Refuse ambiguous selection even when there is no live organizer.
    ini = root/'ModOrganizer.ini'
    _ordinary(ini)
    sections = re.split(rb'(?mi)^[ \t]*\[([^\r\n\]]+)\][^\r\n]*', ini.read_bytes())
    general = [body for key, body in zip(sections[1::2], sections[2::2]) if key.lower() == b'general']
    values = re.findall(rb'(?mi)^[ \t]*selected_profile[ \t]*=[ \t]*([^\r\n]+)', general[0]) if len(general)==1 else []
    if len(values) != 1 or not values[0].strip():
        raise RuntimeError('Cannot verify ModOrganizer.ini selected_profile')
    return values[0]


def _name(value):
    if (not value or value.strip() != value or value.endswith('.') or
            re.search(r'[\x00-\x1f<>:"/\\|?*]', value)):
        raise ValueError(f'Not a single MO2 name: {value!r}')


def _ordinary(path):
    info = path.lstat()
    if path.is_symlink() or getattr(info, 'st_file_attributes', 0) & stat.FILE_ATTRIBUTE_REPARSE_POINT:
        raise ValueError(f'Refusing a linked profile entry: {path}')
    return info.st_dev, info.st_ino


def _profile_hash(root, *, source=False):
    _ordinary(root)
    rows = {}
    for folder, children, files in os.walk(root, onerror=lambda exc: (_ for _ in ()).throw(exc)):
        folder = Path(folder)
        for name in list(children):
            entry = folder / name
            _ordinary(entry)
            if name.casefold() in ('saves','logs','crashdumps') and source:
                # Older clone implementations skip these exact spellings only.
                if name not in ('saves','logs','crashDumps'):
                    raise ValueError('Cannot prove volatile directory would be skipped: ' + name)
                children.remove(name)
            elif name.casefold() == 'saves' and any(entry.iterdir()):
                raise ValueError('Unexpected saves in a disposable profile; retained for inspection')
        for name in files:
            path = folder/name
            _ordinary(path)
            if path.suffix.lower() in ('.ess', '.fos', '.sfs', '.skse', '.f4se'):
                raise ValueError('Found save data outside the skipped saves folder')
            if path.suffix.lower() != '.bak':
                rows[path.relative_to(root).as_posix()] = hashlib.sha256(path.read_bytes()).hexdigest()
    return rows


def guard(path):
    """Use the host's optional additional deletion guard. Never call a game-provided script."""
    guard_path = os.environ.get('BGS_COMPARE_PROFILE_GUARD')
    if guard_path:
        subprocess.run([sys.executable, '-B', guard_path, 'check', str(path)], timeout=90,
                       check=True, stdout=sys.stderr, creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))


def clean_clone(folder, name, receipt):
    if (not receipt or not re.fullmatch('bgs-compare-[a-f0-9]{32}', name) or folder.name != name or
            folder.parent.name != 'profiles' or folder != receipt['folder'] or
            folder.resolve(strict=True) != folder or _ordinary(folder.parent) != receipt['parent_id'] or
            _ordinary(folder) != receipt['folder_id']):
        raise ValueError('Refusing to remove an unowned or replaced clone')
    _profile_hash(folder)
    guard(folder)
    # Only the directory whose creation and file identity were witnessed by this process.
    if _ordinary(folder) != receipt['folder_id']:
        raise RuntimeError('Clone changed before cleanup')
    shutil.rmtree(folder)


def check_masters(files, removed):
    removed = {s.casefold() for s in removed}
    for row in files:
        if row['fileName'].casefold() not in removed and removed:
            deps = {name.casefold() for name in row['masters']} & removed
            if deps:
                raise RuntimeError(f"Cannot disable only this mod: {row['fileName']} requires {sorted(deps)}")


def compare_profile(before, after, mod):
    want = ['-' + mod if line == '+' + mod else line for line in before]
    if before.count('+' + mod) != 1 or after != want:
        raise ValueError('Clone has unexpected mod or priority changes')


async def _mutate(call, tool, path, **kwargs):
    plan = await call(tool, mode='plan', **kwargs)
    if [Path(p) for p in plan['affected_files']] != [path]:
        raise RuntimeError('Unexpected mutation target: ' + str(plan['affected_files']))
    if tool == 'mo2_clone_profile' and os.path.lexists(path):
        raise RuntimeError('Clone destination already in use')
    value = await call(tool, mode='apply', plan_id=plan['plan_id'], lease_token=plan['lease_token'])
    if value.get('plan_id') != plan['plan_id']:
        raise RuntimeError('Mutation acknowledgement mismatch')
    return value


async def _closed(call, name):
    status = await call('mo2_status', profile=name)
    if status.get('permission_ceiling') != 'full-control':
        raise PermissionError('Requires an authorized T3 full-control MO2 deployment for clone and toggle')
    if status['detection']['process_running'] is not False:
        raise RuntimeError('Close MO2 before comparing. Will not close an existing instance.')
    return status


@asynccontextmanager
async def temporary_profile(call, root, profile, mod=None):
    """Only launch the clone, never let MO2 itself write back to the source."""
    _name(profile)
    if mod is not None:
        _name(mod)
    root = Path(root).resolve(strict=True)
    profiles = root/'profiles'
    parent_id = _ordinary(profiles)
    original = profiles/profile
    binding = await call('mo2_session', mo2Root=str(root), profile=profile)
    if binding.get('state') != 'bound' or Path(binding['profileDir']) != original or binding.get('pipeConnected'):
        raise RuntimeError('Expected a closed portable MO2 instance with profiles under its root')
    await _closed(call, profile)
    initial_selection = _selection(root)
    original_hash = _profile_hash(original, source=True)
    if mod is not None:
        mods = (await call('mo2_modlist', profile=profile))['mods']
        selected = [row for row in mods if row['name']==mod and row['enabled'] and not row.get('is_separator')]
        if len(selected) != 1:
            raise ValueError('Expected one enabled mod with that exact name')
    name = 'bgs-compare-' + secrets.token_hex(16)
    folder = profiles/name
    value = await _mutate(call, 'mo2_clone_profile', folder, source=profile, target=name, include_saves=False)
    if value['cloned_from'] != profile or value['to'] != name or Path(value['dst_path']) != folder:
        raise RuntimeError('Unverified clone receipt; do not delete by path')
    receipt = dict(folder=folder, folder_id=_ordinary(folder), parent_id=parent_id)
    try:
        if _profile_hash(folder) != original_hash:
            raise RuntimeError('Source and cloned files disagree')
        binding = await call('mo2_session', mo2Root=str(root), profile=name)
        if binding.get('state') != 'bound' or Path(binding['profileDir']) != folder or binding.get('pipeConnected'):
            raise RuntimeError('Could not bind the clone offline')
        yield folder
    finally:
        await _closed(call, profile)
        if _selection(root) != initial_selection:
            raise RuntimeError(f'selected_profile not restored; retaining clone {name} for recovery')
        clean_clone(folder, name, receipt)
        if _profile_hash(original, source=True) != original_hash:
            raise RuntimeError('Source profile changed externally during comparison; no restore attempted')


async def experiment(call, root, profile, mod, shot):
    """Check the enabled state, then disable one mod in the disposable profile."""
    async with temporary_profile(call, root, profile, mod) as folder:
        name = folder.name
        on = await shot(folder, True)
        await _closed(call, name)
        modlist = folder/'modlist.txt'
        before = modlist.read_text(encoding='utf-8-sig').splitlines()
        await _mutate(call, 'mo2_toggle_mod', modlist, profile=name, name=mod, enabled=False)
        compare_profile(before, modlist.read_text(encoding='utf-8-sig').splitlines(), mod)
        # A duplicate plugin may fall back to an earlier mod. Do not suppress it.
        disappearing = []
        if on['plugins']:
            providers = await call('mo2_assets_resolve', profile=name,
                                   virtual_paths=on['plugins'], include_archives=True)
            missing = {path.casefold() for path in providers['missing']}
            disappearing = [plugin for plugin in on['plugins'] if plugin.casefold() in missing]
            check_masters(on['files'], disappearing)
            for plugin in disappearing:
                await _mutate(call, 'mo2_toggle_plugin', folder/'plugins.txt',
                              profile=name, name=plugin, enabled=False, also_hide_file=False)
        off = await shot(folder, False)
        # MO2 may rewrite the roster at startup or exit. Compare active mod
        # order after both launches; do not attribute a larger change to one mod.
        expected = [line for line in before if line.startswith('+') and line != '+' + mod]
        observed = [line for line in modlist.read_text(encoding='utf-8-sig').splitlines() if line.startswith('+')]
        if observed != expected:
            raise ValueError('Clone has unexpected enabled mods after launch')
        excluded = {p.casefold() for p in disappearing}
        def loaded(frame):
            return [row['fileName'].casefold() for row in frame['files']]
        if [p for p in loaded(on) if p not in excluded] != loaded(off):
            raise RuntimeError('Unexpected plugin roster drift; refusing attribution')
        return on, off
