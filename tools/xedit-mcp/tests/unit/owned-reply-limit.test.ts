import { describe, expect, test } from "vitest";

import { OwnedFailure, ownedReplyMaxBytes, parseOwnedClientFailure } from "../../src/owned.js";

describe("parseOwnedClientFailure", () => {
  test("maps the launcher's reply_too_large refusal with its sizes", () => {
    const stdout = [
      "status: refused",
      "code: reply_too_large",
      "bytes: 5242880",
      "limit: 1048576",
      "reply_too_large:bytes=5242880:limit=1048576",
    ].join("\n");
    const parsed = parseOwnedClientFailure(stdout);
    expect(parsed.status).toBe("refused");
    expect(parsed.code).toBe("reply_too_large");
    expect(parsed.bytes).toBe(5242880);
    expect(parsed.limit).toBe(1048576);
  });

  test("maps an identity refusal", () => {
    const parsed = parseOwnedClientFailure("status: refused\ncode: identity_mismatch\nidentity_mismatch: Original owned daemon is absent");
    expect(parsed.code).toBe("identity_mismatch");
    expect(parsed.bytes).toBeUndefined();
  });

  test("leaves a successful read without a failure code", () => {
    const parsed = parseOwnedClientFailure("automation read-owned\nstatus: ok");
    expect(parsed.status).toBe("ok");
    expect(parsed.code).toBeUndefined();
  });

  test("ignores non-numeric byte counts", () => {
    const parsed = parseOwnedClientFailure("status: refused\ncode: reply_too_large\nbytes: unknown\nlimit: -1");
    expect(parsed.bytes).toBeUndefined();
    expect(parsed.limit).toBeUndefined();
  });
});

describe("ownedReplyMaxBytes", () => {
  test("defaults to 64 MiB", () => {
    expect(ownedReplyMaxBytes({} as NodeJS.ProcessEnv)).toBe(64 * 1024 * 1024);
  });

  test("honours a valid override", () => {
    expect(ownedReplyMaxBytes({ BGS_XEDIT_OWNED_REPLY_MAX_BYTES: "1048576" } as NodeJS.ProcessEnv)).toBe(1048576);
  });

  test("ignores invalid overrides", () => {
    expect(ownedReplyMaxBytes({ BGS_XEDIT_OWNED_REPLY_MAX_BYTES: "1" } as NodeJS.ProcessEnv)).toBe(64 * 1024 * 1024);
    expect(ownedReplyMaxBytes({ BGS_XEDIT_OWNED_REPLY_MAX_BYTES: "big" } as NodeJS.ProcessEnv)).toBe(64 * 1024 * 1024);
    expect(ownedReplyMaxBytes({ BGS_XEDIT_OWNED_REPLY_MAX_BYTES: String(2048 * 1024 * 1024) } as NodeJS.ProcessEnv)).toBe(64 * 1024 * 1024);
  });
});

describe("OwnedFailure kind", () => {
  test("defaults to a non-latching failure", () => {
    expect(new OwnedFailure("x", "unknown").kind).toBe("other");
  });

  test("carries an explicit identity kind", () => {
    expect(new OwnedFailure("x", "unknown", undefined, "identity").kind).toBe("identity");
  });
});
