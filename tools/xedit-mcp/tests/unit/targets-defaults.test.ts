import { describe, expect, it } from "vitest";
import { mkdtempSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

import { resolveSelection, resolveStockApproval } from "../../src/targets.js";

const CLIENT = "C:\\Fixture Workspace\\tools\\mo2-vfs-launcher\\xedit-client.ps1";

function makeData(files: string[]): string {
  const root = mkdtempSync(join(tmpdir(), "xedit-targets-"));
  const data = join(root, "Data");
  mkdirSync(data, { recursive: true });
  for (const file of files) writeFileSync(join(data, file), "");
  return data;
}

function env(overrides: Record<string, string> = {}): NodeJS.ProcessEnv {
  return {
    BGS_XEDIT_CLIENT_SCRIPT: CLIENT,
    BGS_XEDIT_ALLOWED_STOCK_ROOTS: "[]",
    BGS_XEDIT_STOCKSTATE: "",
    ...overrides,
  } as NodeJS.ProcessEnv;
}

describe("explicit launch target resolution", () => {
  it("defaults launcherPath to the host's trusted Stock executable", () => {
    const data = makeData(["Skyrim.esm", "Update.esm"]);
    const scratch = mkdtempSync(join(tmpdir(), "xedit-state-"));
    const resolved = resolveSelection(
      { launchMode: "stock-read-only", gameMode: "SkyrimSE", dataPath: data },
      env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe", BGS_XEDIT_STOCK_STATE_DIR: scratch }),
      CLIENT,
    );
    expect(resolved).not.toHaveProperty("error");
    expect((resolved as { launcherPath: string }).launcherPath.toLowerCase()).toBe("c:\\fixture workspace\\xedit.exe");
  });

  it("generates an official roster when pluginsFile is omitted", () => {
    const data = makeData(["Skyrim.esm", "Update.esm", "Dawnguard.esm", "HearthFires.esm", "Dragonborn.esm", "Other.esp"]);
    const scratch = mkdtempSync(join(tmpdir(), "xedit-state-"));
    const resolved = resolveSelection(
      { launchMode: "stock-read-only", gameMode: "SkyrimSE", dataPath: data },
      env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe", BGS_XEDIT_STOCK_STATE_DIR: scratch }),
      CLIENT,
    ) as { pluginsFile: string };
    expect(resolved.pluginsFile.toLowerCase()).toContain("generated-rosters");
    const roster = readFileSync(resolved.pluginsFile, "utf8");
    expect(roster).toContain("*Skyrim.esm");
    expect(roster).toContain("*Dragonborn.esm");
    expect(roster).not.toContain("Other.esp");
  });

  it("keeps an explicit pluginsFile untouched", () => {
    const data = makeData(["Skyrim.esm"]);
    const explicit = join(mkdtempSync(join(tmpdir(), "xedit-roster-")), "plugins.txt");
    writeFileSync(explicit, "*Skyrim.esm\r\n");
    const resolved = resolveSelection(
      { launchMode: "stock-owned-edit", gameMode: "SkyrimSE", dataPath: data, pluginsFile: explicit, iKnowWhatImDoing: true },
      env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe" }),
      CLIENT,
    ) as { pluginsFile: string };
    expect(resolved.pluginsFile.toLowerCase()).toBe(explicit.toLowerCase());
  });

  it("names the field that is missing instead of one generic sentence", () => {
    const data = makeData(["Skyrim.esm"]);
    const noGame = resolveSelection({ launchMode: "stock-read-only", dataPath: data }, env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe" }), CLIENT);
    expect((noGame as { error: string }).error).toMatch(/No gameMode/);
    const noData = resolveSelection({ launchMode: "stock-read-only", gameMode: "SkyrimSE" }, env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe" }), CLIENT);
    expect((noData as { error: string }).error).toMatch(/No dataPath/);
    const noExe = resolveSelection({ launchMode: "stock-read-only", gameMode: "SkyrimSE", dataPath: data }, env(), CLIENT);
    expect((noExe as { error: string }).error).toMatch(/No xEdit executable/);
  });

  it("refuses to synthesize a roster for a game it does not know", () => {
    const data = makeData(["Fallout4.esm"]);
    const resolved = resolveSelection(
      { launchMode: "stock-read-only", gameMode: "Oblivion", dataPath: data },
      env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe", BGS_XEDIT_STOCK_STATE_DIR: mkdtempSync(join(tmpdir(), "xedit-state-")) }),
      CLIENT,
    );
    expect((resolved as { error: string }).error).toMatch(/Cannot synthesize a roster/);
  });
});

describe("buildRefs opt-in", () => {
  it("is off unless the caller asks for it", () => {
    const data = makeData(["Skyrim.esm"]);
    const scratch = mkdtempSync(join(tmpdir(), "xedit-state-"));
    const envs = env({ BGS_XEDIT_STOCK_EXECUTABLE: "C:\\Fixture Workspace\\xEdit.exe", BGS_XEDIT_STOCK_STATE_DIR: scratch });
    const off = resolveSelection({ launchMode: "stock-read-only", gameMode: "SkyrimSE", dataPath: data }, envs, CLIENT);
    expect((off as { buildRefs: boolean }).buildRefs).toBe(false);
    const on = resolveSelection({ launchMode: "stock-read-only", gameMode: "SkyrimSE", dataPath: data, buildRefs: true }, envs, CLIENT);
    expect((on as { buildRefs: boolean }).buildRefs).toBe(true);
  });

  it("reaches the Stock binding that the launcher call is built from", () => {
    const data = makeData(["Skyrim.esm"]);
    const exe = join(mkdtempSync(join(tmpdir(), "xedit-exe-")), "xEdit.exe");
    writeFileSync(exe, "");
    const roster = join(mkdtempSync(join(tmpdir(), "xedit-roster-")), "plugins.txt");
    writeFileSync(roster, "*Skyrim.esm\r\n");
    const scratch = mkdtempSync(join(tmpdir(), "xedit-state-"));
    const envs = env({
      BGS_XEDIT_STOCK_EXECUTABLE: exe,
      BGS_XEDIT_STOCK_STATE_DIR: scratch,
      BGS_XEDIT_ALLOWED_STOCK_ROOTS: JSON.stringify([join(data, "..")]),
    });
    const binding = resolveStockApproval(
      { launchMode: "stock-read-only", clientScript: CLIENT, launcherPath: exe, gameMode: "SkyrimSE", dataPath: data, pluginsFile: roster, buildRefs: true },
      envs,
    );
    expect(binding.buildRefs).toBe(true);
  });

  it("lists the allowed roots when the Data parent is outside them", () => {
    const data = makeData(["Skyrim.esm"]);
    const exe = join(mkdtempSync(join(tmpdir(), "xedit-exe-")), "xEdit.exe");
    writeFileSync(exe, "");
    const roster = join(mkdtempSync(join(tmpdir(), "xedit-roster-")), "plugins.txt");
    writeFileSync(roster, "*Skyrim.esm\r\n");
    const otherRoot = mkdtempSync(join(tmpdir(), "xedit-other-"));
    const envs = env({
      BGS_XEDIT_STOCK_EXECUTABLE: exe,
      BGS_XEDIT_STOCK_STATE_DIR: mkdtempSync(join(tmpdir(), "xedit-state-")),
      BGS_XEDIT_ALLOWED_STOCK_ROOTS: JSON.stringify([otherRoot]),
    });
    expect(() => resolveStockApproval(
      { launchMode: "stock-read-only", clientScript: CLIENT, launcherPath: exe, gameMode: "SkyrimSE", dataPath: data, pluginsFile: roster },
      envs,
    )).toThrow(new RegExp(`not one of the host's allowed Stock roots: ${otherRoot.replace(/\\/g, "\\\\")}`));
  });
});
