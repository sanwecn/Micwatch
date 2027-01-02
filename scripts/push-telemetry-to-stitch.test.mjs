import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import test from 'node:test';
import { fileURLToPath } from 'node:url';

import {
  DEFAULT_ANNOTATIONS,
  DEFAULT_DATA_SOURCE,
  DEFAULT_DESCRIPTION,
  DEFAULT_SCHEMA,
  MAX_IDENTIFIER_LEN,
  buildFallbackPayload,
  locateStitchJs,
  parseDiagnosticsErrorCounts,
  readIniKey,
  resolveWorkspaceId,
  runStitch,
  validateIdentifier,
} from './push-telemetry-to-stitch.mjs';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const REPO_ROOT = path.resolve(__dirname, '..');
const SCRIPT_PATH = path.join(__dirname, 'push-telemetry-to-stitch.mjs');
const NATIVE_TELEMETRY_HPP = path.join(REPO_ROOT, 'pc-companion-native', 'src', 'telemetry.hpp');
const NATIVE_DIAGNOSTICS_HPP = path.join(REPO_ROOT, 'pc-companion-native', 'src', 'diagnostics.hpp');

function makeTempDir(prefix) {
  return fs.mkdtempSync(path.join(os.tmpdir(), prefix));
}

function createFakeStitchJs(baseDir, relParts = ['node_modules', '@google', 'stitch', 'dist', 'stitch.js'], code = '') {
  const fullPath = path.join(baseDir, ...relParts);
  fs.mkdirSync(path.dirname(fullPath), { recursive: true });
  fs.writeFileSync(fullPath, code || '// fake stitch.js\n', 'utf8');
  return fullPath;
}

function cliFixture(tmpDir, code) {
  const binDir = path.join(tmpDir, 'bin');
  const stitchJs = createFakeStitchJs(binDir, undefined, code);
  // Keep the subprocess away from the user's profile, npm prefix and Stitch credentials.
  const env = { HOME: tmpDir, PATH: binDir };
  let configRoot = path.join(tmpDir, '.config');
  if (process.platform === 'win32') {
    env.USERPROFILE = tmpDir;
    env.APPDATA = path.join(tmpDir, 'Roaming');
    env.LOCALAPPDATA = path.join(tmpDir, 'Local');
    configRoot = env.APPDATA;
  }
  // Node-adjacent installations take precedence over PATH. Never run a real upload.
  assert.equal(locateStitchJs({ env }), stitchJs);
  return { env, appDir: path.join(configRoot, 'NomiWatchMic') };
}

test('validateIdentifier accepts valid UUIDs and Stitch resource IDs', () => {
  const validIds = [
    '99e359e4-4724-4360-bb4c-0edc1726944e',
    'ctx-telemetry-2026',
    'ws_prod.v1-alpha',
    'ctx..123',
    'A1b2C3',
    'a'.repeat(MAX_IDENTIFIER_LEN),
  ];
  for (const id of validIds) {
    assert.equal(validateIdentifier(id, 'testId'), id);
  }
});

