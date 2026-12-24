/// exhibits — models as they arrive, and what each push button does to them
import * as THREE from 'three'
import { GLTFLoader } from 'three/examples/jsm/loaders/GLTFLoader.js'
import { KTX2Loader } from 'three/examples/jsm/loaders/KTX2Loader.js'
import { MeshoptDecoder } from 'three/examples/jsm/libs/meshopt_decoder.module.js'

const PACES = [0, 0.22, 1, -1], SCALE = [1, 9 / 8, 5 / 4, 3 / 2, 5 / 3, 2, 9 / 4, 5 / 2]
const PALETTES = [
  [[1, 0.6, 0.12, 1], [0.95, 0.94, 0.92, 1], [0.95, 0.5, 0.36, 1]],
  [[0.64, 0.026, 0.004, 0], [0.8, 0.78, 0.74, 0], [0.02, 0.02, 0.022, 0]],
  [[0.02, 0.2, 0.42, 0], [0.03, 0.27, 0.12, 0], [0.45, 0.24, 0.02, 1]]]
const LAB = [[0.64, 0.026, 0.004], [0.95, 0.62, 0.2], [0.05, 0.24, 0.55], [0.06, 0.36, 0.16], [0.86, 0.85, 0.83]]
const GLOW = [[1, 0.22, 0.1], [1, 0.55, 0.16], [1, 0.86, 0.62], [0.3, 0.75, 1], [0.42, 0.34, 1]]
const CLAY = [[0, 0.8, 0, 0.8], [0.62, 1.55, 0.2, 0.58], [-0.45, 2.05, -0.15, 0.52], [0.25, 2.75, 0.05, 0.36]]
const TUNE = [[4, 0], [2, 2], [3, 4], [4, 6], [5, 8], [0, 8], [7, 11], [6, 12], [5, 14], [4, 16], [1, 16], [3, 19], [2, 20],
  [1, 22], [2, 24], [3, 26], [0, 28], [4, 28], [5, 30], [7, 32], [2, 32], [6, 35], [5, 36], [4, 38], [5, 40], [3, 40], [0, 44], [5, 44]]
/* A model file may open on another edition than its first button names. */
const EDITIONS = [26, 28, 30, 31], PLAYING = { 11: 2, 12: 2, 39: 2, 40: 2, 41: 2 }

export function makeLoader(renderer) {
  const textures = new KTX2Loader().setTranscoderPath('basis/').detectSupport(renderer)
  textures.setWorkerLimit(Math.min(4, Math.max(1, (navigator.hardwareConcurrency ?? 4) >> 1)))
  return new GLTFLoader().setKTX2Loader(textures).setMeshoptDecoder(MeshoptDecoder)
}

const breathe = (o, wanted, rate, dt) => o + (wanted - o) * (1 - Math.exp(-rate * dt))

export class Exhibits {
  constructor(app) {
    Object.assign(this, app) // scene, page, files, loader, renderer, camera, sound, lamps, changed, light
    this.stages = this.page.exhibits.map(e => ({
      ...e, group: new THREE.Group(), spin: 0, turning: 0, turn: 0, speed: 1, pace: 1, choice: PLAYING[e.id] ?? 0, ready: false,
    }))
    this.focusBoxes = []
    this.stages[7].choice = this.stages[19].choice = 1
    this.stages[9].choice = 2
    this.stages[34].speed = this.stages[34].pace = 0
    this.state = { palette: 0, lab: { rough: 0.15, metal: false, glass: false, color: 0 }, pulse: true, orbit: true, tune: -1, note: 0,
      bars: 0, music: false, filament: false, blowing: false, embers: 0.25, flash: 0, lantern: false, flame: 0, wind: 0.42, melt: 0.45, moves: true, chrome: false }
    this.makeParts()
    this.makeMorph()
    this.makeSculpture()
  }

  /// Things made by code

