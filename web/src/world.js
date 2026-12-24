/// world — house, hills and sky, with the ground a visitor stands on
import * as THREE from 'three'
import { shared, unpack } from './light.js'

/// Sky

const SKY_VERT = 'varying vec3 way; void main() { way = position; gl_Position = (projectionMatrix * mat4(mat3(modelViewMatrix)) * vec4(position, 1.0)).xyww; }'
export async function makeSky(renderer, url) {
  const image = await createImageBitmap(await fetch(url).then(r => r.blob()),
    { colorSpaceConversion: 'none', premultiplyAlpha: 'none' })
  const packed = new THREE.Texture(image)
  packed.flipY = false
  packed.generateMipmaps = false
  packed.minFilter = THREE.LinearFilter
  packed.needsUpdate = true
  const light = new THREE.WebGLRenderTarget(image.width, image.height,
    { type: THREE.HalfFloatType, depthBuffer: false, generateMipmaps: true, minFilter: THREE.LinearMipmapLinearFilter, wrapS: THREE.RepeatWrapping })
  const decode = new THREE.Mesh(new THREE.PlaneGeometry(2, 2), new THREE.ShaderMaterial({
    uniforms: { packed: { value: packed } }, depthTest: false,
    vertexShader: 'varying vec2 at; void main() { at = uv; gl_Position = vec4(position.xy, 0.0, 1.0); }',
    fragmentShader: `uniform sampler2D packed; varying vec2 at;
      void main() { gl_FragColor = vec4((exp2(texture2D(packed, vec2(at.x, 1.0 - at.y)).rgb * log2(1921.0)) - 1.0) / 32.0, 1.0); }`,
  }))
  renderer.setRenderTarget(light)
  renderer.render(new THREE.Scene().add(decode), new THREE.Camera())
  renderer.setRenderTarget(null)
  packed.dispose()
  image.close()
  light.texture.mapping = THREE.EquirectangularReflectionMapping
  const maker = new THREE.PMREMGenerator(renderer)
  const environment = maker.fromEquirectangular(light.texture).texture
  maker.dispose()
  const mesh = new THREE.Mesh(new THREE.IcosahedronGeometry(1, 2), new THREE.ShaderMaterial({
    uniforms: { light: { value: light.texture }, skyLeft: shared.skyLeft },
    vertexShader: SKY_VERT, side: THREE.BackSide, depthWrite: false,
    fragmentShader: `uniform sampler2D light; uniform vec3 skyLeft; varying vec3 way;
      void main() { vec3 d = normalize(way);
        vec2 at = vec2(atan(d.z, d.x) * 0.15915494 + 0.5, asin(clamp(d.y, -1.0, 1.0)) * 0.31830989 + 0.5);
        gl_FragColor = vec4(textureLod(light, at, 0.0).rgb * skyLeft, 1.0); }`,
  }))
  mesh.frustumCulled = false
  mesh.renderOrder = 5 // after everything solid
  return { environment, mesh }
}

/// Hills

