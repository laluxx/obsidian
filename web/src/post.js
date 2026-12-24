/// post — depth of field, bloom, eye adaptation, haze and the AgX film curve
import * as THREE from 'three'

const VERT = /* glsl */`
out vec2 uv0;
void main() {
  uv0 = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
  gl_Position = vec4(uv0 * 2.0 - 1.0, 0.0, 1.0);
}`
const HEAD = /* glsl */`
precision highp float; precision highp sampler2D;
in vec2 uv0; out vec4 color;
float luma(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
`
const pass = (fragment, uniforms) => new THREE.RawShaderMaterial({
  glslVersion: THREE.GLSL3, vertexShader: VERT, fragmentShader: HEAD + fragment, uniforms,
  depthTest: false, depthWrite: false, blending: THREE.NoBlending,
})
const DEPTH = /* glsl */`
uniform sampler2D depth; uniform vec2 planes;
float metres(vec2 uv) { // to the surface, along the view
  float z = textureLod(depth, uv, 0.0).r * 2.0 - 1.0;
  return 2.0 * planes.x * planes.y / (planes.y + planes.x - z * (planes.y - planes.x));
}`

const LENS = DEPTH + /* glsl */`
uniform sampler2D source; uniform vec2 texel; uniform vec2 lens; // 1/focus, radius in pixels per dioptre
float blur(float z) { return clamp(abs(1.0 / z - lens.x) * lens.y, 0.0, 14.0); }
void main() {
  float z = metres(uv0), here = blur(z);
  vec3 sum = textureLod(source, uv0, 0.0).rgb; float total = 1.0;
  float reach = 0.7, turn = fract(52.9829189 * fract(dot(gl_FragCoord.xy, vec2(0.06711056, 0.00583715)))) * 6.2832;
  // Golden angle spiral; what lies nearer than the lens focuses may spill over sharp things.
  for (int i = 0; i < TAPS; ++i) {
    float r = 14.0 * sqrt((float(i) + 0.5) / float(TAPS)); float a = float(i) * 2.39996 + turn;
    vec2 at = uv0 + vec2(cos(a), sin(a)) * r * texel;
    float zi = metres(at), size = blur(zi);
    if (zi > z) size = min(size, here * 2.0);
    float w = smoothstep(r - 0.75, r + 0.75, size);
    sum += min(textureLod(source, at, 0.0).rgb, vec3(24.0)) * w; total += w;
  }
  color = vec4(sum / total, 1.0);
}`
const DOWN = /* glsl */`
uniform sampler2D source; uniform vec2 texel; uniform float first;
vec3 tap(float x, float y) { return textureLod(source, uv0 + vec2(x, y) * texel, 0.0).rgb; }
vec4 box(vec3 a, vec3 b, vec3 c, vec3 d) { // a lone sparkle must not flicker
  vec3 m = (a + b + c + d) * 0.25; float w = first > 0.0 ? 1.0 / (1.0 + luma(m)) : 1.0; return vec4(m, 1.0) * w;
}
void main() {
  vec3 a = tap(-2.,-2.), b = tap(0.,-2.), c = tap(2.,-2.), d = tap(-2.,0.), e = tap(0.,0.), f = tap(2.,0.),
       g = tap(-2.,2.), h = tap(0.,2.), i = tap(2.,2.), j = tap(-1.,-1.), k = tap(1.,-1.), l = tap(-1.,1.), m = tap(1.,1.);
  vec4 s = box(j,k,l,m) * 0.5 + (box(a,b,d,e) + box(b,c,e,f) + box(d,e,g,h) + box(e,f,h,i)) * 0.125;
  color = vec4(min(s.rgb / s.a, vec3(200.0)), 1.0);
}`
const UP = /* glsl */`
uniform sampler2D source, below; uniform vec2 texel;
void main() {
  vec3 s = vec3(0.0);
  for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x)
    s += textureLod(below, uv0 + vec2(x, y) * texel, 0.0).rgb * float((2 - abs(x)) * (2 - abs(y))) / 16.0;
  color = vec4(mix(textureLod(source, uv0, 0.0).rgb, s, 0.68), 1.0);
}`
const METER = /* glsl */`
uniform sampler2D source, last; uniform float dt;
void main() {
  float sum = 0.0;
  for (int y = 0; y < 6; ++y) for (int x = 0; x < 8; ++x)
    sum += log2(max(luma(textureLod(source, (vec2(x, y) + 0.5) / vec2(8.0, 6.0), 0.0).rgb), 1e-4));
  float now = sum / 48.0, was = texelFetch(last, ivec2(0), 0).r;
  color = vec4(dt < 0.0 ? now : was + (now - was) * (1.0 - exp(-(now > was ? 2.6 : 1.2) * dt)));
}`
const FILM = DEPTH + /* glsl */`
uniform sampler2D source, bloom, meter; uniform vec4 haze; uniform vec3 look; uniform float seed, film;
vec3 agx(vec3 c) {
  const mat3 inset = mat3(0.842479062253094, 0.0423282422610123, 0.0423756549057051, 0.0784335999999992, 0.878468636469772,
    0.0784336, 0.0792237451477643, 0.0791661274605434, 0.879142973793104);
  const mat3 outset = mat3(1.19687900512017, -0.0528968517574562, -0.0529716355144438, -0.0980208811401368, 1.15190312990417,
    -0.0980434501171241, -0.0990297440797205, -0.0989611768448433, 1.15107367264116);
  vec3 x = clamp((log2(max(inset * c, 1e-10)) + 12.47393) / (12.47393 + 4.026069), 0.0, 1.0);
  vec3 x2 = x * x, x4 = x2 * x2;
  x = 15.5 * x4 * x2 - 40.14 * x4 * x + 31.96 * x4 - 6.868 * x2 * x + 0.4298 * x2 + 0.1191 * x - 0.00232;
  x = pow(max(x, 0.0), vec3(1.32));
  x = mix(vec3(luma(x)), x, 1.18);
  return pow(max(outset * x, 0.0), vec3(2.2));
}
void main() {
  vec3 light = textureLod(source, uv0, 0.0).rgb;
  float z = metres(uv0);
  if (z < 380.0) light = mix(haze.rgb, light, exp(-max(z - 6.0, 0.0) * haze.w));
  light = mix(light, textureLod(bloom, uv0, 0.0).rgb, look.y);
  vec2 from = (uv0 - 0.5) * 2.0; float edge = dot(from, from) * 0.5;
  float stops = clamp((-1.2 - texelFetch(meter, ivec2(0), 0).r) * 0.55, -1.6, 1.5);
  light *= look.x * exp2(stops) * 0.6 * (1.0 - 0.28 * edge * edge);
  vec3 c = clamp(film > 0.5 ? agx(light) : light, 0.0, 1.0);
  c = mix(c * 12.92, 1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, c));
  float n = fract(52.9829189 * fract(dot(gl_FragCoord.xy + seed * 5.588238, vec2(0.06711056, 0.00583715)))) - 0.5;
  color = vec4(c + n * 0.012 * look.z, 1.0);
}`