  makeParts() {
    const s = this.page, ball = r => new THREE.SphereGeometry(r, 40, 24)
    this.parts = {}
    this.loose = []
    for (const p of s.parts) {
      const material = new THREE.MeshPhysicalMaterial({ color: new THREE.Color(...p.color), roughness: p.rough, metalness: p.metal })
      const mesh = new THREE.Mesh(p.round ? ball(p.half[0]) : new THREE.BoxGeometry(...p.half.map(h => h * 2)), material)
      new THREE.Matrix4().fromArray(p.matrix).decompose(mesh.position, mesh.quaternion, mesh.scale)
      mesh.receiveShadow = true
      mesh.castShadow = !p.role.startsWith('lamp')
      if (p.role.startsWith('body')) {
        if (mesh.position.y < -20) continue // balls nobody has thrown yet
        this.loose.push({ mesh, half: p.half, round: p.round })
      }
      this.parts[p.role] = mesh
      this.scene.add(mesh)
    }
    this.bars = SCALE.map((k, i) => ({ mesh: this.parts[`bar${i}`], k, swing: 0, speed: 0, half: this.parts[`bar${i}`].geometry.parameters.height / 2 }))
    for (const b of this.bars) {
      b.mesh.geometry.translate(0, -b.half, 0)
      b.mesh.position.y += b.half
    }
    this.paintChart(0)
    this.paintBars(0)
    this.paintLab()
    // Push buttons share one draw call.
    const caps = new Map(s.caps), known = s.buttons
    this.caps = new THREE.InstancedMesh(new THREE.SphereGeometry(0.03, 20, 12), new THREE.MeshStandardMaterial({ roughness: 0.32 }), caps.size)
    this.caps.receiveShadow = true
    this.buttons = known.map(([label, action, argument, x, y, z, index]) => {
      const matrix = caps.has(index) ? new THREE.Matrix4().fromArray(caps.get(index)) : null
      return { label, action, argument, at: new THREE.Vector3(x, y, z), matrix, radius: matrix ? 0.0465 : 0.15, glow: 0, travel: 0, shown: -1 }
    })
    let slot = 0
    for (const b of this.buttons) if (b.matrix) b.slot = slot++
    this.caps.count = slot
    this.scene.add(this.caps)
  }
  makeMorph() { // three shapes that melt into one another
    const g = new THREE.IcosahedronGeometry(0.42, 24), at = g.attributes.position, v = new THREE.Vector3(), shapes = [[], []]
    for (let i = 0; i < at.count; ++i) {
      v.fromBufferAttribute(at, i).normalize()
      const wave = 1 + 0.3 * Math.sin(v.x * 9) * Math.sin(v.y * 9) * Math.sin(v.z * 9)
      shapes[0].push(v.x * 0.42 * wave, v.y * 0.42 * wave, v.z * 0.42 * wave)
      const k = 0.36 / Math.max(Math.abs(v.x), Math.abs(v.y), Math.abs(v.z))
      shapes[1].push(v.x * k, v.y * k, v.z * k)
    }
    g.morphAttributes.position = shapes.map(s => new THREE.Float32BufferAttribute(s, 3))
    g.morphAttributes.normal = shapes.map(s => {
      const copy = new THREE.BufferGeometry().setAttribute('position', new THREE.Float32BufferAttribute(s, 3))
      copy.computeVertexNormals()
      return copy.attributes.normal
    })
    const stage = this.stages[12]
    this.morph = new THREE.Mesh(g, new THREE.MeshPhysicalMaterial({ color: new THREE.Color(0.7, 0.24, 0.1), roughness: 0.28, clearcoat: 1, clearcoatRoughness: 0.1 }))
    this.morph.position.set(stage.spot[0], Math.max(stage.spot[1], 1.42), stage.spot[2])
    this.morph.castShadow = this.morph.receiveShadow = true
    this.scene.add(this.morph)
  }
  makeSculpture() { // distances, marched through a ball that holds them
    const [x, y, z] = this.stages[44].spot
    const u = this.sculpture = { balls: { value: Array.from({ length: 4 }, () => new THREE.Vector4()) }, melt: { value: 0.45 } }
    const material = new THREE.MeshStandardMaterial({ color: new THREE.Color(0.86, 0.84, 0.8), roughness: 0.18, side: THREE.BackSide })
    const wire = THREE.MeshStandardMaterial.prototype.onBeforeCompile
    material.onBeforeCompile = shader => {
      wire(shader)
      Object.assign(shader.uniforms, u)
      shader.vertexShader = 'varying vec3 vWorld;\n' + shader.vertexShader.replace('#include <project_vertex>',
        '#include <project_vertex>\nvWorld = (modelMatrix * vec4(transformed, 1.0)).xyz;')
      shader.fragmentShader = `varying vec3 vWorld; uniform vec4 balls[4]; uniform float melt;\nuniform mat4 projectionMatrix;
        float field(vec3 p) { float d = length(p - balls[0].xyz) - balls[0].w;
          for (int i = 1; i < 4; ++i) { float e = length(p - balls[i].xyz) - balls[i].w, k = max(melt, 1e-3);
            float h = clamp(0.5 + 0.5 * (e - d) / k, 0.0, 1.0); d = mix(e, d, h) - k * h * (1.0 - h); } return d; }\n` +
        shader.fragmentShader
          .replace('varying vec3 vViewPosition;', 'vec3 marched;\n#define vViewPosition marched')
          .replace('vec4 diffuseColor = vec4( diffuse, opacity );', `
            vec3 way = normalize(vWorld - cameraPosition), p = cameraPosition; float t = 0.0, d = 1.0;
            vec3 heart = vec3(${x.toFixed(3)}, ${y.toFixed(3)}, ${z.toFixed(3)});
            t = max(0.0, dot(heart - cameraPosition, way) - 2.6);
            for (int i = 0; i < 70; ++i) { p = cameraPosition + way * t; d = field(p); if (d < 0.0008 || t > 80.0) break; t += d; }
            if (d > 0.004) discard;
            vec2 e = vec2(0.001, 0.0);
            vec3 worldN = normalize(vec3(field(p + e.xyy) - field(p - e.xyy), field(p + e.yxy) - field(p - e.yxy), field(p + e.yyx) - field(p - e.yyx)));
            vec4 seen = viewMatrix * vec4(p, 1.0); marched = -seen.xyz;
            vec4 clip = projectionMatrix * seen; gl_FragDepth = clip.z / clip.w * 0.5 + 0.5;
            vec4 diffuseColor = vec4( diffuse, opacity );`)
          .replace('#include <normal_fragment_begin>', 'vec3 normal = normalize((viewMatrix * vec4(worldN, 0.0)).xyz); vec3 nonPerturbedNormal = normal; float faceDirection = 1.0;')
    }
    material.customProgramCacheKey = () => 'sculpture'
    const mesh = new THREE.Mesh(new THREE.SphereGeometry(2.4, 24, 16), material)
    mesh.position.set(x, y, z)
    this.sculptureMesh = mesh
    this.scene.add(mesh)
  }

