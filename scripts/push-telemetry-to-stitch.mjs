#!/usr/bin/env node
/**
 * Repeatable offline/manual Stitch Loop telemetry backfill script for Micwatch.
 *
 * Collects the privacy-safe rolling telemetry snapshot produced by NomiWatchMic.exe
 * (%APPDATA%\NomiWatchMic\telemetry\latest_snapshot.json), or falls back to parsing
 * micwatch_diagnostics.txt when no snapshot exists, and pushes it to the bound
 * Stitch Loop workspace via `stitch create context` (first run) or
 * `stitch edit context <id>` (subsequent runs, refreshing the rolling snapshot in place).
 *
 * Context ID resolution & state boundary:
 *   1. `--context-id <id>` CLI override (unless `--reset-context` is set).
 *   2. `config.ini` `telemetry_context_id` — the cross-client shared primary key
 *      managed by NomiWatchMic.exe. This script reads `config.ini` read-only and
 *      never writes or mutates it.
 *   3. `telemetry/stitch_state.json` — a script-private fallback cache maintained
 *      exclusively by this script for offline backfills (skipped under `--dry-run`).
 *      The native PC companion (`NomiWatchMic.exe`) never reads or writes this file.
 *
 * Usage:
 *   node scripts/push-telemetry-to-stitch.mjs --dry-run
 *   node scripts/push-telemetry-to-stitch.mjs [--workspace <id>] [--context-id <id>] [--input <path>] [--reset-context]
 */

import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const __dirname = path.dirname(fileURLToPath(import.meta.url));
const repoRoot = path.resolve(__dirname, '..');

const DEFAULT_WORKSPACE_ID = '99e359e4-4724-4360-bb4c-0edc1726944e';
const DEFAULT_DATA_SOURCE = 'micwatch-telemetry';
const DEFAULT_SCHEMA = 'micwatch.telemetry.snapshot.v1';
const DEFAULT_DESCRIPTION =
  'Micwatch rolling operational telemetry snapshot (Wear OS watch + Windows PC companion, PII-free)';
const DEFAULT_ANNOTATIONS = Object.freeze({
  app: 'micwatch',
  platform: 'wearos-windows',
  stream: 'audio-bridge',
});
const DIAG_LINE_RE = /^\[[^\]]+\]\s+\[(WARN|ERROR)\]\s+\[([A-Za-z0-9_.-]+)\]\s+([A-Za-z0-9_.-]+)(.*)$/;
const DIAG_REPEAT_SUFFIX_RE = /\s+\(x([1-9]\d*)\)$/;
const SAFE_IDENTIFIER_RE = /^[A-Za-z0-9._-]+$/;
const MAX_IDENTIFIER_LEN = 128;
const STITCH_REL_PARTS = ['node_modules', '@google', 'stitch', 'dist', 'stitch.js'];
const MAX_SHIM_BYTES = 65536;

function validateIdentifier(value, label) {
  if (
    typeof value !== 'string' ||
    !value ||
    value.length > MAX_IDENTIFIER_LEN ||
    value.startsWith('-') ||
    value === '.' ||
    value === '..' ||
    !SAFE_IDENTIFIER_RE.test(value)
  ) {
    throw new Error(
      `Invalid ${label}: ${JSON.stringify(value)}. Expected 1-${MAX_IDENTIFIER_LEN} characters from [A-Za-z0-9._-], not starting with "-" and not "." or "..".`,
    );
  }
  return value;
}

function parseArgs(argv) {
  const opts = {
    dryRun: false,
    resetContext: false,
    workspace: '',
    contextId: '',
    input: '',
    expireHours: 0,
  };
  for (let i = 0; i < argv.length; i++) {
    const a = argv[i];
    if (a === '--dry-run') opts.dryRun = true;
    else if (a === '--reset-context') opts.resetContext = true;
    else if ((a === '--workspace' || a === '-w') && i + 1 < argv.length) opts.workspace = argv[++i];
    else if (a === '--context-id' && i + 1 < argv.length) opts.contextId = argv[++i];
    else if (a === '--input' && i + 1 < argv.length) opts.input = argv[++i];
    else if (a === '--expire-hours' && i + 1 < argv.length) opts.expireHours = Number(argv[++i]) || 0;
    else if (a === '--help' || a === '-h') {
      console.log(
        [
          'Usage: node scripts/push-telemetry-to-stitch.mjs [--dry-run] [--workspace <id>] [--context-id <id>] [--input <path>] [--reset-context] [--expire-hours <n>]',
          '',
          'Offline/manual telemetry backfill uploader for Micwatch.',
          'Context ID resolution order (unless --reset-context is passed):',
          '  1. --context-id <id>',
          '  2. config.ini telemetry_context_id (cross-client shared primary key; read-only, never modified by this script)',
          '  3. telemetry/stitch_state.json (private fallback cache maintained only by this script; not read by NomiWatchMic.exe)',
          'Pass --dry-run to preview without uploading or writing telemetry/stitch_state.json.',
        ].join('\n'),
      );
      process.exit(0);
    }
  }
  return opts;
}

