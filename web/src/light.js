/// light — the engine's baked sky volume, its lamps and its hours, inside three's materials
import * as THREE from 'three'

export const shared = {
  skySeen: { value: null }, skyBounce: { value: null },
  skyMin: { value: new THREE.Vector3() }, skySize: { value: new THREE.Vector4() },
  skyScale: { value: new THREE.Vector2(1, 1) }, // directional reach, brightest bounce
  skyLeft: { value: new THREE.Color(1, 1, 1) },
}
export const AMBIENT = 0.4 // the engine scales all received light by this

export const SKY_GLSL = /* glsl */`
uniform highp sampler3D skySeen, skyBounce;
uniform vec3 skyMin, skyLeft;
uniform vec4 skySize;
uniform vec2 skyScale;
struct SkyAmbient { float diffuse, specular; vec3 bounce; };
SkyAmbient skyAmbient(vec3 at, vec3 Ng, vec3 N, vec3 R) {
  SkyAmbient a = SkyAmbient(1.0, 1.0, vec3(0.0));
  vec3 uvw = (at + Ng * 0.6 * skySize.w - skyMin) / skySize.xyz;
  vec3 rim = min(uvw, 1.0 - uvw) * skySize.xyz;
  float w = clamp(min(rim.x, min(rim.y, rim.z)), 0.0, 1.0);
  if (w <= 0.0) return a;
  vec4 fill = texture(skyBounce, uvw), sh = texture(skySeen, uvw);
  float open = max(fill.a, 0.012); // a buried probe is all zeroes
  sh = vec4(sh.x, (sh.yzw * 255.0 - 127.0) / 127.0 * skyScale.x) / open;
  a.diffuse = mix(1.0, clamp(sh.x + dot(sh.yzw, N), 0.0, 1.0), w);
  a.specular = mix(1.0, clamp(sh.x + dot(sh.yzw, R) * 1.5, 0.0, 1.0), w);
  vec3 c = fill.rgb / open;
  a.bounce = c * c * skyScale.y * w;
  return a;
}`

const chunk = THREE.ShaderChunk
chunk.envmap_physical_pars_fragment += `\n#ifdef USE_ENVMAP\n${SKY_GLSL}\n#endif\n`
chunk.lights_fragment_maps += /* glsl */`
#if defined(USE_ENVMAP) && defined(RE_IndirectDiffuse) && defined(STANDARD)
{
  vec3 skyAt = ((vec4(geometryPosition, 1.0) - viewMatrix[3]) * viewMatrix).xyz;
  vec3 skyN = normalize((vec4(geometryNormal, 0.0) * viewMatrix).xyz);
  vec3 skyG = normalize((vec4(nonPerturbedNormal, 0.0) * viewMatrix).xyz);
  vec3 skyR = normalize((vec4(reflect(-geometryViewDir, geometryNormal), 0.0) * viewMatrix).xyz);
  SkyAmbient sky = skyAmbient(skyAt, skyG, skyN, skyR);
  irradiance = (irradiance * sky.diffuse + PI * sky.bounce * (1.0 - sky.diffuse)) * skyLeft * ${AMBIENT};
  radiance = (radiance * sky.specular + sky.bounce * (1.0 - sky.specular)) * skyLeft * ${AMBIENT};
  clearcoatRadiance = (clearcoatRadiance * sky.specular + sky.bounce * (1.0 - sky.specular)) * skyLeft * ${AMBIENT};
}
#endif
`
/* Twelve taps instead of five: wide penumbras need them. */
chunk.shadowmap_pars_fragment = chunk.shadowmap_pars_fragment.replace(
  /shadow = \(\s*texture\( shadowMap, vec3\( shadowCoord\.xy \+ vogelDiskSample\( 0, 5[\s\S]*?\) \* 0\.2;/,
  `shadow = 0.0;
   for (int tap = 0; tap < SHADOW_TAPS; ++tap)
     shadow += texture(shadowMap, vec3(shadowCoord.xy + vogelDiskSample(tap, SHADOW_TAPS, phi) * radius, shadowCoord.z));
   shadow /= float(SHADOW_TAPS);`)
if (!chunk.shadowmap_pars_fragment.includes('SHADOW_TAPS')) throw new Error('three.js changed its shadows')
const wire = shader => Object.assign(shader.uniforms, shared)
THREE.MeshStandardMaterial.prototype.onBeforeCompile = wire
export function shadowTaps(count) {
  chunk.shadowmap_pars_fragment = `#define SHADOW_TAPS ${count}\n` + chunk.shadowmap_pars_fragment
}

/// Volume

async function unpack(url, channels) {
  const packed = await fetch(url).then(r => r.arrayBuffer())
  const stream = new Response(packed).body.pipeThrough(new DecompressionStream('gzip'))
  const delta = new Uint8Array(await new Response(stream).arrayBuffer())
  if (channels === 1) return delta
  const out = new Uint8Array(delta.length), n = delta.length / channels
  for (let c = 0, o = 0; c < channels; ++c)
    for (let i = 0, last = 0; i < n; ++i) out[i * channels + c] = last = (last + delta[o++]) & 255
  return out
}
export { unpack }

export async function volume(url, size) {
  const t = new THREE.Data3DTexture(await unpack(url, 4), ...size)
  t.format = THREE.RGBAFormat
  t.minFilter = t.magFilter = THREE.LinearFilter
  t.unpackAlignment = 1
  t.needsUpdate = true
  return t
}

/// Lamps

export const LAMP_COLOR = new THREE.Color(1, 0.66, 0.34)
/* Any number may be offered each frame; the nearest get one of a few slots, and
 * fade out before they lose it, so nothing pops. */
export class Lamps {
  constructor(scene, slots) {
    this.slots = Array.from({ length: slots }, () => {
      const l = new THREE.PointLight(0xffffff, 0, 11, 2)
      scene.add(l)
      return l
    })
    this.offers = []
  }
  offer(position, radius, color, power) {
    if (power > 0.01) this.offers.push({ position, radius, color, power, away: 0 })
  }
  settle(eye) {
    const list = this.offers
    for (const o of list) o.away = Math.max(0, o.position.distanceTo(eye) - o.radius)
    list.sort((a, b) => a.away - b.away)
    const edge = list[this.slots.length]?.away ?? Infinity
    this.slots.forEach((l, i) => {
      const o = list[i]
      if (!o) return void (l.intensity = 0)
      l.position.copy(o.position)
      l.color.copy(o.color)
      l.distance = o.radius
      l.intensity = o.power * AMBIENT * Math.min(1, edge === Infinity ? 1 : (edge - o.away) / 1.5)
    })
    this.offers = []
  }
}
