/// light — the engine's lighting block and surface shading, inside three's materials
import * as THREE from 'three'
import SCENE_COLOR from 'engine:scene_color.glsl'
import LIGHTING from 'engine:lighting.glsl'
import SHADOWS from 'engine:shadow_sampling.glsl'
import SKY from 'engine:sky_volume.glsl'
import SHADING from 'engine:pbr_shading.glsl'

/// The lighting block

/* Byte for byte the engine's LightingUBO with one shadow map instead of four.
 * Every program's block reads binding 0, so one upload a frame serves all. */
const AT = { sunWay: 0, sun: 4, lamps: 8, counts: 72, eye: 76, shadow: 80, texel: 140, range: 144, softness: 148, low: 152, size: 156, shade: 160 }
export const LAMPS = 8
export class Lighting {
  constructor(renderer) {
    this.gl = renderer.getContext()
    this.floats = new Float32Array(164)
    this.ints = new Int32Array(this.floats.buffer)
    this.buffer = this.gl.createBuffer()
    this.gl.bindBufferBase(this.gl.UNIFORM_BUFFER, 0, this.buffer)
    this.gl.bufferData(this.gl.UNIFORM_BUFFER, this.floats.byteLength, this.gl.DYNAMIC_DRAW)
    this.ints[AT.counts + 2] = this.ints[AT.counts + 3] = 1 // light from the sky, shadows
  }
  set(name, ...values) { this.floats.set(values, AT[name]) }
  set ambient(k) { this.floats[AT.counts + 1] = k }
  lamp(i, at, radius, color, power) { this.floats.set([at.x, at.y, at.z, radius, color.r, color.g, color.b, power], AT.lamps + i * 8) }
  set lampCount(n) { this.ints[AT.counts] = n }
  upload() {
    this.gl.bindBuffer(this.gl.UNIFORM_BUFFER, this.buffer)
    this.gl.bufferSubData(this.gl.UNIFORM_BUFFER, 0, this.floats)
  }
}

export const shared = {
  irradianceMap: { value: null }, prefilterMap: { value: null }, brdfLUT: { value: null },
  shadowMap: { value: null }, shadowDepthMap: { value: null },
  skyVisibility: { value: null }, skyBounce: { value: null }, screenSize: { value: new THREE.Vector2(1, 1) },
}

/* What each program needs from the engine; the machine decides the tap counts. */
export let HEAD = ''
export const PRECISION = 'precision highp float; precision highp int; precision highp sampler2D; precision highp sampler3D; precision highp sampler2DShadow;\n'
export function setTaps({ blockers, filter }) {
  HEAD = `#define SHADOW_CASCADES 1\n#define SHADOW_GRID 1\n#define SHADOW_BLOCKER_TAPS ${blockers}\n#define SHADOW_FILTER_TAPS ${filter}\n`
  THREE.ShaderLib.physical.fragmentShader = SURFACE.replace('ENGINE', () => HEAD + SCENE_COLOR + LIGHTING + SHADOWS + SKY +
    '#ifndef USE_TRANSMISSION\n#define SURFACE_OPAQUE\n#else\n#define opaqueScreenMap transmissionSamplerMap\n#define SCREEN_SIZE screenSize\nuniform vec2 screenSize;\n#endif\n' + SHADING)
}

/// Materials