const LEVELS = 6
export class Post {
  constructor(renderer, { samples, taps }) {
    this.renderer = renderer
    this.settings = { bloom: true, lens: taps > 0, film: true, exposure: 2, focus: 1 / 6, aperture: 0.018 }
    const half = { type: THREE.HalfFloatType, depthBuffer: false }
    this.scene = new THREE.WebGLRenderTarget(4, 4, { type: THREE.HalfFloatType, samples })
    this.scene.depthTexture = new THREE.DepthTexture(4, 4, THREE.UnsignedIntType)
    this.sharp = new THREE.WebGLRenderTarget(4, 4, half)
    this.down = Array.from({ length: LEVELS }, () => new THREE.WebGLRenderTarget(4, 4, half))
    this.up = Array.from({ length: LEVELS - 1 }, () => new THREE.WebGLRenderTarget(4, 4, half))
    const one = { type: THREE.HalfFloatType, depthBuffer: false, minFilter: THREE.NearestFilter, magFilter: THREE.NearestFilter }
    this.meters = [0, 1].map(() => new THREE.WebGLRenderTarget(1, 1, one))
    this.fresh = true
    const v2 = () => ({ value: new THREE.Vector2() }), t = () => ({ value: null })
    this.lens = pass(LENS.replaceAll('TAPS', String(Math.max(taps, 1))),
      { source: t(), depth: t(), planes: v2(), texel: v2(), lens: v2() })
    this.shrink = pass(DOWN, { source: t(), texel: v2(), first: { value: 0 } })
    this.grow = pass(UP, { source: t(), below: t(), texel: v2() })
    this.gauge = pass(METER, { source: t(), last: t(), dt: { value: 0 } })
    this.film = pass(FILM, {
      source: t(), bloom: t(), meter: t(), depth: t(), planes: v2(), seed: { value: 0 }, film: { value: 1 },
      haze: { value: new THREE.Vector4() }, look: { value: new THREE.Vector3() },
    })
    const triangle = new THREE.BufferGeometry()
    triangle.setAttribute('position', new THREE.BufferAttribute(new Float32Array(9), 3))
    this.quad = new THREE.Mesh(triangle, this.film)
    this.quad.frustumCulled = false
    this.stage = new THREE.Scene().add(this.quad)
    this.eye = new THREE.Camera()
  }
  resize(w, h) {
    this.scene.setSize(w, h)
    this.sharp.setSize(w, h)
    this.down.forEach((t, i) => t.setSize(Math.max(1, w >> (i + 1)), Math.max(1, h >> (i + 1))))
    this.up.forEach((t, i) => t.setSize(Math.max(1, w >> (i + 1)), Math.max(1, h >> (i + 1))))
  }
  draw(material, target) {
    this.quad.material = material
    this.renderer.setRenderTarget(target)
    this.renderer.render(this.stage, this.eye)
  }
  render(scene, camera, dt, seed) {
    const { renderer: r, settings: s } = this, { width: w, height: h } = this.scene
    r.setRenderTarget(this.scene)
    r.render(scene, camera)
    const shadows = r.shadowMap.needsUpdate
    let picture = this.scene.texture
    if (s.lens) {
      const u = this.lens.uniforms
      u.source.value = picture
      u.depth.value = this.scene.depthTexture
      u.planes.value.set(camera.near, camera.far)
      u.texel.value.set(1 / w, 1 / h)
      u.lens.value.set(s.focus, (s.aperture * 0.5 * h) / (2 * Math.tan((camera.fov * Math.PI) / 360)))
      this.draw(this.lens, this.sharp)
      picture = this.sharp.texture
    }
    for (let i = 0, from = picture, fw = w, fh = h; i < LEVELS; ++i) {
      const u = this.shrink.uniforms, to = this.down[i]
      u.source.value = from
      u.texel.value.set(1 / fw, 1 / fh)
      u.first.value = i ? 0 : 1
      this.draw(this.shrink, to)
      ;[from, fw, fh] = [to.texture, to.width, to.height]
    }
    if (s.bloom)
      for (let i = LEVELS - 2; i >= 0; --i) {
        const u = this.grow.uniforms, below = i === LEVELS - 2 ? this.down[LEVELS - 1] : this.up[i + 1]
        u.source.value = this.down[i].texture
        u.below.value = below.texture
        u.texel.value.set(1 / below.width, 1 / below.height)
        this.draw(this.grow, this.up[i])
      }
    const g = this.gauge.uniforms
    g.source.value = this.down[LEVELS - 1].texture
    g.last.value = this.meters[1].texture
    g.dt.value = this.fresh ? -1 : dt
    this.fresh = false
    this.draw(this.gauge, this.meters[0])
    this.meters.reverse()
    const f = this.film.uniforms
    f.source.value = picture
    f.bloom.value = this.up[0].texture
    f.meter.value = this.meters[1].texture
    f.depth.value = this.scene.depthTexture
    f.planes.value.set(camera.near, camera.far)
    f.look.value.set(s.exposure, s.bloom ? 0.055 : 0, s.film ? 1 : 0.4)
    f.film.value = s.film ? 1 : 0
    f.haze.value.copy(s.haze)
    f.seed.value = seed
    this.draw(this.film, null)
    return shadows
  }
}
