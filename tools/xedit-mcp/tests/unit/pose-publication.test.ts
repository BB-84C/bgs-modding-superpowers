import { describe, expect, it } from "vitest";
import { makeCallHandler } from "../../src/tools/call.js";
import { defaultRegistry } from "../../src/rules/registry.js";
import type { AuditRecord } from "../../src/audit.js";
import type { DaemonCall, NativeEnvelope } from "../../src/daemon-adapter.js";
import type { ToolContext } from "../../src/types.js";

const cmd = "records.pose_snapshot";
const args = { file: "Patch.esp", formId: "02000800" };
const origin = { daemonPid: 1234, readySince: 1234567, launchGeneration: 3 };
const good = (q: DaemonCall) => ({ ok: true as const, command: q.command, requestId: q.requestId, result: { native_process_id: 1234 } });
function fixture(native = good as (q: DaemonCall) => NativeEnvelope) {
  let epoch = origin;
  const change = () => { epoch = { ...origin, launchGeneration: 4 }; };
  const context: ToolContext = { sessionId: "pose-unit", daemonPid: 1234, loadOrder: [args.file], capabilities: { contractVersion: "0.26", gameMode: "Starfield", fetchedAt: "", commands: [cmd] } };
  const records: AuditRecord[] = []; const calls: DaemonCall[] = [];
  const audit = { async append(record: AuditRecord) { records.push(record); } };
  const opts = { audit, adapter: { async call(q: DaemonCall) { calls.push(q); return native(q); } }, registry: defaultRegistry(), getContext: () => context, getPoseEpoch: () => epoch };
  return { opts, records, calls, change };
}

function latch() { let release!: () => void; const promise = new Promise<void>(r => { release = r; }); return { promise, release }; }

describe("pose publication and its single audit decision", () => {
  it.each(["before", "after"])("honors generation transition %s synchronous audit commit", async (side) => {
    const {opts, records, calls, change} = fixture();
    const paused = latch(), resume = latch();
    const audit = {
      async append(record: AuditRecord) { records.push(record); paused.release(); await resume.promise; },
      async appendDecision(decide: () => AuditRecord) {
        if (side === "before") { paused.release(); await resume.promise; }
        records.push(decide());
        if (side === "after") { paused.release(); await resume.promise; }
      },
    };
    const call = makeCallHandler({ ...opts, audit })({ command: cmd, args });
    await paused.promise; change(); resume.release();
    const env = await call;
    expect(calls).toHaveLength(1);
    expect(records).toHaveLength(1);
    expect(records[0].ok).toBe(env.ok);
    expect(env.ok).toBe(side === "after");
    if (!env.ok) { expect(env.code).toBe("state_conflict"); expect(env).not.toHaveProperty("data"); expect(records[0]).toMatchObject({decision:"refused",code:"state_conflict"}); }
    else { expect(env).toHaveProperty("nativeCorrelation.launchGeneration", origin.launchGeneration); expect(records[0].decision).toBe("warned"); }
  });

  it("does not retain the old context when generation changes across rule evaluation", async () => {
    const {opts, calls, records, change} = fixture();
    const rule = { id:"EPOCH", appliesTo:["xedit_call"], riskLevel:"MEDIUM" as const, description:"", suggestion:"", rationale:"", check: () => { queueMicrotask(change); return null; } };
    const registry = { forTool: () => [rule], all: () => [rule] };
    const env = await makeCallHandler({...opts, registry})({command:cmd,args});
    expect(calls).toHaveLength(0);
    expect(env).toMatchObject({ok:false,code:"state_conflict"});
    expect(env).not.toHaveProperty("data");
    expect(records).toHaveLength(1);
    expect(records[0]).toMatchObject({ok:false,decision:"refused",code:"state_conflict"});
  });

  it.each(["truthy-ok", "missing-ok", "missing-error", "bad-error", "invalid-policy", "valid-policy"])("handles %s with one refusal and no pose", async (key) => {
    const {opts, calls, records} = fixture(q => {
      const x: Record<string, unknown> = {...good(q)};
      if (key === "truthy-ok") x.ok = 1;
      if (key === "missing-ok") delete x.ok;
      if (key === "missing-error") x.ok = false;
      if (key === "bad-error") Object.assign(x,{ok:false,error:{code:1,message:"malformed"}});
      if (key.endsWith("policy")) { delete x.requestId; Object.assign(x,{ok:false,error:{code:"readonly_policy_denied",message:key==="valid-policy"?"route denies read":5}}); }
      return x as unknown as NativeEnvelope;
    });
    const env = await makeCallHandler(opts)({command:cmd,args});
    expect(calls).toHaveLength(1);
    expect(records).toHaveLength(1);
    expect(records[0]).toMatchObject({ok:false,decision:"refused",code:"daemon_error"});
    expect(env).toMatchObject({ok:false,code:"daemon_error"});
    expect(env).not.toHaveProperty("data");
    expect(env).not.toHaveProperty("nativeCorrelation");
    expect(env).toHaveProperty("detail.daemonCode",key==="valid-policy"?"readonly_policy_denied":"pose_correlation_refused");
  });
});
