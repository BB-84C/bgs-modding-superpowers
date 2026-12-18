# xedit-mcp multi-session design (2026-12-09)

Status: implemented (steps 1-5, 2026-12-10). Smoke: `<WORKSPACE>\.dsh\artifacts\dsh-multi-session-smoke\smoke3.log` (15/15). Driver: in DSH the profile has **one** `bgs-xedit-mcp`
server process shared by every session/workspace, so `xedit_start` in two places overwrites one
global launch state. Symptoms observed live: `xedit_status` reports `ready` for a dead pid,
`xedit_read_record` refused by `LOAD001` (target file not in the *other* game's load order),
`xedit_session` refused with `state_violation`, owned reads failing after another member's start.

## Goals

1. N independent xEdit daemons inside one MCP server process.
2. Every daemon-facing tool targets exactly one session; nothing silently falls back to "whatever
   daemon happens to be running".
3. Existing single-session usage keeps working unchanged.

## Session identity

- `xedit_start` allocates `sessionId = "xs_" + 8 lowercase hex` (random, not derived from pid), stores
  it with the launch target (launchMode, gameMode, dataPath, moRoot/moProfile, launcherPath).
- `xedit_start` returns it: `data: { sessionId, status, ... }`, and the response envelope carries
  `sessionId` at top level for every daemon tool.
- Session id is stable for the life of that daemon; `xedit_restart` keeps the same id (replaces the
  daemon), `xedit_stop` retires it.

## Tool surface

- Daemon tools gain an optional `session` string property:
  `xedit_session`, `xedit_status`, `xedit_health`, `xedit_dirty`, `xedit_flush`, `xedit_stop`,
  `xedit_restart`, `xedit_list_capabilities`, `xedit_find_record`, `xedit_read_record`,
  `xedit_find_records_by_pattern`, `xedit_inspect_conflicts`, `xedit_inspect_conflicts_deep`,
  `xedit_create_child_record`, `xedit_navigate_ancestry`, `xedit_call`.
- Resolution rule (single helper, one place):
  - explicit `session` → must exist, else `unknown_session` with the known ids;
  - omitted and exactly one session exists → that one (backward compatible);
  - omitted and zero sessions → `session_required` ("call xedit_start first");
  - omitted and more than one session → `ambiguous_session` listing ids; never pick silently.
- `xedit_status` with no `session`: returns `data.sessions[]` (id, status, pid, target summary) plus
  the legacy single-session fields when exactly one session exists (compat).
- `xedit_start` may be called repeatedly; each call creates a new session. No implicit reuse.

## Isolation

- One `SessionRuntime` per session owns: `LaunchState`, `LaunchedDaemon`, `PendingSaveTracker`,
  per-session `ServerToolset`, `launchGeneration`, stock occupancy lease, `lastFlush`, and the
  `target` used at launch.
- Registry/load order, audit rows (`sessionId` field), and owned-stock occupancy already derive from
  the runtime object, so they become per-session by construction.
- Launcher temp/session dirs already include a UUID (client side), so on-disk isolation is free.
- The process-wide guards (`stockClosing`, `stockResidual`) move into the session that owns them.

## Implementation plan (small commits)

1. Extract the current singleton state + lifecycle helpers from `main()` into
   `class XeditSessionRuntime` (constructor takes `{ audit, env }`, exposes `start`, `stop`,
   `restart`, `statusFields`, `dirty`, `flush`, `health`, `toolset`). Pure move, no behaviour change;
   `main()` keeps a one-element table.
2. Add `SessionTable` with resolution helper + `session` schema property on every tool, plus the new
   error codes (`session_required`, `ambiguous_session`, `unknown_session`).
3. Make `xedit_start` allocate ids and insert; make `xedit_stop`/`xedit_restart` operate per session.
4. Tests (`tests/unit/multi-session.test.ts`): start returns id; two runtimes keep separate
   adapters/status; tool without `session` and two sessions → `ambiguous_session`; with one →
   default; stop A leaves B ready; restart A keeps A's id and B untouched; audit rows carry the
   right session id.
5. Publish: build `dist`, pack a `releases/<tag>` tree + config-only overlay, DSH smoke: two
   sessions (MO2 KSkyrim + stock FO4) alive at once, read a record from each, stop both.

## Compatibility

Single-session callers (current skills, acceptance scripts) keep calling tools with no `session`
argument; they only need to pass it once a second session exists. No tool is removed and no field is
renamed.

## Implementation notes (2026-12-10)

- `src/runtime.ts` holds `XeditSessionRuntime` (one daemon per session: launch state, toolset, pending-save
  tracker, last flush, close retention, stock occupancy lease). `main()` only routes.
- `src/session-table.ts` owns id allocation filtering, resolution and the `session` schema injection.
- Per-session isolation: audit rows carry `sessionId`; the toolset id is the session id; the owned-stock
  occupancy latch lives under `<BGS_XEDIT_STOCK_STATE_DIR>/sessions/<sessionId>/`.
- `xedit_stop` retires the session id; `xedit_restart` keeps it.
- Known unrelated limitation found while smoking: `records.conflict_status` on very heavy records (for
  example WRLD `Skyrim.esm` 0x0000003C, child group 303k entries) answers with a reply larger than the
  owned-read client's 4 MB cap, so that single call fails with `Incomplete or oversized verified pipe reply`
  and the owned adapter latches `identityFailure` for the rest of the session. Cheap records (for example
  PLYR 0x00000014) read fine. Not multi-session specific; tracked with the owned-read work.

## Owned reply limits (2026-12-10)

- `Invoke-XeditClientOwnedPipe` used to refuse any reply above a hard 4 MiB with
  `Incomplete or oversized verified pipe reply`, and the MCP adapter then latched `identityFailure`
  for the whole session. Both are fixed:
  - reply cap is `BGS_XEDIT_OWNED_REPLY_MAX_BYTES` (default **64 MiB**); an oversized reply is a
    structured `reply_too_large` error carrying `bytes` and `limit`, raised only for that command;
  - per-command read budget is `BGS_XEDIT_OWNED_READ_TIMEOUT_SECONDS` (default **60 s**, the client's
    own ceiling), so a slow-but-legitimate answer is no longer mistaken for a broken pipe;
  - `identityFailure` now latches **only** on a real identity mismatch (`code: identity_mismatch` from
    pid/image/pipe-peer checks); timeouts, oversized replies and malformed replies leave the session usable;
  - the adapter's own boot probes (describe/capabilities/load order) always use the 64 MiB cap, so an
    operator lowering the cap for a test cannot stop a launch.
- `records.conflict_status` on a very heavy record (WRLD `Skyrim.esm` 0x0000003C, child group ~303k) is
  still a **daemon-side** problem: the native side needs longer than the 60 s client budget to build that
  answer, so the session is effectively busy until it finishes. Pagination/truncation of that command is
  xedit-dev's side; the client no longer locks the session out because of it.
