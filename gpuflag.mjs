import { Chromium } from './harness/runner/lib/chromium-gpu.mjs';
import { decodePng } from './harness/runner/lib/png.mjs';
import { pathToFileURL } from 'node:url'; import fs from 'node:fs';
const all = fs.globSync('harness/fixtures/[01]*/*.html').filter((f) => !f.includes('00-bench')).sort().filter((_, i) => i % 3 === 0);
const shoot = async (gpu) => { process.env.GPU = gpu; const c = await Chromium.launch(); const r = [];
  try {
    const { targetId } = await c.send('Target.createTarget', { url: 'chrome://gpu' }); const { sessionId } = await c.send('Target.attachToTarget', { targetId, flatten: true });
    await new Promise((r) => setTimeout(r, 2500));
    const t = (await c.send('Runtime.evaluate', { expression: "(document.body.innerText + [...document.querySelectorAll('*')].map((e) => e.shadowRoot?.textContent ?? '').join(' ')).match(/(Canvas|Rasterization|Compositing|GL_RENDERER|Skia Backend|Display type)[^\\n]{0,90}/g)?.slice(0,8).join(' ; ')", returnByValue: true }, sessionId)).result.value;
    console.log(`flags "${gpu || '--disable-gpu'}": ${t}`);
    for (const f of all) r.push((await c.capture({ url: pathToFileURL(f).href, width: 800, height: 600, dpr: 1 })).png);
  } finally { c.child.kill(); } return r; };
const diff = (a, b) => { const x = decodePng(a), y = decodePng(b); let n = 0, m = 0; for (let i = 0; i < x.data.length; i += 4) { let d = 0; for (let k = 0; k < 3; k++) d = Math.max(d, Math.abs(x.data[i + k] - y.data[i + k])); if (d) n++; m = Math.max(m, d); } return [n, m]; };
const cpu = await shoot('');
for (const g of ['--enable-gpu', '--enable-gpu --enable-gpu-rasterization --ignore-gpu-blocklist']) { const got = await shoot(g); let same = 0; const out = [];
  got.forEach((p, i) => { const [n, m] = diff(cpu[i], p); if (n) out.push(`${all[i].slice(17)} ${n} px, most ${m}`); else same++; });
  console.log(`${g}: ${same} of ${all.length} pages identical to --disable-gpu\n  ${out.join('\n  ')}`); }