  /// Models

  /* Whatever is nearest to the visitor, and in sight, comes first. */
  async load(eye, sees, most = Infinity, parallel = 3) {
    const wait = this.stages.filter(s => s.file && !s.asked)
    const next = async () => {
      while (wait.length && most-- > 0) {
        const cost = s => Math.hypot(s.spot[0] - eye.x, s.spot[2] - eye.z) + (sees(s.id) ? 0 : 60)
        const s = wait.reduce((a, b) => (cost(b) < cost(a) ? b : a))
        wait.splice(wait.indexOf(s), 1)
        s.asked = true
        try { await this.open(s) } catch (e) { console.warn(`exhibit ${s.title}:`, e) }
      }
    }
    await Promise.all(Array.from({ length: parallel }, next))
  }
  async open(s) {
    const gltf = await this.loader.loadAsync(this.files(s.file))
    s.gltf = gltf
    s.meshes = []
    gltf.scene.traverse(o => {
      if (!o.isMesh) return
      s.meshes.push(o)
      o.receiveShadow = true
      if (o.isSkinnedMesh) o.frustumCulled = false
      this.finish(o)
    })
    s.rest = new THREE.Matrix4().fromArray(s.matrix)
    s.group.matrixAutoUpdate = false
    s.group.matrix.copy(s.rest)
    s.group.add(gltf.scene)
    if (gltf.animations.length) {
      s.mixer = new THREE.AnimationMixer(gltf.scene)
      s.clips = gltf.animations.map(a => s.mixer.clipAction(a))
      s.clip = s.clips[0].play()
      s.mixer.update(0)
    } else {
      gltf.scene.traverse(o => { o.updateMatrix(); o.matrixAutoUpdate = false })
    }
    s.group.updateMatrixWorld(true)
    if (EDITIONS.includes(s.id)) await this.variant(s, 0)
    if (s.id === 9) this.each(s, m => { if (m.transmission > 0) m.ior = 1.55 })
    await this.renderer.compileAsync(s.group, this.camera, this.scene)
    this.scene.add(s.group)
    if (s.solid) {
      const box = new THREE.Box3().setFromObject(s.group), c = box.getCenter(new THREE.Vector3()), h = box.getSize(new THREE.Vector3()).multiplyScalar(0.45)
      const b = [c.x - h.x, c.y - h.y, c.z - h.z, c.x + h.x, c.y + h.y, c.z + h.z]
      this.focusBoxes.push(b)
      this.solid(b)
    }
    s.ready = true
    this.changed()
  }
  finish(mesh) {
    for (const m of [mesh.material].flat()) {
      if (m.transmission > 0 && this.plainGlass) {
        m.transmission = 0
        m.transparent = true
        m.opacity = 0.38
      }
      mesh.castShadow = !(m.transmission > 0 || m.transparent)
    }
  }
  each(s, f) { s.meshes?.forEach(o => [o.material].flat().forEach(m => { f(m, o); m.needsUpdate = true })) }
  async variant(s, index) {
    await Promise.all(s.meshes.map(async o => {
      const list = o.userData.gltfExtensions?.KHR_materials_variants?.mappings
      const pick = list?.find(m => m.variants.includes(index))
      if (!pick) return
      o.material = await s.gltf.parser.getDependency('material', pick.material)
      s.gltf.parser.assignFinalMaterial(o)
      this.finish(o)
    }))
    s.choice = index
    this.changed()
  }

