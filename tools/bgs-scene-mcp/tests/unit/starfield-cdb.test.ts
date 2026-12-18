import { expect, it, vi } from "vitest";
import { existsSync, mkdirSync, mkdtempSync, renameSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { tmpdir } from "node:os";
import { pruneFrozenCache, resolveViewCdb } from "../../src/zero-config.js";

function scene() {
  const workRoot = mkdtempSync(join(tmpdir(), "scene-cdb-"));
  const dataPath = join(workRoot, "Data");
  mkdirSync(dataPath);
  writeFileSync(join(dataPath, "Starfield - Materials.ba2"), "archive");
  const extract = async (_exe: string, _input: string, out: string) => {
    mkdirSync(join(out, "materials"));
    writeFileSync(join(out, "materials", "materialsbeta.cdb"), "BETH0000");
  };
  return { workRoot, dataPath, game: "starfield", extract, archiveTool: "unused" };
}

it("keeps a cold CDB alive during periodic eviction until the view releases it", async () => {
  const options = scene();
  let release = () => {};
  try {
    const cdb = await resolveViewCdb({ ...options, retain: (done: () => void) => { release = done; } });
    const sweep = () => pruneFrozenCache(options.workRoot, new Set(), { maxBytes: 0 });
    expect(sweep()).toEqual([]);
    expect(existsSync(cdb!.path)).toBe(true);
    release();
    expect(sweep()).toHaveLength(1);
  } finally { release(); rmSync(options.workRoot, {recursive:true, force:true}); }
});

it("isolates a concurrent view rather than reusing an unleased CDB path", async () => {
  const options = scene();
  const privateRoot = join(options.workRoot, "parallel-view");
  mkdirSync(privateRoot);
  let release = () => {};
  try {
    const shared = await resolveViewCdb({ ...options, retain: done => { release = done; } });
    const other = await resolveViewCdb({ ...options, privateRoot });
    expect(other?.path).toContain(privateRoot);
    expect(other?.sha256).toBe(shared?.sha256);
    release();
    pruneFrozenCache(options.workRoot, new Set(), { maxBytes: 0 });
    expect(existsSync(shared!.path)).toBe(false);
    expect(existsSync(other!.path)).toBe(true);
  } finally { release(); rmSync(options.workRoot, {recursive:true, force:true}); }
});

it("retries a transient Windows publish denial and names a persistent one", async () => {
  const options = scene();
  const denied = () => { throw Object.assign(new Error("sharing violation"), { code: "EPERM" }); };
  try {
    const publish = vi.fn(denied as (from: string, to: string) => void).mockImplementationOnce(denied).mockImplementationOnce(renameSync);
    const cdb = await resolveViewCdb({ ...options, publish });
    expect(publish).toHaveBeenCalledTimes(2);
    expect(existsSync(cdb!.path)).toBe(true);
    writeFileSync(join(options.dataPath, "Starfield - Materials.ba2"), "changed");
    await expect(resolveViewCdb({ ...options, publish: denied })).rejects.toThrow(/CDB.*EPERM.*cdb-/);
  } finally { rmSync(options.workRoot, {recursive:true, force:true}); }
});

it("identifies an already-present incomplete target instead of masking it as a lock", async () => {
  const options = scene();
  try {
    const first = await resolveViewCdb(options);
    rmSync(first!.path);
    await expect(resolveViewCdb(options)).rejects.toThrow(/incomplete.*cdb-/i);
  } finally { rmSync(options.workRoot, {recursive:true, force:true}); }
});

it("uses explicit CDB unchanged and only auto-resolves Starfield sessions", async () => {
  const extract = vi.fn();
  const options = { workRoot: "unused", archiveTool: "unused", extract };
  expect(await resolveViewCdb({ ...options, game: "starfield", explicit: "explicit.cdb" }))
    .toEqual({ source: "explicit", path: "explicit.cdb" });
  expect(await resolveViewCdb({ ...options, game: "fallout4", dataPath: "unused" })).toBeUndefined();
  expect(extract).not.toHaveBeenCalled();
});

it("extracts exactly one archive member and invalidates the cache when archive bytes change", async () => {
  const root = mkdtempSync(join(tmpdir(), "scene-cdb-"));
  const dataPath = join(root, "Data");
  mkdirSync(dataPath);
  const archive = join(dataPath, "Starfield - Materials.ba2");
  const extract = vi.fn(async (_tool: string, path: string, out: string) => {
    expect(path).toBe(archive);
    mkdirSync(dirname(join(out, "materials", "materialsbeta.cdb")), { recursive: true });
    writeFileSync(join(out, "materials", "materialsbeta.cdb"), Buffer.from("BETH\x08\0\0\0test body"));
  });
  try {
    const options = { workRoot: root, game: "starfield", dataPath, archiveTool: "bgs-archive", extract };
    await expect(resolveViewCdb(options)).rejects.toThrow("Materials.ba2");
    writeFileSync(archive, "version A");
    const one = await resolveViewCdb(options);
    expect(one).toMatchObject({ source: "auto", archive, cached: false, sha256: expect.stringMatching(/^[a-f0-9]{64}$/) });
    expect(one?.path).toContain("frozen-cache");
    expect(await resolveViewCdb(options)).toMatchObject({ path: one?.path, cached: true });
    expect(extract).toHaveBeenCalledTimes(1);
    writeFileSync(archive, "version B");
    expect((await resolveViewCdb(options))?.path).not.toEqual(one?.path);
    expect(extract).toHaveBeenCalledTimes(2);
  } finally { rmSync(root, { recursive: true, force: true }); }
});
