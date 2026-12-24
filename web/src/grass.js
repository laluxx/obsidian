/// grass — the engine's mesh-shader meadow, grown in a vertex shader
import * as THREE from 'three'
import { AMBIENT, SKY_GLSL, shared } from './light.js'

const TILE = 4
const VERT = /* glsl */`
precision highp float; precision highp int; precision highp sampler2D;
uniform mat4 viewMatrix, projectionMatrix; uniform vec3 cameraPosition;
uniform sampler2D field; uniform vec4 grid; uniform vec2 gridSize; // west, north, cell
uniform vec2 tile; uniform float keep, time; uniform vec4 wind; uniform vec3 visitor;
in vec3 position; // side, height, row
in vec4 blade;    // x, z, two chances
out vec3 at, normal; out vec4 look; flat out int petal;
uint hash(uint x) { x = x * 747796405u + 2891336453u; x = ((x >> ((x >> 28) + 4u)) ^ x) * 277803737u; return (x >> 22) ^ x; }
float unit(inout uint s) { s = hash(s); return float(s >> 8) / 16777216.0; }
float lattice(ivec2 p) { return float(hash(uint(p.x) * 73856093u ^ uint(p.y) * 19349663u) >> 8) / 16777216.0; }
float valueNoise(vec2 p) {
  ivec2 i = ivec2(floor(p)); vec2 f = fract(p); f = f * f * (3.0 - 2.0 * f);
  return mix(mix(lattice(i), lattice(i + ivec2(1, 0)), f.x), mix(lattice(i + ivec2(0, 1)), lattice(i + ivec2(1, 1)), f.x), f.y);
}
vec2 ground(vec2 p) {
  p = clamp((p - grid.xy) / grid.z, vec2(0.0), gridSize - 1.001); ivec2 i = ivec2(p); vec2 f = p - vec2(i);
  return mix(mix(texelFetch(field, i, 0).rg, texelFetch(field, i + ivec2(1, 0), 0).rg, f.x),
             mix(texelFetch(field, i + ivec2(0, 1), 0).rg, texelFetch(field, i + ivec2(1, 1), 0).rg, f.x), f.y);
}
// Every blade follows the nearest tuft, which keeps a field from looking like noise.
void main() {
  vec2 xz = tile + blade.xy; vec2 land = ground(xz); float cover = land.y;
  uint rng = hash(uint(gl_InstanceID) * 9277u ^ uint(int(tile.x) * 73 + int(tile.y) * 1973 + 90000));
  float grow = clamp((keep - blade.w) * 12.0, 0.0, 1.0);
  petal = 0; at = vec3(0.0); normal = vec3(0.0, 1.0, 0.0); look = vec4(0.0);
  if (grow <= 0.0 || unit(rng) > cover * 1.6) { gl_Position = vec4(2.0, 2.0, 2.0, 1.0); return; }
  vec3 root = vec3(xz.x, land.x - 0.02, xz.y), toEye = cameraPosition - root; float away = length(toEye);
  vec2 p = xz / 0.62, heart = vec2(0.0); ivec2 cell = ivec2(floor(p)); float reach = 9.0, ta = 0.0, tb = 0.0;
  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) {
    uint h = hash(uint(cell.x + x) * 73856093u ^ uint(cell.y + y) * 19349663u);
    vec2 c = vec2(cell + ivec2(x, y)) + vec2(h & 1023u, (h >> 10) & 1023u) / 1023.0; float d = distance(p, c);
    if (d < reach) { reach = d; heart = (p - c) * 0.62; ta = float(h >> 20) / 4095.0; tb = float(hash(h) >> 20) / 4095.0; }
  }
  float broad = valueNoise(xz * 0.16 + 40.0), clump = ta * 0.55 + broad * 0.45;
  float height = 0.42 * mix(0.45, 1.45, clump) * mix(0.62, 1.18, unit(rng)) * mix(0.45, 1.0, cover) * grow;
  float angle = unit(rng) * 6.2831853;
  vec2 facing = normalize(vec2(cos(angle), sin(angle)) * 0.75 + heart / 0.3 + vec2(1e-4, 0.0));
  float lean = mix(0.10, 0.62, unit(rng)) * mix(0.7, 1.25, tb);
  float hue = clamp(unit(rng) * 0.35 + tb * 0.45 + broad * 0.45 - 0.15, 0.0, 1.0);
  float drift = valueNoise(xz * 0.33 + 90.0);
  if (cover > 0.55 && blade.z < 0.020 * smoothstep(0.52, 0.80, drift)) petal = 1 + int(valueNoise(xz * 0.21 + 7.0) * 2.999);
  else if (blade.z > 1.0 - 0.030 * smoothstep(0.35, 0.75, broad)) petal = 4;
  if (petal != 0) { height *= petal == 4 ? 1.38 : 1.12; lean *= 0.55; }
  vec2 along = wind.xy; float gust = valueNoise(xz * 0.13 - along * time * 1.5);
  gust = gust * gust * 1.3 + 0.30 * valueNoise(xz * 0.55 - along * time * 2.6);
  float flutter = sin(time * (3.2 + 2.0 * unit(rng)) + unit(rng) * 6.28) * (0.25 + gust);
  vec2 bend = facing * lean + along * wind.z * (0.15 + 1.5 * gust) + vec2(-along.y, along.x) * wind.z * 0.22 * flutter;
  vec2 from = xz - visitor.xz; float gap = length(from);
  float press = abs(root.y - visitor.y) < 1.0 ? 1.0 - smoothstep(0.2, 0.55, gap) : 0.0;
  bend = mix(bend, from / max(gap, 1e-3) * 1.7, press);
  float far = length(bend), rise = inversesqrt(1.0 + far * far);
  vec3 tip = vec3(bend.x * rise, rise, bend.y * rise) * height;
  vec3 mid = vec3(tip.x * 0.22, height * mix(0.62, 0.45, clamp(far, 0.0, 1.0)), tip.z * 0.22);
  vec3 side = normalize(vec3(-facing.y, 0.0, facing.x)), view = toEye / max(away, 1e-3);
  vec3 level = normalize(cross(vec3(0.0, 1.0, 0.0), view) + vec3(1e-4, 0.0, 0.0));
  side = normalize(mix(side, level * (dot(side, level) < 0.0 ? -1.0 : 1.0), 0.45));
  float width = 0.011 * mix(0.70, 1.25, unit(rng)) * wind.w * (1.0 + away * 0.012);
  float t = position.y, s = position.x;
  vec3 q = 2.0 * (1.0 - t) * t * mid + t * t * tip;
  vec3 tangent = normalize(2.0 * (1.0 - t) * mid + 2.0 * t * (tip - mid) + vec3(0.0, 1e-4, 0.0));
  float wide = 0.5 * width * (1.0 - 0.30 * t - 0.50 * t * t);
  if (petal != 0) {
    wide *= 0.4; float head = (petal == 4 ? 0.011 : 0.028) * (1.0 + away * 0.03), size = petal == 4 ? head * 6.0 : head * 1.3;
    if (position.z >= 1.0) { float up = t >= 1.0 ? 1.0 : position.z < 1.5 ? 0.0 : 0.55;
      q = tip + vec3(0.0, up * size, 0.0); wide = position.z < 1.5 ? 0.4 * wide : head; } else petal = 0;
  }
  at = root + q + side * s * wide;
  normal = normalize(cross(side, tangent)); normal = normalize(normal + side * s * 0.55);
  look = vec4(t, s, hue, mix(1.0, 0.75, press) * mix(0.72, 1.0, smoothstep(0.1, 0.7, reach)));
  gl_Position = projectionMatrix * viewMatrix * vec4(at, 1.0);
}`
const FRAG = /* glsl */`
precision highp float; precision highp int; precision highp sampler2D; precision highp sampler3D; precision highp sampler2DShadow;
in vec3 at, normal; in vec4 look; flat in int petal; out vec4 color;
uniform vec3 cameraPosition, sunWay, sunLight; uniform mat4 shadowSpace; uniform sampler2DShadow shadowMap; uniform float shadowTexel;
uniform vec3 ambientUp, ambientDown; uniform vec4 lampAt[4]; uniform vec3 lampLight[4];
${SKY_GLSL}
void main() {
  float t = look.x, away = distance(cameraPosition, at), far = smoothstep(4.0, 40.0, away);
  vec3 V = normalize(cameraPosition - at), N = normalize(normal); if (dot(N, V) < 0.0) N = -N;
  N = normalize(mix(N, vec3(0.0, 1.0, 0.0), mix(0.30, 0.85, far)));
  vec3 fresh = mix(vec3(0.012, 0.040, 0.010), vec3(0.085, 0.215, 0.028), smoothstep(0.0, 0.6, t));
  fresh = mix(fresh, vec3(0.200, 0.310, 0.060), smoothstep(0.55, 1.0, t));
  vec3 dry = mix(vec3(0.050, 0.055, 0.016), vec3(0.390, 0.340, 0.120), t);
  vec3 albedo = mix(fresh, dry, look.z * look.z * 0.75) * (1.0 - 0.16 * (1.0 - abs(look.y)) * (1.0 - far));
  float occlusion = mix(mix(0.16, 1.0, smoothstep(0.0, 0.80, t)) * look.w, 0.8, smoothstep(15.0, 45.0, away)), thin = 0.9;
  if (petal != 0) { albedo = petal == 1 ? vec3(0.88, 0.86, 0.80) : petal == 2 ? vec3(0.90, 0.58, 0.05) : petal == 3 ? vec3(0.42, 0.22, 0.72)
    : vec3(0.46, 0.36, 0.17); occlusion = 1.0; thin = 0.6; }
  vec3 s = (shadowSpace * vec4(at, 1.0)).xyz; float seen = 1.0;
  if (max(abs(s.x - 0.5), abs(s.y - 0.5)) < 0.499 && s.z < 1.0) {
    float turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))); seen = 0.0;
    for (int i = 0; i < 3; ++i) { float a = (float(i) + turn) * 2.0944;
      seen += texture(shadowMap, vec3(s.xy + vec2(cos(a), sin(a)) * 1.8 * shadowTexel, s.z - 0.0006)) / 3.0; }
  }
  vec3 L = sunWay, H = normalize(L + V);
  float through = pow(clamp(dot(V, -L), 0.0, 1.0), 3.0) * thin + 0.16;
  vec3 filtered = albedo * (petal != 0 ? vec3(1.0) : vec3(1.25, 1.15, 0.35));
  float sheen = pow(max(dot(N, H), 0.0), 42.0) * 3.4 * (0.04 + 0.96 * pow(1.0 - max(dot(V, H), 0.0), 5.0)) * smoothstep(0.2, 0.9, t);
  vec3 light = sunLight * seen * occlusion * ((albedo * clamp(dot(N, L) * 0.8 + 0.2, 0.0, 1.0) + filtered * through * t) * 0.318 * 1.7
    + sheen * (1.0 - 0.7 * far));
  SkyAmbient sky = skyAmbient(at, vec3(0.0, 1.0, 0.0), N, N);
  vec3 ambient = mix(ambientDown, ambientUp, N.y * 0.5 + 0.5);
  light += (ambient * sky.diffuse + sky.bounce * (1.0 - sky.diffuse)) * albedo * occlusion * ${AMBIENT} * 1.2 * skyLeft;
  for (int i = 0; i < 4; ++i) { vec3 to = lampAt[i].xyz - at; float d = length(to);
    float fall = clamp(1.0 - pow(d / max(lampAt[i].w, 1e-3), 4.0), 0.0, 1.0);
    light += lampLight[i] * albedo * occlusion * (0.35 + 0.65 * abs(dot(N, to / d))) * 0.318 * fall * fall / (d * d + 0.05); }
  color = vec4(light, 1.0);
}`

