// Paints solid things by the light of one lamp, with its shadows and its beams, in four colours.
// Units are the page's pixels, y runs down, and whatever has z = 0 stands exactly on the glass, where the page's words are.

const { sin, cos, PI, min, max, hypot, abs, sqrt, exp } = Math

// Meshes: points and normals
export class Mesh {
  constructor() { this.at = []; this.list = [] }
  point(x, y, z, a, b, c) { this.at.push(x, y, z, a, b, c); return this.at.length / 6 - 1 }
  // A sheet of rings of points, with soft normals
  sheet(rows, closed) {
    const n = rows[0].length, first = this.at.length / 6
    rows.forEach((row, j) => row.forEach((p, i) => {
      const w = (k) => (closed ? (k + n) % n : max(0, min(n - 1, k)))
      const [a, b, c, d] = [row[w(i - 1)], row[w(i + 1)], rows[max(0, j - 1)][i], rows[min(rows.length - 1, j + 1)][i]]
      const u = b.map((v, k) => v - a[k]), v = d.map((v, k) => v - c[k])
      const m = [u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]], l = hypot(...m) || 1
      this.point(...p, ...m.map((v) => v / l))
    }))
    for (let j = 0; j + 1 < rows.length; j++) for (let i = 0; i < (closed ? n : n - 1); i++) {
      const [a, b] = [first + j * n + i, first + j * n + (i + 1) % n]
      this.list.push(a, b, a + n, b, b + n, a + n)
    }
    return this
  }
  // A flat outline from glyphs.js, `deep` thick
  slab([, flat, ends, tris, turn], scale, up, deep, from = 0) {
    for (const side of [1, -1]) {
      const first = this.at.length / 6
      for (let i = 0; i < flat.length; i += 2) this.point(flat[i] * scale, flat[i + 1] * scale * up, side * deep / 2, 0, 0, side)
      for (const i of tris) this.list.push(first + i)
    }
    if (from === 0) this.front = this.list.length / 2
    let start = 0
    for (const end of ends) {
      for (let i = start; i < end; i++) {
        const j = i + 1 === end ? start : i + 1, [ax, ay, bx, by] = [flat[i * 2], flat[i * 2 + 1], flat[j * 2], flat[j * 2 + 1]]
        const l = hypot(bx - ax, by - ay) * turn, n = [(by - ay) / l, -(bx - ax) / l * up, 0], k = this.at.length / 6
        for (const [x, y] of [[ax, ay], [bx, by]]) for (const z of [1, -1]) this.point(x * scale, y * scale * up, z * deep / 2, ...n)
        this.list.push(k, k + 1, k + 2, k + 2, k + 1, k + 3)
      }
      start = end
    }
    return this
  }
  box(x0, y0, z0, x1, y1, z1) {
    const p = [[x0, x1], [y0, y1], [z0, z1]]
    for (let axis = 0; axis < 3; axis++) for (const s of [0, 1]) {
      const [u, v] = [(axis + 1) % 3, (axis + 2) % 3], k = this.at.length / 6
      for (const [a, b] of [[0, 0], [1, 0], [0, 1], [1, 1]]) {
        const q = [0, 0, 0], n = [0, 0, 0]
        q[axis] = p[axis][s]; q[u] = p[u][a]; q[v] = p[v][b]; n[axis] = s * 2 - 1
        this.point(...q, ...n)
      }
      this.list.push(k, k + 1, k + 2, k + 2, k + 1, k + 3)
    }
    return this
  }
  // Rings round a standing axis: [y, rx, rz], shaped by f(angle, y)
  turned(rings, many = 24, f = () => 1, x = 0, z = 0) {
    return this.sheet(rings.map(([y, rx, rz = rx]) => Array.from({ length: many }, (_, i) => {
      const a = i / many * PI * 2, k = f(a, y)
      return [x + sin(a) * rx * k, y, z + cos(a) * rz * k]
    })), true)
  }
  // A square rib along a line of points in a plane that `side` is upright on
  rib(points, side, wide, tall) {
    for (const [a, b] of [[-1, -1], [1, -1], [1, 1], [-1, 1]].map((p, i, all) => [p, all[(i + 1) % 4]])) {
      this.sheet([a, b].map(([s, t]) => points.map((p, i) => {
        const q = points[max(0, i - 1)], r = points[min(points.length - 1, i + 1)], d = [r[0] - q[0], r[1] - q[1], r[2] - q[2]], l = hypot(...d)
        const n = [(d[1] * side[2] - d[2] * side[1]) / l, (d[2] * side[0] - d[0] * side[2]) / l, (d[0] * side[1] - d[1] * side[0]) / l]
        return p.map((v, k) => v + side[k] * s * wide / 2 + n[k] * t * tall / 2)
      })), false)
    }
    return this
  }
}
// A pointed arch from a to b, both at height y
export const arch = (a, b, y, rise, many = 9) => {
  const half = [], mid = [(a[0] + b[0]) / 2, (a[1] + b[1]) / 2]
  for (let i = 0; i <= many; i++) { const t = i / many, k = 1 - sqrt(1 - t * t * 0.85); half.push([k / (1 - sqrt(0.15)), t]) }
  const go = (p) => half.map(([k, t]) => [p[0] + (mid[0] - p[0]) * k, y - rise * t, p[1] + (mid[1] - p[1]) * k])
  return [...go(a), ...go(b).reverse().slice(1)]
}

