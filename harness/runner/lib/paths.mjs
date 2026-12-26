import fs from 'node:fs';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';

export const HARNESS = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
export const FIXTURES = path.join(HARNESS, 'fixtures');
export const CACHE = process.env.HARNESS_CACHE || path.join(HARNESS, '.cache');
export const OUT = path.join(HARNESS, 'out');
export const SNAPSHOT_SCRIPT = path.join(HARNESS, 'runner', 'lib', 'snapshot.js');
export const CAPTURE_MODULE = path.join(HARNESS, 'runner', 'lib', 'chromium.mjs');
export const DRIVE_MODULE = path.join(HARNESS, 'runner', 'lib', 'drive.mjs');
export const METER_SOURCE = path.join(HARNESS, 'runner', 'tools', 'procmeter.c');

// What Nosferatab keeps between starts, so that no test run writes into a person's own data folder. Every
// script that starts it imports this file, and the programs inherit the variable.
if (!process.env.NOSFERATAB_HOME) {
  process.env.NOSFERATAB_HOME = path.join(HARNESS, '..', 'out', 'home');
  fs.mkdirSync(process.env.NOSFERATAB_HOME, { recursive: true });
  fs.chmodSync(process.env.NOSFERATAB_HOME, 0o700);
}

const OS = { darwin: 'macos', linux: 'linux' };
export const PLATFORM = `${OS[process.platform] ?? process.platform}-${process.arch}`;

// Chromium draws text differently on each macOS version, so each has its own references. CI makes the
// committed ones. A Mac on another version uses its own once `refs` has made them.
export const COMMITTED_REFS = 'macos-15-arm64';
const macos = () => execFileSync('sw_vers', ['-productVersion'], { encoding: 'utf8' }).split('.')[0].trim();
export const OWN_REFS = process.platform === 'darwin' ? `macos-${macos()}-${process.arch}` : PLATFORM;
export const refsPlatform = () => (process.platform === 'darwin' && !fs.existsSync(path.join(refsDir(OWN_REFS), 'manifest.json'))
  ? COMMITTED_REFS : OWN_REFS);

export const refsDir = (platform) => path.join(HARNESS, 'refs', platform);
