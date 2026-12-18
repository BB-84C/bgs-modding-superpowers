import { afterEach, describe, expect, it } from "vitest";
import { mkdtempSync, mkdirSync, rmSync, utimesSync, writeFileSync, existsSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { join } from "node:path";

import { frozenCacheKey, frozenCacheRoot, leaseActorCache, leaseExteriorMembers, materializeAssetRoot, pruneFrozenCache, tryLeaseCacheEntry } from "../../src/zero-config.js";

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

  const scratch = process.env.BGS_SCENE_TEST_ROOT || fileURLToPath(new URL("../../../../.dsh/artifacts/task-270-tests/", import.meta.url));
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

  it("evicts a cold package, not a recently used sibling or a complete tile in the same stock root", () => {
    const work = setup();
    const name = `stock-${"c".repeat(64)}`;
    const root = join(frozenCacheRoot(work), name);
    const cold = join(root, "classic-packages", "1".repeat(64));
    const hot = join(root, "classic-packages", "2".repeat(64));
    const tile = join(root, "decoded-lod", "fallout4", "a".repeat(24), "commonwealth.4.-8.-4");
    for (const path of [cold, hot, tile]) {
      mkdirSync(path, { recursive: true });
      writeFileSync(join(path, "payload"), "12345678");
      writeFileSync(join(path, path === tile ? "page.json" : "complete.json"), "{}");
    }
    writeFileSync(join(root, ".complete.json"), "{}");
    utimesSync(join(cold, "complete.json"), 0, (now - 5000) / 1000);
    const release = tryLeaseCacheEntry(root)!;
    try {
      expect(pruneFrozenCache(work, new Set(), { maxBytes: 1, now })).toEqual([]);
      expect(existsSync(join(cold, "payload"))).toBe(true);
    } finally { release(); }
    pruneFrozenCache(work, new Set(), { maxBytes: 22, now });
    expect(existsSync(cold)).toBe(false);
    expect(existsSync(join(hot, "payload"))).toBe(true);
    expect(existsSync(join(tile, "page.json"))).toBe(true);
    expect(existsSync(join(root, ".complete.json"))).toBe(true);
  });

  it("trims only cold MO2 members under the profile lease before its index", () => {
    const work = setup();
    const name = `mo2-${"e".repeat(20)}`;
    const root = join(frozenCacheRoot(work), name);
    const members = join(root, "members");
    const index = join(root, `mo2-assets-index-${"a".repeat(16)}.json.gz`);
    const cold = `${"a".repeat(64)}.${"b".repeat(64)}`;
    const hot = `${"c".repeat(64)}.${"d".repeat(64)}`;
    mkdirSync(members, { recursive: true });
    writeFileSync(join(root, ".complete.json"), "{}");
    writeFileSync(index, "12345");
    writeFileSync(join(members, cold), "1234");
    writeFileSync(join(members, hot), "1234");
    utimesSync(index, 0, (now - 8000) / 1000);
    utimesSync(join(members, cold), 0, (now - 5000) / 1000);
    utimesSync(join(members, hot), 0, (now - 1000) / 1000);
    const release = tryLeaseCacheEntry(root)!;
    try {
      expect(pruneFrozenCache(work, new Set(), { maxBytes: 0, now })).toEqual([]);
      expect(existsSync(join(members, cold))).toBe(true);
    } finally { release(); }
    expect(pruneFrozenCache(work, new Set(), { maxBytes: 11, now })).toEqual([`${name}/members/${cold}`]);
    expect(existsSync(index)).toBe(true);
    expect(existsSync(join(members, hot))).toBe(true);
    expect(existsSync(join(root, ".complete.json"))).toBe(true);
    expect(pruneFrozenCache(work, new Set(), { maxBytes: 11, now })).toEqual([]);
    pruneFrozenCache(work, new Set(), { maxBytes: 0, now });
    expect(existsSync(index)).toBe(false);
    expect(existsSync(join(members, hot))).toBe(false);
  });

  it("reuses actor data only within the same leased xEdit generation", () => {
    const work = setup();
    const session = sessionRecord({ launchMode: 'mo2', readySince: now });
    const first = leaseActorCache(work, session, 'fallout4')!;
    expect(leaseActorCache(work, session, 'fallout4')).toBeUndefined();
    expect(leaseActorCache(work, { ...session, launchMode: 'stock-owned-edit' }, 'fallout4')).toBeUndefined();
    expect(leaseActorCache(work, { ...session, sessionId: '../outside' }, 'fallout4')).toBeUndefined();
    writeFileSync(join(first.root, 'appearances.json'), 'test');
    expect(pruneFrozenCache(work, new Set(), { maxBytes: 0 })).toEqual([]);
    first.release();
    const warm = leaseActorCache(work, session, 'fallout4')!;
    expect(warm.root).toBe(first.root);
    warm.release();
    for (const update of [{ readySince: now + 1 }, { daemonPid: 42 }, { sessionId: 'xs_bbbbbbb2' }]) {
      const other = leaseActorCache(work, { ...session, ...update }, 'fallout4')!;
      expect(other.root).not.toBe(first.root);
      other.release();
    }
    pruneFrozenCache(work, new Set(), { maxBytes: 0 });
    expect(existsSync(first.root)).toBe(false);
  });

  it("is a no-op when no cache directory exists yet", () => {
    const work = setup();
    expect(pruneFrozenCache(work, new Set())).toEqual([]);
  });
});
