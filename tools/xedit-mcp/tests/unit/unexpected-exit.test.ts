import { describe, expect, it } from 'vitest';
import type { AuditRecord } from '../../src/audit.js';
import { XeditSessionRuntime } from '../../src/runtime.js';
import { makeMockAdapter } from '../fixtures/daemon-mock.js';

function attach() {
  const events: AuditRecord[] = [];
  let exit!: (info: { exitCode: number; exitedAt: string }) => void;
  let released = false;
  const rt = new XeditSessionRuntime({id: 'xs_observe', audit: {append: async row => { events.push(row); }},
    observeExit: (_pid, _ticks, notify) => { exit = notify; return () => { released = true; }; }});
  const adapter = makeMockAdapter({
    'system.describe': () => ({ gameMode: 'Fallout4' }),
    'system.capabilities': () => ({ contractVersion: '0.49', commands: ['records.get'], supports: {} }),
    'files.list': () => ({ files: ['Fallout4.esm'] }),
    'session.get_dirty_state': () => ({ dirty: false, dirtyFiles: [], unsavedChangeCount: 0 }),
    'records.get': () => ({ formId:'0000003C' }),
  });
  const signal = () => exit({exitCode: -33, exitedAt:'2026-12-13T15:00:00.000Z'});
  rt.adopt({ pid: process.pid, createdUtcTicks:'639301000000000000', adapter, stop: async () => signal(), waitForExit: async () => true },
    {launchMode:'stock-read-only',gameMode:'Fallout4',launcherPath:'C:\\Fixture\\xEdit.exe',clientScript:'C:\\Fixture\\launcher.ps1',dataPath:'C:\\Fixture\\Data'});
  return { rt, events, signal, released: () => released };
}

describe('terminal daemon evidence', () => {
  it('keeps the last command and native reply without logging its payload', async () => {
    const {rt, signal, events} = attach();
    await rt.handleTool('xedit_call',{command:'records.get',args:{file:'Fallout4.esm',formId:'0000003C'}});
    signal(); signal();
    const status = JSON.parse((await rt.handleTool('xedit_status',{})).content[0].text);
    expect(status.data.unexpectedExit).toMatchObject({exitCode:-33,exitedAt:'2026-12-13T15:00:00.000Z',lastCommand:'records.get',receipt:'ok'});
    const failures=events.filter(e=>e.code==='unexpected_exit');
    expect(failures).toHaveLength(1);
    expect(failures[0]).toMatchObject({sessionId:'xs_observe',daemonPid:process.pid,unexpectedExit:status.data.unexpectedExit});
    expect(JSON.stringify(failures)).not.toContain('Fallout4.esm');
  });
  it('does not report a normal stop as a failure and closes its observer', async () => {
    const {rt,events,signal,released}=attach();
    await rt.handleTool('xedit_stop',{session:rt.id});
    signal();
    expect(released()).toBe(true);
    expect(rt.statusFields()).not.toHaveProperty('unexpectedExit');
    expect(events.some(e=>e.code==='unexpected_exit')).toBe(false);
  });
});