/* three reads the textures, the engine does everything with light. */
const SURFACE = /* glsl */`
#define STANDARD
uniform vec3 diffuse, emissive;
uniform float roughness, metalness, opacity;
varying vec3 vViewPosition;
#ifdef USE_TRANSMISSION
uniform mat4 modelMatrix, projectionMatrix;
uniform float transmission, thickness, attenuationDistance, ior;
uniform vec3 attenuationColor;
uniform sampler2D transmissionSamplerMap;
#ifdef USE_TRANSMISSIONMAP
uniform sampler2D transmissionMap;
#endif
#ifdef USE_THICKNESSMAP
uniform sampler2D thicknessMap;
#endif
#ifdef USE_DISPERSION
uniform float dispersion;
#endif
#endif
#include <common>
#include <color_pars_fragment>
#include <uv_pars_fragment>
#include <map_pars_fragment>
#include <alphamap_pars_fragment>
#include <alphatest_pars_fragment>
#include <emissivemap_pars_fragment>
#include <normal_pars_fragment>
#include <normalmap_pars_fragment>
#include <roughnessmap_pars_fragment>
#include <metalnessmap_pars_fragment>
#ifdef USE_AOMAP
uniform sampler2D aoMap;
uniform float aoMapIntensity;
#endif
#undef PI
struct View { mat4 view, proj; vec4 cameraPos; };
View ubo;
ENGINE
vec3 toWorld(vec3 v) { return normalize((vec4(v, 0.0) * viewMatrix).xyz); }
void main() {
  vec4 diffuseColor = vec4( diffuse, opacity );
  vec3 totalEmissiveRadiance = emissive;
  #include <map_fragment>
  #include <color_fragment>
  #include <alphamap_fragment>
  #include <alphatest_fragment>
  #include <roughnessmap_fragment>
  #include <metalnessmap_fragment>
  #include <normal_fragment_begin>
  #include <normal_fragment_maps>
  #include <emissivemap_fragment>
  Surface s;
  s.position = ((vec4(-vViewPosition, 1.0) - viewMatrix[3]) * viewMatrix).xyz;
  s.Ng = toWorld(nonPerturbedNormal);
  s.N = toWorld(normal);
  float len = 1.0;
#ifdef USE_NORMALMAP_TANGENTSPACE
  len = length(texture2D(normalMap, vNormalMapUv).xyz * 2.0 - 1.0);
#endif
  s.albedo = diffuseColor.rgb;
  s.metallic = clamp(metalnessFactor, 0.0, 1.0);
  s.roughness = settledRoughness(clamp(roughnessFactor, 0.04, 1.0), s.N, len);
  s.ao = 1.0;
#ifdef USE_AOMAP
  s.ao = mix(1.0, texture2D(aoMap, vAoMapUv).r, aoMapIntensity);
#endif
  s.emissive = totalEmissiveRadiance;
  s.reflects = true;
  s.transmission = 0.0;
  s.coat = s.combed = s.glow = 0.0;
  s.T = vec3(1.0, 0.0, 0.0);
  ubo.cameraPos = vec4(cameraPosition, 1.0);
#ifdef USE_TRANSMISSION
  ubo.view = viewMatrix;
  ubo.proj = projectionMatrix;
  s.transmission = transmission;
  s.pathLength = thickness * (length(modelMatrix[0].xyz) + length(modelMatrix[1].xyz) + length(modelMatrix[2].xyz)) / 3.0;
#ifdef USE_TRANSMISSIONMAP
  s.transmission *= texture2D(transmissionMap, vTransmissionMapUv).r;
#endif
#ifdef USE_THICKNESSMAP
  s.pathLength *= texture2D(thicknessMap, vThicknessMapUv).g;
#endif
  s.ior = ior;
  s.dispersion = 0.0;
#ifdef USE_DISPERSION
  s.dispersion = dispersion;
#endif
  s.attenuationColor = attenuationColor;
  s.attenuationDistance = attenuationDistance;
#endif
#ifdef OPAQUE
  diffuseColor.a = 1.0;
#endif
  gl_FragColor = vec4(encodeScene(shadeSurface(s)), s.transmission > 0.0 ? 1.0 : diffuseColor.a);
}`
/* three's own shadow coordinates are not needed: the lighting block has them. */
for (const k of ['shadowmap_pars_vertex', 'shadowmap_vertex']) THREE.ShaderLib.physical.vertexShader = THREE.ShaderLib.physical.vertexShader.replace(`#include <${k}>`, '')
/* Whatever else draws into the scene stores its light the same way. */
THREE.ShaderLib.basic.fragmentShader = THREE.ShaderLib.basic.fragmentShader
  .replace('void main() {', () => `${SCENE_COLOR}\nvoid main() {`)
  .replace('#include <colorspace_fragment>', 'gl_FragColor.rgb = encodeScene(gl_FragColor.rgb);')
THREE.MeshStandardMaterial.prototype.onBeforeCompile = shader => Object.assign(shader.uniforms, shared)

/// Baked light

export async function unpack(url, channels) {
  const packed = await fetch(url).then(r => r.arrayBuffer())
  const stream = new Response(packed).body.pipeThrough(new DecompressionStream('gzip'))
  const delta = new Uint8Array(await new Response(stream).arrayBuffer())
  if (channels === 1) return delta
  const out = new Uint8Array(delta.length), n = delta.length / channels
  for (let c = 0, o = 0; c < channels; ++c)
    for (let i = 0, last = 0; i < n; ++i) out[i * channels + c] = last = (last + delta[o++]) & 255
  return out
}

/* `decode` turns the byte of a channel, and the share of open air, into light. */
export async function volume(url, size, decode) {
  const bytes = await unpack(url, 4), half = new Uint16Array(bytes.length)
  const table = new Map(), of = (value, open, c) => {
    const key = (c << 16) | (open << 8) | value
    let h = table.get(key)
    if (h === undefined) table.set(key, h = THREE.DataUtils.toHalfFloat(decode(value, open / 255, c)))
    return h
  }
  for (let i = 0; i < bytes.length; i += 4)
    for (let c = 0; c < 4; ++c) half[i + c] = of(bytes[i + c], bytes[i + 3], c)
  const t = new THREE.Data3DTexture(half, ...size)
  t.format = THREE.RGBAFormat
  t.type = THREE.HalfFloatType
  t.minFilter = t.magFilter = THREE.LinearFilter
  t.needsUpdate = true
  return t
}
export const seenLight = reach => (v, _, c) => (c ? ((v - 127) / 127) * reach : v / 255)
export const bouncedLight = brightest => (v, open, c) => (c === 3 ? open : open > 0 ? (v / 255 / open) ** 2 * brightest * open : 0)

