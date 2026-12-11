import { describe, expect, it } from "vitest";

import {
  buildRecordBatch,
  mergeRecordSelectors,
  decodeF32,
  framePosition,
  isRecordSelector,
  moveCamera,
  orbitCamera,
  positionFromFields,
} from "../../src/interactive.js";

const bits = (value: number) => {
  const buffer = Buffer.alloc(4);
  buffer.writeFloatBE(value, 0);
  return buffer.toString("hex").toUpperCase();
};

const leaves = (x: number, y: number, z: number) => [
  { path: "DATA\\Position\\X", bits: bits(x) },
  { path: "DATA\\Position\\Y", bits: bits(y) },
  { path: "DATA\\Position\\Z", bits: bits(z) },
  { path: "DATA\\Rotation\\X", bits: bits(0) },
  { path: "DATA\\Rotation\\Y", bits: bits(0) },
  { path: "DATA\\Rotation\\Z", bits: bits(0) },
  { path: "XSCL", bits: bits(1) },
];

describe("interactive camera and batch helpers", () => {
  it("decodes xEdit f32 leaves back to numbers", () => {
    expect(decodeF32(bits(-23.5934143))).toBeCloseTo(-23.5934143, 5);
  });

  it("reads the REFR translation out of the seven leaves", () => {
    expect(positionFromFields(leaves(10, 20, -30))).toEqual([10, 20, -30]);
    expect(() => positionFromFields([{ path: "DATA\\Position\\X", bits: "00000000" }])).toThrow(/missing/);
  });

  it("frames a position while keeping the current view direction and distance", () => {
    const current = { eye: [100, -100, 50] as [number, number, number], look_at: [0, 0, 0] as [number, number, number], up: [0, 0, 1] as [number, number, number], span: 180 };
    const framed = framePosition([400, 500, -250], current, 45);
    expect(framed.look_at).toEqual([400, 500, -205]);
    const distance = Math.hypot(framed.eye[0] - framed.look_at[0], framed.eye[1] - framed.look_at[1], framed.eye[2] - framed.look_at[2]);
    const before = Math.hypot(100, -100, 50);
    expect(distance).toBeCloseTo(before, 6);
  });

  it("orbits around the look-at point without moving it", () => {
    const start = { eye: [100, 0, 0] as [number, number, number], look_at: [0, 0, 0] as [number, number, number], up: [0, 0, 1] as [number, number, number], span: 120 };
    const turned = orbitCamera(start, { yaw: 90 });
    expect(turned.look_at).toEqual([0, 0, 0]);
    expect(turned.eye[0]).toBeCloseTo(0, 6);
    expect(turned.eye[1]).toBeCloseTo(100, 6);
    const closer = orbitCamera(start, { distance: 50 });
    expect(Math.hypot(closer.eye[0], closer.eye[1], closer.eye[2])).toBeCloseTo(50, 6);
  });

  it("translates the camera rig in its own frame", () => {
    const start = { eye: [0, 0, 100] as [number, number, number], look_at: [0, 100, 100] as [number, number, number], up: [0, 0, 1] as [number, number, number], span: 120 };
    const moved = moveCamera(start, { forward: 25, right: 10 });
    expect(moved.eye).toEqual([10, 25, 100]);
    expect(moved.look_at).toEqual([10, 125, 100]);
  });

  it("builds a valid bgs-scene-record-updates/v1 batch", () => {
    const batch = buildRecordBatch([
      { file: "Skyrim.esm", formId: "10e323", fields: leaves(1, 2, 3) },
    ], 7);
    expect(batch.schema).toBe("bgs-scene-record-updates/v1");
    expect(batch.expected_state_revision).toBe(7);
    expect(batch.updates[0].instance_id).toBe("refr-10e323");
    expect(batch.updates[0].record.formId).toBe("10E323");
    expect(batch.updates[0].fields).toHaveLength(7);
    expect(() => buildRecordBatch([{ file: "Skyrim.esm", formId: "00000001", fields: [] }], 0)).toThrow(/seven/);
  });

  it("refreshes previously applied placements when rebinding without duplicating requests", () => {
    expect(mergeRecordSelectors(["Skyrim.esm:14", "SKYRIM.ESM:0x15"], ["skyrim.esm:00000014", "Update.esm:15"]))
      .toEqual(["Skyrim.esm:00000014", "SKYRIM.ESM:00000015", "Update.esm:00000015"]);
    expect(mergeRecordSelectors([], ["Skyrim.esm:14"])).toEqual(["Skyrim.esm:00000014"]);
    expect(() => mergeRecordSelectors(["Skyrim.esm:xyz"], [])).toThrow(/FILE:FORMID/);
  });

  it("recognises record selectors", () => {
    expect(isRecordSelector("Skyrim.esm:0010E323")).toBe(true);
    expect(isRecordSelector("000133C6")).toBe(true);
    expect(isRecordSelector([1, 2, 3])).toBe(false);
    expect(isRecordSelector("not a form")).toBe(false);
  });
});
