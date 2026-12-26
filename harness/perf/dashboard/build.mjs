// Bundles the app as a production build into dist/.
import * as esbuild from 'esbuild';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const dist = path.join(here, 'dist');
fs.rmSync(dist, { recursive: true, force: true });
fs.mkdirSync(dist, { recursive: true });
await esbuild.build({
  absWorkingDir: here,
  entryPoints: { app: 'src/main.jsx', worker: 'src/worker.js' },
  bundle: true, minify: true, format: 'iife', target: 'es2022', jsx: 'automatic',
  define: { 'process.env.NODE_ENV': '"production"' },
  external: ['*.woff2'], outdir: dist, logLevel: 'error',
});
fs.copyFileSync(path.join(here, 'src/index.html'), path.join(dist, 'index.html'));
const fonts = path.join(here, '../../fixtures/assets/fonts');
for (const f of ['inter-400.woff2', 'inter-700.woff2']) fs.copyFileSync(path.join(fonts, f), path.join(dist, f));
