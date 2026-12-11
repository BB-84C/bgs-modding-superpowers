import { expect, it, vi } from "vitest";
import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join } from "node:path";
import { tmpdir } from "node:os";
import { resolveViewCdb } from "../../src/zero-config.js";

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
