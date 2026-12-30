import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import {
  locateStitchJs,
  resolveWorkspaceId,
  runStitch,
  validateIdentifier,
} from './push-telemetry-to-stitch.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const SCRIPT_PATH = path.join(__dirname, 'push-telemetry-to-stitch.mjs');

function makeTempDir(prefix) {
  return fs.mkdtempSync(path.join(os.tmpdir(), prefix));
}

function createFakeStitchJs(baseDir, relParts = ['node_modules', '@google', 'stitch', 'dist', 'stitch.js'], code = '') {
  const fullPath = path.join(baseDir, ...relParts);
  fs.mkdirSync(path.dirname(fullPath), { recursive: true });
  fs.writeFileSync(fullPath, code || '// fake stitch.js\n', 'utf8');
  return fullPath;
}

test('validateIdentifier accepts valid UUIDs and Stitch resource IDs', () => {
  const validIds = [
    '99e359e4-4724-4360-bb4c-0edc1726944e',
    'ctx-telemetry-2026',
    'ws_prod.v1-alpha',
    'A1b2C3',
  ];
  for (const id of validIds) {
    assert.equal(validateIdentifier(id, 'testId'), id);
  }
});

test('validateIdentifier rejects shell metacharacters, spaces, empty strings, and leading hyphens', () => {
  const invalidIds = [
    '',
    ' ',
    'abc def',
    'abc&whoami',
    'abc|calc',
    'abc>out.txt',
    'abc<in.txt',
    '%COMSPEC%',
    'abc"def',
    "abc'def",
    'abc`id`',
    'abc$(id)',
    'abc;ls',
    'abc\ndef',
    '../escape',
    '-w',
    '--inject',
  ];
  for (const bad of invalidIds) {
    assert.throws(
      () => validateIdentifier(bad, 'workspaceId'),
      /Invalid workspaceId/,
      `Expected ${JSON.stringify(bad)} to be rejected`,
    );
  }
});

test('resolveWorkspaceId validates CLI and .stitch.json workspace IDs without silent fallback', (t) => {
  const tmpDir = makeTempDir('micwatch-ws-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  assert.equal(
    resolveWorkspaceId('99e359e4-4724-4360-bb4c-0edc1726944e', { repoRoot: tmpDir }),
    '99e359e4-4724-4360-bb4c-0edc1726944e',
  );

  assert.throws(
    () => resolveWorkspaceId('bad&whoami', { repoRoot: tmpDir }),
    /Invalid workspaceId/,
  );

  fs.writeFileSync(
    path.join(tmpDir, '.stitch.json'),
    JSON.stringify({ workspace: 'ctx-from-file_1.0' }),
    'utf8',
  );
  assert.equal(resolveWorkspaceId('', { repoRoot: tmpDir }), 'ctx-from-file_1.0');

  fs.writeFileSync(
    path.join(tmpDir, '.stitch.json'),
    JSON.stringify({ workspace: '99e359e4&calc.exe' }),
    'utf8',
  );
  assert.throws(
    () => resolveWorkspaceId('', { repoRoot: tmpDir }),
    /Invalid workspaceId/,
  );
});

