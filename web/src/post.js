/// post — runs the engine's passes after the scene: air, lens, bloom, film
import * as THREE from 'three'
import VERT from 'engine:post.vert'
import AIR from 'engine:post_air.frag'
import COMPOSITE from 'engine:post_composite.frag'
import DOF from 'engine:post_dof.frag'
import BLOOM from 'engine:post_bloom.frag'
import TONEMAP from 'engine:post_tonemap.frag'
import LENS_WASM from '../build/lens.wasm'
import { HEAD, PRECISION, shared } from './light.js'

const textures = { sourceMap: { value: null }, depthMap: { value: null }, airMap: { value: null }, bloomMap: { value: null }, selectionMap: { value: null } }
const pass = (fragmentShader, pc, defines = '') => new THREE.RawShaderMaterial({
  glslVersion: THREE.GLSL3, vertexShader: PRECISION + VERT, fragmentShader: defines + PRECISION + fragmentShader,
  uniforms: { ...shared, ...textures, pc: { value: pc } }, depthTest: false, depthWrite: false, blending: THREE.NoBlending,
})
const v2 = () => new THREE.Vector2(), v4 = () => new THREE.Vector4()

/* Numbers for the processor: how far things are at the points the lens looks at,
 * then the smallest bloom level. Each float leaves as its own four bytes. */
const GAUGE = /* glsl */`
uniform sampler2D depthMap, sourceMap; uniform vec2 depth, points[POINTS]; uniform float aspect;
out vec4 bytes;
void main() {
  int i = int(gl_FragCoord.x); float value;
  if (i < POINTS) {
    float d = textureLod(depthMap, 0.5 + points[i] * vec2(aspect, 1.0), 0.0).r;
    value = d >= 1.0 ? 1e9 : depth.y / (d + depth.x);
  } else {
    int t = i - POINTS, w = textureSize(sourceMap, 0).x;
    value = texelFetch(sourceMap, ivec2((t / 3) % w, t / 3 / w), 0)[t % 3];
  }
  uint u = floatBitsToUint(value);
  bytes = vec4(uvec4(u, u >> 8, u >> 16, u >> 24) & 255u) / 255.0;
}`

/// Pyramid sizes, as in post.c
const LEVELS = 7

export class Post {
  constructor(renderer, { samples, taps, steps, air }, look) {
    this.renderer = renderer
    this.quality = { taps, air }
    this.settings = { lens: taps > 0, shafts: air, occlusion: air, bloom: true, film: true, manual: 0, aperture: look.aperture, sunlight: new THREE.Color() }
    this.look = look
    this.seed = 0
    const half = { type: THREE.HalfFloatType, depthBuffer: false }, point = { minFilter: THREE.NearestFilter, magFilter: THREE.NearestFilter }
    const target = (o = half) => new THREE.WebGLRenderTarget(4, 4, o)
    this.scene = target({ type: THREE.HalfFloatType, samples })
    this.scene.depthTexture = new THREE.DepthTexture(4, 4, THREE.UnsignedIntType)
    this.composed = target()
    this.sharp = target()
    this.air = target({ ...half, ...point })
    this.bloom = Array.from({ length: LEVELS }, () => target())
    this.numbers = target({ ...point, depthBuffer: false })

    const engine = new WebAssembly.Instance(new WebAssembly.Module(LENS_WASM), {
      math: { sin: Math.sin, cos: Math.cos, exp: Math.exp, exp2: x => 2 ** x, log2: Math.log2 } }).exports
    this.motor = engine
    this.points = engine.count()
    const points = new Float32Array(engine.memory.buffer, engine.points(), this.points * 2)
    this.measured = new Float32Array(engine.memory.buffer, engine.measured())
    this.lens = new Float32Array(engine.memory.buffer, engine.lens(), 2) // dioptres, opening
    this.focus = 1 / 6
    this.restless = 0

    this.passes = {
      air: pass(AIR, { right: v4(), up: v4(), forward: v4(), eye: v4(), depth: v2(), aoRadius: 0.55, density: 0 }, `${HEAD}#define SHAFT_STEPS ${steps}\n`),
      composite: pass(COMPOSITE, { sun: v4(), haze: v4(), depth: v2() }),
      dof: pass(DOF, { depthA: 0, depthB: 0, focus: 1, cocScale: 0, maxRadius: 0 }, `#define LENS_TAPS ${Math.max(taps, 1)}\n`),
      down: pass(BLOOM, { up: 0, first: 0, spread: 1 }),
      up: pass(BLOOM, { up: 1, first: 0, spread: 0.62 }),
      film: pass(TONEMAP.replace('outColor = vec4(color, 1.0);', // the engine's screen does this by itself
        'outColor = vec4(mix(color * 12.92, 1.055 * pow(color, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, color)), 1.0);'),
      { exposure: 1, bloom: 0, vignette: look.vignette, grain: look.grain, curve: 1, seed: 0, saturation: look.saturation, outline: 0 }),
      gauge: new THREE.RawShaderMaterial({ glslVersion: THREE.GLSL3, vertexShader: PRECISION + VERT, fragmentShader: `#define POINTS ${this.points}\n${PRECISION}${GAUGE}`,
        uniforms: { ...textures, depth: { value: v2() }, aspect: { value: 1 }, points: { value: points } }, depthTest: false, depthWrite: false, blending: THREE.NoBlending }),
    }
    Object.assign(this.passes.up, { transparent: true, blending: THREE.CustomBlending, blendSrc: THREE.SrcAlphaFactor, blendDst: THREE.OneMinusSrcAlphaFactor })
    const triangle = new THREE.BufferGeometry()
    triangle.setAttribute('position', new THREE.BufferAttribute(new Float32Array(9), 3))
    this.quad = new THREE.Mesh(triangle, this.passes.film)
    this.quad.frustumCulled = false
    this.stage = new THREE.Scene().add(this.quad)
    this.stage.matrixWorldAutoUpdate = false
    this.eye = new THREE.Camera()
  }
  resize(w, h) {
    for (const t of [this.scene, this.composed, this.sharp]) t.setSize(w, h)
    const hw = Math.max(1, w >> 1), hh = Math.max(1, h >> 1)
    this.air.setSize(hw, hh)
    this.levels = 1
    while (this.levels < LEVELS && hw >> this.levels > 1 && hh >> this.levels > 1) ++this.levels
    this.bloom.forEach((t, i) => t.setSize(Math.max(1, hw >> i), Math.max(1, hh >> i)))
    const last = this.bloom[this.levels - 1]
    this.texels = last.width * last.height
    this.numbers.setSize(this.points + this.texels * 3, 1)
    shared.screenSize.value.set(w, h)
  }
  draw(name, source, target) {
    textures.sourceMap.value = source?.texture ?? null
    this.quad.material = this.passes[name]
    this.renderer.setRenderTarget(target)
    this.renderer.render(this.stage, this.eye)
  }
  push(name) { return this.passes[name].uniforms.pc.value }

