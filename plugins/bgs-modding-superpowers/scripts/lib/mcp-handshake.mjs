// Minimal MCP stdio handshake probe, dependency-free.
//
// `scripts/verify-plugin-bundle.ps1` runs this against each server's built
// dist/index.js so "the checkout can start its MCP servers" is proven by the
// protocol itself, not by "the file exists". Deliberately no imports: it must run
// on a bare git clone where no node_modules is installed yet.
//
// Usage: node mcp-handshake.mjs <path-to-dist-index.js> [--timeout-seconds N]
// Prints one JSON object on stdout and exits 0 (ok) / 1 (failure).

import { spawn } from "node:child_process";
import { existsSync } from "node:fs";

const args = process.argv.slice(2);
const serverPath = args.find((a) => !a.startsWith("--"));
if (!serverPath) {
  console.log(JSON.stringify({ ok: false, error: "usage: mcp-handshake.mjs <server.js> [--timeout-seconds N]" }));
  process.exit(2);
}
const timeoutFlagIndex = args.indexOf("--timeout-seconds");
const timeoutSeconds = timeoutFlagIndex >= 0 ? Number(args[timeoutFlagIndex + 1]) || 60 : 60;

if (!existsSync(serverPath)) {
  console.log(JSON.stringify({ ok: false, error: `server not found: ${serverPath}` }));
  process.exit(1);
}

const child = spawn(process.execPath, [serverPath], {
  stdio: ["pipe", "pipe", "pipe"],
  windowsHide: true,
  env: { ...process.env },
});

let stdout = "";
let stderr = "";
let settled = false;

function finish(result, code) {
  if (settled) return;
  settled = true;
  try {
    child.kill();
  } catch {
    /* ignore */
  }
  console.log(JSON.stringify(result));
  process.exit(code);
}

const timer = setTimeout(() => {
  finish({ ok: false, error: `handshake timed out after ${timeoutSeconds}s`, stderr: stderr.slice(-2000) }, 1);
}, timeoutSeconds * 1000);
timer.unref?.();

child.stderr.on("data", (chunk) => {
  stderr += chunk.toString();
});

const pending = new Map();

function send(message) {
  child.stdin.write(JSON.stringify(message) + "\n");
}

function readMessage(line) {
  const trimmed = line.trim();
  if (!trimmed) return;
  let message;
  try {
    message = JSON.parse(trimmed);
  } catch {
    return;
  }
  if (message.id !== undefined && pending.has(message.id)) {
    const resolve = pending.get(message.id);
    pending.delete(message.id);
    resolve(message);
  }
}

child.stdout.on("data", (chunk) => {
  stdout += chunk.toString();
  let newlineIndex;
  while ((newlineIndex = stdout.indexOf("\n")) >= 0) {
    const line = stdout.slice(0, newlineIndex);
    stdout = stdout.slice(newlineIndex + 1);
    readMessage(line);
  }
});

function request(id, method, params) {
  return new Promise((resolve) => {
    pending.set(id, resolve);
    send({ jsonrpc: "2.0", id, method, params });
  });
}

try {
  const init = await request(1, "initialize", {
    protocolVersion: "2024-11-05",
    capabilities: {},
    clientInfo: { name: "bgs-plugin-bundle-verify", version: "1.0.0" },
  });
  if (init?.error) {
    finish({ ok: false, stage: "initialize", error: init.error, stderr: stderr.slice(-2000) }, 1);
  }
  send({ jsonrpc: "2.0", method: "notifications/initialized", params: {} });
  const list = await request(2, "tools/list", {});
  if (list?.error) {
    finish({ ok: false, stage: "tools/list", error: list.error, stderr: stderr.slice(-2000) }, 1);
  }
  const tools = list?.result?.tools ?? [];
  finish(
    {
      ok: true,
      server: init?.result?.serverInfo ?? null,
      protocolVersion: init?.result?.protocolVersion ?? null,
      toolCount: tools.length,
      toolNames: tools.slice(0, 5).map((tool) => tool.name),
      stderr: stderr.trim() ? stderr.slice(-2000) : undefined,
    },
    0,
  );
} catch (error) {
  finish({ ok: false, stage: "exception", error: String(error), stderr: stderr.slice(-2000) }, 1);
}