function getAppConfigDir() {
  if (process.platform === 'win32' && process.env.APPDATA) {
    return path.join(process.env.APPDATA, 'NomiWatchMic');
  }
  return path.join(os.homedir(), '.config', 'NomiWatchMic');
}

function resolveWorkspaceId(cliWorkspace, options = {}) {
  if (cliWorkspace) {
    return validateIdentifier(cliWorkspace, 'workspaceId');
  }
  const rootDir = options.repoRoot || repoRoot;
  const fsImpl = options.fsImpl || fs;
  const repoStitchJson = path.join(rootDir, '.stitch.json');
  let configuredWorkspace = '';
  if (fsImpl.existsSync(repoStitchJson)) {
    try {
      const cfg = JSON.parse(fsImpl.readFileSync(repoStitchJson, 'utf8'));
      if (typeof cfg.workspace === 'string' && cfg.workspace.trim()) {
        configuredWorkspace = cfg.workspace.trim();
      }
    } catch {
      // ignore malformed local file
    }
  }
  if (configuredWorkspace) {
    return validateIdentifier(configuredWorkspace, 'workspaceId');
  }
  return DEFAULT_WORKSPACE_ID;
}

function isRegularFile(filePath, fsImpl) {
  try {
    return fsImpl.statSync(filePath).isFile();
  } catch {
    return false;
  }
}

function resolveShimTarget(shimPath, shimDir, fsImpl) {
  try {
    const stat = fsImpl.statSync(shimPath);
    if (!stat.isFile() || stat.size > MAX_SHIM_BYTES) return null;
    const content = fsImpl.readFileSync(shimPath, 'utf8');
    const re = /"([^"\r\n]*?stitch\.js)"|(?:^|\s)([^\s"\r\n]*?stitch\.js)(?=\s|$)/gi;
    let match;
    while ((match = re.exec(content)) !== null) {
      const rawTarget = (match[1] || match[2] || '').trim();
      if (!rawTarget) continue;
      let candidate;
      if (/^%~?dp0%?[\\/]?/i.test(rawTarget)) {
        const rel = rawTarget.replace(/^%~?dp0%?[\\/]?/i, '').replace(/\\/g, path.sep);
        candidate = path.resolve(shimDir, rel);
      } else if (/^\$\{?basedir\}?[\\/]?/i.test(rawTarget)) {
        const rel = rawTarget.replace(/^\$\{?basedir\}?[\\/]?/i, '').replace(/\\/g, path.sep);
        candidate = path.resolve(shimDir, rel);
      } else {
        const normalized = path.sep === '/' ? rawTarget.replace(/\\/g, '/') : rawTarget;
        candidate = path.isAbsolute(normalized) ? normalized : path.resolve(shimDir, normalized);
      }
      if (isRegularFile(candidate, fsImpl)) {
        return candidate;
      }
    }
  } catch {
    // ignore unreadable shims
  }
  return null;
}

