import { EventEmitter } from "node:events";
import { expect, it, vi } from "vitest";
import { launchDaemon } from "../../src/launch.js";

const f = vi.hoisted(() => ({ calls: [] as string[][], stop: "" as string, wait: "timeout", probe: "same" }));
vi.mock("../../src/daemon-adapter.js", () => ({
  createPowershellAdapter: () => ({ call: async () => ({ ok: true, result: { files: ["Fixture.esm"] } }) }),
}));
vi.mock("node:child_process", () => ({
  spawn: (_cmd: string, args: string[]) => {
    f.calls.push(args);
    const child = Object.assign(new EventEmitter(), { stdout: new EventEmitter(), stderr: new EventEmitter() });
    queueMicrotask(() => {
      let code = 0;
      let out = "";
      if (args.includes("launch")) out = "status: ok\nxedit-pid: 4242\nxedit-executable-path: D:\\Tools with spaces\\xEdit.exe\nxedit-created-utc-ticks: 639312606743336008\n";
      else if (args.includes("stop")) { out = f.stop; code = f.stop === "deny" ? 1 : 0; }
      else if (args.includes("wait")) out = `status: ${f.wait}\nxedit-pid: 4242\n`;
      else if (args.includes("-EncodedCommand")) out = JSON.stringify({ status: f.probe });
      child.stdout.emit("data", Buffer.from(out));
      child.emit("close", code);
    });
    return child;
  },
}));

it.each(["deny", "status: stopped\nxedit-pid: 9999\n", "status: timeout\nxedit-pid: 4242\n"])("does not resolve stop after launcher refusal or unconfirmed exit (%s)", async stop => {
  f.calls.length = 0; f.stop = stop; f.wait = "timeout"; f.probe = "same";
  const d = await launchDaemon({ clientScript: "client.ps1", launcherPath: "D:\\Tools with spaces\\xEdit.exe", gameMode:"SkyrimSE" });
  await expect(d.stop()).rejects.toThrow(/exit|stop/i);
  const sent = f.calls.find(args => args.includes("stop"));
  expect(sent).toContain("--expected-image");
  expect(sent).toContain("639312606743336008");
  expect(f.calls.filter(args => args.includes("launch"))).toHaveLength(1);
  f.probe = "absent";
  await expect(d.stop()).resolves.toBeUndefined();
  expect(f.calls.filter(args => args.includes("stop"))).toHaveLength(1); // already exited: no second close
});

it("returns after a successful matching stop receipt", async () => {
  f.calls.length = 0; f.stop = "status: stopped\nxedit-pid: 4242\n"; f.wait = "timeout"; f.probe = "same";
  const d = await launchDaemon({ clientScript: "client.ps1", launcherPath: "D:\\Tools with spaces\\xEdit.exe", gameMode:"SkyrimSE" });
  await expect(d.stop()).resolves.toBeUndefined();
});
