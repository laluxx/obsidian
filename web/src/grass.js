/// grass — the engine's meadow, with its task and mesh stages as instancing
import * as THREE from 'three'
import BLADE from 'engine:grass_blade.glsl'
import FRAG from 'engine:grass.frag'
import { HEAD, PRECISION, shared } from './light.js'

const PATCH = 0.5, GROUP = 32, TILE = 8 // metres, blades, patches along a tile
const VIEW = 'struct UBO { mat4 vp; mat4 view; mat4 proj; vec4 cameraPos; float time; };\nuniform UBO ubo;\n'
const VERT = /* glsl */`
struct GrassPush { vec2 origin; float cell, patchSize; uvec2 size, patches; float bladeHeight, bladeWidth, time; vec4 wind, visitor; };
uniform GrassPush pc;
uniform sampler2D field;
in uint group; // patch, 26 bits; which of its groups; how coarse
out vec3 inPos, inNormal; out vec4 inBlade; flat out uint inPetal;
vec2 grassSample(vec2 xz) {
  vec2 p = clamp((xz - pc.origin) / pc.cell, vec2(0.0), vec2(pc.size - 1u) - 1e-3); ivec2 i = ivec2(p); vec2 f = p - vec2(i);
  return mix(mix(texelFetch(field, i, 0).rg, texelFetch(field, i + ivec2(1, 0), 0).rg, f.x),
             mix(texelFetch(field, i + ivec2(0, 1), 0).rg, texelFetch(field, i + ivec2(1, 1), 0).rg, f.x), f.y);
}
${BLADE}
void main() {
  uint vertex = uint(gl_VertexID), verts = ROWS * 2u + 1u;
  Blade grown = growBlade(group & 0x3FFFFFFu, ((group >> 26) & 3u) * uint(BLADES_PER_GROUP) + vertex / verts);
  inPos = inNormal = vec3(0.0); inBlade = vec4(0.0); inPetal = 0u;
  gl_Position = vec4(2.0, 2.0, 2.0, 1.0); // out of sight
  if (!grown.alive) return;
  BladePoint p = bladePoint(grown, vertex % verts, ROWS);
  gl_Position = ubo.vp * vec4(p.position, 1.0);
  inPos = p.position; inNormal = p.normal; inBlade = p.look; inPetal = p.petal;
}`

