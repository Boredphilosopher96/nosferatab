// Reading and writing references. Each platform keeps its own directory and manifest.
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { execFileSync } from 'node:child_process';
import { Chromium, chromiumFlags, PIN } from './chromium.mjs';
import { sourceHasher } from './cases.mjs';
import { captureDriven } from './drive.mjs';
import { Browser } from '../../wpt/lib/browser.mjs';
import { pinFontRendering } from './fonts.mjs';
import { OWN_REFS, refsDir } from './paths.mjs';

// One element per line keeps reference changes reviewable in a diff.
export function formatDoc({ elements, ...head }) {
  const lines = elements.map((e) => `  ${JSON.stringify(e)}`).join(',\n');
  return `${JSON.stringify(head).slice(0, -1)},"elements":[\n${lines}\n]}\n`;
}

export function writeCapture(dir, { png, snapshot }) {
  fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(dir, 'screenshot.png'), png);
  fs.writeFileSync(path.join(dir, 'geometry.json'), formatDoc(snapshot.geometry));
  fs.writeFileSync(path.join(dir, 'styles.json'), formatDoc(snapshot.styles));
}

export const osVersion = () => (process.platform === 'darwin'
  ? execFileSync('sw_vers', ['-productVersion'], { encoding: 'utf8' }).trim() : os.release());

export function readManifest(platform) {
  const file = path.join(refsDir(platform), 'manifest.json');
  return fs.existsSync(file) ? JSON.parse(fs.readFileSync(file, 'utf8')) : null;
}

// The flags that a platform's references are made with, short of the profile, which is a new one each time.
const flagsOn = (platform) => chromiumFlags('', platform.startsWith('linux')).filter((f) => !f.startsWith('--user-data-dir')).join(' ');

// Why a reference can't be trusted for this case, or null when it is current.
function staleReason(manifest, c, hash) {
  if (!manifest) return 'no references for this platform';
  if (manifest.chromium !== PIN.version) return `references are from Chromium ${manifest.chromium}, the pin is ${PIN.version}`;
  if (manifest.flags !== flagsOn(manifest.platform)) return 'references were made with other flags';
  if (!manifest.cases[c.id]) return 'no reference for this case';
  if (manifest.cases[c.id] !== hash(c)) return 'fixture changed after its reference was made';
  return null;
}

export function staleCases(cases, platform) {
  const manifest = readManifest(platform);
  const hash = sourceHasher();
  return cases.map((c) => [c.id, staleReason(manifest, c, hash)]).filter(([, why]) => why);
}

// Regenerates the given cases. With `all`, references of deleted fixtures are removed too.
export async function generate(cases, { all, log = () => {} }) {
  const dir = refsDir(OWN_REFS);
  const hash = sourceHasher();
  const previous = readManifest(OWN_REFS);
  const broken = [];
  const entries = {};
  pinFontRendering();
  const browser = await Chromium.launch();
  const driven = cases.some((c) => c.driven) ? await Browser.chromium() : null;
  const capture = (c) => (c.driven ? captureDriven(driven, c) : browser.capture(c));
  try {
    for (const c of cases) {
      const first = await capture(c);
      const second = await capture(c);
      const problems = [...first.problems];
      if (!first.png.equals(second.png) || JSON.stringify(first.snapshot) !== JSON.stringify(second.snapshot)) {
        problems.push('two captures of the same page differ');
      }
      if (problems.length) { broken.push(c.id); log(`BROKEN ${c.id}: ${problems.join('; ')}`); continue; }
      const target = path.join(dir, c.id);
      fs.rmSync(target, { recursive: true, force: true });
      writeCapture(target, first);
      entries[c.id] = hash(c);
      log(`wrote ${c.id}`);
    }
  } finally { await browser.close(); await driven?.kill(); }
  if (broken.length) throw new Error(`these fixtures can't be used as references: ${broken.join(', ')}`);
  if (all) {
    for (const id of Object.keys(previous?.cases ?? {})) {
      if (!entries[id]) fs.rmSync(path.join(dir, id), { recursive: true, force: true });
    }
  }
  const keep = !all && previous?.chromium === PIN.version && previous.flags === flagsOn(OWN_REFS) ? previous.cases : {};
  const merged = Object.fromEntries(Object.entries({ ...keep, ...entries }).sort(([a], [b]) => (a < b ? -1 : 1)));
  fs.writeFileSync(path.join(dir, 'manifest.json'),
    `${JSON.stringify({ platform: OWN_REFS, chromium: PIN.version, flags: flagsOn(OWN_REFS), os: osVersion(), cases: merged }, null, 1)}\n`);
  return dir;
}
