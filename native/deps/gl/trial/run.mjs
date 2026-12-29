#!/usr/bin/env node
// Compares the library with the pinned Chromium on this machine: run.mjs DIR, after build.sh DIR.
// Exits with 1 when a pixel differs.
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fetchChromium } from '../../../../harness/runner/lib/chromium.mjs';

const SIZE = 128;
const here = import.meta.dirname, dir = path.resolve(process.argv[2]);
const scenes = fs.readFileSync(path.join(here, 'scenes.txt'), 'utf8').split(/^== /m).slice(1).map((s) => ({ name: s.slice(0, s.indexOf('\n')), body: s.slice(s.indexOf('\n') + 1) }));

// What trial.cc does, in a page.
function draw(scenes, SIZE) {
  const all = [];
  for (const [alpha, antialias] of [[true, false], [true, true], [false, true]]) {
    const canvas = document.createElement('canvas');
    canvas.width = canvas.height = SIZE;
    const gl = canvas.getContext('webgl', { alpha, antialias });
    gl.getExtension('OES_standard_derivatives');
    const dots = [];
    for (let i = 0; i < 256; i++) dots.push(i * 37 % 256, i * 91 % 256, i * i % 256, 255 - (i >> 1));
    gl.bindTexture(gl.TEXTURE_2D, gl.createTexture());
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGBA, 16, 16, 0, gl.RGBA, gl.UNSIGNED_BYTE, new Uint8Array(dots));
    gl.generateMipmap(gl.TEXTURE_2D);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR_MIPMAP_LINEAR);
    gl.bindBuffer(gl.ARRAY_BUFFER, gl.createBuffer());
    gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-.9, -.8, .85, -.3, -.1, .9, .1, -.95, .97, .1, .6, .93]), gl.STATIC_DRAW);
    gl.enableVertexAttribArray(0);
    gl.vertexAttribPointer(0, 2, gl.FLOAT, false, 0, 0);
    gl.enable(gl.BLEND);
    gl.blendFunc(gl.SRC_ALPHA, gl.ONE_MINUS_SRC_ALPHA);
    for (const { name, body } of scenes) {
      const program = gl.createProgram();
      for (const [kind, text] of [[gl.VERTEX_SHADER, 'attribute vec2 a; varying vec2 v; void main() { v = a; gl_PointSize = 9.0; gl_Position = vec4(a, 0.0, 1.0); }'],
        [gl.FRAGMENT_SHADER, `#extension GL_OES_standard_derivatives : enable\nprecision mediump float; varying vec2 v; uniform sampler2D t; void main() {\n${body}}`]]) {
        const s = gl.createShader(kind);
        gl.shaderSource(s, text);
        gl.compileShader(s);
        gl.attachShader(program, s);
      }
      gl.bindAttribLocation(program, 0, 'a');
      gl.linkProgram(program);
      gl.useProgram(program);
      gl.clearColor(.1, .2, .3, 1);
      gl.clear(gl.COLOR_BUFFER_BIT);
      for (const kind of [gl.TRIANGLES, gl.LINE_LOOP, gl.POINTS]) gl.drawArrays(kind, 0, 6);
      const pixels = new Uint8Array(SIZE * SIZE * 4);
      gl.readPixels(0, 0, SIZE, SIZE, gl.RGBA, gl.UNSIGNED_BYTE, pixels);
      const error = gl.getError();
      if (error) throw new Error(`${name}: ${error}`);
      let text = '';
      for (const p of pixels) text += String.fromCharCode(p);
      all.push(btoa(text));
    }
    all.renderer = gl.getParameter(gl.getExtension('WEBGL_debug_renderer_info').UNMASKED_RENDERER_WEBGL);
  }
  return JSON.stringify({ all, renderer: all.renderer });
}

// Without a GPU, Chromium has WebGL only with the first flag, which Playwright always gives.
const work = fs.mkdtempSync(path.join(os.tmpdir(), 'gl-trial-')), page = path.join(work, 'page.html');
fs.writeFileSync(page, `<body><script>document.body.textContent = (${draw})(${JSON.stringify(scenes)}, ${SIZE})</script>`);
const shown = execFileSync(await fetchChromium('chrome-headless-shell'), ['--enable-unsafe-swiftshader', '--no-sandbox', `--user-data-dir=${path.join(work, 'profile')}`,
  '--timeout=120000', '--dump-dom', `file://${page}`], { encoding: 'utf8', maxBuffer: 1 << 28, stdio: ['ignore', 'pipe', 'inherit'] });
fs.rmSync(work, { recursive: true, force: true });
const theirs = JSON.parse(/<body>(\{.*\})\s*<\/body>/s.exec(shown)[1]);
console.log(`Chromium: ${theirs.renderer}`);

const isMac = os.platform() === 'darwin', object = path.join(dir, `angle-${isMac ? 'macos' : 'linux'}-${os.arch()}.o`), trial = path.join(dir, 'trial'), pixels = path.join(dir, 'pixels');
execFileSync(process.env.NT_CXX ?? 'clang++', ['-std=c++20', '-O1', '-I', path.join(dir, 'src/angle/include'), '-DEGL_EGL_PROTOTYPES=1', '-DGL_GLES_PROTOTYPES=1',
  path.join(here, 'trial.cc'), object, ...(isMac ? ['-framework', 'CoreFoundation', '-framework', 'Foundation'] : ['-ldl', '-lpthread']), '-o', trial], { stdio: 'inherit' });
console.log(`Ours: ${execFileSync(trial, [path.join(here, 'scenes.txt'), pixels], { encoding: 'utf8' }).trim()}`);
const ours = fs.readFileSync(pixels), one = SIZE * SIZE * 4;
let bad = 0;
// For information: 0 on a Mac would mean that Chromium's shown picture is BGRX there without alpha, ours is RGBX.
const colors = (text) => Buffer.from(text, 'base64').map((v, i) => i % 4 === 3 ? 0 : v);
const opaque = theirs.all.splice(2 * scenes.length).filter((text, i) => !colors(text).equals(colors(theirs.all[scenes.length + i]))).length;
console.log(`Chromium without alpha: ${opaque} of ${scenes.length} pictures differ from those with it`);
theirs.all.forEach((text, i) => {
  const a = ours.subarray(i * one, (i + 1) * one), b = Buffer.from(text, 'base64');
  let count = 0, most = 0, drawn = 0;
  for (let p = 0; p < one; p += 4) {
    const by = Math.max(...[0, 1, 2, 3].map((k) => Math.abs(a[p + k] - b[p + k])));
    count += by > 0;
    most = Math.max(most, by);
    drawn += b.readUInt32LE(p) !== b.readUInt32LE(0);
  }
  bad += count > 0;
  console.log(`${count ? 'DIFFERS' : 'same   '} ${scenes[i % scenes.length].name}${i >= scenes.length ? ', antialiased' : ''}: ${count ? `${count} pixels, by up to ${most}` : `${drawn} pixels drawn`}`);
});
console.log(bad ? `${bad} of ${theirs.all.length} pictures differ` : `all ${theirs.all.length} pictures are the same`);
process.exitCode = bad ? 1 : 0;