// Matrices by columns
const IDENTITY = new Float32Array([1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1])
const place3 = (x, y, z, s = 1, up = s) => new Float32Array([s, 0, 0, 0, 0, up, 0, 0, 0, 0, s, 0, x, y, z, 1])
const times = (a, b) => { const o = new Float32Array(16); for (let c = 0; c < 4; c++) for (let r = 0; r < 4; r++) for (let k = 0; k < 4; k++) o[c * 4 + r] += a[k * 4 + r] * b[c * 4 + k]; return o }
const spun = (q, x, y, z, s = 1) => {
  const [a, b, c, w] = q
  return new Float32Array([
    s * (1 - 2 * (b * b + c * c)), s * 2 * (a * b + c * w), s * 2 * (a * c - b * w), 0,
    s * 2 * (a * b - c * w), s * (1 - 2 * (a * a + c * c)), s * 2 * (b * c + a * w), 0,
    s * 2 * (a * c + b * w), s * 2 * (b * c - a * w), s * (1 - 2 * (a * a + b * b)), 0, x, y, z, 1])
}
const qmul = ([a, b, c, d], [e, f, g, h]) => [d * e + a * h + b * g - c * f, d * f - a * g + b * h + c * e, d * g + a * f - b * e + c * h, d * h - a * e - b * f - c * g]
const qnorm = (q) => { const l = hypot(...q) || 1; return q.map((v) => v / l) }
const around = (x, y, z, a) => { const s = sin(a / 2); return [x * s, y * s, z * s, cos(a / 2)] }
const cross = (a, b) => [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
const dot = (a, b) => a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
const mix = (a, b, t) => a + (b - a) * t, mix3 = (a, b, t) => a.map((v, i) => mix(v, b[i], t))
const smooth = (a, b, v) => { const t = max(0, min(1, (v - a) / (b - a))); return t * t * (3 - 2 * t) }
// The unit cone, from a to b
const limb = (a, b, r) => {
  const d = b.map((v, i) => v - a[i]), l = hypot(...d) || 1, y = d.map((v) => v / l), t = abs(y[1]) < 0.9 ? [0, 1, 0] : [1, 0, 0]
  let x = cross(t, y); const k = hypot(...x); x = x.map((v) => v / k * r)
  const z = cross(x, y)
  return new Float32Array([...x, 0, ...d, 0, ...z, 0, ...a, 1])
}

const HEADER = `#version 300 es
precision highp float; precision highp int; precision highp samplerCubeShadow;
uniform vec4 u_lamp; uniform vec2 u_near; uniform vec3 u_eye; uniform vec2 u_size; uniform float u_time;`
// Kinds of stuff: 0 plain, 1 bricks, 2 tiles, 3 letters, 4 cloth, 5 glows, 6 sleeves, 7 paper, 8 sky
const VERTEX = `${HEADER}
layout(location=0) in vec3 a_at; layout(location=1) in vec3 a_up;
uniform mat4 u_model; uniform mat3 u_face; uniform int u_kind; uniform float u_dark; uniform vec4 u_wind;
out vec3 v_at; out vec3 v_up; out vec3 v_own;
void main() {
  vec3 own = a_at;
  if (u_kind == 4) {
    float low = smoothstep(u_wind.x, u_wind.y, own.y);
    own.x += low * (sin(own.y * 5. - u_time * 2.6 + own.x * 4.) * .025 + u_wind.z * low);
    own.z += low * (sin(own.y * 7. - u_time * 2.1 + own.x * 9.) * .03 - abs(u_wind.z) * .2 * low);
    // Falling, the cloth stands up.
    own.xz *= 1. - u_wind.w * low * .3; own.y += u_wind.w * low * (1.5 + .14 * sin(u_time * 9. + a_at.x * 14.));
  }
  vec4 at = u_model * vec4(own, 1.);
  v_at = at.xyz; v_up = mat3(u_model) * a_up; v_own = a_at;
  float A = (u_near.y + u_near.x) / (u_near.y - u_near.x), B = -2. * u_near.y * u_near.x / (u_near.y - u_near.x);
  if (u_dark > 0.) { vec3 d = u_face * (at.xyz - u_lamp.xyz); gl_Position = vec4(d.xy, d.z * A + B, d.z); return; }
  float w = u_eye.z - at.z;
  vec2 on = at.xy * u_eye.z - u_eye.xy * at.z;
  gl_Position = vec4((2. / u_size * on - w) * vec2(1., -1.), w * A + B, w);
}`
const LIT = `
uniform samplerCubeShadow u_shade;
// Where the lamp's light arrives. Its shadow map keeps the distance along the longest axis.
float seen(vec3 at, float slack) {
  vec3 d = at - u_lamp.xyz, a = abs(d);
  float far = max(a.x, max(a.y, a.z)) - slack;
  float A = (u_near.y + u_near.x) / (u_near.y - u_near.x), B = -2. * u_near.y * u_near.x / (u_near.y - u_near.x);
  return texture(u_shade, vec4(d, (A + B / max(far, u_near.x)) * .5 + .5));
}`
const FRAGMENT = `${HEADER}${LIT}
uniform int u_kind; uniform vec4 u_tone, u_wind; uniform float u_brick; uniform mat4 u_model;
in vec3 v_at; in vec3 v_up; in vec3 v_own; out vec4 o_tone;
float hash(vec2 p) { return fract(sin(dot(p, vec2(41.3, 289.1))) * 43758.5453); }
void main() {
  vec3 n = normalize(v_up), to = vec3(u_eye.xy, u_eye.z) - v_at, eye = normalize(to);
  float back = dot(n, eye) < 0. ? 1. : 0.;
  if (back > 0.) n = -n;
  vec3 l = u_lamp.xyz - v_at; float d = length(l); l /= d;
  float albedo = u_tone.x, floor_ = u_tone.y, cap = u_tone.z;
  float close = 1. / (1. + 5. * d * d / (u_lamp.w * u_lamp.w)), shine = 0.;
  if (u_kind == 1) {
    vec2 p = (abs(n.z) > .6 ? v_own.xy : abs(n.x) > .6 ? v_own.zy : v_own.xz) / u_brick;
    float row = floor(p.y * 2.); p.x += .5 * mod(row, 2.);
    vec2 e = abs(fract(vec2(p.x, p.y * 2.)) - .5); float r = hash(vec2(floor(p.x), row));
    albedo *= (.75 + .45 * r) * (max(e.x + .22, e.y + .04) > .47 && max(e.x - .455, (e.y - .42) * .5) > 0. ? .25 : 1.);
  }
  if (u_kind == 2) {
    vec2 p = v_own.xz / u_brick, e = abs(fract(p) - .5);
    float odd = mod(floor(p.x) + floor(p.y), 2.);
    albedo *= mix(.35, 1.1, odd) * (max(e.x, e.y) > .48 ? .4 : 1.);
    vec3 h = normalize(l + eye); shine = pow(max(dot(n, h), 0.), 60.) * 1.6 + pow(max(dot(n, h), 0.), 12.) * .25;
  }
  float falls = max(0., dot(n, l)), light = (falls * .92 + .08 * smoothstep(-.4, .2, dot(n, l))) * seen(v_at + n * u_lamp.w * .006, u_lamp.w * .008);
  // The moon stands behind him.
  float rim = u_kind == 4 && back < 1. || u_kind == 6 ? pow(1. - max(0., dot(n, eye)), 2.5) * 1.5 : 0.;
  if (u_kind == 4 && back > 0.) { albedo *= u_tone.w; cap = 2.; }
  float v = 3.6 * pow(max(0., (light * albedo + shine * light) * close * 1.9), .72);
  if (u_kind == 3) floor_ *= smoothstep(.25, .95, abs(n.z)) ;
  // Lines of text, with room above each task for its name. u_wind holds where the tasks end, u_tone.w where on the paper this piece begins.
  if (u_kind == 7) {
    vec2 p = v_own.xy * vec2(length(u_model[0].xyz), length(u_model[1].xyz)); p.y += u_tone.w; float line = u_brick, wide = length(u_model[0].xyz), row = floor(p.y / line), ink = floor_;
    float since = p.y - (p.y > u_wind.z ? u_wind.z : p.y > u_wind.y ? u_wind.y : p.y > u_wind.x ? u_wind.x : 0.);
    if (p.y < u_wind.w && since > line * 4.4 && fract(p.y / line) < .42 && p.x > line * .5) {
      float x = p.x / line - .5, word = 0., end = wide / line - 1. - 2.5 * hash(vec2(row, 7.));
      for (int i = 0; i < 9 && word < end; i++) {
        float next = word + 1. + 2.6 * hash(vec2(row, float(i)));
        if (x >= word && x < min(next - .4, end)) { ink = hash(vec2(float(i) + 3., row)) > .93 ? (floor_ > 2.5 ? 2. : 3.) : 0.; break; }
        word = next;
      }
    }
    o_tone = vec4(ink / 4., .8, 0., 1.); return;
  }
  // Clean at the top, where the numbers stand, and red at the horizon. At night it is out.
  if (u_kind == 8) {
    vec2 p = gl_FragCoord.xy / u_brick;
    float v = 3.3 - 2.1 * smoothstep(0., 1., (1. - p.y / u_size.y) * .95 + abs(p.x / u_size.y - .5 * u_size.x / u_size.y) * .5 - .26);
    o_tone = vec4(clamp(v, 0., 3.) * (1. - u_tone.w) / 4., (u_tone.w > .5 ? 2. : 3.2) / 4., 0., 1.); return;
  }
  if (u_kind == 5) { o_tone = vec4(floor_ / 4., cap / 4., 0., 1.); return; }
  o_tone = vec4(min(max(max(v, 0.) + floor_, rim), max(cap, rim)) / 4., cap / 4., 0., 1.);
}`
const FLAT = `#version 300 es
void main() { gl_Position = vec4(vec2(gl_VertexID & 1, gl_VertexID >> 1) * 4. - 1., 0., 1.); }`
const POST = `${HEADER}${LIT}
uniform sampler2D u_scene, u_depth; uniform vec4 u_fog; uniform vec2 u_cells; uniform int u_steps; out vec4 o_ink;
uniform vec4 u_flood; uniform vec4 u_pour;
float hash(float p) { return fract(sin(p * 41.3) * 43758.5453); }
float bayer(ivec2 p) { int v = 0; for (int i = 0; i < 3; i++) { int s = 2 - i; int x = (p.x >> s) & 1, y = (p.y >> s) & 1; v |= ((x ^ y) << 1 | y) << (2 * i); } return (float(v) + .5) / 64.; }
float puff(vec3 p) { return sin(p.x + sin(p.y * 1.7 + p.z)) * sin(p.y * 1.3 + sin(p.z * 1.1 + p.x * .7)) * .5 + .5; }
void main() {
  ivec2 cell = ivec2(gl_FragCoord.xy); vec2 uv = gl_FragCoord.xy / u_cells;
  float v = texture(u_scene, uv).r * 4., cap = texture(u_scene, uv).g * 4.;
  float A = (u_near.y + u_near.x) / (u_near.y - u_near.x), B = -2. * u_near.y * u_near.x / (u_near.y - u_near.x);
  float w = B / ((texture(u_depth, uv).r * 2. - 1.) - A);
  vec2 on = vec2(uv.x, 1. - uv.y) * u_size; vec3 eye = vec3(u_eye.xy, u_eye.z), hit = vec3(u_eye.xy + (on - u_eye.xy) * w / u_eye.z, u_eye.z - w);
  vec3 ray = hit - eye; float far = length(ray); ray /= far;
  // Steps that crowd where the ray passes the lamp, so that few are enough
  float mid = dot(u_lamp.xyz - eye, ray), near = max(length(eye + ray * mid - u_lamp.xyz), u_lamp.w * .012);
  float a = atan((u_eye.z * .45 - mid) / near), b = atan((far - mid) / near), sum = 0.;
  float grain = fract(bayer(cell) + .5 * float(cell.x & 1));
  for (int i = 0; i < u_steps; i++) {
    float t = mid + near * tan(mix(a, b, (float(i) + grain) / float(u_steps)));
    vec3 p = eye + ray * t;
    sum += seen(p, 0.) * mix(1., puff(p / u_lamp.w * 9. + vec3(u_time * .35, u_time * .2, 0.)) * 1.4 + .3, .55);
  }
  float fog = max(0., b - a) / near * u_lamp.w * .5 * sum / float(u_steps) * u_fog.x;
  fog = u_fog.y * (1. - exp(-fog));
  // Letters and the lamp shine through it. Under the edge of the floor it is dark, for the words there.
  fog *= smoothstep(u_flood.x + u_flood.y, u_flood.x, on.y);
  if (cap < 2.9 && cap > .05) v = max(v, 0.) + fog * max(0., 1. - v / 3.);
  v = floor(clamp(v, 0., 3.) * 32. + .5) / 32.;
  float low = floor(v), up = step(bayer(cell), v - low); float ink = low + up;
  // Paper white eats the picture. Then two grounds run down over it, in drops, and meet at u_pour.z.
  if (bayer(cell) < u_pour.x) ink = 3.;
  float x = gl_FragCoord.x, y = u_cells.y - gl_FragCoord.y;
  if (u_pour.y > -9e4) {
    float drop = 0.;
    for (int i = 0; i < 2; i++) { float n = 13. + 8. * float(i), k = floor(x / n), at = (x / n - k - .5) * 2.; drop = max(drop, (hash(k + float(i) * 77.) * .8 + .2) * sqrt(max(0., 1. - at * at * 1.6))); }
    if (y < u_pour.y + drop * u_cells.y * .3) ink = x < u_pour.z ? 3. : 2.;
  }
  // Blood under a restless surface. The waves are those of surface() in pictures.js.
  float deep = y - u_flood.z - sin(x * .035 + u_time * 2.3) * 3. - sin(x * .012 - u_time * 1.3) * 7. - sin(x * .11 + u_time * 4.) * 1.2;
  if (deep > 0.) {
    vec2 d = vec2(x - u_cells.x * .5, (y - u_cells.y * .62) * 2.6) / u_cells.y; float r = length(d), ring = sin(r * 34. - u_time * 4.2);
    float b = min(2.05 - .95 * smoothstep(.15, 1.7, r) + .42 * ring / (.7 + r), 2.);
    ink = deep < 1.6 && sin(x * .05 - u_time * 1.7) > .1 || ring > .985 - .02 / (.2 + r) && r < 1.5 && r > .2 ? 3. : floor(b) + step(bayer(cell), fract(b));
  }
  // Down to u_pour.w black and white are turned around.
  if (y < u_pour.w && (ink < .5 || ink > 2.5)) ink = 3. - ink;
  o_ink = vec4(ink < .5 ? vec3(10.) : ink < 1.5 ? vec3(122., 16., 32.) : ink < 2.5 ? vec3(220., 31., 58.) : vec3(244., 242., 238.), 255.) / 255.;
}`
// How a cube map names its sides: across, down and out
const SIDES = [[0, 0, -1, 0, -1, 0, 1, 0, 0], [0, 0, 1, 0, -1, 0, -1, 0, 0], [1, 0, 0, 0, 0, 1, 0, 1, 0], [1, 0, 0, 0, 0, -1, 0, -1, 0], [1, 0, 0, 0, -1, 0, 0, 0, 1], [-1, 0, 0, 0, -1, 0, 0, 0, -1]]
  .map((r) => [r[0], r[3], r[6], r[1], r[4], r[7], r[2], r[5], r[8]])

// The painter. It is null where the machine has no graphics chip for it: then Blood's flat pictures stay.
export function painter(canvas) {
  const gl = canvas.getContext('webgl2', { alpha: false, antialias: false, depth: false, powerPreference: 'high-performance', failIfMajorPerformanceCaveat: true })
  // Some browsers say yes and then paint on the processor.
  if (!gl || /swiftshader|llvmpipe|basic render/i.test(gl.getParameter(gl.getExtension('WEBGL_debug_renderer_info')?.UNMASKED_RENDERER_WEBGL ?? gl.RENDERER))) return null
  const build = (vertex, fragment) => {
    const p = gl.createProgram()
    for (const [type, text] of [[gl.VERTEX_SHADER, vertex], [gl.FRAGMENT_SHADER, fragment]]) {
      const s = gl.createShader(type)
      gl.shaderSource(s, text)
      gl.compileShader(s)
      gl.attachShader(p, s)
    }
    gl.linkProgram(p)
    if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(p) + gl.getAttachedShaders(p).map((s) => gl.getShaderInfoLog(s)).join())
    const at = {}
    for (let i = gl.getProgramParameter(p, gl.ACTIVE_UNIFORMS); i--;) { const { name } = gl.getActiveUniform(p, i); at[name] = gl.getUniformLocation(p, name) }
    return { p, at }
  }
  const solid = build(VERTEX, FRAGMENT), shade = build(VERTEX, '#version 300 es\nvoid main() {}'), post = build(FLAT, POST)
  const picture = (internal, w, h, format, type) => {
    const t = gl.createTexture()
    gl.bindTexture(gl.TEXTURE_2D, t)
    gl.texImage2D(gl.TEXTURE_2D, 0, internal, w, h, 0, format, type, null)
    for (const k of [gl.TEXTURE_WRAP_S, gl.TEXTURE_WRAP_T]) gl.texParameteri(gl.TEXTURE_2D, k, gl.CLAMP_TO_EDGE)
    const f = format === gl.RGBA ? gl.LINEAR : gl.NEAREST
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, f)
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, f)
    return t
  }
  const EDGE = [512, 384, 256], STEPS = [28, 20, 14], FINE = [2, 2, 1]
  let level = 0, frame = null, w = 0, h = 0, cube, dark, edge = 0
  const lamps = () => {
    if (edge === EDGE[level]) return
    if (cube) gl.deleteTexture(cube)
    edge = EDGE[level]
    cube = gl.createTexture()
    gl.bindTexture(gl.TEXTURE_CUBE_MAP, cube)
    gl.texStorage2D(gl.TEXTURE_CUBE_MAP, 1, gl.DEPTH_COMPONENT24, edge, edge)
    gl.texParameteri(gl.TEXTURE_CUBE_MAP, gl.TEXTURE_MIN_FILTER, gl.LINEAR)
    gl.texParameteri(gl.TEXTURE_CUBE_MAP, gl.TEXTURE_MAG_FILTER, gl.LINEAR)
    gl.texParameteri(gl.TEXTURE_CUBE_MAP, gl.TEXTURE_COMPARE_MODE, gl.COMPARE_REF_TO_TEXTURE)
    dark ??= gl.createFramebuffer()
  }
  const size = (cw, ch) => {
    const k = FINE[level]
    if (frame && w === cw && h === ch && frame.k === k) return
    if (frame) { gl.deleteTexture(frame.ink); gl.deleteTexture(frame.depth); gl.deleteFramebuffer(frame.f) }
    ;[w, h] = [cw, ch]
    ;[canvas.width, canvas.height] = [w, h]
    frame = { k, ink: picture(gl.RGBA8, w * k, h * k, gl.RGBA, gl.UNSIGNED_BYTE), depth: picture(gl.DEPTH_COMPONENT24, w * k, h * k, gl.DEPTH_COMPONENT, gl.UNSIGNED_INT), f: gl.createFramebuffer() }
    gl.bindFramebuffer(gl.FRAMEBUFFER, frame.f)
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, gl.TEXTURE_2D, frame.ink, 0)
    gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_2D, frame.depth, 0)
  }
  return {
    gl,
    // Machines that can't keep up get coarser light.
    slower() { if (level < 2) level++; return level },
    mesh(m) {
      const vao = gl.createVertexArray()
      gl.bindVertexArray(vao)
      const at = gl.createBuffer(), list = gl.createBuffer()
      gl.bindBuffer(gl.ARRAY_BUFFER, at)
      gl.bufferData(gl.ARRAY_BUFFER, new Float32Array(m.at), gl.STATIC_DRAW)
      gl.bindBuffer(gl.ELEMENT_ARRAY_BUFFER, list)
      gl.bufferData(gl.ELEMENT_ARRAY_BUFFER, new Uint32Array(m.list), gl.STATIC_DRAW)
      gl.enableVertexAttribArray(0)
      gl.enableVertexAttribArray(1)
      gl.vertexAttribPointer(0, 3, gl.FLOAT, false, 24, 0)
      gl.vertexAttribPointer(1, 3, gl.FLOAT, false, 24, 12)
      gl.bindVertexArray(null)
      return { vao, n: m.list.length, free() { gl.deleteVertexArray(vao); gl.deleteBuffer(at); gl.deleteBuffer(list) } }
    },
    // things: { mesh, model, kind, tone: [albedo, floor, cap, lining], brick, dim, wind }
    paint(things, { wide, high, cell, eye, lamp, far, time, fog = [1, 2], reach, edge: under = 1e6, level: blood = 1e5, bleach = 0, front = -1e5, split = 0, turned = -1 }) {
      size(Math.ceil(wide / cell), Math.ceil(high / cell))
      lamps()
      const near = reach * 0.02
      const common = ({ at }, n, f) => {
        gl.uniform4f(at.u_lamp, ...lamp, reach)
        gl.uniform2f(at.u_near, n, f)
        gl.uniform3f(at.u_eye, ...eye)
        gl.uniform2f(at.u_size, w * cell, h * cell)
        gl.uniform1f(at.u_time, time)
      }
      const draw = (at, t) => {
        gl.uniformMatrix4fv(at.u_model, false, t.model ?? IDENTITY)
        gl.uniform1i(at.u_kind, t.kind ?? 0)
        gl.uniform4f(at.u_wind, ...(t.wind ?? [0, 1, 0, 0]))
        gl.bindVertexArray(t.mesh.vao)
        gl.drawElements(gl.TRIANGLES, t.n ?? t.mesh.n, gl.UNSIGNED_INT, (t.from ?? 0) * 4)
      }
      gl.enable(gl.DEPTH_TEST)
      gl.useProgram(shade.p)
      common(shade, near, far)
      gl.uniform1f(shade.at.u_dark, 1)
      gl.bindFramebuffer(gl.FRAMEBUFFER, dark)
      gl.viewport(0, 0, edge, edge)
      for (let i = 0; i < 6; i++) {
        gl.framebufferTexture2D(gl.FRAMEBUFFER, gl.DEPTH_ATTACHMENT, gl.TEXTURE_CUBE_MAP_POSITIVE_X + i, cube, 0)
        gl.clear(gl.DEPTH_BUFFER_BIT)
        gl.uniformMatrix3fv(shade.at.u_face, false, SIDES[i])
        for (const t of things) if (t.dim !== false) draw(shade.at, t)
      }
      // The picture and the shadow map measure depth alike, so that one set of numbers is enough.
      gl.useProgram(solid.p)
      common(solid, near, far)
      gl.uniform1f(solid.at.u_dark, 0)
      gl.activeTexture(gl.TEXTURE0)
      gl.bindTexture(gl.TEXTURE_CUBE_MAP, cube)
      gl.uniform1i(solid.at.u_shade, 0)
      gl.bindFramebuffer(gl.FRAMEBUFFER, frame.f)
      gl.viewport(0, 0, w * frame.k, h * frame.k)
      gl.clearColor(0, 0, 0, 1)
      gl.clear(gl.COLOR_BUFFER_BIT | gl.DEPTH_BUFFER_BIT)
      for (const t of things) {
        if (t.unseen) continue
        gl.uniform4f(solid.at.u_tone, ...t.tone, ...(t.tone.length < 4 ? [1] : []))
        gl.uniform1f(solid.at.u_brick, t.kind === 8 ? frame.k / cell : t.brick ?? 1)
        draw(solid.at, t)
      }
      gl.disable(gl.DEPTH_TEST)
      gl.useProgram(post.p)
      common(post, near, far)
      gl.uniform2f(post.at.u_cells, w, h)
      gl.uniform4f(post.at.u_fog, ...fog, 0, 0)
      gl.uniform4f(post.at.u_flood, under, cell * 6, blood, 0)
      gl.uniform4f(post.at.u_pour, bleach, front, split, turned)
      gl.uniform1i(post.at.u_steps, STEPS[level])
      gl.uniform1i(post.at.u_shade, 0)
      gl.activeTexture(gl.TEXTURE1)
      gl.bindTexture(gl.TEXTURE_2D, frame.ink)
      gl.uniform1i(post.at.u_scene, 1)
      gl.activeTexture(gl.TEXTURE2)
      gl.bindTexture(gl.TEXTURE_2D, frame.depth)
      gl.uniform1i(post.at.u_depth, 2)
      gl.bindFramebuffer(gl.FRAMEBUFFER, null)
      gl.viewport(0, 0, w, h)
      gl.bindVertexArray(null)
      gl.drawArrays(gl.TRIANGLES, 0, 3)
      gl.activeTexture(gl.TEXTURE0)
    },
  }
}

export { IDENTITY, place3, spun, times, qmul, qnorm, around, cross, dot, mix, mix3, smooth, limb }
