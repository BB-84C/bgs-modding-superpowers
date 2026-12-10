import { describe, expect, test } from "vitest";

import { annotateSessionId, TOOL_DEFINITIONS } from "../../src/index.js";
import { SessionTable, sessionRefusalSummary, withSessionSelector } from "../../src/session-table.js";

interface FakeSession {
  readonly id: string;
  snapshot(): unknown;
}

const fake = (id: string): FakeSession => ({ id, snapshot: () => ({ sessionId: id, status: "ready" }) });

const table = (ids: string[]): SessionTable<FakeSession> => {
  const sessions = new SessionTable<FakeSession>();
  for (const id of ids) sessions.add(fake(id));
  return sessions;
};

const jsonOf = (result: unknown): Record<string, unknown> => {
  const envelope = result as { content: { text: string }[]; isError?: boolean };
  return JSON.parse(envelope.content[0].text) as Record<string, unknown>;
};

describe("SessionTable resolution", () => {
  test("refuses when no session exists", () => {
    const picked = table([]).resolve({});
    expect(picked.ok).toBe(false);
    if (picked.ok) return;
    expect(picked.code).toBe("session_required");
    expect(picked.sessions).toEqual([]);
  });

  test("uses the single live session when the selector is omitted", () => {
    const picked = table(["xs_a"]).resolve({});
    expect(picked.ok).toBe(true);
    if (!picked.ok) return;
    expect(picked.session.id).toBe("xs_a");
  });

  test("refuses to guess between two sessions", () => {
    const picked = table(["xs_a", "xs_b"]).resolve({});
    expect(picked.ok).toBe(false);
    if (picked.ok) return;
    expect(picked.code).toBe("ambiguous_session");
    expect(picked.sessions.map((session) => session.id)).toEqual(["xs_a", "xs_b"]);
  });

  test("honours an explicit session even when several exist", () => {
    const picked = table(["xs_a", "xs_b"]).resolve({ session: "xs_b" });
    expect(picked.ok).toBe(true);
    if (!picked.ok) return;
    expect(picked.session.id).toBe("xs_b");
  });

  test("rejects an unknown explicit session instead of falling back", () => {
    const picked = table(["xs_a"]).resolve({ session: "xs_missing" });
    expect(picked.ok).toBe(false);
    if (picked.ok) return;
    expect(picked.code).toBe("unknown_session");
    expect(picked.requested).toBe("xs_missing");
  });

  test("ignores non-string selectors and treats blank as omitted", () => {
    expect(table(["xs_a"]).resolve({ session: 42 }).ok).toBe(true);
    expect(table(["xs_a"]).resolve({ session: "   " }).ok).toBe(true);
  });

  test("stop retires exactly one session", () => {
    const sessions = table(["xs_a", "xs_b"]);
    expect(sessions.delete("xs_a")).toBe(true);
    expect(sessions.delete("xs_a")).toBe(false);
    expect(sessions.ids()).toEqual(["xs_b"]);
  });
});

describe("sessionRefusalSummary", () => {
  test("names the known sessions", () => {
    const sessions = [fake("xs_a"), fake("xs_b")];
    expect(sessionRefusalSummary("ambiguous_session", sessions)).toContain("xs_a, xs_b");
    expect(sessionRefusalSummary("unknown_session", sessions, "xs_zz")).toContain("xs_zz");
    expect(sessionRefusalSummary("session_required", [])).toContain("xedit_start");
  });
});

describe("withSessionSelector", () => {
  test("adds an optional session to every published tool", () => {
    const tools = withSessionSelector(TOOL_DEFINITIONS);
    expect(tools).toHaveLength(TOOL_DEFINITIONS.length);
    for (const tool of tools) {
      const schema = tool.inputSchema as { properties?: Record<string, { type?: string }> };
      expect(schema.properties?.session?.type, tool.name).toBe("string");
    }
  });

  test("preserves each tool's own properties", () => {
    const tools = withSessionSelector(TOOL_DEFINITIONS);
    const start = tools.find((tool) => tool.name === "xedit_start");
    const schema = start?.inputSchema as { properties: Record<string, unknown> };
    expect(schema.properties.launchMode).toBeDefined();
    expect(schema.properties.session).toBeDefined();
  });

  test("does not mutate the single-sourced definitions", () => {
    const before = TOOL_DEFINITIONS.map((tool) => JSON.stringify(tool.inputSchema));
    withSessionSelector(TOOL_DEFINITIONS);
    const after = TOOL_DEFINITIONS.map((tool) => JSON.stringify(tool.inputSchema));
    expect(after).toEqual(before);
  });
});

describe("annotateSessionId", () => {
  const envelope = (body: Record<string, unknown>, isError = false) => ({
    content: [{ type: "text", text: JSON.stringify(body) }],
    isError,
  });

  test("adds the session id to the body and to data", () => {
    const result = annotateSessionId(envelope({ ok: true, data: { status: "starting" } }), "xs_abc");
    const body = jsonOf(result);
    expect(body.sessionId).toBe("xs_abc");
    expect((body.data as Record<string, unknown>).sessionId).toBe("xs_abc");
  });

  test("keeps the error flag of a refused envelope", () => {
    const result = annotateSessionId(envelope({ ok: false, code: "lifecycle_busy" }, true), "xs_abc");
    expect((result as { isError?: boolean }).isError).toBe(true);
    expect(jsonOf(result).sessionId).toBe("xs_abc");
  });

  test("passes non-JSON content through untouched", () => {
    const passthrough = { content: [{ type: "text", text: "not json" }], isError: false };
    expect(annotateSessionId(passthrough, "xs_abc")).toBe(passthrough);
  });
});
