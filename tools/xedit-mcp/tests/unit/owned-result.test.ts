import { describe, expect,it } from "vitest";
import { runOwnedCommand } from "../../src/owned.js";

describe("owned launcher stdout completion", () => {
  it("uses the parent's exit rather than waiting for a child's inherited output handle", async () => {
    const script = 'const {spawn}=require("node:child_process");const p=spawn(process.execPath,["-e","setTimeout(()=>{},4000)"],{stdio:["ignore",1,2],windowsHide:true});p.unref();process.stdout.write("status: ok\\n");';
    const start = Date.now();
    const result = await runOwnedCommand(process.execPath,["-e",script], 2500);
    expect(result).toEqual({success:true,stdout:"status: ok\n"});
    expect(Date.now()-start).toBeLessThan(3500);
  });
  it("preserves a refusal result from a nonzero parent", async () => {
    expect(await runOwnedCommand(process.execPath,["-e",'process.stdout.write("status: refused\\n");process.exitCode=2;'],2000)).toEqual({success:false,stdout:"status: refused\n"});
  });
});
