# Read a profile and one virtual file on the same MO2 connection

`mo2_observe_target` is a read-only observation tool. The existing profile-only request remains `{ "target_id": "example-target" }`. Optionally add `"file_id": "example-file"` to observe one pre-approved plugin leaf under a specific active profile. Both IDs are host-issued opaque identifiers. A caller cannot pass a path, a pipe name, a PID, or a profile selection. The tool does not start or switch MO2, change the current binding, or enable or write files.

## Host configuration

Use a matched MCP/helper and live-bridge release. The following is a **schematic example only**; do not use these example values as live identities.

- In the MCP host environment, `BGS_MO2_TARGET_OBSERVATION` is a JSON array. For an existing target, set `allow_read: true`, configure its approved `organizer_image` and `peer` pins (expected local pipe, PID, creation FILETIME, and the same image), and add `file_ids: ["example-file"]` on that target. `BGS_MO2_PEER_PYTHON` identifies the approved local Python executable for the packaged helper. Keep the normal workspace tool grant in place.
- In the bridge host's own trusted environment, `BGS_MO2_SCOPED_VFS` is one JSON object with `file_id`, `leaf`, `profile_name`, and `profile_path`. For example, `file_id` may be `example-file` and `leaf` may be `Example.esp`; the leaf is relative to the virtual Data root, not an arbitrary path. Supply the exact expected profile name and its ordinary, drive-letter absolute Windows path. On each side the bridge changes `/` to `\` in the profile path, rejects malformed paths, then compares the result and profile name exactly both before and after querying. It does not fold case, dots, duplicate or trailing separators, UNC paths, or other aliases. The scoped result reports the validated path using `\`; `resolvePath` and legacy profile-only reply formats are unchanged. Configure this authority only on the intended Organizer host. Neither process consumes policy from tool arguments.
- Without `file_id` the profile-only path is unaffected by the bridge's file policy. A scoped request has no fallback to the bound instance, sidecar, or a filesystem search. Install/upgrade or launch a bridge only via the documented host workflow and its usual authorization; configuring identifiers isn't proof that a host is active.

## Interpret the result

| Outcome | Meaning |
|---|---|
| `verified` | Legacy profile-only observation. |
| `file_observed` | The authenticated host returned a matching profile, an absolute resolved path, and origin names for the configured leaf. Origins are returned as provided by Organizer, not ranked or certified individually. |
| `profile_mismatch` | The expected profile was not present or changed during the observation; no profile or file data is returned. |
| `busy` / `deadline_exceeded` | The bridge's one read slot was occupied, or its monotonic one-second deadline expired. An expired queued read won't call Organizer. A synchronous native call already in progress is **not interrupted** and holds the slot until it returns; late data is discarded. This is not an end-to-end response-time guarantee. |
| `unavailable` | Organizer failed or one/both file fields were empty or unusable. This does **not** prove the file is missing. |
| `unknown` | The response could not be validated as a correlated, authenticated scoped reply. Do not fall back to an untrusted path. |
| `target_observation_not_granted` / `target_file_not_granted` | Local host admission refused; no helper invocation. |
| `scoped_file_not_granted` | The authenticated bridge refused the file; the MCP records `refused` and returns no profile, path, or origins. |

This observation is not an atomic VFS snapshot, proof of actual xEdit/game loading, complete mod roster, or permission to write. A native call might have another state change between the two profile reads.

## Regression tests

From the observer MCP package, run `npm test -- --run tests/observer-scoped-file.test.ts`. From the repository root, run `python -B tests/test_mo2_scoped_file.py`. These are isolated contract tests: synthetic policies, guarded helper/native declarations, and a real in-memory bridge queue under a controlled clock. They open no MO2, Qt, pipe, or game files. For release qualification, additionally check the portable package's registration and exercise its extracted helper and paired bridge in an isolated Windows host; the unit tests do not replace this check.
