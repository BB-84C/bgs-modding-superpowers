// For opt-in release checks only. Do not assume npm's global install layout:
// a packaged Host can ship its own Node and hoist MCP dependencies.
import assert from 'node:assert/strict';
import { readFileSync, realpathSync } from 'node:fs';
import { createRequire } from 'node:module';
import { isAbsolute, join } from 'node:path';

export function hostRuntime(env = process.env) {
  const installed = env.DSH_INSTALL_DIR && join(env.DSH_INSTALL_DIR, 'package.json');
  const anchor = installed || env.BGS_DSH_PACKAGE_JSON;
  assert(anchor && isAbsolute(anchor), 'set DSH_INSTALL_DIR or BGS_DSH_PACKAGE_JSON to the active DSH installation');
  if (installed && env.BGS_DSH_PACKAGE_JSON) {
    assert.equal(realpathSync(env.BGS_DSH_PACKAGE_JSON), realpathSync(installed), 'conflicting DSH installations');
  }
  if (env.DSH_NODE_EXECUTABLE) {
    assert.equal(realpathSync(process.execPath), realpathSync(env.DSH_NODE_EXECUTABLE), 'use the DSH Host Node executable');
  }
  const pkg = JSON.parse(readFileSync(anchor, 'utf8'));
  assert.equal(pkg.name, '@deepseek-ai/dsh');
  const require = createRequire(anchor);
  const boot = require('@deepseek-ai/dsh-app-boot');
  assert.equal(boot.getDshRuntimeVersion(), pkg.version, 'DSH CLI and app-boot version mismatch');
  const transport = createRequire(require.resolve('@deepseek-ai/dsh-mcp-client'));
  const { scrubbedParentEnv } = transport('@deepseek-ai/dsh-subprocess');
  assert.equal(typeof scrubbedParentEnv, 'function');
  return { version: pkg.version, scrubbedParentEnv, check: manifest => boot.evaluatePluginCompatibility(manifest) };
}
