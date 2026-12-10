import { expect, it, vi } from "vitest";
import { main } from "../../src/index.js";

const f = vi.hoisted(() => ({ call: undefined as undefined | ((r: any) => Promise<any>), launches: 0, late: false, stopFails: true, protocol: 0, stopCalls: 0 }));
vi.mock("@modelcontextprotocol/sdk/server/index.js", () => ({ Server: class {
  setRequestHandler(s: any, cb: any) { if (s.shape.method.value === "tools/call") f.call = cb; }
  async connect() {}
} }));
vi.mock("@modelcontextprotocol/sdk/server/stdio.js", () => ({ StdioServerTransport: class {} }));
vi.mock("../../src/audit.js", () => ({ createAuditLogger: () => ({ append: async () => {} }) }));
vi.mock("../../src/launch.js", () => ({ launchDaemon: async () => {
  f.launches += 1; const pid = process.pid; // real live pid: status retires sessions whose daemon died
  return { pid, waitForExit: async () => f.late, stop: async () => { f.stopCalls++; if (f.stopFails) throw new Error("original exit unconfirmed"); }, adapter: { call: async ({ command }: {command:string}) => {
    f.protocol++;
    if (f.late) throw new Error("original absent");
    return { ok:true, command, result: command === "session.get_dirty_state" ? { dirty:false, dirtyFiles:[], pendingShutdownFiles:[], unsavedChangeCount:0, pendingShutdownCount:0 } : {} };
  } } };
} }));

it("keeps the old daemon usable on close refusal, then restarts only once an independently confirmed delayed exit is available", async () => {
  delete process.env.BGS_XEDIT_ACCESS_MODE;
  process.env.BGS_XEDIT_CLIENT_SCRIPT = "D:\\Test\\xedit-client.ps1";
  await main();
  const call = async (name:string, args={}) => JSON.parse((await f.call!({params:{name,arguments:args}})).content[0].text);
  const target = {moRoot:"D:\\MO2",launcherPath:"D:\\Tools\\xEdit.exe",dataPath:"D:\\Game\\Data",gameMode:"Fallout4",moProfile:"Profile"};
  expect((await call("xedit_start",target)).kicked).toBe(true);
  expect((await call("xedit_status")).data.pid).toBe(process.pid);
  expect((await call("xedit_restart", {...target,gameMode:"SkyrimSE"})).code).toBe("close_unconfirmed");
  expect(f.launches).toBe(1);
  expect((await call("xedit_status")).data.pid).toBe(process.pid);
  expect((await call("xedit_health")).data.responsive).toBe(true);
  f.late = true;
  const after = await call("xedit_restart", {...target,gameMode:"SkyrimSE"});
  expect(after.kicked).toBe(true);
  expect(f.launches).toBe(2);
  expect(f.stopCalls).toBe(1);
  f.late = false; f.stopFails = false;
  expect((await call("xedit_stop")).data.status).toBe("not_started");
  expect(f.stopCalls).toBe(2);
});
