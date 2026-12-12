import { readFileSync } from "node:fs";
import { describe, expect, it } from "vitest";

import { ownedCommandAllowed, ownedReadTimeoutSeconds } from "../../src/owned.js";

describe("owned Stock command policy", () => {
  // Contract 0.30/0.31 added read-only commands; an owned-edit session must not treat
  // them as writes, or the scene roster silently falls back to the Pascal script.
  it.each(["cell.references", "terrain.land_layers", "world.large_references", "records.diff_against_master", "system.build_references"])("%s is admitted on both routes", (command) => {
    expect(ownedCommandAllowed(command, false)).toBe(true);
    expect(ownedCommandAllowed(command, true)).toBe(true);
    // The launcher independently checks the same read before opening the pipe.
    const script = readFileSync(new URL("../../../mo2-vfs-launcher/lib/xedit-client.owned.ps1", import.meta.url), "utf8");
    const readList = /^\s*\$allowed\s*=\s*@\(([^)]*)\)/m.exec(script)?.[1];
    expect(readList?.split(",").map((name) => name.trim())).toContain(`'${command}'`);
  });

  it("reserves 900 seconds for reference building without widening ordinary read budgets", () => {
    const env = { BGS_XEDIT_OWNED_READ_TIMEOUT_SECONDS: "30" };
    expect(ownedReadTimeoutSeconds(env, "system.build_references")).toBe(900);
    expect(ownedReadTimeoutSeconds(env, "records.diff_against_master")).toBe(30);
    expect(ownedReadTimeoutSeconds({}, "system.ping")).toBe(60);
  });

  it("admits the long-standing read commands on the read-only route", () => {
    for (const command of ["system.ping", "system.describe", "system.capabilities", "files.list", "records.get", "elements.get", "session.get_dirty_state"]) {
      expect(ownedCommandAllowed(command, false)).toBe(true);
    }
  });

  it("never admits saving or writing, on either route", () => {
    for (const command of ["files.save", "files.write", "session.flush", "files.backup", "records.save", "elements.write_values"]) {
      expect(ownedCommandAllowed(command, false)).toBe(false);
      expect(ownedCommandAllowed(command, true)).toBe(false);
    }
  });

  it("admits in-memory edits only on the owned-edit route", () => {
    for (const command of ["elements.set_value", "records.copy_into", "files.create", "records.create"]) {
      expect(ownedCommandAllowed(command, false)).toBe(false);
      expect(ownedCommandAllowed(command, true)).toBe(true);
    }
  });

  it("refuses unknown commands on the read-only route", () => {
    expect(ownedCommandAllowed("records.mutate_something", false)).toBe(false);
    expect(ownedCommandAllowed("records.mutate_something", true)).toBe(false);
  });
});