test('validateIdentifier rejects shell metacharacters, spaces, empty strings, and leading hyphens', () => {
  const invalidIds = [
    '',
    ' ',
    '.',
    '..',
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
    'a'.repeat(MAX_IDENTIFIER_LEN + 1),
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
  const shim = path.join(binDir, 'stitch');
  let fsImpl = fs;
  try {
    fs.symlinkSync(targetStitch, shim);
  } catch (err) {
    if (process.platform !== 'win32' || err.code !== 'EPERM') throw err;
    // Without file symlink privileges, resolve the same file through a real NTFS
    // directory junction. Only adapt the extensionless shim lookup.
    fs.symlinkSync(path.dirname(targetStitch), shim, 'junction');
    fsImpl = Object.create(fs);
    fsImpl.realpathSync = (p) => fs.realpathSync(p === shim ? path.join(p, 'stitch.js') : p);
  }

  const linkOptions = {
    platform: 'linux',
    execPath: path.join(tmpDir, 'empty-node', 'node'),
    env: { PATH: binDir },
    fsImpl,
  };
  const foundViaSymlink = locateStitchJs(linkOptions);
  assert.equal(foundViaSymlink, fs.realpathSync(targetStitch));
  fs.unlinkSync(targetStitch);
  assert.equal(locateStitchJs(linkOptions), null, 'must reject a missing link target');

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
  const { env, appDir } = cliFixture(
    tmpDir,
    `import fs from 'node:fs'; fs.writeFileSync(${JSON.stringify(markerFile)}, 'ran');\n`,
  );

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
  fs.mkdirSync(appDir, { recursive: true });
  fs.writeFileSync(path.join(appDir, 'config.ini'), '[Settings]\ntelemetry_context_id=bad&id\n', 'utf8');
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

  const recordedArgsPath = path.join(tmpDir, 'recorded-args.json');
  const { env, appDir } = cliFixture(
    tmpDir,
    `import fs from 'node:fs';
fs.writeFileSync(${JSON.stringify(recordedArgsPath)}, JSON.stringify(process.argv.slice(2)));
process.stdout.write(JSON.stringify({ id: 'ctx-created-123' }) + '\\n');
`,
  );

  const workspaceId = '99e359e4-4724-4360-bb4c-0edc1726944e';
  const statePath = path.join(appDir, 'telemetry', 'stitch_state.json');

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
  fs.unlinkSync(recordedArgsPath);
  const liveRes = spawnSync(
    process.execPath,
    [SCRIPT_PATH, '--workspace', workspaceId],
    { env, encoding: 'utf8' },
  );
  assert.equal(liveRes.status, 0, liveRes.stderr);
  const liveArgs = JSON.parse(fs.readFileSync(recordedArgsPath, 'utf8'));
  assert.deepEqual(liveArgs.slice(0, 4), ['create', 'context', '-w', workspaceId]);
  assert.equal(liveArgs.includes('--dry-run'), false);
  const savedState = JSON.parse(fs.readFileSync(statePath, 'utf8'));
  assert.equal(savedState.workspaceId, workspaceId);
  assert.equal(savedState.contextId, 'ctx-created-123');
});

function extractCppConstString(source, constantName) {
  const re = new RegExp(`constexpr\\s+const\\s+char\\*\\s+${constantName}\\s*=\\s*"([^"]+)";`);
  const match = re.exec(source);
  assert.ok(match, `Expected C++ constant ${constantName} in telemetry.hpp`);
  return match[1];
}

function extractNativeTelemetryContract(telemetryHppText, diagnosticsHppText) {
  const dataSource = extractCppConstString(telemetryHppText, 'kTelemetryDataSource');
  const schema = extractCppConstString(telemetryHppText, 'kTelemetrySchemaName');
  const description = extractCppConstString(telemetryHppText, 'kTelemetryDescription');

  const annotationsMatch = /out\s*\+=\s*"\\"annotations\\":(\{[^;]+\}),";/.exec(telemetryHppText);
  assert.ok(annotationsMatch, 'Expected annotations JSON serialization in telemetry.hpp');
  const annotations = JSON.parse(annotationsMatch[1].replace(/\\"/g, '"'));

  const repeatMatch =
    /if\s*\(\s*ev\.repeatCount\s*>\s*1\s*\)\s*\{\s*row\s*\+=\s*L"([^"]+)"\s*\+\s*std::to_wstring\(ev\.repeatCount\)\s*\+\s*L"([^"]+)";\s*\}/.exec(
      diagnosticsHppText,
    );
  assert.ok(repeatMatch, 'Expected (x<N>) repeatCount suffix formatting in diagnostics.hpp');

  assert.match(
    diagnosticsHppText,
    /L"\["\s*\+\s*ev\.timestamp\s*\+\s*L"\] \["\s*\+\s*diagSeverityToString\(ev\.severity\)\s*\+\s*L"\] \["\s*\+\s*ev\.subsystem\s*\+\s*L"\] "\s*\+\s*ev\.code/,
    'Expected diagnostic row header format in diagnostics.hpp',
  );
  assert.match(
    telemetryHppText,
    /counts\[key\]\s*\+=\s*std::max<uint32_t>\(1u,\s*ev\.repeatCount\);/,
    'Expected aggregateDiagErrorCodes to weight by repeatCount in telemetry.hpp',
  );

  return {
    dataSource,
    schema,
    description,
    annotations,
    repeatPrefix: repeatMatch[1],
    repeatSuffix: repeatMatch[2],
  };
}

function assertTelemetryContractParity(nativeContract, scriptContract) {
  assert.equal(scriptContract.dataSource, nativeContract.dataSource, 'dataSource mismatch');
  assert.equal(scriptContract.schema, nativeContract.schema, 'schema mismatch');
  assert.equal(scriptContract.description, nativeContract.description, 'description mismatch');
  assert.deepEqual(scriptContract.annotations, nativeContract.annotations, 'annotations mismatch');

  const syntheticLine = `[2026-01-01 00:00:00] [ERROR] [NET] TIMEOUT: lost${nativeContract.repeatPrefix}7${nativeContract.repeatSuffix}`;
  assert.deepEqual(
    scriptContract.parseDiagnosticsErrorCounts(syntheticLine),
    { 'NET:TIMEOUT': 7 },
    'diagnostic repeat-count format mismatch',
  );
}

test('parseDiagnosticsErrorCounts handles plain, folded (x<N>), mixed, INFO, and invalid/forged suffixes', () => {
  // Single folded WARN line
  assert.deepEqual(
    parseDiagnosticsErrorCounts('[2026-01-01 00:00:00] [WARN] [NET] RETRY: timeout (x4)'),
    { 'NET:RETRY': 4 },
  );

  // Single folded ERROR line with (x5) and without message body
  assert.deepEqual(
    parseDiagnosticsErrorCounts('[2026-01-01 00:00:00] [ERROR] [AUDIO] UNDERRUN (x5)'),
    { 'AUDIO:UNDERRUN': 5 },
  );

  // Mixed plain, folded, INFO, forged in-body (x99), and invalid trailing suffixes
  const log = [
    '--- Recent Diagnostic Events (9 / 128) ---',
    '[2026-01-01 00:00:00] [INFO] [NET] CONNECTED: ok (x5)',
    '[2026-01-01 00:00:01] [WARN] [NET] RETRY: timeout',
    '[2026-01-01 00:00:02] [WARN] [NET] RETRY: timeout (x4)',
    '[2026-01-01 00:00:03] [WARN] [NET] RETRY: saw (x99) in payload',
    '[2026-01-01 00:00:04] [ERROR] [AUDIO] DROP: glitch (x0)',
    '[2026-01-01 00:00:05] [ERROR] [AUDIO] DROP: glitch (xabc)',
    '[2026-01-01 00:00:06] [ERROR] [AUDIO] DROP: glitch (x-3)',
    '[2026-01-01 00:00:07] [ERROR] [AUDIO] DROP: glitch (x05)',
    '[2026-01-01 00:00:08] [ERROR] [AUDIO] DROP: glitch (x3)',
    '[2026-01-01 00:00:09] [ERROR] [BLE] DISCONNECT',
  ].join('\n');

  assert.deepEqual(parseDiagnosticsErrorCounts(log), {
    'NET:RETRY': 6, // 1 + 4 + 1 (forged in-body ignored)
    'AUDIO:DROP': 7, // 1 (x0) + 1 (xabc) + 1 (x-3) + 1 (x05) + 3 (x3)
    'BLE:DISCONNECT': 1,
  });
});

test('buildFallbackPayload aggregates folded diagnostic counts from micwatch_diagnostics.txt', (t) => {
  const tmpDir = makeTempDir('micwatch-diag-');
  t.after(() => fs.rmSync(tmpDir, { recursive: true, force: true }));

  const emptyPayload = buildFallbackPayload(tmpDir);
  assert.equal(emptyPayload.data.source, 'bootstrap-empty');
  assert.deepEqual(emptyPayload.data.errorCodeCounts, {});
  assert.equal(emptyPayload.dataSource, DEFAULT_DATA_SOURCE);
  assert.equal(emptyPayload.schema, DEFAULT_SCHEMA);
  assert.equal(emptyPayload.description, DEFAULT_DESCRIPTION);
  assert.deepEqual(emptyPayload.annotations, DEFAULT_ANNOTATIONS);

  fs.writeFileSync(
    path.join(tmpDir, 'micwatch_diagnostics.txt'),
    [
      '[2026-01-01 00:00:00] [WARN] [NET] RETRY: timeout (x4)',
      '[2026-01-01 00:00:05] [WARN] [NET] RETRY: timeout (x2)',
      '[2026-01-01 00:00:10] [INFO] [NET] RETRY: recovered (x10)',
      '[2026-01-01 00:00:15] [ERROR] [USB] IO_ERR: reset',
    ].join('\n') + '\n',
    'utf8',
  );

  const fallbackPayload = buildFallbackPayload(tmpDir);
  assert.equal(fallbackPayload.data.source, 'diagnostics-fallback');
  assert.deepEqual(fallbackPayload.data.errorCodeCounts, {
    'NET:RETRY': 6,
    'USB:IO_ERR': 1,
  });
});

test('script telemetry metadata and diagnostic format match native C++ headers', () => {
  const telemetryHppText = fs.readFileSync(NATIVE_TELEMETRY_HPP, 'utf8');
  const diagnosticsHppText = fs.readFileSync(NATIVE_DIAGNOSTICS_HPP, 'utf8');

  const nativeContract = extractNativeTelemetryContract(telemetryHppText, diagnosticsHppText);
  const scriptContract = {
    dataSource: DEFAULT_DATA_SOURCE,
    schema: DEFAULT_SCHEMA,
    description: DEFAULT_DESCRIPTION,
    annotations: DEFAULT_ANNOTATIONS,
    parseDiagnosticsErrorCounts,
  };

  assertTelemetryContractParity(nativeContract, scriptContract);

  // Verify that modifying any single metadata constant or repeat format is caught
  const mutations = [
    { ...nativeContract, dataSource: 'micwatch-telemetry-drifted' },
    { ...nativeContract, schema: 'micwatch.telemetry.snapshot.v2' },
    { ...nativeContract, description: 'Drifted description' },
    { ...nativeContract, annotations: { ...nativeContract.annotations, stream: 'drifted-stream' } },
    { ...nativeContract, annotations: { ...nativeContract.annotations, extra: 'unexpected' } },
    { ...nativeContract, repeatPrefix: ' [x', repeatSuffix: ']' },
  ];
  for (const drifted of mutations) {
    assert.throws(
      () => assertTelemetryContractParity(drifted, scriptContract),
      assert.AssertionError,
    );
  }
});

test('CLI --help documents config.ini and stitch_state.json state boundaries', () => {
  const res = spawnSync(process.execPath, [SCRIPT_PATH, '--help'], { encoding: 'utf8' });
  assert.equal(res.status, 0, res.stderr);
  assert.match(res.stdout, /config\.ini/);
  assert.match(res.stdout, /telemetry_context_id/);
  assert.match(res.stdout, /stitch_state\.json/);
});

test('readIniKey aligns with config.hpp on BOMs, [Settings] scope, duplicate keys, comments, and latin-1 fallback', () => {
  const tmpDir = makeTempDir('nomi-ini-interop-');
  try {
    const iniPath = path.join(tmpDir, 'config.ini');

    // Missing file returns empty string
    assert.equal(readIniKey(iniPath, 'telemetry_context_id'), '');

    const multiSectionBody = [
      'telemetry_context_id=pre_section_ctx',
      '[Other]',
      'telemetry_context_id=wrong_ctx',
      'language=en-GB',
      '; semicolon comment',
      '# hash comment',
      '  [sEtTiNgS]  ',
      '; in-section comment',
      '# in-section hash comment',
      'telemetry_context_id=first_ctx',
      'telemetry_context_id=second_ctx',
      'language=en-US',
      'language=zh-TW',
      '[Trailing]',
      'telemetry_context_id=trailing_ctx',
      'language=en_AU',
      '',
    ].join('\r\n');

    // UTF-16LE BOM
    const utf16Buf = Buffer.concat([Buffer.from([0xff, 0xfe]), Buffer.from(multiSectionBody, 'utf16le')]);
    fs.writeFileSync(iniPath, utf16Buf);
    assert.equal(readIniKey(iniPath, 'telemetry_context_id'), 'second_ctx');
    assert.equal(readIniKey(iniPath, 'language'), 'zh-TW');

    // UTF-8 BOM
    const utf8BomBuf = Buffer.concat([Buffer.from([0xef, 0xbb, 0xbf]), Buffer.from(multiSectionBody, 'utf8')]);
    fs.writeFileSync(iniPath, utf8BomBuf);
    assert.equal(readIniKey(iniPath, 'telemetry_context_id'), 'second_ctx');
    assert.equal(readIniKey(iniPath, 'TELEMETRY_CONTEXT_ID'), 'second_ctx');
    assert.equal(readIniKey(iniPath, 'language'), 'zh-TW');

    // Keys only outside [Settings] are ignored
    fs.writeFileSync(
      iniPath,
      '[Other]\ntelemetry_context_id=wrong_ctx\n[Trailing]\ntelemetry_context_id=trailing_ctx\n',
      'utf8',
    );
    assert.equal(readIniKey(iniPath, 'telemetry_context_id'), '');

    // Invalid UTF-8 bytes fall back safely to latin-1 without throwing or returning empty
    const invalidUtf8Buf = Buffer.concat([
      Buffer.from('[Settings]\r\n; legacy ansi comment ', 'ascii'),
      Buffer.from([0x80, 0xfe]),
      Buffer.from('\r\ntelemetry_context_id=ctx-ansi-01\r\nlanguage=en_AU\r\n', 'ascii'),
    ]);
    fs.writeFileSync(iniPath, invalidUtf8Buf);
    assert.equal(readIniKey(iniPath, 'telemetry_context_id'), 'ctx-ansi-01');
    assert.equal(readIniKey(iniPath, 'language'), 'en_AU');

    // Shared language tag values stored in [Settings] are read verbatim without truncation
    for (const tag of ['zh-CN', 'zh-TW', 'zh_HK', 'en-US', 'en-GB', 'en_AU', '0', '1', '2', 'auto', 'invalid']) {
      fs.writeFileSync(iniPath, `[Settings]\r\nlanguage=${tag}\r\n`, 'utf8');
      assert.equal(readIniKey(iniPath, 'language'), tag);
    }
  } finally {
    fs.rmSync(tmpDir, { recursive: true, force: true });
  }
});