function locateStitchJs(options = {}) {
  const platform = options.platform ?? process.platform;
  const env = options.env ?? process.env;
  const execPath = options.execPath ?? process.execPath;
  const fsImpl = options.fsImpl ?? fs;
  const pathDelimiter = options.pathDelimiter ?? (platform === 'win32' ? ';' : path.delimiter);

  const candidates = [];
  const nodeDir = path.dirname(execPath);
  candidates.push(path.join(nodeDir, ...STITCH_REL_PARTS));
  candidates.push(path.join(nodeDir, '..', 'lib', ...STITCH_REL_PARTS));

  if (env.npm_config_prefix) {
    candidates.push(path.join(env.npm_config_prefix, ...STITCH_REL_PARTS));
    candidates.push(path.join(env.npm_config_prefix, 'lib', ...STITCH_REL_PARTS));
  }
  if (env.APPDATA) {
    candidates.push(path.join(env.APPDATA, 'npm', ...STITCH_REL_PARTS));
  }
  if (env.VOLTA_HOME) {
    candidates.push(
      path.join(env.VOLTA_HOME, 'tools', 'image', 'packages', '@google', 'stitch', ...STITCH_REL_PARTS),
    );
    candidates.push(
      path.join(env.VOLTA_HOME, 'tools', 'image', 'packages', '@google', 'stitch', 'lib', ...STITCH_REL_PARTS),
    );
  }
  if (env.LOCALAPPDATA) {
    const hermesDir = path.join(env.LOCALAPPDATA, 'hermes', 'tools');
    if (fsImpl.existsSync(hermesDir)) {
      try {
        for (const entry of fsImpl.readdirSync(hermesDir).sort().reverse()) {
          if (entry.startsWith('node-')) {
            candidates.push(path.join(hermesDir, entry, ...STITCH_REL_PARTS));
          }
        }
      } catch {
        // ignore unreadable directory
      }
    }
  }

  for (const p of candidates) {
    if (isRegularFile(p, fsImpl)) return p;
  }

  const rawPath = env.PATH || env.Path || env.path || '';
  const pathDirs = rawPath
    .split(pathDelimiter)
    .map((entry) => entry.trim().replace(/^"(.*)"$/, '$1'))
    .filter(Boolean);

  for (const dir of pathDirs) {
    const directCandidates = [
      path.join(dir, ...STITCH_REL_PARTS),
      path.join(dir, '..', 'lib', ...STITCH_REL_PARTS),
      path.join(dir, '..', 'tools', 'image', 'packages', '@google', 'stitch', ...STITCH_REL_PARTS),
      path.join(dir, '..', 'tools', 'image', 'packages', '@google', 'stitch', 'lib', ...STITCH_REL_PARTS),
    ];
    for (const p of directCandidates) {
      if (isRegularFile(p, fsImpl)) return p;
    }

    const cmdShim = path.join(dir, 'stitch.cmd');
    if (fsImpl.existsSync(cmdShim)) {
      const resolved = resolveShimTarget(cmdShim, dir, fsImpl);
      if (resolved) return resolved;
    }

    const unixShim = path.join(dir, 'stitch');
    if (fsImpl.existsSync(unixShim)) {
      try {
        const realPath = fsImpl.realpathSync(unixShim);
        if (realPath.toLowerCase().endsWith('stitch.js') && isRegularFile(realPath, fsImpl)) {
          return realPath;
        }
      } catch {
        // ignore broken symlink
      }
      const resolved = resolveShimTarget(unixShim, dir, fsImpl);
      if (resolved) return resolved;
    }
  }

  return null;
}

// Authoritative config.ini decoding and [Settings] section contract is defined
// in pc-companion-native/src/config.hpp. Cross-platform scripts fall back to
// latin-1 on invalid UTF-8 bytes (whereas Windows native uses CP_ACP) so they
// remain zero-dependency across platforms.
function decodeIniBytes(buf) {
  if (!buf || buf.length === 0) return '';
  if (buf.length >= 2 && buf[0] === 0xff && buf[1] === 0xfe) {
    return buf.subarray(2).toString('utf16le');
  }
  let slice = buf;
  if (buf.length >= 3 && buf[0] === 0xef && buf[1] === 0xbb && buf[2] === 0xbf) {
    slice = buf.subarray(3);
    if (slice.length === 0) return '';
  }
  try {
    return new TextDecoder('utf-8', { fatal: true }).decode(slice);
  } catch {
    return slice.toString('latin1');
  }
}