  /* The picture itself says how far things are and how bright; reading it back
   * may take a frame or two, which neither eye nor lens notices. */
  measure(camera) {
    if (this.reading) return
    const g = this.passes.gauge.uniforms, { width } = this.numbers, texels = this.texels
    g.depth.value.copy(this.depth)
    g.aspect.value = 1 / camera.aspect
    this.draw('gauge', this.bloom[this.levels - 1], this.numbers)
    const bytes = new Uint8Array(width * 4)
    this.reading = this.renderer.readRenderTargetPixelsAsync(this.numbers, 0, 0, width, 1, bytes).then(() => {
      this.measured.set(new Float32Array(bytes.buffer))
      this.motor.meter(texels)
    }).catch(() => {}).finally(() => { this.reading = null })
  }
  focusLens(camera, dt, busy) { // update_focus in museum.c
    const s = this.settings, p11 = camera.projectionMatrix.elements[5]
    this.restless += (busy - this.restless) * (1 - Math.exp(-(busy > this.restless ? 14 : 3) * dt))
    let opening = 1
    if (s.manual) {
      this.focus += (1 / s.manual - this.focus) * (1 - Math.exp(-16 * dt))
      this.lens[0] = this.focus
    } else {
      this.motor.focus(this.restless, 0.25 * s.aperture * p11, dt)
      this.focus = Math.max(this.lens[0], 1 / 200)
      opening = this.lens[1]
    }
    return { metres: 1 / this.focus, scale: 0.25 * s.aperture * opening * p11 }
  }

  render(scene, camera, dt, busy = 0) {
    const { renderer: r, settings: s, look } = this, { height } = this.scene, e = camera.projectionMatrix.elements
    const depth = this.depth ??= v2()
    depth.set((e[10] - 1) / 2, e[14] / 2)
    r.setRenderTarget(this.scene)
    r.render(scene, camera)
    let picture = this.scene
    textures.depthMap.value = this.scene.depthTexture

    if (this.quality.air) {
      const p = this.push('air'), m = camera.matrixWorld.elements
      p.right.set(m[0], m[1], m[2], 0).divideScalar(e[0])
      p.up.set(m[4], m[5], m[6], 0).divideScalar(e[5])
      p.forward.set(-m[8], -m[9], -m[10], 0)
      p.eye.set(m[12], m[13], m[14], s.shafts ? s.hour[1] : 0)
      p.depth.copy(depth)
      p.aoRadius = s.occlusion ? 0.55 : 0
      p.density = s.hour[2]
      this.draw('air', null, this.air)
      textures.airMap.value = this.air.texture
    }
    const c = this.push('composite')
    c.sun.set(...(this.quality.air ? s.sunlight.toArray() : [0, 0, 0]), s.occlusion ? look.occlusion : 0)
    c.haze.set(s.haze.x, s.haze.y, s.haze.z, s.hour[3])
    c.depth.copy(depth)
    this.draw('composite', picture, this.composed)
    picture = this.composed

    const { metres, scale } = this.focusLens(camera, dt, busy)
    if (s.lens) {
      Object.assign(this.push('dof'), { depthA: depth.x, depthB: depth.y, focus: metres, cocScale: scale * height, maxRadius: look.max_blur * height })
      this.draw('dof', picture, this.sharp)
      picture = this.sharp
    }
    for (let i = 0; i < this.levels; ++i) {
      this.push('down').first = i ? 0 : 1
      this.draw('down', i ? this.bloom[i - 1] : picture, this.bloom[i])
    }
    this.measure(camera)
    if (s.bloom) {
      r.autoClear = false // it blends with what is there
      for (let i = this.levels - 1; i-- > 0;) this.draw('up', this.bloom[i + 1], this.bloom[i])
      r.autoClear = true
    }
    const f = this.push('film')
    f.exposure = s.hour[0] * this.motor.settle(dt)
    f.bloom = s.bloom ? look.bloom : 0
    f.curve = s.film ? 1 : 0
    f.seed = this.seed++ & 63
    textures.bloomMap.value = this.bloom[0].texture
    this.draw('film', picture, null)
  }
}