export class Field {
  constructor(info, bytes) {
    Object.assign(this, info)
    const n = info.nx * info.nz, raw = new Uint16Array(bytes.buffer, bytes.byteOffset, n)
    this.samples = new Float32Array(n * 2)
    for (let i = 0; i < n; ++i) {
      this.samples[i * 2] = info.low + (raw[i] / 65535) * (info.high - info.low)
      this.samples[i * 2 + 1] = bytes[n * 2 + i] / 255
    }
  }
  static async load(info, url) { return new Field(info, await unpack(url, 1)) }
  height(x, z) {
    const px = Math.min(Math.max((x - this.west) / this.cell, 0), this.nx - 1.001)
    const pz = Math.min(Math.max((z - this.north) / this.cell, 0), this.nz - 1.001)
    const ix = Math.floor(px), iz = Math.floor(pz), fx = px - ix, fz = pz - iz
    const at = (a, b) => this.samples[((iz + b) * this.nx + ix + a) * 2]
    return (at(0, 0) * (1 - fx) + at(1, 0) * fx) * (1 - fz) + (at(0, 1) * (1 - fx) + at(1, 1) * fx) * fz
  }
  texture() {
    const t = new THREE.DataTexture(this.samples, this.nx, this.nz, THREE.RGFormat, THREE.FloatType)
    t.needsUpdate = true
    return t // read with texelFetch: float filtering is not everywhere
  }
  mesh() {
    const { nx, nz, west, north, cell } = this
    const at = new Float32Array(nx * nz * 3), normal = new Float32Array(nx * nz * 3), index = []
    for (let i = 0, n = new THREE.Vector3(); i < nx * nz; ++i) {
      const x = west + (i % nx) * cell, z = north + Math.floor(i / nx) * cell
      at.set([x, this.samples[i * 2], z], i * 3)
      n.set(this.height(x - 0.25, z) - this.height(x + 0.25, z), 0.5, this.height(x, z - 0.25) - this.height(x, z + 0.25))
        .normalize().toArray(normal, i * 3)
    }
    for (let z = 0; z < nz - 1; ++z)
      for (let x = 0; x < nx - 1; ++x) {
        const a = z * nx + x, c = a + nx
        index.push(a, c, a + 1, a + 1, c, c + 1)
      }
    const g = new THREE.BufferGeometry()
    g.setAttribute('position', new THREE.BufferAttribute(at, 3))
    g.setAttribute('normal', new THREE.BufferAttribute(normal, 3))
    g.setIndex(index)
    const m = new THREE.Mesh(g, new THREE.MeshStandardMaterial({ color: new THREE.Color(0.06, 0.095, 0.026), roughness: 1 }))
    m.receiveShadow = true
    return m
  }
}

/// Words on the walls, at the engine's places

export function wallWords(list) {
  const group = new THREE.Group()
  for (const [text, x, y, z, size] of list) {
    const canvas = document.createElement('canvas'), pen = canvas.getContext('2d'), px = 128
    const font = `${px}px "Noto Sans", system-ui, sans-serif`
    pen.font = font
    canvas.width = Math.ceil(pen.measureText(text).width) + 16
    canvas.height = px * 1.5
    pen.font = font
    pen.fillStyle = '#fff'
    pen.fillText(text, 8, px * 1.08)
    const map = new THREE.CanvasTexture(canvas), high = (size * canvas.height) / px, wide = (size * canvas.width) / px
    map.anisotropy = 8
    const word = new THREE.Mesh(new THREE.PlaneGeometry(wide, high),
      new THREE.MeshBasicMaterial({ color: 0x050505, alphaMap: map, transparent: true, depthWrite: false }))
    word.position.set(x + wide / 2, y + high * 0.22, z)
    group.add(word)
  }
  return group
}

/// Seeing

/* Bits worked out while packing: what can be seen from which square metre. */
export class Sight {
  constructor(info) {
    Object.assign(this, info)
    this.bits = Uint8Array.from(atob(info.bits), c => c.charCodeAt(0))
  }
  sees(x, z, target) {
    const cx = Math.floor(x - this.x0), cz = Math.floor(z - this.z0)
    if (cx < 0 || cz < 0 || cx >= this.nx || cz >= this.nz) return true
    return (this.bits[(cz * this.nx + cx) * this.stride + (target >> 3)] >> (target & 7) & 1) === 1
  }
}
/* Distance to the first box along a ray. */
export function rayBoxes(boxes, eye, aim, most) {
  for (const b of boxes) {
    let near = 0, far = most
    for (let a = 0; a < 3 && near < far; ++a) {
      const d = aim.getComponent(a), o = eye.getComponent(a)
      if (Math.abs(d) < 1e-7) {
        if (o < b[a] || o > b[a + 3]) far = -1
        continue
      }
      const s = (b[a] - o) / d, t = (b[a + 3] - o) / d
      near = Math.max(near, Math.min(s, t))
      far = Math.min(far, Math.max(s, t))
    }
    if (near < far && near > 0) most = near
  }
  return most
}
