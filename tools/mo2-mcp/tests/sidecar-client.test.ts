import { tmpdir } from "node:os";
import { join } from "node:path";
import { describe, it, expect, vi } from "vitest";
import { SidecarClient } from "../src/sidecar-client.js";

describe("SidecarClient", () => {
  it("isReady returns false before start", () => {
    const client = new SidecarClient();
    expect(client.isReady()).toBe(false);
  });

  it("throws when call() invoked before start", async () => {
    const client = new SidecarClient();
    await expect(client.call("system.echo", {})).rejects.toThrow(/sidecar_not_ready/);
  });

  it("selects the host-configured interpreter unless the caller specifies one", async () => {
    const modsRoot = join(tmpdir(), "no-sidecar-on-enoent");
    const host = join(modsRoot, "missing-configured-python.exe");
    const explicit = join(modsRoot, "missing-explicit-python.exe");
    vi.stubEnv("BGS_MO2_SIDECAR_PYTHON_EXE", host);
    try {
      const opts = { modsRoot, game: "FALLOUT4" as const };
      await expect(new SidecarClient().start(opts)).rejects.toMatchObject({ code: "ENOENT", path: host });
      await expect(new SidecarClient().start({ ...opts, pythonPath: explicit })).rejects.toMatchObject({ code: "ENOENT", path: explicit });
    } finally {
      vi.unstubAllEnvs();
    }
  });
});