export class Grass {
  constructor(field, look, share) {
    Object.assign(this, { field, share })
    this.nx = Math.floor((field.nx - 1) * field.cell / PATCH)
    this.nz = Math.floor((field.nz - 1) * field.cell / PATCH)
    this.height = look.height
    const way = Math.hypot(...look.wind)
    this.view = { vp: new THREE.Matrix4(), cameraPos: new THREE.Vector4() }
    this.pc = {
      origin: new THREE.Vector2(field.west, field.north), cell: field.cell, patchSize: PATCH,
      size: new THREE.Vector2(field.nx, field.nz), patches: new THREE.Vector2(this.nx, this.nz),
      bladeHeight: look.height, bladeWidth: look.width, time: 0,
      wind: new THREE.Vector4(look.wind[0] / way, look.wind[1] / way, 0, 0), visitor: new THREE.Vector4(0, 0, 0, look.reach),
    }
    this.group = new THREE.Group()
    const uniforms = { ...shared, ubo: { value: this.view }, pc: { value: this.pc }, field: { value: field.texture() } }
    this.levels = [3, 2, 1].map((rows, lod) => {
      const verts = rows * 2 + 1, index = [], g = new THREE.InstancedBufferGeometry()
      for (let b = 0; b < GROUP; ++b)
        for (let i = 0; i < verts - 2; ++i) index.push(b * verts + i, b * verts + i + 1, b * verts + i + 2)
      g.setIndex(index)
      const list = new THREE.InstancedBufferAttribute(new Uint32Array(8192), 1)
      list.setUsage(THREE.DynamicDrawUsage)
      g.setAttribute('group', list)
      const mesh = new THREE.Mesh(g, new THREE.RawShaderMaterial({ glslVersion: THREE.GLSL3, side: THREE.DoubleSide, uniforms,
        vertexShader: `#define ROWS ${rows}u\n#define GRASS_SHARE ${share.toFixed(3)}\n${PRECISION}${VIEW}${VERT}`,
        fragmentShader: HEAD + PRECISION + FRAG }))
      mesh.frustumCulled = false
      mesh.matrixAutoUpdate = false
      mesh.renderOrder = 1 + lod
      this.group.add(mesh)
      return { g, list, count: 0 }
    })
    this.plant()
  }
  /* Patches that carry any grass, in tiles that are left out together. */
  plant() {
    const { field: f, nx, nz } = this, step = PATCH / f.cell, tiles = new Map()
    const at = (x, z) => (Math.min(f.nz - 1, Math.round(z * step)) * f.nx + Math.min(f.nx - 1, Math.round(x * step))) * 2
    for (let z = 0; z < nz; ++z)
      for (let x = 0; x < nx; ++x) {
        const a = at(x, z), b = at(x + 1, z + 1)
        const wx = f.west + (x + 0.5) * PATCH, wz = f.north + (z + 0.5) * PATCH
        if (Math.max(f.samples[a + 1], f.samples[b + 1], f.cover(wx, wz)) <= 0.01) continue
        const key = Math.floor(z / TILE) * 4096 + Math.floor(x / TILE)
        if (!tiles.has(key)) tiles.set(key, { patches: [], ball: new THREE.Sphere(), box: new THREE.Box3() })
        const t = tiles.get(key), y = f.height(wx, wz) + this.height / 2
        t.patches.push([wx, y, wz, 0.71 * PATCH + Math.abs(f.samples[a] - f.samples[b]) + this.height, z * nx + x])
        t.box.expandByPoint(new THREE.Vector3(wx, y, wz))
      }
    this.tiles = [...tiles.values()]
    for (const t of this.tiles) {
      t.box.getBoundingSphere(t.ball)
      t.ball.radius += 1.2
      t.patches = Float64Array.from(t.patches.flat())
    }
  }
  /* What grass.task does for every patch. */
  update(camera, clock, wind, feet, visible) {
    this.group.visible = visible
    if (!visible) return
    const eye = camera.position, ball = this.ball ??= new THREE.Sphere(), frustum = this.frustum ??= new THREE.Frustum()
    this.view.vp.multiplyMatrices(camera.projectionMatrix, camera.matrixWorldInverse)
    this.view.cameraPos.copy(eye)
    frustum.setFromProjectionMatrix(this.view.vp)
    this.pc.time = clock
    this.pc.wind.z = wind
    this.pc.visitor.set(feet.x, feet.y, feet.z, this.pc.visitor.w)
    for (const l of this.levels) l.count = 0
    for (const t of this.tiles) t.away = t.ball.center.distanceToSquared(eye)
    this.tiles.sort((a, b) => a.away - b.away) // near blades hide far ones
    for (const { ball: whole, patches: p } of this.tiles) {
      if (!frustum.intersectsSphere(whole)) continue
      for (let i = 0; i < p.length; i += 5) {
        ball.center.set(p[i], p[i + 1], p[i + 2])
        ball.radius = p[i + 3]
        if (!frustum.intersectsSphere(ball)) continue
        const away = ball.center.distanceTo(eye), s = Math.min(Math.max((away - 5) / 33, 0), 1)
        const groups = Math.ceil(4 * (1 - 0.91 * s * s * (3 - 2 * s)) * this.share), lod = away < 7 ? 0 : away < 20 ? 1 : 2, l = this.levels[lod]
        for (let g = 0; g < groups && l.count < 8192; ++g) l.list.array[l.count++] = (p[i + 4] | (g << 26) | (lod << 28)) >>> 0
      }
    }
    for (const { g, list, count } of this.levels) {
      g.instanceCount = count
      list.clearUpdateRanges()
      if (count) { list.addUpdateRange(0, count); list.needsUpdate = true }
    }
  }
}
