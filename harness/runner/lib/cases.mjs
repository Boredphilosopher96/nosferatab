// Discovers fixtures and expands each into cases (fixture x viewport x device pixel ratio).
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { pathToFileURL } from 'node:url';
import { parseSteps } from './drive.mjs';
import { CAPTURE_MODULE, DRIVE_MODULE, FIXTURES, SNAPSHOT_SCRIPT } from './paths.mjs';

const DEFAULT_VIEWPORT = '800x600';

export function parseMeta(html) {
  const tag = html.match(/<meta\s+name="harness"\s+content="([^"]*)"/i);
  const meta = { viewports: [DEFAULT_VIEWPORT], dprs: [1], schemes: ['light'], media: ['screen'], benchOnly: false };
  for (const part of (tag?.[1] ?? '').split(';')) {
    const [key, value] = part.split('=').map((s) => s.trim());
    if (!key) continue;
    const values = (value ?? '').split(',').map((s) => s.trim());
    if (key === 'viewport' && values.every((v) => /^\d+x\d+$/.test(v))) meta.viewports = values;
    else if (key === 'dpr' && values.every((v) => Number(v) > 0)) meta.dprs = values.map(Number);
    else if (key === 'scheme' && values.every((v) => v === 'light' || v === 'dark')) meta.schemes = values;
    else if (key === 'media' && values.every((v) => v === 'screen' || v === 'print')) meta.media = values;
    else if (part.trim() === 'bench-only') meta.benchOnly = true;
    else throw new Error(`bad harness meta entry "${part.trim()}"`);
  }
  return meta;
}

export function loadCases({ root = FIXTURES, filter, bench = false } = {}) {
  const cases = [];
  const groups = fs.readdirSync(root, { withFileTypes: true })
    .filter((d) => d.isDirectory() && /^\d\d-/.test(d.name)).map((d) => d.name).sort();
  for (const group of groups) {
    const files = fs.readdirSync(path.join(root, group)).filter((f) => f.endsWith('.html')).sort();
    for (const file of files) {
      const full = path.join(root, group, file);
      const html = fs.readFileSync(full, 'utf8');
      let meta, steps;
      try { meta = parseMeta(html); steps = parseSteps(html); } catch (e) { throw new Error(`${group}/${file}: ${e.message}`); }
      if (meta.benchOnly && !bench) continue;
      for (const viewport of meta.viewports) {
        for (const dpr of meta.dprs) {
          const [width, height] = viewport.split('x').map(Number);
          let id = `${group}/${file.slice(0, -5)}`;
          if (viewport !== DEFAULT_VIEWPORT) id += `@${viewport}`;
          if (dpr !== 1) id += `@${dpr}x`;
          for (const scheme of meta.schemes) {
            for (const media of meta.media) {
              cases.push({
                id: id + (scheme === 'dark' ? '@dark' : '') + (media === 'print' ? '@print' : ''),
                group, file: full, url: pathToFileURL(full).href, width, height, dpr, scheme, media,
                driven: steps.length > 0 || scheme === 'dark' || media === 'print',
              });
            }
          }
        }
      }
    }
  }
  if (!filter) return cases;
  const patterns = filter.split(',').map((s) => s.trim()).filter(Boolean);
  return cases.filter((c) => patterns.some((p) => c.id.includes(p)));
}

function* walk(dir) {
  for (const e of fs.readdirSync(dir, { withFileTypes: true }).sort((a, b) => (a.name < b.name ? -1 : 1))) {
    const p = path.join(dir, e.name);
    if (e.isDirectory()) yield* walk(p);
    else yield p;
  }
}

// Hash of everything a reference depends on: the fixture, the shared assets and how pages are captured.
export function sourceHasher(root = FIXTURES) {
  const shared = crypto.createHash('sha256').update(fs.readFileSync(SNAPSHOT_SCRIPT)).update(fs.readFileSync(CAPTURE_MODULE));
  const assets = path.join(root, 'assets');
  if (fs.existsSync(assets)) {
    for (const f of walk(assets)) shared.update(path.relative(root, f)).update(fs.readFileSync(f));
  }
  const base = shared.digest('hex');
  const drive = fs.readFileSync(DRIVE_MODULE);
  return (c) => crypto.createHash('sha256').update(base).update(c.driven ? drive : '').update(fs.readFileSync(c.file)).digest('hex').slice(0, 16);
}
