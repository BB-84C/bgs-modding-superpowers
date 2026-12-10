import { describe, expect, it } from "vitest";
import { mkdtempSync, mkdirSync, writeFileSync, existsSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

import { frozenCacheKey, frozenCacheRoot, pruneFrozenCache } from "../../src/zero-config.js";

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

  it("prunes entries whose xEdit session is gone and keeps live ones", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-cache-"));
    const cache = frozenCacheRoot(work);
    mkdirSync(join(cache, "xs_live0001-deadbeef"), { recursive: true });
    mkdirSync(join(cache, "xs_gone0002-cafebabe"), { recursive: true });
    writeFileSync(join(cache, "xs_live0001-deadbeef", ".complete.json"), "{}", "utf8");
    const removed = pruneFrozenCache(work, new Set(["xs_live0001"]));
    expect(removed).toEqual(["xs_gone0002-cafebabe"]);
    expect(existsSync(join(cache, "xs_live0001-deadbeef"))).toBe(true);
    expect(existsSync(join(cache, "xs_gone0002-cafebabe"))).toBe(false);
  });

  it("is a no-op when no cache directory exists yet", () => {
    const work = mkdtempSync(join(tmpdir(), "scene-cache-empty-"));
    expect(pruneFrozenCache(work, new Set())).toEqual([]);
  });
});
