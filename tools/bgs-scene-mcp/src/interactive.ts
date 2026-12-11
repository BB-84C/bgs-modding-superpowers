/**
 * Interactive-session helpers: camera conveniences and record-batch construction.
 *
 * These are deliberately pure so the MCP tool surface can be tested without a
 * worker or a daemon; the index handler only wires them to the worker CLI.
 */
import type { Camera } from "./worker.js";

export type Vec3 = [number, number, number];

/** Decode one IEEE-754 f32 stored as 8 big-endian hex digits by xEdit leaves. */
export function decodeF32(bits: string): number {
  const value = Buffer.from(bits, "hex").readFloatBE(0);
  return value;
}

export interface RefrFields {
  path: string;
  bits: string;
}

/** REFR translation from the seven placement leaves (first three are X/Y/Z). */
export function positionFromFields(fields: RefrFields[]): Vec3 {
  const byPath = new Map(fields.map((field) => [field.path, field.bits]));
  const read = (path: string): number => {
    const bits = byPath.get(path);
    if (typeof bits !== "string" || !/^[0-9a-fA-F]{8}$/.test(bits)) throw new Error(`REFR leaf ${path} is missing from the roster`);
    return decodeF32(bits);
  };
  return [read("DATA\\Position\\X"), read("DATA\\Position\\Y"), read("DATA\\Position\\Z")];
}

const sub = (left: Vec3, right: Vec3): Vec3 => [left[0] - right[0], left[1] - right[1], left[2] - right[2]];
const add = (left: Vec3, right: Vec3): Vec3 => [left[0] + right[0], left[1] + right[1], left[2] + right[2]];
const scale = (value: Vec3, factor: number): Vec3 => [value[0] * factor, value[1] * factor, value[2] * factor];
const length = (value: Vec3): number => Math.hypot(value[0], value[1], value[2]);
const normalize = (value: Vec3): Vec3 => {
  const magnitude = length(value);
  if (magnitude === 0 || !Number.isFinite(magnitude)) throw new Error("camera direction has zero length");
  return scale(value, 1 / magnitude);
};

/** Default three-quarter view direction used when no previous camera exists. */
const DEFAULT_BACK = normalize([0.72, 0.62, 0.31]);

/**
 * Frame one world position: keep the current camera's viewing direction and
 * distance, move the look-at point onto the object. `zOffset` lifts the aim to the
 * object's visual centre (a REFR origin is at its base, not its middle).
 */
export function framePosition(position: Vec3, current?: Camera, zOffset = 45, fallbackDistance = 220): Camera {
  const direction = current ? normalize(sub(current.eye, current.look_at)) : DEFAULT_BACK;
  const distance = current ? Math.max(40, length(sub(current.eye, current.look_at))) : fallbackDistance;
  const lookAt: Vec3 = [position[0], position[1], position[2] + zOffset];
  const eye = add(lookAt, scale(direction, distance));
  return { eye, look_at: lookAt, up: current?.up ?? [0, 0, 1], span: current?.span ?? 180 };
}

export interface OrbitRequest {
  yaw?: number;
  pitch?: number;
  distance?: number;
}

/** Rotate the eye around the look-at point (degrees), optionally changing distance. */
export function orbitCamera(current: Camera, request: OrbitRequest): Camera {
  const offset = sub(current.eye, current.look_at);
  const radius = length(offset);
  // Spherical coordinates around +Z; yaw rotates in the XY plane, pitch lifts Z.
  const horizontal = Math.hypot(offset[0], offset[1]);
  let yaw = Math.atan2(offset[1], offset[0]);
  let pitch = Math.atan2(offset[2], horizontal);
  if (typeof request.yaw === "number" && Number.isFinite(request.yaw)) yaw += (request.yaw * Math.PI) / 180;
  if (typeof request.pitch === "number" && Number.isFinite(request.pitch)) pitch += (request.pitch * Math.PI) / 180;
  const limit = Math.PI / 2 - 0.02;
  pitch = Math.max(-limit, Math.min(limit, pitch));
  const nextRadius = typeof request.distance === "number" && Number.isFinite(request.distance) && request.distance > 0
    ? request.distance
    : radius;
  const eye: Vec3 = [
    current.look_at[0] + nextRadius * Math.cos(pitch) * Math.cos(yaw),
    current.look_at[1] + nextRadius * Math.cos(pitch) * Math.sin(yaw),
    current.look_at[2] + nextRadius * Math.sin(pitch),
  ];
  return { eye, look_at: current.look_at, up: current.up, span: current.span };
}

