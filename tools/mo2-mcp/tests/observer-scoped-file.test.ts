import { afterEach, beforeEach, describe, expect, it, vi } from "vitest";
import { dispatchToolCall } from "../src/dispatch.js";
import "../src/tools/target-observation.js";

const helper = vi.hoisted(() => vi.fn());
vi.mock("node:child_process", async (load) => ({ ...await load<typeof import("node:child_process")>(), execFile: helper }));
vi.mock("node:fs", async (load) => ({ ...await load<typeof import("node:fs")>(), lstatSync: () => ({ isFile: () => true }) }));

// Inert Windows-schema examples only: no real file, pipe, or subprocess is opened.
const image = "C:\\fixture\\ModOrganizer.exe";
const peer = { pipe: "\\\\.\\pipe\\fixture-only", pid: 42, birth: "134409273043994034", image };
const profile = { name: "Approved", path: "C:\\fixture\\profiles\\Approved" };
const target = { target_id: "allowed", organizer_image: image, allow_read: true, peer };
const fileArgs = { target_id: "allowed", file_id: "one-file" };
const audit = vi.fn();
function policy(scoped: boolean) {
  vi.stubEnv("BGS_MO2_TARGET_OBSERVATION", JSON.stringify(scoped ? [{ ...target, file_ids: ["one-file"] }] : [target]));
}
async function call(rawArgs: unknown) {
  const response = await dispatchToolCall({ toolName: "mo2_observe_target", rawArgs,
    ctx: { sessionId: "fixture", audit: { log: audit } } as never, rules: [] });
  return JSON.parse(response.content[0].text);
}
function stubReply(value: unknown) {
  helper.mockImplementation((_exe, _args, _opts, cb) => cb(null, JSON.stringify(value)));
}

beforeEach(() => {
  vi.stubGlobal("process", Object.create(process, { platform: { value: "win32" } }));
  vi.stubEnv("BGS_MO2_PEER_PYTHON", "C:\\fixture\\python.exe");
  policy(true);
  helper.mockReset();
  audit.mockReset();
});
afterEach(() => { vi.unstubAllEnvs(); vi.unstubAllGlobals(); });

describe("profile-scoped single-file admission", () => {
  it.each([
    [{ ...fileArgs, path: "untrusted" }, "invalid_arguments"],
    [{ ...fileArgs, target_id: "unknown" }, "target_observation_not_granted"],
    [{ ...fileArgs, file_id: "unknown" }, "target_file_not_granted"],
  ])("rejects %j before creating a helper", async (args, code) => {
    expect(await call(args)).toMatchObject({ ok: false, error: { code } });
    expect(helper).not.toHaveBeenCalled();
    expect(audit).toHaveBeenCalledTimes(1);
    expect(audit).toHaveBeenCalledWith(expect.objectContaining({ decision: "refused" }));
  });

  it("maps authenticated, ACK-completed bridge refusal to a data-free audited refusal", async () => {
    stubReply({ state: "verified_read_only_scoped_file", retained_process_closed: true, file: { status: "not_granted" } });
    expect(await call(fileArgs)).toEqual({ ok: false, error: { code: "scoped_file_not_granted" } });
    expect(helper).toHaveBeenCalledTimes(1);
    const command = helper.mock.calls[0][1] as string[];
    expect(JSON.parse(command.at(-1)!)).toEqual({ ...peer, file_id: "one-file" });
    expect(audit).toHaveBeenCalledTimes(1);
    expect(audit).toHaveBeenCalledWith(expect.objectContaining({ decision: "refused" }));
  });

  it("retains the original profile-only request, with no VFS ID passed", async () => {
    policy(false);
    stubReply({ state: "verified_read_only_profile", retained_process_closed: true, profile });
    expect(await call({ target_id: "allowed" })).toMatchObject({ ok: true, result: { status: "verified", profile } });
    expect(helper).toHaveBeenCalledTimes(1);
    const command = helper.mock.calls[0][1] as string[];
    expect(JSON.parse(command.at(-1)!)).toEqual(peer);
    expect(audit).toHaveBeenCalledTimes(1);
    expect(audit).toHaveBeenCalledWith(expect.objectContaining({ decision: "ok" }));
  });
});
