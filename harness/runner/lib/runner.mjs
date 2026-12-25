// Runs a browser command over the cases and compares every capture with its reference.
import fs from 'node:fs';
import path from 'node:path';
import { compareGeometry, comparePixels, compareStyles, diffImage } from './compare.mjs';
import { browserArgv, pool, run } from './exec.mjs';
import { decodePng, encodePng } from './png.mjs';
import { osVersion, readManifest, staleCases } from './refs.mjs';
import { PLATFORM, refsDir } from './paths.mjs';

export const ASPECTS = ['geometry', 'pixels', 'styles'];
const EXIT_MEANING = { 2: 'bad arguments', 3: 'load failure', 4: 'timeout' };

const readJson = (file) => JSON.parse(fs.readFileSync(file, 'utf8'));

function readDoc(dir, name) {
  const file = path.join(dir, name);
  if (!fs.existsSync(file)) return null;
  const doc = readJson(file);
  if (doc?.format !== 1 || !Array.isArray(doc.elements)) throw new Error(`${name} is not in the format CONTRACT.md defines`);
  return doc;
}

// The initial font-family is a browser preference: Times on macOS and "Times New Roman" on Linux. The
// product answers as on macOS everywhere, so on Linux both sides are read as if they said Times.
function readStyles(dir, platform) {
  const doc = readDoc(dir, 'styles.json');
  if (platform.startsWith('linux') && doc?.defaults?.['font-family'] === '"Times New Roman"') doc.defaults['font-family'] = 'Times';
  return doc;
}

async function runCase(c, { command, platform, out, timeout, tolerance, require }) {
  const dir = path.join(out, 'cases', c.id);
  const refDir = path.join(refsDir(platform), c.id);
  fs.mkdirSync(dir, { recursive: true });
  const result = { id: c.id, group: c.group, status: 'error' };
  const proc = await run(browserArgv(command, c, dir), { timeout });
  result.ms = proc.ms;
  if (proc.timedOut || proc.error || proc.code !== 0) {
    result.status = proc.timedOut || proc.code === 4 ? 'timeout' : 'error';
    result.error = proc.timedOut ? `no result after ${timeout} ms`
      : proc.error ?? `exit code ${proc.code}${EXIT_MEANING[proc.code] ? ` (${EXIT_MEANING[proc.code]})` : ''}`;
    if (proc.log) result.log = proc.log;
    return result;
  }
  try {
    const refGeometry = readDoc(refDir, 'geometry.json');
    const geometry = readDoc(dir, 'geometry.json');
    result.geometry = geometry ? compareGeometry(refGeometry, geometry, tolerance) : { status: 'missing' };

    const shot = path.join(dir, 'screenshot.png');
    if (fs.existsSync(shot)) {
      const ref = decodePng(fs.readFileSync(path.join(refDir, 'screenshot.png')));
      const { mask, ...pixels } = comparePixels(ref, decodePng(fs.readFileSync(shot)), refGeometry, tolerance);
      if (mask) fs.writeFileSync(path.join(dir, 'diff.png'), encodePng(diffImage(ref, mask)));
      result.pixels = pixels;
    } else result.pixels = { status: 'missing' };

    const styles = readStyles(dir, platform);
    result.styles = styles ? compareStyles(readStyles(refDir, platform), styles, result.geometry, tolerance) : { status: 'missing' };
    result.status = require.every((a) => result[a].status === 'pass') ? 'pass' : 'fail';
  } catch (e) {
    result.status = 'error';
    result.error = e.message;
  }
  return result;
}

const tally = (results, pick) => {
  const passed = results.filter(pick).length;
  return { passed, total: results.length, rate: results.length ? passed / results.length : 0 };
};

export function summarize(results) {
  const groups = {};
  for (const g of new Set(results.map((r) => r.group))) {
    groups[g] = tally(results.filter((r) => r.group === g), (r) => r.status === 'pass');
  }
  return {
    ...tally(results, (r) => r.status === 'pass'),
    errors: results.filter((r) => r.status === 'error' || r.status === 'timeout').length,
    ...Object.fromEntries(ASPECTS.map((a) => [a, tally(results, (r) => r[a]?.status === 'pass')])),
    groups,
  };
}

export async function runSuite(cases, options) {
  const { platform, out, jobs, log = () => {} } = options;
  const stale = staleCases(cases, platform);
  if (stale.length) {
    const shown = stale.slice(0, 5).map(([id, why]) => `  ${id}: ${why}`).join('\n');
    throw new Error(`${stale.length} case(s) have no current ${platform} reference:\n${shown}\nSee "References" in harness/README.md.`);
  }
  const manifest = readManifest(platform);
  const major = (v) => v.split('.')[0];
  if (process.platform === 'darwin' && platform === PLATFORM && major(manifest.os) !== major(osVersion())) {
    console.error(`warning: references are from macOS ${manifest.os} and this is ${osVersion()}. Cases that use system fonts or default controls may differ.`);
  }
  fs.rmSync(path.join(out, 'cases'), { recursive: true, force: true });
  const results = await pool(cases, jobs, async (c) => {
    const r = await runCase(c, options);
    log(r);
    return r;
  });
  return {
    format: 1, platform, chromium: manifest.chromium, command: options.command, require: options.require,
    tolerance: options.tolerance, summary: summarize(results), cases: results,
  };
}

// Which cases pass each check now, in the form of an expectations file.
export function passing(report) {
  return Object.fromEntries(ASPECTS.map((a) => [a, report.cases.filter((r) => r[a]?.status === 'pass').map((r) => r.id)]));
}

// Compares with the checks that are expected to pass, so CI can hold ground while the engine is partial.
// Each check counts on its own: a case whose layout matches must keep it even if its pixels never did.
export function checkExpectations(report, expected) {
  const now = passing(report);
  const ran = new Set(report.cases.map((r) => r.id));
  const missing = (from, other) => ASPECTS.flatMap((a) => (from[a] ?? [])
    .filter((id) => ran.has(id) && !(other[a] ?? []).includes(id)).map((id) => `${id} (${a})`));
  return { regressions: missing(expected, now), improvements: missing(now, expected) };
}