export async function reflections(url) {
  const data = (await unpack(url, 1)).buffer, cube = (edge, at) => {
    const faces = Array.from({ length: 6 }, (_, f) => {
      const t = new THREE.DataTexture(new Uint32Array(data, at + f * edge * edge * 4, edge * edge), edge, edge, THREE.RGBFormat, THREE.UnsignedInt5999Type)
      t.needsUpdate = true
      return t
    })
    return { image: faces, end: at + edge * edge * 24 }
  }
  const texture = levels => {
    const t = new THREE.CubeTexture(levels[0].image, undefined, undefined, undefined, THREE.LinearFilter,
      levels.length > 1 ? THREE.LinearMipmapLinearFilter : THREE.LinearFilter, THREE.RGBFormat, THREE.UnsignedInt5999Type)
    t.generateMipmaps = false
    t.mipmaps = levels.slice(1)
    t.flipY = false
    t.needsUpdate = true
    return t
  }
  const dull = cube(32, 0), glossy = []
  for (let edge = 128, at = dull.end; edge >= 8; edge >>= 1) at = (glossy[glossy.length] = cube(edge, at)).end
  const table = new THREE.DataTexture(new Uint16Array(data, glossy.at(-1).end), 64, 64, THREE.RGFormat, THREE.HalfFloatType)
  table.minFilter = table.magFilter = THREE.LinearFilter
  table.needsUpdate = true
  shared.irradianceMap.value = texture([dull])
  shared.prefilterMap.value = texture(glossy)
  shared.brdfLUT.value = table
}

/// Shadows

/* The engine looks for whatever stands in the light in plain depths, and then
 * compares against the same map. WebGL reads a texture one way only, so the first
 * search gets a copy at half the size, made whenever shadows are drawn. */
export function keepDepths(renderer, sun) {
  const map = renderer.shadowMap, draw = map.render
  let copy = null
  map.render = (...rest) => {
    const due = map.needsUpdate
    draw.apply(map, rest)
    const from = sun.shadow.map
    if (!due || !from) return
    const edge = sun.shadow.mapSize.x >> 1, gl = renderer.getContext()
    if (!copy) {
      copy = new THREE.WebGLRenderTarget(edge, edge, { minFilter: THREE.NearestFilter, magFilter: THREE.NearestFilter })
      copy.depthTexture = new THREE.DepthTexture(edge, edge, THREE.UnsignedIntType)
      renderer.initRenderTarget(copy)
    }
    const buffer = t => renderer.properties.get(t).__webglFramebuffer
    renderer.state.bindFramebuffer(gl.READ_FRAMEBUFFER, buffer(from))
    renderer.state.bindFramebuffer(gl.DRAW_FRAMEBUFFER, buffer(copy))
    gl.blitFramebuffer(0, 0, edge * 2, edge * 2, 0, 0, edge, edge, gl.DEPTH_BUFFER_BIT, gl.NEAREST)
    renderer.setRenderTarget(renderer.getRenderTarget())
    shared.shadowMap.value = from.depthTexture
    shared.shadowDepthMap.value = copy.depthTexture
  }
}

/// Lamps

export const LAMP_COLOR = new THREE.Color(1, 0.66, 0.34)
/* Any number may be offered each frame; the nearest get one of a few slots, and
 * fade out before they lose it, so nothing pops. */
export class Lamps {
  constructor(lighting, slots) {
    Object.assign(this, { lighting, slots, offers: [] })
  }
  offer(position, radius, color, power) {
    if (power > 0.01) this.offers.push({ position, radius, color, power, away: 0 })
  }
  settle(eye) {
    const list = this.offers
    for (const o of list) o.away = Math.max(0, o.position.distanceTo(eye) - o.radius)
    list.sort((a, b) => a.away - b.away)
    const edge = list[this.slots]?.away ?? Infinity, n = Math.min(list.length, this.slots)
    for (let i = 0; i < n; ++i) {
      const o = list[i]
      this.lighting.lamp(i, o.position, o.radius, o.color, o.power * (edge === Infinity ? 1 : Math.min(1, (edge - o.away) / 1.5)))
    }
    this.lighting.lampCount = n
    this.offers = []
  }
}
