import { afterEach, describe, expect, it } from "vitest";
import { mkdtempSync, mkdirSync, rmSync, utimesSync, writeFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { join } from "node:path";

import { frozenCacheKey, frozenCacheRoot, leaseExteriorMembers, materializeAssetRoot, pruneFrozenCache, tryLeaseCacheEntry } from "../../src/zero-config.js";

const sessionRecord = (overrides: Record<string, unknown> = {}) => ({
  schema: "xedit-session-registry/v1",
  sessionId: "xs_aaaaaaa1",
  daemonPid: 1111,
  gameMode: "SkyrimSE",
  dataPath: "C:\\Games\\Data",
  pluginsFile: "C:\\Games\\plugins.txt",
  launchMode: "stock-owned-edit",
  ...overrides,
});

describe("frozen asset cache", () => {
  it("keys the same session and asset set to the same entry, independent of list order and case", () => {
    const left = frozenCacheKey("skyrim-se-classic", sessionRecord(), ["meshes/b.nif", "Meshes/A.NIF"]);
    const right = frozenCacheKey("skyrim-se-classic", sessionRecord(), ["meshes/a.nif", "meshes/b.nif"]);
    expect(left).toBe(right);
    expect(left).toMatch(/^[0-9a-f]{20}$/);
  });

  it("separates sessions, games and Data directories", () => {
    const base = frozenCacheKey("skyrim-se-classic", sessionRecord(), ["meshes/a.nif"]);
    expect(frozenCacheKey("skyrim-se-classic", sessionRecord({ sessionId: "xs_bbbbbbb2" }), ["meshes/a.nif"])).toBe(base);
    expect(frozenCacheKey("skyrim-ng", sessionRecord(), ["meshes/a.nif"])).not.toBe(base);
    expect(frozenCacheKey("skyrim-se-classic", sessionRecord({ dataPath: "D:\\Other\\Data" }), ["meshes/a.nif"])).not.toBe(base);
  });

  const scratch = fileURLToPath(new URL("../../../../.dsh/artifacts/task-270-tests/", import.meta.url));
  const roots: string[] = [];
  const setup = () => {
    mkdirSync(scratch, { recursive: true });
    const work = mkdtempSync(join(scratch, "frozen-"));
    roots.push(work);
    return work;
  };
  afterEach(() => roots.splice(0).forEach(path => rmSync(path, { recursive: true, force: true })));
  const now = Date.now();
  const hour = 60 * 60 * 1000;
  const oldest = `xs_aaaaaaa1-${"a".repeat(20)}`;
  const recent = `xs_bbbbbbb2-${"b".repeat(20)}`;
  const fixture = (work: string, name: string, accessMs: number) => {
    const dir = join(frozenCacheRoot(work), name);
    mkdirSync(dir, { recursive: true });
    writeFileSync(join(dir, "model.nif"), "mock-nif");
    writeFileSync(join(dir, ".complete.json"), "{}");
    utimesSync(join(dir, ".complete.json"), 0, accessMs / 1000);
    return dir;
  };

  it("refuses to silently render a modded session with Stock assets", async () => {
    const work = setup();
    await expect(materializeAssetRoot({ python: "must-not-launch", assetsEngineSrc: work, workRoot: work,
      sessionKey: "sc_1234", game: "skyrim-se-classic", nifs: ["meshes/a.nif"],
      session: sessionRecord({ launchMode: "mo2", moRoot: work }) })).rejects.toThrow(/publish its instance root and profile/);
  });

  it("gives newly missing sessions an hour, but expires old orphans even below capacity", () => {
    const work = setup();
    const orphan = fixture(work, oldest, now - 4 * hour);
    const live = fixture(work, recent, now - 4 * hour);
    const liveIds = new Set(["xs_bbbbbbb2"]);
    expect(pruneFrozenCache(work, liveIds, { now })).toEqual([]);
    expect(pruneFrozenCache(work, liveIds, { now: now + hour + 1 })).toEqual([oldest]);
    expect(existsSync(orphan)).toBe(false);
    expect(existsSync(live)).toBe(true);
  });

  it("evicts the least recently used idle entry over the byte cap, even on a live xEdit session", () => {
    const work = setup();
    const old = fixture(work, oldest, now - 5000);
    const hot = fixture(work, recent, now);
    const foreign = fixture(work, "not-a-cache-key", now - hour);
    const live = new Set(["xs_aaaaaaa1", "xs_bbbbbbb2"]);
    expect(pruneFrozenCache(work, live, { maxBytes: 11, now })).toEqual([oldest]);
    expect(existsSync(old)).toBe(false);
    expect(existsSync(hot)).toBe(true);
    expect(existsSync(foreign)).toBe(true);
  });

  it("does not evict an entry leased by an in-flight export", () => {
    const work = setup();
    const path = fixture(work, oldest, now - hour);
    const release = tryLeaseCacheEntry(path);
    expect(release).toBeTypeOf("function");
    try {
      expect(tryLeaseCacheEntry(path)).toBeUndefined();
      expect(pruneFrozenCache(work, new Set(), { maxBytes: 0, now })).toEqual([]);
      expect(existsSync(path)).toBe(true);
    } finally { release?.(); }
    expect(pruneFrozenCache(work, new Set(), { maxBytes: 0, now })).toEqual([oldest]);
  });

  it("reuses stock members across xEdit sessions and invalidates when an archive changes", () => {
    const work = setup();
    const dataPath = join(work, "Data");
    mkdirSync(dataPath);
    const archive = join(dataPath, "Test.ba2");
    writeFileSync(archive, "first");
    const first = sessionRecord({ dataPath });
    const second = sessionRecord({ dataPath, sessionId: "xs_ccccccc3" });
    const original = leaseExteriorMembers(work, "starfield", first)!;
    writeFileSync(join(original.root, "member"), "authored");
    expect(leaseExteriorMembers(work, "starfield", second)).toBeUndefined();
    expect(pruneFrozenCache(work, new Set(), { maxBytes: 0 })).not.toContain(original.root);
    original.release();
    const warm = leaseExteriorMembers(work, "starfield", second)!;
    expect(warm.root).toBe(original.root);
    expect(existsSync(join(warm.root, "member"))).toBe(true);
    warm.release();
    writeFileSync(archive, "a different revision and size");
    const changed = leaseExteriorMembers(work, "starfield", first)!;
    expect(changed.root).not.toBe(original.root);
    expect(existsSync(join(changed.root, "member"))).toBe(false);
    changed.release();
  });

  it("is a no-op when no cache directory exists yet", () => {
    const work = setup();
    expect(pruneFrozenCache(work, new Set())).toEqual([]);
  });
});
