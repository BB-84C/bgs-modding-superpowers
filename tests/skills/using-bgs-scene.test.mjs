// Keeps skills/using-bgs-scene honest against the tools it documents.
// Run: node --test tests/skills/using-bgs-scene.test.mjs
import { test } from "node:test";
import assert from "node:assert/strict";
import { readFileSync, readdirSync, existsSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";

const repo = join(dirname(fileURLToPath(import.meta.url)), "..", "..");
const skillPath = join(repo, "skills", "using-bgs-scene", "SKILL.md");
const skill = readFileSync(skillPath, "utf8");

const frontmatter = (() => {
  const match = /^---\r?\n([\s\S]*?)\r?\n---\r?\n/.exec(skill);
  assert.ok(match, "SKILL.md must start with YAML frontmatter");
  const fields = {};
  for (const line of match[1].split(/\r?\n/)) {
    const entry = /^([a-z_]+):\s*(.*)$/.exec(line.trim());
    if (entry) fields[entry[1]] = entry[2];
  }
  return fields;
})();

function quotedToolNames(text) {
  const names = new Set();
  for (const match of text.matchAll(/`([a-z]+_[a-z_]+)`/g)) names.add(match[1]);
  return names;
}

function declaredTools(source) {
  const names = new Set();
  for (const match of source.matchAll(/name:\s*"([a-z]+_[a-z_]+)"/g)) names.add(match[1]);
  return names;
}

test("frontmatter names the skill and carries a trigger-bearing description", () => {
  assert.equal(frontmatter.name, "using-bgs-scene");
  assert.ok(frontmatter.description && frontmatter.description.length > 120, "description must explain when to load the skill");
  assert.match(frontmatter.description, /Triggers -/, "description must list triggers like the other using-* skills");
});

test("required sections are present and non-empty", () => {
  for (const heading of [
    "# Using bgs-scene",
    "## When To Use",
    "## Do Not Use It For",
    "## Prerequisites",
    "## Standard Workflow",
    "## Common Errors",
    "## Support Matrix",
    "## Verification Checklist",
    "## Outputs",
  ]) {
    assert.ok(skill.includes(heading), `missing section: ${heading}`);
    const body = skill.split(heading)[1]?.split(/\n## /)[0] ?? "";
    assert.ok(body.trim().length > 20, `section is empty: ${heading}`);
  }
});

test("standard workflow walks the arc in order", () => {
  const workflow = skill.split("## Standard Workflow")[1].split("\n## ")[0];
  const steps = ["### 1.", "### 2.", "### 3.", "### 4.", "### 5.", "### 6."].map((marker) => workflow.indexOf(marker));
  steps.forEach((position, index) => assert.notEqual(position, -1, `workflow is missing step ${index + 1}`));
  for (let index = 1; index < steps.length; index += 1) {
    assert.ok(steps[index] > steps[index - 1], `workflow step ${index + 1} is out of order`);
  }
  const step1 = workflow.slice(steps[0], steps[1]);
  const step2 = workflow.slice(steps[1], steps[2]);
  const step3 = workflow.slice(steps[2], steps[3]);
  const step4 = workflow.slice(steps[3], steps[4]);
  const step5 = workflow.slice(steps[4], steps[5]);
  const step6 = workflow.slice(steps[5]);
  assert.match(step1, /xedit_start\(/, "step 1 must start the xEdit session");
  assert.match(step1, /xedit_session\(/, "step 1 must call xedit_session before any xedit_call");
  assert.ok(/scene_view\(/.test(step2) && /scene_start\(/.test(step2), "step 2 must show both entry points");
  assert.match(step3, /scene_camera\(/, "step 3 must move the camera");
  assert.match(step4, /scene_capture\(/, "step 4 must capture");
  assert.match(step5, /scene_apply_records\(/, "step 5 must push the edited record");
  assert.match(step5, /copy_into/, "step 5 must show the override route");
  assert.ok(/scene_close\(/.test(step6) && /xedit_stop\(/.test(step6), "step 6 must tear down both sessions");
});

test("every quoted tool name exists in one of the two MCP servers", () => {
  const xedit = readFileSync(join(repo, "tools", "xedit-mcp", "src", "index.ts"), "utf8");
  const scene = readFileSync(join(repo, "tools", "bgs-scene-mcp", "src", "index.ts"), "utf8");
  const known = new Set([...declaredTools(xedit), ...declaredTools(scene)]);
  assert.ok(known.size > 20, "tool extraction found suspiciously few tools");
  const validated = [...quotedToolNames(skill)].filter((name) => name.startsWith("xedit_") || name.startsWith("scene_"));
  assert.ok(validated.length >= 8, `expected the skill to quote its tools, found ${validated.length}`);
  for (const name of validated) {
    assert.ok(known.has(name), `skill quotes unknown tool: ${name}`);
  }
});

test("documented error codes still exist in the server sources", () => {
  const sources = ["tools/xedit-mcp/src", "tools/bgs-scene-mcp/src"].flatMap((dir) => {
    return readdirSync(join(repo, dir))
      .filter((file) => file.endsWith(".ts"))
      .map((file) => readFileSync(join(repo, dir, file), "utf8"));
  });
  const blob = sources.join("\n");
  for (const code of ["invalid_frame", "ambiguous_session", "state_violation", "unknown_session", "session_dead"]) {
    assert.ok(blob.includes(`"${code}"`), `documented MCP error code is gone from the servers: ${code}`);
  }
  // mutation_not_allowed comes from the xEdit daemon itself, not from these sources.
  assert.match(skill, /mutation_not_allowed/, "the skill must still document the daemon's master-edit refusal");
});

test("support matrix and the read-only path stay documented", () => {
  assert.match(skill, /cell\.references/, "the skill must name the native cell roster command");
  assert.match(skill, /stock-read-only`? is enough for both records and cells/i, "the skill must state that read-only sessions can render");
  assert.match(skill, /rosterSource/, "the skill must document how the receipt reports the roster path");
  const ng = skill.split("| TES5 NG")[1].split("\n")[0];
  assert.ok(ng.includes("✅"), "TES5 NG must be marked verified once it has been");
  assert.match(ng, /scene_apply_records/, "NG must document the verified REFR update route");
  assert.match(ng, /mounted LAND refresh only in `stock-owned-edit` streams/i, "limit terrain refresh to mounted LAND in owned streams");
  assert.match(ng, /not distant LOD/i, "do not promise distant LOD edits");
  assert.match(skill, /affected:writeResult\.affected/);
  assert.match(skill, /Do not mix REFR and LAND updates/);
  assert.match(skill, /Starfield overview requires xEdit 0\.48\+.*BGS_XEDIT_EXPORT_ROOT/);
  assert.match(skill, /T3 full-control.*Never raise the ceiling/i);
  assert.ok(existsSync(join(repo, "tools", "bgs-mod-compare", "compare.py")));
  assert.ok(existsSync(join(repo, "skills", "comparing-bgs-mod-visuals", "SKILL.md")));
});

test("support matrix names all four games, not just one", () => {
  for (const game of ["TES5 classic", "TES5 NG", "FO4", "Starfield"]) {
    assert.ok(skill.includes(game), `support matrix is missing ${game}`);
  }
  const matrix = skill.split("## Support Matrix")[1].split("\n## ")[0];
  assert.equal((matrix.match(/^\|/gm) ?? []).length >= 6, true, "support matrix must be a table with a row per game");
});

test("the skill never promises save/persist semantics", () => {
  assert.match(skill, /never saves plugins/i);
  assert.match(skill, /in-memory edits die with the xEdit session/i);
});

test("documented call arguments match the tool schemas", () => {
  const scene = readFileSync(join(repo, "tools", "bgs-scene-mcp", "src", "index.ts"), "utf8");
  const xedit = readFileSync(join(repo, "tools", "xedit-mcp", "src", "index.ts"), "utf8");
  const schemaOf = (source, tool) => {
    const start = source.indexOf(`name: "${tool}"`);
    assert.notEqual(start, -1, `tool not found in sources: ${tool}`);
    const block = source.slice(start, source.indexOf("},\n  {", start));
    return block;
  };
  // Arguments this skill teaches must be accepted by the live schemas.
  const expectations = [
    [scene, "scene_view", ["cell", "record", "out"]],
    [scene, "scene_start", ["cell", "record", "preset", "package"]],
    [scene, "scene_camera", ["look_at", "orbit", "move", "preset", "camera"]],
    [scene, "scene_apply_records", ["records", "affected"]],
    [xedit, "xedit_start", ["launchMode", "gameMode", "iKnowWhatImDoing", "moProfile", "moRoot"]],
    [xedit, "xedit_find_record", ["editorId", "signature"]],
    [xedit, "xedit_find_records_by_pattern", ["signatures", "file", "limit"]],
  ];
  // Every session-scoped tool accepts `session`: the scene server injects it through
  // withSessionSelector, the xEdit server through its shared launch/session properties.
  const sceneWorker = readFileSync(join(repo, "tools", "bgs-scene-mcp", "src", "worker.ts"), "utf8");
  assert.match(sceneWorker, /withSessionSelector/, "scene server must keep injecting the session selector");
  assert.ok(xedit.includes('session'), "xEdit server must keep its session argument");
  assert.match(skill, /"session": "sc_/, "skill must show the scene session argument");
  assert.match(skill, /"session": "xs_/, "skill must show the xEdit session argument");
  for (const [source, tool, args] of expectations) {
    const block = schemaOf(source, tool);
    for (const arg of args) {
      // Launch/session arguments are spread from shared property blocks, so accept
      // the name anywhere in the server source when the tool block itself omits it.
      assert.ok(block.includes(`${arg}:`) || source.includes(`${arg}:`), `${tool} schema no longer accepts ${arg}`);
      const mentioned = skill.includes(`"${arg}"`) || skill.includes(`${arg}:`) || skill.includes(`\`${arg}\``);
      assert.ok(mentioned, `skill does not mention ${tool}'s ${arg}`);
    }
  }
});

test("the shipped example values and receipt fields stay correct", () => {
  assert.ok(!/(?<![0-9])6\.4065857/.test(skill), "the set_value example must not carry the truncated 6.4 value");
  assert.match(skill, /76\.4065857/, "the set_value example must show the 76.4 value");
  assert.match(skill, /requestedPath/, "the receipt path echo must be documented");
  assert.match(skill, /placement/, "xedit_read_record must be documented as returning placement");
  assert.match(skill, /dsh --profile .* --dump-config/, "the missing-scene-tool diagnosis must name the config dump");
  assert.match(skill, /force: true/, "xedit_stop's force/dirty behavior must be stated");
});

test("related skills exist in the repo", () => {
  for (const name of ["xedit-automation", "xedit-conflict-audit", "writing-bgs-load-order"]) {
    assert.ok(existsSync(join(repo, "skills", name, "SKILL.md")), `related skill missing: ${name}`);
  }
});
