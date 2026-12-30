#!/usr/bin/env node
/**
 * Repeatable Stitch Loop telemetry ingestion script for Micwatch.
 *
 * Collects the privacy-safe rolling telemetry snapshot produced by NomiWatchMic.exe
 * (%APPDATA%\NomiWatchMic\telemetry\latest_snapshot.json) and pushes it to the
 * bound Stitch Loop workspace via `stitch create context` (first run) or
 * `stitch edit context <id>` (subsequent runs, refreshing the rolling snapshot in place).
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
        'Usage: node scripts/push-telemetry-to-stitch.mjs [--dry-run] [--workspace <id>] [--context-id <id>] [--input <path>] [--reset-context] [--expire-hours <n>]',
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

function resolveWorkspaceId(cliWorkspace) {
  if (cliWorkspace) return cliWorkspace;
  const repoStitchJson = path.join(repoRoot, '.stitch.json');
  if (fs.existsSync(repoStitchJson)) {
    try {
      const cfg = JSON.parse(fs.readFileSync(repoStitchJson, 'utf8'));
      if (typeof cfg.workspace === 'string' && cfg.workspace.trim()) {
        return cfg.workspace.trim();
      }
    } catch {
      // ignore malformed local file
    }
  }
  return DEFAULT_WORKSPACE_ID;
}

function locateStitchJs() {
  const candidates = [];
  const nodeDir = path.dirname(process.execPath);
  candidates.push(path.join(nodeDir, 'node_modules', '@google', 'stitch', 'dist', 'stitch.js'));
  if (process.env.APPDATA) {
    candidates.push(path.join(process.env.APPDATA, 'npm', 'node_modules', '@google', 'stitch', 'dist', 'stitch.js'));
  }
  if (process.env.LOCALAPPDATA) {
    const hermesDir = path.join(process.env.LOCALAPPDATA, 'hermes', 'tools');
    if (fs.existsSync(hermesDir)) {
      for (const entry of fs.readdirSync(hermesDir).sort().reverse()) {
        if (entry.startsWith('node-')) {
          candidates.push(path.join(hermesDir, entry, 'node_modules', '@google', 'stitch', 'dist', 'stitch.js'));
        }
      }
    }
  }
  for (const p of candidates) {
    if (fs.existsSync(p)) return p;
  }
  return null;
}

function readIniKey(iniPath, keyName) {
  if (!fs.existsSync(iniPath)) return '';
  const text = fs.readFileSync(iniPath, 'utf8');
  const needle = keyName.toLowerCase();
  for (const rawLine of text.split(/\r?\n/)) {
    const line = rawLine.trim();
    if (!line || line.startsWith(';') || line.startsWith('#') || line.startsWith('[')) continue;
    const eq = line.indexOf('=');
    if (eq < 0) continue;
    if (line.slice(0, eq).trim().toLowerCase() === needle) {
      return line.slice(eq + 1).trim();
    }
  }
  return '';
}

function buildFallbackPayload(appDir) {
  const diagPath = path.join(appDir, 'micwatch_diagnostics.txt');
  const errorCounts = {};
  let diagPresent = false;
  if (fs.existsSync(diagPath)) {
    diagPresent = true;
    const lines = fs.readFileSync(diagPath, 'utf8').split(/\r?\n/);
    const re = /^\[[^\]]+\]\s+\[(WARN|ERROR)\]\s+\[([A-Za-z0-9_.-]+)\]\s+([A-Za-z0-9_.-]+)/;
    for (const line of lines) {
      const m = re.exec(line.trim());
      if (m) {
        const key = `${m[2]}:${m[3]}`;
        errorCounts[key] = (errorCounts[key] || 0) + 1;
      }
    }
  }
  return {
    dataSource: DEFAULT_DATA_SOURCE,
    description: DEFAULT_DESCRIPTION,
    schema: DEFAULT_SCHEMA,
    annotations: {
      app: 'micwatch',
      platform: 'wearos-windows',
      stream: 'audio-bridge',
    },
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
  payload.annotations = payload.annotations || {
    app: 'micwatch',
    platform: 'wearos-windows',
    stream: 'audio-bridge',
  };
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

function runStitch(stitchJs, args) {
  const res = stitchJs
    ? spawnSync(process.execPath, [stitchJs, ...args], {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
      })
    : spawnSync('stitch', args, {
        encoding: 'utf8',
        stdio: ['ignore', 'pipe', 'pipe'],
        shell: process.platform === 'win32',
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
  const statePath = path.join(telemetryDir, 'stitch_state.json');

  const workspaceId = resolveWorkspaceId(opts.workspace);
  const stitchJs = locateStitchJs();

  let savedContextId = '';
  if (!opts.resetContext) {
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
      fs.mkdirSync(telemetryDir, { recursive: true });
      fs.writeFileSync(
        statePath,
        JSON.stringify({ workspaceId, contextId: newId, updatedAtUtc: new Date().toISOString() }, null, 2) + '\n',
        'utf8',
      );
    }
  }
}

main();