/* A blade with `rows` pairs of points and a tip, as an indexed strip. */
function bladeShape(rows) {
  const at = [], index = []
  for (let r = 0; r < rows; ++r) at.push(-1, r / rows, r, 1, r / rows, r)
  at.push(0, 1, rows)
  for (let i = 0; i < rows * 2 - 1; ++i) index.push(...(i & 1 ? [i + 1, i, i + 2] : [i, i + 1, i + 2]))
  return { at: new Float32Array(at), index }
}

export class Grass {
  constructor(field, density) {
    const most = Math.round(15000 * density), blades = new Float32Array(most * 4)
    let state = 3
    const random = () => ((state = (Math.imul(state, 1664525) + 1013904223) >>> 0) / 4294967296)
    for (let i = 0; i < most; ++i) blades.set([random() * TILE, random() * TILE, random(), i / most], i * 4)
    const shared4 = new THREE.InstancedBufferAttribute(blades, 4)
    this.shapes = [3, 2, 1].map(rows => {
      const shape = bladeShape(rows), g = new THREE.InstancedBufferGeometry()
      g.setAttribute('position', new THREE.BufferAttribute(shape.at, 3))
      g.setAttribute('blade', shared4)
      g.setIndex(shape.index)
      return g
    })
    this.most = most
    this.group = new THREE.Group()
    const vec = n => Array.from({ length: n }, () => new THREE.Vector4())
    this.uniforms = {
      ...shared, field: { value: field.texture() }, grid: { value: new THREE.Vector4(field.west, field.north, field.cell, 0) },
      gridSize: { value: new THREE.Vector2(field.nx, field.nz) }, time: { value: 0 }, visitor: { value: new THREE.Vector3() },
      sunWay: { value: new THREE.Vector3() }, sunLight: { value: new THREE.Color() }, shadowSpace: { value: new THREE.Matrix4() },
      shadowMap: { value: null }, shadowTexel: { value: 1 / 4096 }, lampAt: { value: vec(4) },
      lampLight: { value: vec(4).map(() => new THREE.Vector3()) },
      ambientUp: { value: new THREE.Color(0.75, 0.95, 1.25) }, ambientDown: { value: new THREE.Color(0.35, 0.38, 0.25) },
    }
    this.tiles = []
    const base = new THREE.RawShaderMaterial({ glslVersion: THREE.GLSL3, vertexShader: VERT, fragmentShader: FRAG, side: THREE.DoubleSide })
    for (let z = field.north; z < field.north + (field.nz - 1) * field.cell; z += TILE)
      for (let x = field.west; x < field.west + (field.nx - 1) * field.cell; x += TILE) {
        let cover = 0, low = Infinity, high = -Infinity
        for (let j = 0; j <= 8; ++j)
          for (let i = 0; i <= 8; ++i) {
            const cx = Math.min(field.nx - 1, Math.round((x - field.west) / field.cell) + i)
            const cz = Math.min(field.nz - 1, Math.round((z - field.north) / field.cell) + j)
            cover = Math.max(cover, field.samples[(cz * field.nx + cx) * 2 + 1])
            low = Math.min(low, field.samples[(cz * field.nx + cx) * 2])
            high = Math.max(high, field.samples[(cz * field.nx + cx) * 2])
          }
        if (cover < 0.02) continue
        const material = base.clone()
        const own = { tile: { value: new THREE.Vector2(x, z) }, keep: { value: 1 }, wind: { value: new THREE.Vector4(0.8, 0.6, 0.42, 1) } }
        material.uniforms = { ...this.uniforms, ...own }
        const g = this.shapes.map(shape => {
          const own = new THREE.InstancedBufferGeometry()
          own.attributes = shape.attributes
          own.index = shape.index
          own.boundingSphere = new THREE.Sphere(new THREE.Vector3(x + TILE / 2, (low + high) / 2 + 0.25, z + TILE / 2),
            Math.hypot(TILE * 0.72, (high - low) / 2 + 0.4))
          return own
        })
        const mesh = new THREE.Mesh(g[0], material)
        mesh.matrixAutoUpdate = false
        this.group.add(mesh)
        this.tiles.push({ mesh, g, own, x: x + TILE / 2, z: z + TILE / 2 })
      }
  }
  update(eye, clock, wind, visible) {
    this.group.visible = visible
    if (!visible) return
    this.uniforms.time.value = clock
    for (const t of this.tiles) {
      const away = Math.max(0, Math.hypot(t.x - eye.x, t.z - eye.z) - TILE * 0.5)
      const s = Math.min(Math.max((away - 3) / 30, 0), 1)
      const keep = 1 - 0.93 * (1 - (1 - s) ** 3)
      t.own.keep.value = keep
      t.own.wind.value.z = wind
      t.own.wind.value.w = Math.min(1 / Math.sqrt(keep), 3.6) * Math.min(Math.sqrt(15000 / this.most), 1.7)
      t.mesh.geometry = t.g[away < 5 ? 0 : away < 16 ? 1 : 2]
      t.mesh.geometry.instanceCount = Math.ceil(this.most * keep)
      t.mesh.renderOrder = 1 + away * 0.01
    }
  }
}