function readIniKey(iniPath, keyName) {
  if (!fs.existsSync(iniPath)) return '';
  let buf;
  try {
    buf = fs.readFileSync(iniPath);
  } catch {
    return '';
  }
  let text = decodeIniBytes(buf);
  if (text.startsWith('\ufeff')) {
    text = text.slice(1);
  }
  const needle = keyName.toLowerCase();
  let inSettings = false;
  let found = '';
  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.replace(/^\ufeff/, '').trim();
    if (!line || line.startsWith(';') || line.startsWith('#')) continue;
    if (line.startsWith('[')) {
      const close = line.indexOf(']');
      if (close !== -1) {
        const section = line.slice(1, close).trim().toLowerCase();
        inSettings = section === 'settings';
      }
      continue;
    }
    if (!inSettings) continue;
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    if (line.slice(0, eq).trim().toLowerCase() === needle) {
      found = line.slice(eq + 1).trim();
    }
  }
  return found;
}

function parseDiagnosticsErrorCounts(text) {
  const errorCounts = {};
  if (typeof text !== 'string' || !text) return errorCounts;
  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.trim();
    const m = DIAG_LINE_RE.exec(line);
    if (!m) continue;
    const key = `${m[2]}:${m[3]}`;
    const repeatMatch = DIAG_REPEAT_SUFFIX_RE.exec(m[4]);
    let increment = 1;
    if (repeatMatch) {
      const parsed = Number.parseInt(repeatMatch[1], 10);
      if (Number.isSafeInteger(parsed) && parsed >= 1) {
        increment = parsed;
      }
    }
    errorCounts[key] = (errorCounts[key] || 0) + increment;
  }
  return errorCounts;
}

function buildFallbackPayload(appDir) {
  const diagPath = path.join(appDir, 'micwatch_diagnostics.txt');
  let errorCounts = {};
  let diagPresent = false;
  if (fs.existsSync(diagPath)) {
    diagPresent = true;
    errorCounts = parseDiagnosticsErrorCounts(fs.readFileSync(diagPath, 'utf8'));
  }
  return {
    dataSource: DEFAULT_DATA_SOURCE,
    description: DEFAULT_DESCRIPTION,
    schema: DEFAULT_SCHEMA,
    annotations: { ...DEFAULT_ANNOTATIONS },
    data: {
      schemaVersion: 1,
      updatedAtUtc: new Date().toISOString().replace(/\.\d{3}Z$/, 'Z'),
      source: diagPresent ? 'diagnostics-fallback' : 'bootstrap-empty',
      totals: {
        sessions: 0,
        unexpectedDisconnects: 0,
        pcDropouts: 0,
        watchAudioReadErrors: 0,
        watchAudioTrackUnderruns: 0,
        presenceWakeSignals: 0,
        presenceDisplayWakes: 0,
        sessionsByTransport: {},
      },
      errorCodeCounts: errorCounts,
      latestSession: null,
      recentSessions: [],
    },
  };
}

function loadPayload(inputPath, appDir, expireHours) {
  let payload;
  if (fs.existsSync(inputPath)) {
    payload = JSON.parse(fs.readFileSync(inputPath, 'utf8'));
  } else {
    payload = buildFallbackPayload(appDir);
  }
  if (!payload || typeof payload !== 'object') {
    throw new Error('Telemetry payload must be a JSON object');
  }
  payload.dataSource = payload.dataSource || DEFAULT_DATA_SOURCE;
  payload.description = payload.description || DEFAULT_DESCRIPTION;
  payload.schema = payload.schema || DEFAULT_SCHEMA;
  payload.annotations = payload.annotations || { ...DEFAULT_ANNOTATIONS };
  if (expireHours > 0) {
    payload.expireTime = new Date(Date.now() + expireHours * 3600 * 1000).toISOString();
  }
  return payload;
}

function extractContextId(stdout) {
  try {
    const parsed = JSON.parse(stdout);
    const id = parsed?.data?.id || parsed?.id;
    if (typeof id === 'string' && id.trim()) return id.trim();
    const name = parsed?.data?.name || parsed?.name || '';
    const idx = name.lastIndexOf('/contexts/');
    if (idx >= 0) return name.slice(idx + '/contexts/'.length);
  } catch {
    // ignore
  }
  return '';
}

