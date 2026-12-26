// Bundles one page per chart library into dist/.
import * as esbuild from 'esbuild';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url)), dist = path.join(here, 'dist');
export const PAGES = { recharts: 'recharts.jsx', d3: 'd3.js', visx: 'visx.jsx', highcharts: 'highcharts.js' };
fs.rmSync(dist, { recursive: true, force: true });
fs.mkdirSync(dist, { recursive: true });
await esbuild.build({
  absWorkingDir: here, entryPoints: Object.fromEntries(Object.entries(PAGES).map(([k, v]) => [k, `src/${v}`])),
  bundle: true, minify: true, format: 'iife', target: 'es2022', jsx: 'automatic', charset: 'utf8',
  define: { 'process.env.NODE_ENV': '"production"' }, outdir: dist, logLevel: 'error',
});
const html = fs.readFileSync(path.join(here, 'src/page.html'), 'utf8');
for (const name of Object.keys(PAGES)) fs.writeFileSync(path.join(dist, `${name}.html`), `${html}<script src="${name}.js"></script>\n`);
fs.copyFileSync(path.join(here, '../../fixtures/assets/fonts/inter-400.woff2'), path.join(dist, 'inter-400.woff2'));