test('locateStitchJs resolves stitch.js from PATH sibling node_modules with Windows-style PATH', (t) => {
  const tmpDir = makeTempDir('micwatch-path-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const binDir = path.join(tmpDir, 'npm-global');
  const stitchJs = createFakeStitchJs(binDir);

  const found = locateStitchJs({
    platform: 'win32',
    execPath: path.join(tmpDir, 'empty-node', 'node.exe'),
    env: { Path: `"${binDir}";${path.join(tmpDir, 'missing')}` },
  });
  assert.equal(found, stitchJs);
});

test('locateStitchJs resolves stitch.js by parsing stitch.cmd shims on PATH', (t) => {
  const tmpDir = makeTempDir('micwatch-cmd-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const shimDir = path.join(tmpDir, 'shims');
  const customStitch = createFakeStitchJs(tmpDir, ['custom-pkg', 'dist', 'stitch.js']);
  fs.mkdirSync(shimDir, { recursive: true });
  fs.writeFileSync(
    path.join(shimDir, 'stitch.cmd'),
    '@ECHO off\r\nSET dp0=%~dp0\r\n"%_prog%" "%dp0%\\..\\custom-pkg\\dist\\stitch.js" %*\r\n',
    'utf8',
  );

  const found = locateStitchJs({
    platform: 'win32',
    execPath: path.join(tmpDir, 'empty-node', 'node.exe'),
    env: { PATH: shimDir },
  });
  assert.equal(found, customStitch);
});

test('locateStitchJs resolves stitch.js via PATH symlink and npm_config_prefix', (t) => {
  const tmpDir = makeTempDir('micwatch-link-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const binDir = path.join(tmpDir, 'bin');
  fs.mkdirSync(binDir, { recursive: true });
  const targetStitch = createFakeStitchJs(tmpDir, ['pkg', 'dist', 'stitch.js']);
  fs.symlinkSync(targetStitch, path.join(binDir, 'stitch'));

  const foundViaSymlink = locateStitchJs({
    platform: 'linux',
    execPath: path.join(tmpDir, 'empty-node', 'node'),
    env: { PATH: binDir },
  });
  assert.equal(foundViaSymlink, fs.realpathSync(targetStitch));

  const prefixDir = path.join(tmpDir, 'prefix');
  const prefixStitch = createFakeStitchJs(prefixDir);
  const foundViaPrefix = locateStitchJs({
    platform: 'win32',
    execPath: path.join(tmpDir, 'empty-node', 'node.exe'),
    env: { npm_config_prefix: prefixDir, PATH: '' },
  });
  assert.equal(foundViaPrefix, prefixStitch);

  const notFound = locateStitchJs({
    platform: 'win32',
    execPath: path.join(tmpDir, 'empty-node', 'node.exe'),
    env: { PATH: path.join(tmpDir, 'nonexistent') },
  });
  assert.equal(notFound, null);
});

test('runStitch never sets shell: true and fails closed on Windows when stitch.js is missing', () => {
  const calls = [];
  const fakeSpawn = (cmd, args, opts) => {
    calls.push({ cmd, args, opts });
    return { status: 0, stdout: '{}', stderr: '' };
  };

  // Windows with stitch.js resolved: spawns node directly with shell: false
  runStitch('C:\\npm\\stitch.js', ['create', 'context'], {
    platform: 'win32',
    execPath: 'C:\\node\\node.exe',
    spawn: fakeSpawn,
  });
  assert.equal(calls.length, 1);
  assert.equal(calls[0].cmd, 'C:\\node\\node.exe');
  assert.deepEqual(calls[0].args, ['C:\\npm\\stitch.js', 'create', 'context']);
  assert.equal(calls[0].opts.shell, false);

  // Windows without stitch.js: fails closed and never invokes spawn
  calls.length = 0;
  assert.throws(
    () =>
      runStitch(null, ['create', 'context'], {
        platform: 'win32',
        execPath: 'C:\\node\\node.exe',
        spawn: fakeSpawn,
      }),
    /Refusing to invoke stitch through cmd\.exe/,
  );
  assert.equal(calls.length, 0);

  // Non-Windows without stitch.js: spawns 'stitch' directly with shell: false
  runStitch(null, ['create', 'context'], {
    platform: 'linux',
    execPath: '/usr/bin/node',
    spawn: fakeSpawn,
  });
  assert.equal(calls.length, 1);
  assert.equal(calls[0].cmd, 'stitch');
  assert.equal(calls[0].opts.shell, false);
});

test('CLI rejects malicious workspaceId and savedContextId before executing stitch', (t) => {
  const tmpDir = makeTempDir('micwatch-cli-reject-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const markerFile = path.join(tmpDir, 'stitch-was-invoked.txt');
  const binDir = path.join(tmpDir, 'bin');
  createFakeStitchJs(
    binDir,
    ['node_modules', '@google', 'stitch', 'dist', 'stitch.js'],
    `import fs from 'node:fs'; fs.writeFileSync(${JSON.stringify(markerFile)}, 'ran');\n`,
  );

  const env = { ...process.env, HOME: tmpDir, PATH: binDir };

  const badCases = [
    ['--dry-run', '--workspace', 'abc&whoami'],
    ['--dry-run', '--workspace', 'abc|cat'],
    ['--dry-run', '--workspace', 'abc>pwn'],
    ['--dry-run', '--workspace', '%TEMP%'],
    ['--dry-run', '--workspace', 'abc"def'],
    ['--dry-run', '--workspace', 'abc def'],
    ['--dry-run', '--workspace', '99e359e4-4724-4360-bb4c-0edc1726944e', '--context-id', 'ctx&whoami'],
    ['--dry-run', '--workspace', '99e359e4-4724-4360-bb4c-0edc1726944e', '--context-id', 'ctx | id'],
  ];

  for (const cliArgs of badCases) {
    const res = spawnSync(process.execPath, [SCRIPT_PATH, ...cliArgs], {
      env,
      encoding: 'utf8',
    });
    assert.notEqual(res.status, 0, `Expected non-zero exit for args: ${cliArgs.join(' ')}`);
    assert.match(res.stderr, /Invalid (workspaceId|savedContextId)/);
    assert.equal(fs.existsSync(markerFile), false, 'stitch.js must not be invoked on invalid IDs');
  }

  // Also test invalid telemetry_context_id from config.ini
  const appDir = path.join(tmpDir, '.config', 'NomiWatchMic');
  fs.mkdirSync(appDir, { recursive: true });
  fs.writeFileSync(path.join(appDir, 'config.ini'), 'telemetry_context_id=bad&id\n', 'utf8');
  const iniRes = spawnSync(
    process.execPath,
    [SCRIPT_PATH, '--dry-run', '--workspace', '99e359e4-4724-4360-bb4c-0edc1726944e'],
    { env, encoding: 'utf8' },
  );
  assert.notEqual(iniRes.status, 0);
  assert.match(iniRes.stderr, /Invalid savedContextId/);
  assert.equal(fs.existsSync(markerFile), false);

  // Also test invalid contextId from stitch_state.json
  fs.unlinkSync(path.join(appDir, 'config.ini'));
  const telemetryDir = path.join(appDir, 'telemetry');
  fs.mkdirSync(telemetryDir, { recursive: true });
  fs.writeFileSync(
    path.join(telemetryDir, 'stitch_state.json'),
    JSON.stringify({ contextId: 'ctx>evil' }),
    'utf8',
  );
  const stateRes = spawnSync(
    process.execPath,
    [SCRIPT_PATH, '--dry-run', '--workspace', '99e359e4-4724-4360-bb4c-0edc1726944e'],
    { env, encoding: 'utf8' },
  );
  assert.notEqual(stateRes.status, 0);
  assert.match(stateRes.stderr, /Invalid savedContextId/);
  assert.equal(fs.existsSync(markerFile), false);
});

test('CLI preserves normal --dry-run and live upload behavior with valid IDs', (t) => {
  const tmpDir = makeTempDir('micwatch-cli-ok-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const binDir = path.join(tmpDir, 'bin');
  const recordedArgsPath = path.join(tmpDir, 'recorded-args.json');
  createFakeStitchJs(
    binDir,
    ['node_modules', '@google', 'stitch', 'dist', 'stitch.js'],
    `import fs from 'node:fs';
fs.writeFileSync(${JSON.stringify(recordedArgsPath)}, JSON.stringify(process.argv.slice(2)));
process.stdout.write(JSON.stringify({ id: 'ctx-created-123' }) + '\\n');
`,
  );

  const env = { ...process.env, HOME: tmpDir, PATH: binDir };
  const workspaceId = '99e359e4-4724-4360-bb4c-0edc1726944e';
  const statePath = path.join(tmpDir, '.config', 'NomiWatchMic', 'telemetry', 'stitch_state.json');

  // Dry run should pass --dry-run and not write stitch_state.json
  const dryRes = spawnSync(
    process.execPath,
    [SCRIPT_PATH, '--dry-run', '--workspace', workspaceId],
    { env, encoding: 'utf8' },
  );
  assert.equal(dryRes.status, 0, dryRes.stderr);
  const dryArgs = JSON.parse(fs.readFileSync(recordedArgsPath, 'utf8'));
  assert.equal(dryArgs[0], 'create');
  assert.equal(dryArgs[1], 'context');
  assert.equal(dryArgs.includes('--dry-run'), true);
  assert.equal(fs.existsSync(statePath), false);

  // Live run should write stitch_state.json
  const liveRes = spawnSync(
    process.execPath,
    [SCRIPT_PATH, '--workspace', workspaceId],
    { env, encoding: 'utf8' },
  );
  assert.equal(liveRes.status, 0, liveRes.stderr);
  const savedState = JSON.parse(fs.readFileSync(statePath, 'utf8'));
  assert.equal(savedState.workspaceId, workspaceId);
  assert.equal(savedState.contextId, 'ctx-created-123');
});
