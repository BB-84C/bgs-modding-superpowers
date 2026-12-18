import { readFileSync } from "node:fs";
import { describe, expect, it } from "vitest";

import { ownedCommandAllowed, ownedReadTimeoutSeconds } from "../../src/owned.js";

describe("owned Stock command policy", () => {
  // Contract 0.30/0.31 added read-only commands; an owned-edit session must not treat
  // them as writes, or the scene roster silently falls back to the Pascal script.
  it.each(["cell.references", "terrain.land_layers", "world.large_references", "actor.appearance", "world.cell_summary", "world.export_placements", "world.export_terrain", "records.subrecord_bytes", "records.diff_against_master", "system.build_references"])("%s is admitted on both routes", (command) => {
    expect(ownedCommandAllowed(command, false)).toBe(true);
    expect(ownedCommandAllowed(command, true)).toBe(true);
    // The launcher independently checks the same read before opening the pipe.
    const script = readFileSync(new URL("../../../mo2-vfs-launcher/lib/xedit-client.owned.ps1", import.meta.url), "utf8");
    const readList = /^\s*\$allowed\s*=\s*@\(([^)]*)\)/m.exec(script)?.[1];
    expect(readList?.split(",").map((name) => name.trim())).toContain(`'${command}'`);
  });

  it.each(["owned", "launch"])("only uses an explicit placement export root in the %s launcher", (route) => {
    const script = readFileSync(new URL(`../../../mo2-vfs-launcher/lib/xedit-client.${route}.ps1`, import.meta.url), "utf8");
    expect(script).toContain("$exports = $env:BGS_XEDIT_EXPORT_ROOT");
    expect(script).toContain("-automation-export-root:");
    expect(script).not.toMatch(/\$exports\s*=\s*Join-Path\s+\$env:BGS_XEDIT_MO2_WORKSPACE_ROOT/);
  });

  it("reserves 900 seconds for reference building without widening ordinary read budgets", () => {
    const env = { BGS_XEDIT_OWNED_READ_TIMEOUT_SECONDS: "30" };
    expect(ownedReadTimeoutSeconds(env, "system.build_references")).toBe(900);
    expect(ownedReadTimeoutSeconds(env, "world.export_placements")).toBe(210);
    expect(ownedReadTimeoutSeconds(env, "world.export_terrain")).toBe(210);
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

  it.each(["terrain.set_heights", "terrain.paint_layer"])("admits %s only for a consented Stock edit session", (command) => {
    expect(ownedCommandAllowed(command, false)).toBe(false);
    expect(ownedCommandAllowed(command, true)).toBe(true);
    const script = readFileSync(new URL("../../../mo2-vfs-launcher/lib/xedit-client.owned.ps1", import.meta.url), "utf8");
    expect(/^\s*\$allowedEdit\s*=\s*@\(([^)]*)\)/m.exec(script)?.[1]).toContain(`'${command}'`);
    expect(/^\s*\$allowed\s*=\s*@\(([^)]*)\)/m.exec(script)?.[1]).not.toContain(`'${command}'`);
    expect(script).toContain("if ($mutationConsent) { $psi.ArgumentList.Add('-automation-stock-owned-edit') }");
  });

  it("refuses unknown commands on the read-only route", () => {
    expect(ownedCommandAllowed("records.mutate_something", false)).toBe(false);
    expect(ownedCommandAllowed("records.mutate_something", true)).toBe(false);
  });
});
