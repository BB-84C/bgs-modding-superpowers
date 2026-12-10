import { describe, expect, it, vi } from "vitest";
import { getTool } from "../src/tool-registry.js";
import { dispatchToolCall } from "../src/dispatch.js";
import "../src/tools/target-observation.js";

const mock = vi.hoisted(() => ({ child: vi.fn(), stat: vi.fn(() => ({ isFile: () => true })) }));
vi.mock("node:child_process", async (orig) => ({ ...await orig<typeof import("node:child_process")>(), execFile: mock.child }));
vi.mock("node:fs", async (orig) => ({ ...await orig<typeof import("node:fs")>(), lstatSync: mock.stat }));
const name = "mo2_observe_target";
const image = "Q:\\fixture\\ModOrganizer.exe";
const peer = { pipe: "\\\\.\\pipe\\fixture-owned", pid: 42, birth: "134409273043994034", image };
function grant(wants: typeof peer) {
  vi.stubEnv("BGS_MO2_TARGET_OBSERVATION", JSON.stringify([{ target_id: "fixture", organizer_image: image, allow_read: true, peer: wants }]));
  vi.stubEnv("BGS_MO2_PEER_PYTHON", "Q:\\fixture\\python.exe");
}
const ok = JSON.stringify({state:"verified_read_only_profile", retained_process_closed:true, profile:{name:"Fixture",path:"Q:\\fixture\\Profile"}});
const invoke = () => getTool(name)!.handler({target_id:"fixture"}, {} as never);

describe("observer fix regressions", () => {
  it("rejects a different host peer image before the helper runs", async () => {
    grant({...peer,image:"Q:\\other\\ModOrganizer.exe"});mock.child.mockClear();
    mock.child.mockImplementation((_exe,_args,_opts,cb)=>cb(null,ok));
    try { expect(await invoke()).toMatchObject({ok:false,error:{code:"target_peer_image_mismatch"}}); expect(mock.child).not.toHaveBeenCalled(); }
    finally { vi.unstubAllEnvs(); }
  });
  it("passes the single canonical organizer image and refuses a second live observer", async () => {
    grant({...peer,image:image.toLowerCase()});mock.child.mockClear();let release!: () => void;
    mock.child.mockImplementation((_exe,args,_opts,cb)=>{expect(JSON.parse(args.at(-1)).image).toBe(image);release=()=>cb(null,ok);});
    try { const first=invoke(); await Promise.resolve(); expect(await invoke()).toMatchObject({ok:false,error:{code:"target_observation_busy"}}); release(); expect(await first).toMatchObject({ok:true,result:{status:"verified"}}); expect(mock.child).toHaveBeenCalledTimes(1); }
    finally { vi.unstubAllEnvs(); }
  });
  it("missing helper never spawns", async () => {
    grant(peer);mock.child.mockClear();mock.stat.mockImplementationOnce(()=>{throw Error("missing fixture helper")});mock.child.mockImplementation((_exe,_args,_opts,cb)=>cb(null,ok));
    try { expect(await invoke()).toMatchObject({ok:true,result:{status:"unknown"}});expect(mock.child).not.toHaveBeenCalled(); }
    finally { vi.unstubAllEnvs(); }
  });
  it("does not touch binding or Stock paths but keeps rules, schema and audit", async () => {
    vi.stubEnv("BGS_MO2_TARGET_OBSERVATION", "[]");const audit=vi.fn();const snapshot=vi.fn(()=>({state:"binding"}));const settle=vi.fn(()=>{throw Error("old binding wait")});const rule=vi.fn(async(ctx)=>{ expect(ctx.binding.getSnapshot()).toEqual({state:"unbound"});return null; });
    const ctx={binding:{getSnapshot:snapshot,awaitSettled:settle},sessionId:"fixture",audit:{log:audit}} as never;
    try { const r=await dispatchToolCall({toolName:name,rawArgs:{target_id:"fixture"},ctx,rules:[{id:"TEST",severity:"CRITICAL",appliesTo:()=>true,evaluate:rule}]}); expect(JSON.parse(r.content[0].text)).toMatchObject({ok:false,error:{code:"target_observation_not_granted"}});expect(snapshot).not.toHaveBeenCalled();expect(settle).not.toHaveBeenCalled();expect(rule).toHaveBeenCalledTimes(1);expect(audit).toHaveBeenCalledTimes(1); }
    finally { vi.unstubAllEnvs(); }
  });
  it("slow binding never delays observer and slow observer never delays regular work", async () => {
    const { createToolCallScheduler }=await import("../src/observer-lane.js");
    const schedule=createToolCallScheduler(); let releaseBind!: (x: string)=>void;let releasePeer!: (x: string)=>void;
    const a=schedule("mo2_session",()=>new Promise<string>(r=>{releaseBind=r;}));await Promise.resolve();
    expect(await schedule(name,async()=>"read")).toBe("read");releaseBind("bound");await a;
    const b=schedule(name,()=>new Promise<string>(r=>{releasePeer=r;}));expect(await schedule("mo2_status",async()=>"status")).toBe("status");releasePeer("observed");await b;
  });
});