  /// Buttons

  paintChart(palette) {
    this.state.palette = palette
    for (let i = 0; i < 21; ++i) {
      const m = this.parts[`chart${i}`].material, [r, g, b, metal] = PALETTES[palette][Math.floor(i / 7)]
      m.color.setRGB(r, g, b)
      m.metalness = metal
    }
  }
  paintBars(kind) {
    this.state.bars = kind
    for (const { mesh: { material: m } } of this.bars) {
      m.color.setRGB(...[[0.93, 0.72, 0.42], [0.34, 0.15, 0.06], [0.75, 0.92, 0.9]][kind])
      m.metalness = kind ? 0 : 1
      m.roughness = [0.22, 0.5, 0.05][kind]
      m.transparent = kind === 2
      m.opacity = kind === 2 ? 0.45 : 1
      m.needsUpdate = true
    }
  }
  paintLab() {
    const l = this.state.lab, m = this.parts.lab.material
    m.color.setRGB(...LAB[l.color])
    if (l.glass) m.color.lerp(new THREE.Color(1, 1, 1), 0.65)
    m.roughness = Math.max(l.rough, 0.03)
    m.metalness = l.metal && !l.glass ? 1 : 0
    m.transmission = l.glass && !this.plainGlass ? 1 : 0
    m.transparent = l.glass && !!this.plainGlass
    m.opacity = m.transparent ? 0.4 : 1
    m.thickness = 0.5
    m.needsUpdate = true
  }
  strike(i, force = 0.7) {
    const b = this.bars[i], at = b.mesh.position
    b.speed += 1.6 * force
    this.sound.play(`bar${this.state.bars}`, { at: { x: at.x, y: 1.8, z: at.z }, gain: force, rate: b.k / 2, near: 2.5 })
  }
  async press(b) {
    const s = this.state, n = b.argument, stage = this.stages[n >> 4], own = this.stages[n], pick = n & 15
    b.travel = 1
    if (b.matrix) {
      this.sound.play('button0', { at: b.at, gain: 0.5 })
      setTimeout(() => this.sound.play('button1', { at: b.at, gain: 0.35 }), 110)
    }
    switch (b.action) {
      case 'palette': return this.paintChart(n)
      case 'spin': return void (own.spin = own.spin ? 0 : 24)
      case 'variant': return this.variant(stage, pick)
      case 'strip': {
        const bare = stage.choice === 0
        stage.choice = bare ? 1 : 0
        return this.each(stage, m => {
          m.userData.kept ??= { map: m.map, normalMap: m.normalMap, roughnessMap: m.roughnessMap, metalnessMap: m.metalnessMap, aoMap: m.aoMap,
            color: m.color.clone(), metalness: m.metalness, roughness: m.roughness }
          const k = m.userData.kept
          if (!bare) { Object.assign(m, { ...k, color: k.color.clone() }) } else {
            m.normalMap = null
            if (pick === 2) {
              Object.assign(m, { map: null, roughnessMap: null, metalnessMap: null, aoMap: null, metalness: 0, roughness: 0.75 })
              m.color.setRGB(0.62, 0.42, 0.32)
            }
          }
        })
      }
      case 'dispersion': stage.choice = pick
        return this.each(stage, m => { if (m.dispersion !== undefined) m.dispersion = (m.userData.spread ??= m.dispersion) * [0, 1, 4][pick] })
      case 'ior': this.stages[9].choice = n
        return this.each(this.stages[9], m => { if (m.transmission > 0) m.ior = [1.0, 1.33, 1.55, 2.33][n] })
      case 'clip': {
        const to = stage.clips?.[pick]
        if (!to || stage.choice === pick) return
        to.reset().play().crossFadeFrom(stage.clip, 0.35, false)
        stage.clip = to
        stage.choice = pick
        return
      }
      case 'pace': stage.choice = pick
        return void (stage.speed = PACES[pick])
      case 'crates': return n === 0 ? this.bodies?.stack() : n === 1 ? this.bodies && (this.bodies.light = !this.bodies.light) : this.bodies?.clear()
      case 'domino': return this.bodies?.dominoes(n === 1)
      case 'bars': return this.paintBars({ 3: 0, 1: 1, 4: 2 }[n])
      case 'bar': return this.strike(n)
      case 'tune': s.tune = s.tune < 0 ? 0 : -1
        return void (s.note = 0)
      case 'glow': return void (s.pulse = !s.pulse)
      case 'lab': {
        const l = s.lab
        if (n < 2) l.rough = Math.min(1, Math.max(0, l.rough + (n ? 0.15 : -0.15)))
        else if (n === 2) l.metal = !l.metal
        else if (n === 3) l.glass = !l.glass
        else l.color = (l.color + 1) % LAB.length
        return this.paintLab()
      }
      case 'sound': return n === 0 ? void (s.orbit = !s.orbit) : n === 1 ? void (this.sound.hrtf = !this.sound.hrtf) : void (this.sound.echo = !this.sound.echo)
      case 'music': return void (s.music = !s.music)
      case 'tap': return this.sound.play(n === 23 || n === 38 || n === 32 ? 'hit2' : 'bar2', { at: b.at, gain: 0.6, rate: n === 29 ? 1.7 : 1.2 })
      case 'shutter': s.flash = 1
        return this.sound.play('button0', { at: b.at, gain: 1, rate: 0.7 })
      case 'filament': return void (s.filament = !s.filament)
      case 'door': own.once = true
        return void (own.speed = 1)
      case 'coals': return void (s.blowing = !s.blowing)
      case 'wind': return void (s.wind = [0.05, 0.42, 1][n])
      case 'lamp': return void (s.lantern = !s.lantern)
      case 'sculpture':
        if (n === 0) s.moves = !s.moves
        else if (n === 1) s.melt = s.melt > 0.6 ? 0.02 : s.melt > 0.2 ? 1 : 0.45
        else s.chrome = !s.chrome
        this.sculptureMesh.material.metalness = s.chrome ? 1 : 0
        return
      default: return this.other(b)
    }
  }
  lit(b) {
    const s = this.state, n = b.argument, stage = this.stages[n >> 4], pick = n & 15
    switch (b.action) {
      case 'palette': return s.palette === n
      case 'spin': return this.stages[n].spin > 0
      case 'variant': case 'clip': case 'pace': case 'dispersion': return stage.choice === pick
      case 'strip': return stage.choice > 0
      case 'ior': return this.stages[9].choice === n
      case 'crates': return n === 1 && !!this.bodies?.light
      case 'bars': return s.bars === { 3: 0, 1: 1, 4: 2 }[n]
      case 'tune': return s.tune >= 0
      case 'glow': return s.pulse
      case 'lab': return n === 2 ? s.lab.metal : n === 3 && s.lab.glass
      case 'sound': return n === 0 ? s.orbit : n === 1 ? this.sound.hrtf : this.sound.echo
      case 'music': return s.music
      case 'filament': return s.filament
      case 'door': return this.stages[n].speed > 0
      case 'coals': return s.blowing
      case 'wind': return s.wind === [0.05, 0.42, 1][n]
      case 'lamp': return s.lantern
      case 'sculpture': return n === 0 ? s.moves : n === 2 && s.chrome
      default: return this.otherLit(b)
    }
  }
  /* As in the engine: reach grows with size, and small things are easy to hit. */
  pick(eye, aim, clear) {
    let best = null, least = 1
    for (const b of this.buttons) {
      const x = b.at.x - eye.x, y = b.at.y - eye.y, z = b.at.z - eye.z, along = x * aim.x + y * aim.y + z * aim.z
      if (along <= 0 || along > 3.6 + 20 * (b.radius - 0.0465) || along - b.radius - 0.06 > clear) continue
      const miss = Math.sqrt(Math.max(x * x + y * y + z * z - along * along, 0)) / (b.radius + 0.006 * along)
      if (miss < least) { least = miss; best = b }
    }
    return best
  }