export interface MoveRequest {
  right?: number;
  up?: number;
  forward?: number;
}

/** Translate the camera rig in its own frame (forward = eye→look_at). */
export function moveCamera(current: Camera, request: MoveRequest): Camera {
  const forward = normalize(sub(current.look_at, current.eye));
  const right = normalize([
    forward[1] * current.up[2] - forward[2] * current.up[1],
    forward[2] * current.up[0] - forward[0] * current.up[2],
    forward[0] * current.up[1] - forward[1] * current.up[0],
  ]);
  const up = normalize([
    right[1] * forward[2] - right[2] * forward[1],
    right[2] * forward[0] - right[0] * forward[2],
    right[0] * forward[1] - right[1] * forward[0],
  ]);
  let delta: Vec3 = [0, 0, 0];
  if (typeof request.right === "number" && Number.isFinite(request.right)) delta = add(delta, scale(right, request.right));
  if (typeof request.up === "number" && Number.isFinite(request.up)) delta = add(delta, scale(up, request.up));
  if (typeof request.forward === "number" && Number.isFinite(request.forward)) delta = add(delta, scale(forward, request.forward));
  return { eye: add(current.eye, delta), look_at: add(current.look_at, delta), up: current.up, span: current.span };
}

/** Deduplicate stable form locators while preserving the order requested by the caller. */
export function mergeRecordSelectors(requested: string[], previouslyApplied: string[]): string[] {
  const unique = new Map<string, string>();
  for (const selector of [...requested, ...previouslyApplied]) {
    const parts = /^(.+):(?:0x)?([0-9a-f]{1,8})$/i.exec(selector.trim());
    if (!parts) throw new Error(`Expected FILE:FORMID, got ${selector}`);
    const file = parts[1].trim();
    const form = parts[2].toUpperCase().padStart(8, "0");
    const key = `${file.toLowerCase()}:${form}`;
    if (!unique.has(key)) unique.set(key, `${file}:${form}`);
  }
  return [...unique.values()];
}

export interface RosterRecord {
  file: string;
  formId: string;
  instance_id?: string;
  fields?: RefrFields[];
}

export interface RecordUpdateBatch {
  schema: "bgs-scene-record-updates/v1";
  expected_state_revision: number;
  updates: Array<{
    instance_id: string;
    record: { file: string; formId: string };
    fields: RefrFields[];
  }>;
}

/** Build one `bgs-scene-record-updates/v1` batch from freshly read REFR leaves. */
export function buildRecordBatch(records: RosterRecord[], expectedStateRevision: number): RecordUpdateBatch {
  if (!Array.isArray(records) || records.length === 0) throw new Error("apply_records needs at least one record");
  const updates = records.map((record) => {
    const fields = record.fields;
    if (!Array.isArray(fields) || fields.length !== 7) {
      throw new Error(`record ${record.file}:${record.formId} does not carry the seven placement leaves`);
    }
    const instanceId = record.instance_id ?? `refr-${record.formId.slice(-6)}`;
    return {
      instance_id: instanceId,
      record: { file: record.file, formId: record.formId.toUpperCase() },
      fields,
    };
  });
  return { schema: "bgs-scene-record-updates/v1", expected_state_revision: expectedStateRevision, updates };
}

/** True when the selector names a record rather than a literal camera vector. */
export function isRecordSelector(value: unknown): value is string {
  return typeof value === "string" && (value.includes(":") || /^[0-9a-fA-F]{1,8}$/.test(value.trim()));
}
