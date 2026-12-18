import { describe, expect, it } from 'vitest';
import { streamRecordUpdate } from '../../src/exterior-stream.js';

const row = { grid: [3, 3], cell: '0000DBC1', land: '0000F4C0', sourceFile: 'Patch.esp', previousSourceFile: 'Fallout4.esm' };

describe('resident LAND updates', () => {
  it('forwards only the xEdit terrain write locators under a trusted stream mode', () => {
    expect(streamRecordUpdate({ affected: [row], session: 'sc_example' }, true))
      .toEqual({ affected: [row], allow_land: true });
    expect(() => streamRecordUpdate({ affected: [row], allow_land: true }, false)).toThrow(/owned-edit/);
  });
  it('keeps existing placed-reference updates, including on read-only and BTD streams', () => {
    expect(streamRecordUpdate({ records: ['A.esm:1234'], allow_land: true }, false)).toEqual({ records: ['A.esm:1234'] });
    expect(streamRecordUpdate({ records: ['Patch.esp:0000F4C0'] }, true)).toEqual({ records: ['Patch.esp:0000F4C0'], allow_land: true });
  });
  it('rejects user payloads, rebinds, mixed selections, unbounded grids and ambiguous inputs', () => {
    for (const args of [{ affected: [row], batch: {} }, { affected: [row], batchPath: 'inject.json' },
      { affected: [row], xeditSession: 'xs_other' }, { affected: [row], records: ['B.esm:12'] },
      { affected: [{...row, heights: []}] }, { affected: [null] }, { affected: null }, { affected: [] },
      { affected: Array(17).fill(row) }, { affected: [{ ...row, grid: [0.1, 0] }] },
      { affected: [{ ...row, grid: [0, 32768] }] }, { affected: [{ ...row, land: '1' }] },
      { affected: [{ ...row, sourceFile: '../Patch.esp' }] }]) {
      expect(() => streamRecordUpdate(args, true)).toThrow();
    }
  });
});