  /// Every frame

  update(dt, clock, sees, hovered) {
    const s = this.state, near = id => this.stages[id].spot
    let moved = false
    for (const st of this.stages) {
      if (!st.ready) continue
      const visible = sees(st.id)
      st.group.visible = visible
      st.turning = breathe(st.turning, st.spin, 2.5, dt)
      if (Math.abs(st.turning) > 0.05) {
        st.turn += (st.turning * dt * Math.PI) / 180
        const c = new THREE.Matrix4().makeTranslation(st.spot[0], 0, st.spot[2])
        st.group.matrix.copy(c).multiply(new THREE.Matrix4().makeRotationY(st.turn))
          .multiply(new THREE.Matrix4().makeTranslation(-st.spot[0], 0, -st.spot[2])).multiply(st.rest)
        st.group.matrixWorldNeedsUpdate = true
        moved ||= visible
      }
      if (!st.mixer) continue
      st.pace = breathe(st.pace, st.speed, 4, dt)
      if (Math.abs(st.pace) < 0.002) continue
      if (st.once) {
        st.clip.setLoop(THREE.LoopOnce)
        st.mixer.update(dt * st.pace)
        if (!st.clip.isRunning()) { st.once = false; st.speed = st.pace = 0; st.clip.reset() }
      } else if (visible) st.mixer.update(dt * st.pace)
      moved ||= visible
    }
    { // shapes, chimes, glows and the wandering sound
      const st = this.stages[12]
      st.pace = breathe(st.pace, st.speed, 4, dt)
      st.time = (st.time ?? 0) + dt * st.pace
      this.morph.morphTargetInfluences[0] = Math.max(0, Math.sin(st.time * 1.1))
      this.morph.morphTargetInfluences[1] = Math.max(0, Math.sin(st.time * 1.1 + Math.PI))
      st.turning = breathe(st.turning, st.spin, 2.5, dt)
      this.morph.rotation.y += (st.turning * dt * Math.PI) / 180
      this.morph.visible = sees(12)
    }
    for (const b of this.bars) {
      b.speed += (-38 * b.swing - 0.9 * b.speed) * dt
      b.swing += b.speed * dt
      b.mesh.rotation.x = b.swing * 0.35
    }
    if (s.tune >= 0) {
      s.tune += dt
      while (TUNE[s.note] && TUNE[s.note][1] * 0.2 <= s.tune) this.strike(TUNE[s.note++][0], 0.6)
      if (s.tune > 11) s.tune = -1
    }
    if (s.pulse) this.breath = (this.breath ?? 0) + dt
    for (let i = 0; i < 5; ++i) {
      const m = this.parts[`glow${i}`], power = 0.55 + 0.45 * Math.cos((this.breath ?? 0) * 1.7 - 0.8 * i)
      m.material.emissive.setRGB(...GLOW[i])
      m.material.emissiveIntensity = 0.6 * 2 ** i * power
    }
    const ball = this.parts.orbit
    if (s.orbit) this.orbit = (this.orbit ?? 0) + 0.75 * dt
    const o = near(16), a = this.orbit ?? 0
    ball.position.set(o[0] + 2.3 * Math.cos(a), 1.55 + 0.35 * Math.sin(a * 2), o[2] + 2 * Math.sin(a))
    ball.material.emissive.setRGB(1, 0.62, 0.3)
    ball.material.emissiveIntensity = 1.4
    if (Math.floor(clock * 1.6) !== this.beat) {
      this.beat = Math.floor(clock * 1.6)
      if (ball.position.distanceTo(this.camera.position) < 12)
        this.sound.play('bar2', { at: ball.position, gain: 0.32, rate: SCALE[(this.beat * 5) % 8] * 0.5, near: 1.2 })
    }
    // Small lights
    s.flash *= Math.exp(-14 * dt)
    if (s.flash > 0.01) this.lamps.offer(new THREE.Vector3(near(24)[0] + 0.3, 1.9, near(24)[2] + 0.5), 14, new THREE.Color(0.9, 0.95, 1), 420 * s.flash)
    s.embers = breathe(s.embers, s.blowing ? 1 : 0.25, 1.6, dt)
    const heat = s.embers * (1 + 0.1 * Math.sin(clock * 1.7) + 0.06 * Math.sin(clock * 5.3))
    this.each2(38, /coal/i, m => { m.emissiveIntensity = 9 * heat })
    this.lamps.offer(new THREE.Vector3(near(38)[0], 1.45, near(38)[2]), 4, new THREE.Color(1, 0.34, 0.08), 5 * heat)
    this.each2(33, /filament/i, m => { m.emissiveIntensity = s.filament ? 26 : 0 })
    if (s.filament) this.lamps.offer(new THREE.Vector3(near(33)[0], 1.25, near(33)[2] + 0.25), 6, new THREE.Color(1, 0.62, 0.28), 9)
    s.flame = breathe(s.flame, s.lantern ? 1 : 0, 5, dt)
    const flicker = s.flame * (1 + 0.12 * Math.sin(clock * 11) * Math.sin(clock * 7.3))
    const hung = this.lanternAt ??= new THREE.Vector3(near(43)[0] + 0.55, near(43)[1] + 0.75, near(43)[2])
    this.lamps.offer(hung, 9, new THREE.Color(1, 0.6, 0.25), 26 * flicker)
    this.each2(43, /./, m => { if (m.emissiveMap) m.emissiveIntensity = 14 * flicker })
    // The sculpture's four balls
    if (s.moves) this.dance = (this.dance ?? 0) + dt
    const t = this.dance ?? 0, c = near(44), u = this.sculpture
    u.melt.value = breathe(u.melt.value, s.melt, 4, dt)
    u.balls.value.forEach((b, i) => {
      const [x, y, z, r] = CLAY[i], phase = t * (0.55 + 0.13 * i) + 1.9 * i, reach = i ? 0.42 : 0.08
      b.set(c[0] + x * Math.cos(0.4 * t) + reach * Math.sin(phase), c[1] - 1.5 + y + 0.28 * reach * Math.sin(1.6 * phase),
        c[2] + z + reach * Math.cos(phase * 0.9), r)
    })
    this.sculptureMesh.visible = sees(44)
    if (this.glowed !== hovered || this.buttons.some(b => b.matrix && (b.travel > 0.01 || Math.abs(b.goal - b.glow) > 0.01)) || !this.capped || clock - this.capped > 0.25)
      this.showCaps(dt, hovered, clock)
    return moved
  }
  each2(id, name, f) {
    for (const o of this.stages[id].meshes ?? []) if (name.test(o.material.name) || name.test(o.name)) f(o.material)
  }
  showCaps(dt, hovered, clock) {
    const color = new THREE.Color(), m = new THREE.Matrix4(), n = new THREE.Vector3()
    this.glowed = hovered
    this.capped = clock
    for (const b of this.buttons) {
      if (!b.matrix) continue
      b.goal = (this.lit(b) ? 1 : 0) + (b === hovered ? 0.45 : 0)
      b.glow = breathe(b.glow, b.goal, 14, dt)
      b.travel *= Math.exp(-9 * dt)
      const on = Math.min(b.glow, 1), over = Math.max(b.glow - on, 0)
      color.setRGB(0.88 + 1.6 * on + 1.6 * over, 0.87 - 0.45 * on + 0.5 * over, 0.84 - 0.7 * on + 0.12 * over)
      n.setFromMatrixColumn(b.matrix, 2).normalize()
      m.copy(b.matrix)
      m.elements[12] -= n.x * 0.011 * b.travel
      m.elements[13] -= n.y * 0.011 * b.travel
      m.elements[14] -= n.z * 0.011 * b.travel
      this.caps.setMatrixAt(b.slot, m)
      this.caps.setColorAt(b.slot, color)
    }
    this.caps.instanceMatrix.needsUpdate = true
    this.caps.instanceColor.needsUpdate = true
  }
}