function runStitch(stitchJs, args, options = {}) {
  const platform = options.platform ?? process.platform;
  const execPath = options.execPath ?? process.execPath;
  const spawnFn = options.spawn ?? spawnSync;

  if (!stitchJs && platform === 'win32') {
    throw new Error(
      'Unable to locate @google/stitch/dist/stitch.js on Windows. ' +
        'Refusing to invoke stitch through cmd.exe. ' +
        'Install @google/stitch globally (e.g., `npm install -g @google/stitch`) and ensure its bin directory is on PATH.',
    );
  }

  const res = stitchJs
    ? spawnFn(execPath, [stitchJs, ...args], {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
        shell: false,
      })
    : spawnFn('stitch', args, {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
        shell: false,
      });
  if (res.error) {
    throw res.error;
  }
  return res;
}

function main() {
  const opts = parseArgs(process.argv.slice(2));
  const appDir = getAppConfigDir();
  const telemetryDir = path.join(appDir, 'telemetry');
  const snapshotPath = opts.input || path.join(telemetryDir, 'latest_snapshot.json');
  // Private fallback cache maintained solely by this offline backfill script.
  // The native PC companion (NomiWatchMic.exe) never reads or writes stitch_state.json;
  // config.ini `telemetry_context_id` is the cross-client shared primary key.
  const statePath = path.join(telemetryDir, 'stitch_state.json');

  const workspaceId = resolveWorkspaceId(opts.workspace);

  let savedContextId = '';
  if (!opts.resetContext) {
    // Prefer CLI override, then read-only shared key from config.ini, then script-private cache.
    savedContextId = opts.contextId || readIniKey(path.join(appDir, 'config.ini'), 'telemetry_context_id');
    if (!savedContextId && fs.existsSync(statePath)) {
      try {
        const st = JSON.parse(fs.readFileSync(statePath, 'utf8'));
        if (typeof st.contextId === 'string') savedContextId = st.contextId.trim();
      } catch {
        // ignore
      }
    }
  }
  if (savedContextId) {
    validateIdentifier(savedContextId, 'savedContextId');
  }

  const stitchJs = locateStitchJs();

  const payload = loadPayload(snapshotPath, appDir, opts.expireHours);
  const payloadJson = JSON.stringify(payload);

  const baseArgs = savedContextId ? ['edit', 'context', savedContextId] : ['create', 'context'];
  const args = [...baseArgs, '-w', workspaceId, '--json', payloadJson, '--format', 'json'];
  if (opts.dryRun) {
    args.push('--dry-run');
  }

  let res = runStitch(stitchJs, args);

  // If editing an existing context failed in live mode, fall back to creating a fresh context
  if (!opts.dryRun && res.status !== 0 && savedContextId) {
    const createArgs = ['create', 'context', '-w', workspaceId, '--json', payloadJson, '--format', 'json'];
    res = runStitch(stitchJs, createArgs);
  }

  if (res.stdout) process.stdout.write(res.stdout);
  if (res.stderr) process.stderr.write(res.stderr);

  if (res.status !== 0) {
    process.exit(res.status || 1);
  }

  if (!opts.dryRun) {
    const newId = extractContextId(res.stdout || '');
    if (newId) {
      validateIdentifier(newId, 'contextId');
      // Persist only to the script-private stitch_state.json cache; never mutate config.ini.
      fs.mkdirSync(telemetryDir, { recursive: true });
      fs.writeFileSync(
        statePath,
        JSON.stringify({ workspaceId, contextId: newId, updatedAtUtc: new Date().toISOString() }, null, 2) + '\n',
        'utf8',
      );
    }
  }
}

function isDirectExecution() {
  if (!process.argv[1]) return false;
  try {
    return fs.realpathSync(process.argv[1]) === fs.realpathSync(fileURLToPath(import.meta.url));
  } catch {
    return path.resolve(process.argv[1]) === fileURLToPath(import.meta.url);
  }
}

export {
  DEFAULT_ANNOTATIONS,
  DEFAULT_DATA_SOURCE,
  DEFAULT_DESCRIPTION,
  DEFAULT_SCHEMA,
  MAX_IDENTIFIER_LEN,
  SAFE_IDENTIFIER_RE,
  buildFallbackPayload,
  extractContextId,
  locateStitchJs,
  main,
  parseArgs,
  parseDiagnosticsErrorCounts,
  readIniKey,
  resolveWorkspaceId,
  runStitch,
  validateIdentifier,
};

if (isDirectExecution()) {
  try {
    main();
  } catch (err) {
    process.stderr.write(`${err instanceof Error ? err.message : String(err)}\n`);
    process.exit(1);
  }
}
