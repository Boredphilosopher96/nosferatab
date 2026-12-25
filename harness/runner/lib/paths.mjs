import path from 'node:path';
import { fileURLToPath } from 'node:url';

export const HARNESS = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
export const FIXTURES = path.join(HARNESS, 'fixtures');
export const CACHE = process.env.HARNESS_CACHE || path.join(HARNESS, '.cache');
export const OUT = path.join(HARNESS, 'out');
export const SNAPSHOT_SCRIPT = path.join(HARNESS, 'runner', 'lib', 'snapshot.js');
export const CAPTURE_MODULE = path.join(HARNESS, 'runner', 'lib', 'chromium.mjs');
export const METER_SOURCE = path.join(HARNESS, 'runner', 'tools', 'procmeter.c');

const OS = { darwin: 'macos', linux: 'linux' };
export const PLATFORM = `${OS[process.platform] ?? process.platform}-${process.arch}`;

export const refsDir = (platform) => path.join(HARNESS, 'refs', platform);
