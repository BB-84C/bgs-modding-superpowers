import { describe, expect, test } from "vitest";

import { isPidAlive, targetChangeConflict, type LaunchOptions } from "../../src/runtime.js";

const target = (overrides: Partial<LaunchOptions> = {}): LaunchOptions =>
  ({
    launchMode: "stock-read-only",
    launcherPath: "D:\\xedit\\xEdit.exe",
    gameMode: "SkyrimSE",
    dataPath: "B:\\SteamLibrary\\steamapps\\common\\Skyrim Special Edition\\Data",
    pluginsFile: "D:\\work\\plugins.txt",
    ...overrides,
  }) as LaunchOptions;

describe("isPidAlive", () => {
  test("reports the current process as alive", () => {
    expect(isPidAlive(process.pid)).toBe(true);
  });

  test("reports an impossible pid as dead", () => {
    expect(isPidAlive(0x7ffffffe)).toBe(false);
  });
});

describe("targetChangeConflict", () => {
  test("no overrides means no conflict", () => {
    expect(targetChangeConflict(target(), {})).toEqual([]);
  });

  test("identical values in different case or slash style are not a change", () => {
    expect(targetChangeConflict(target(), {
      dataPath: "b:\\steamlibrary\\steamapps\\common\\skyrim special edition\\data",
    })).toEqual([]);
  });

  test("a different Data directory is reported", () => {
    expect(targetChangeConflict(target(), {
      dataPath: "C:\\Softwares\\TES Skyrim JL V3\\Mod Organizer 2\\Stock Game\\Skyrim Special Edition\\Data",
    })).toEqual(["dataPath"]);
  });

  test("several changed fields are all reported", () => {
    const changed = targetChangeConflict(target(), {
      gameMode: "Fallout4",
      dataPath: "B:\\WastelandBlues 2.0\\Stock Game\\Fallout 4\\Data",
    });
    expect(changed).toEqual(["gameMode", "dataPath"]);
  });

  test("switching launch mode is a change", () => {
    expect(targetChangeConflict(target({ launchMode: "mo2" }), { launchMode: "stock-read-only" })).toEqual(["launchMode"]);
  });

  test("an unknown current target imposes no constraint", () => {
    expect(targetChangeConflict(undefined, { dataPath: "B:\\other\\Data" })).toEqual([]);
  });
});
