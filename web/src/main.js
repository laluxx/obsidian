/// main — the museum of the Obsidian engine, in a browser
import * as THREE from 'three'
import { bouncedLight, keepDepths, LAMP_COLOR, LAMPS, Lamps, Lighting, reflections, seenLight, setTaps, shared, volume } from './light.js'
import { Field, makeSky, rayBoxes, Sight, wallWords } from './world.js'
import { Exhibits, makeLoader } from './exhibits.js'
import { Grass } from './grass.js'
import { Post } from './post.js'
import { Sound } from './sound.js'
import { Input, Visitor } from './visitor.js'

const $ = id => document.getElementById(id)
const files = name => MANIFEST[name][0]
const query = new URLSearchParams(location.search)
const touch = matchMedia('(pointer: coarse)').matches
const calm = matchMedia('(prefers-reduced-motion: reduce)').matches

/// How much this machine is asked for

const small = touch || (navigator.hardwareConcurrency ?? 8) <= 4
const TIER = small
  ? { shadow: 2048, blockers: 5, filter: 6, grass: 0.35, lamps: 3, samples: 4, air: false, steps: 1, taps: 0, most: 1.5, plainGlass: true, anisotropy: 4 }
  : { shadow: 4096, blockers: 10, filter: 20, grass: 1, lamps: LAMPS, samples: 4, air: true, steps: 14, taps: 32, most: 2, plainGlass: false, anisotropy: 8 }

/// Fetching, with honest progress

const FIRST = ['museum.json', 'building.glb', 'light.bin', 'bounce0.bin', 'field.bin', 'sky.webp', 'reflections.bin']
const total = FIRST.reduce((sum, n) => sum + MANIFEST[n][1], 0)
let fetched = 0
async function first(name) {
  const response = await fetch(files(name))
  if (!response.ok) throw new Error(`${name}: ${response.status}`)
  const reader = response.body.getReader(), parts = []
  for (;;) {
    const { done, value } = await reader.read()
    if (done) break
    parts.push(value)
    fetched += value.length
    $('bar').style.transform = `scaleX(${Math.min(fetched / total, 1) * 0.92})`
  }
  return URL.createObjectURL(new Blob(parts))
}

async function main() {
  const canvas = $('view')
  const renderer = new THREE.WebGLRenderer({ canvas, antialias: false, alpha: false, stencil: false, powerPreference: 'high-performance' })
  /* A lost context takes the baked sky with it; starting over is quick. */
  canvas.addEventListener('webglcontextrestored', () => {
    const again = Number(sessionStorage.getItem('restarts') ?? 0)
    if (again < 3) { sessionStorage.setItem('restarts', again + 1); location.reload() }
  })
  renderer.toneMapping = THREE.NoToneMapping
  renderer.info.autoReset = false
  renderer.shadowMap.enabled = true
  renderer.shadowMap.type = THREE.PCFShadowMap
  renderer.shadowMap.autoUpdate = false
  renderer.transmissionResolutionScale = 0.5
  setTaps(TIER)
  const lighting = new Lighting(renderer)

  const urls = Object.fromEntries(await Promise.all(FIRST.map(async n => [n, await first(n)])))
  const page = await fetch(urls['museum.json']).then(r => r.json())
  const { grid, look } = page
  const post = new Post(renderer, TIER, look)
  lighting.ambient = look.ambient
  lighting.set('low', ...grid.min, 1)
  lighting.set('size', ...grid.size.map(n => n * grid.cell), grid.cell)
  const skyLeft = { value: new THREE.Color(1, 1, 1) }, bounced = (h, url) => volume(url, grid.size, bouncedLight(grid.brightest[h]))
  const loader = makeLoader(renderer)
  const [seen, bounce, field, sky, building,] = await Promise.all([
    volume(urls['light.bin'], grid.size, seenLight(grid.reach)), bounced(0, urls['bounce0.bin']),
    Field.load(page.field, urls['field.bin']), makeSky(renderer, urls['sky.webp'], skyLeft), loader.loadAsync(urls['building.glb']),
    reflections(urls['reflections.bin']),
  ])
  Object.values(urls).forEach(u => URL.revokeObjectURL(u))
  shared.skyVisibility.value = seen
  const bounces = [bounce, null, null, null]
  const showBounce = h => { shared.skyBounce.value = bounces[h] }
  showBounce(0)

  /// Scene

  const scene = new THREE.Scene()
  scene.matrixWorldAutoUpdate = true
  const camera = new THREE.PerspectiveCamera(look.fov, 1, 0.05, 400)
  building.scene.traverse(o => {
    if (!o.isMesh) return
    o.castShadow = o.receiveShadow = true
    for (const k of ['map', 'normalMap', 'roughnessMap']) if (o.material[k]) o.material[k].anisotropy = TIER.anisotropy
    if (o.material.map) o.material.color.multiplyScalar(1.25) // tiles are stored at 0.8 of full scale
    o.updateMatrix()
    o.matrixAutoUpdate = false
  })
  scene.add(building.scene, field.mesh(), sky)
  scene.add(wallWords([['obsidian', -3.2, 2.35, -8.985, 0.5], ['motion', 1.6, 2.35, -18.585, 0.33], ['sound', -16.4, 3.12, -18.585, 0.33],
    ['objects', -7.4, 2.7, -44.985, 0.33], ['figures', -16.6, 2.9, -44.985, 0.33], ['matter', -14.6, 2.7, -27.985, 0.33]]))
  const sun = new THREE.DirectionalLight(0xffffff, 1)
  sun.castShadow = true
  sun.shadow.mapSize.set(TIER.shadow, TIER.shadow)
  scene.add(sun, sun.target)
  keepDepths(renderer, sun)
  /* One tight shadow map holds the whole house: its light rarely changes, so most
   * frames draw no shadows at all. */
  const corners = []
  for (const x of [-21.6, 13.4]) for (const y of [-0.9, 4.6]) for (const z of [-45.6, 4]) corners.push(new THREE.Vector3(x, y, z))
  corners.push(new THREE.Vector3(19, 3, -4), new THREE.Vector3(24, 3.5, -20))
  const fit = new THREE.Vector3()
  function aimSun(way) {
    const cam = sun.shadow.camera
    sun.target.position.set(-3, 0, -20)
    sun.position.copy(sun.target.position).addScaledVector(way, -60)
    cam.position.copy(sun.position)
    cam.lookAt(sun.target.position)
    cam.updateMatrixWorld()
    const low = new THREE.Vector3(1e9, 1e9, 1e9), high = low.clone().negate()
    for (const c of corners) { fit.copy(c).applyMatrix4(cam.matrixWorldInverse); low.min(fit); high.max(fit) }
    // Square, so that a texel measures the same both ways.
    const half = Math.max(high.x - low.x, high.y - low.y) / 2 + 0.2, x = (low.x + high.x) / 2, y = (low.y + high.y) / 2
    Object.assign(cam, { left: x - half, right: x + half, bottom: y - half, top: y + half, near: -high.z - 1, far: -low.z + 1 })
    cam.updateProjectionMatrix()
    const toDepth = new THREE.Matrix4().set(1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0.5, 0.5, 0, 0, 0, 1) // to 0..1, as the engine has it
    lighting.set('shadow', ...toDepth.multiply(cam.projectionMatrix).multiply(cam.matrixWorldInverse).elements)
    lighting.set('texel', (half * 2) / TIER.shadow)
    lighting.set('range', cam.far - cam.near)
    lighting.set('sunWay', way.x, way.y, way.z, 0)
    renderer.shadowMap.needsUpdate = true
  }
  let softness = 1
  const lamps = new Lamps(lighting, TIER.lamps)
  const boxes = page.boxes.map(b => b.slice())
  const visitor = new Visitor(boxes, field)
  visitor.still = calm
  const sight = new Sight(page.seen)
  const sound = new Sound(files('sounds.mp3'), page.sounds)
  let stale = 3
  const changed = () => { stale = Math.max(stale, 1) }
  let bodies = null
  const late = []
  const exhibits = new Exhibits({
    scene, page, files, loader, renderer, camera, sound, lamps, changed, plainGlass: TIER.plainGlass,
    solid: b => { boxes.push(b); bodies ? bodies.wall(b) : late.push(b) },
    other: b => {
      if (b.action === 'hour') setHour(b.argument)
      else if (b.action === 'softness') { softness = b.argument; changed() }
      else if (b.action === 'listen') walkFloors()
      else if (b.action === 'lens') {
        const s = post.settings
        if (b.argument === 0) s.lens = !s.lens && TIER.taps > 0
        if (b.argument === 1) s.shafts = !s.shafts
        if (b.argument === 2) s.occlusion = !s.occlusion
        if (b.argument === 3) s.bloom = !s.bloom
        if (b.argument === 4) s.film = !s.film
      }
    },
    otherLit: b => b.action === 'hour' ? hour === b.argument : b.action === 'softness' ? softness === b.argument
      : b.action === 'lens' ? [post.settings.lens, post.settings.shafts, post.settings.occlusion, post.settings.bloom, post.settings.film][b.argument] : false,
  })
  /* Phones go without the costlier effects, so without their buttons too. */
  if (!TIER.air) exhibits.buttons = exhibits.buttons.filter(b => !(b.action === 'lens' && b.argument < 3))
  exhibits.stages = exhibits.stages.map(s => ([35, 36, 37].includes(s.id) ? { ...s, title: '' } : s))
  const grass = new Grass(field, page.grass, TIER.grass)
  scene.add(grass.group)

  /// Hours of the day

  const mixable = h => ({ sun: new THREE.Vector3(...h.sun).normalize(), color: new THREE.Color(...h.color.slice(0, 3)), power: h.color[3],
    left: new THREE.Color(1 - h.shade[0], 1 - h.shade[1], 1 - h.shade[2]), haze: new THREE.Vector3(...h.haze), look: [...h.look], night: h.night })
  const hours = page.hours.map(mixable), day = mixable(page.hours[0]), from = mixable(page.hours[0])
  let hour = 0, mix = 1, shown = 0
  async function setHour(h) {
    if (h === hour) return
    hour = h
    sound.play('swell0', { gain: 0.25, rate: [1, 1.12, 0.84, 0.67][h] })
    const at = h
    bounces[h] ??= await bounced(h, files(`bounce${h}.bin`))
    if (at !== hour) return
    for (const k of ['sun', 'color', 'left', 'haze']) from[k].copy(day[k])
    Object.assign(from, { power: day.power, look: [...day.look], night: day.night })
    mix = 0
  }
  function dayPasses(dt) {
    if (mix < 1) {
      mix = Math.min(1, mix + dt / 2.4)
      const t = mix * mix * (3 - 2 * mix), to = hours[hour]
      day.sun.lerpVectors(from.sun, to.sun, t).normalize()
      day.color.lerpColors(from.color, to.color, t)
      day.left.lerpColors(from.left, to.left, t)
      day.haze.lerpVectors(from.haze, to.haze, t)
      for (const k of ['power', 'night']) day[k] = from[k] + (to[k] - from[k]) * t
      day.look = to.look.map((v, i) => from.look[i] + (v - from.look[i]) * t)
      if (mix > 0.5 && shown !== hour) showBounce(shown = hour)
      aimSun(day.sun)
    }
    lighting.set('sun', day.color.r, day.color.g, day.color.b, day.power)
    lighting.set('shade', 1 - day.left.r, 1 - day.left.g, 1 - day.left.b)
    skyLeft.value.copy(day.left)
    post.settings.haze = day.haze
    post.settings.hour = day.look
    post.settings.sunlight.copy(day.color).multiplyScalar(day.power)
    const lit = 0.12 + 0.88 * THREE.MathUtils.smoothstep(day.night, 0.15, 1)
    for (let i = 0; i < 9; ++i) {
      const m = exhibits.parts[`lamp${i}`]
      m.material.emissive.copy(LAMP_COLOR)
      m.material.emissiveIntensity = 0.8 + 5 * lit
      lamps.offer(m.userData.light ??= m.position.clone().setY(m.position.y - 0.15), 11, LAMP_COLOR, 44 * lit)
    }
  }
  aimSun(day.sun)

  /// The visitor

  const input = new Input(canvas, visitor)
  const aim = new THREE.Vector3(), ray = new THREE.Vector3(), eye = visitor.eye
  let hovered = null, wanted = 1 / 6, tour = null, busy = 0
  /* Seven floors side by side: wood, carpet, metal, glass, gravel, water, stone. */
  const FLOORS = [1, 5, 3, 4, 6, 7, 0]
  visitor.floors = (x, z) => (z > -11.9 && z < -9.5 && FLOORS[Math.round((-9.75 - x) / 1.5)]) || 0
  visitor.on = (what, surface, force) => {
    if (what === 'step') sound.play(`step${surface * 4 + (force > 0.7 ? 3 : Math.floor(Math.random() * 3))}`, { gain: 0.16 + 0.24 * force, rate: 0.95 + Math.random() * 0.1 })
    else if (what === 'land') sound.play(`land${surface}`, { gain: 0.25 + 0.4 * force })
    else sound.play(`step${surface * 4 + 3}`, { gain: 0.22, rate: 1.15 })
  }
  function walkFloors() { tour = tour ? null : { t: 0, end: visitor.feet.x > -14 ? -19 : -9.6 } }
  input.act = at => {
    let way = aim
    if (at) way = ray.set(at.x, at.y, 0.5).unproject(camera).sub(eye).normalize()
    const b = exhibits.pick(eye, way, rayBoxes(boxes, eye, way, 60))
    if (b) return void exhibits.press(b)
    bodies?.throwBall(eye, way)
    sound.play('flight0', { gain: 0.3 })
  }
  input.focus = d => {
    if (!post.settings.manual) wanted = post.focus
    wanted = Math.max(1 / 60, Math.min(1 / 0.2, wanted * Math.exp(Math.sign(d) * -0.12)))
    post.settings.manual = 1 / wanted
    if (TIER.taps) post.settings.lens = true
    hint(`Focus ${(1 / wanted).toFixed(1)} m. F for autofocus`)
  }
  input.key = code => {
    if (code === 'KeyF') { post.settings.manual = 0; hint('Autofocus') }
    if (/^Digit[1-4]$/.test(code)) setHour(Number(code[5]) - 1)
  }
  let hintGone = 0
  function hint(text) {
    $('hint').textContent = text
    $('hint').classList.add('on')
    clearTimeout(hintGone)
    hintGone = setTimeout(() => $('hint').classList.remove('on'), 2200)
  }

  /// Entering and leaving

  let entered = false, inside = false
  async function enter() {
    if (!inside) {
      inside = true
      input.active = true
      input.touch = touch
      document.body.classList.add('inside')
      canvas.focus({ preventScroll: true })
    }
    if (!touch) try { await canvas.requestPointerLock({ unadjustedMovement: true }) } catch { try { await canvas.requestPointerLock() } catch { hint('Drag to look around') } }
    if (entered) return sound.rest(false)
    entered = true
    visitor.yaw = -90
    visitor.pitch = 2
    hint(touch ? 'Left thumb walks, right thumb looks, tap presses' : 'WASD to walk, click to press or throw')
    sound.start().catch(() => {})
    exhibits.load(eye, seenHere)
    import('./bodies.js').then(m => m.makeBodies({ url: files('jolt.wasm'), boxes: page.boxes, field, parts: exhibits.loose, scene, sound, changed }))
      .then(b => { bodies = exhibits.bodies = b; late.splice(0).forEach(b.wall) }).catch(e => console.warn('physics:', e))
  }
  input.left = () => {
    inside = input.active = false
    document.body.classList.remove('inside')
    $('enter').textContent = 'Continue'
    sound.rest(true)
    if (document.pointerLockElement) document.exitPointerLock()
  }
  $('enter').onclick = enter
  $('pause').onclick = () => input.left()
  $('mute').onclick = () => { sound.mute(!sound.muted); $('mute').setAttribute('aria-pressed', sound.muted); $('mute').textContent = sound.muted ? 'Sound off' : 'Sound on' }
  $('full').onclick = () => (document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen?.())
  if (!document.fullscreenEnabled) $('full').hidden = true

  /// Size and pace

  const scales = [0.5, 0.62, 0.75, 0.87, 1, 1.25, 1.5, 2].filter(s => s <= Math.min(devicePixelRatio || 1, TIER.most) + 0.01)
  let level = Math.min(scales.length - 1, scales.indexOf(1) < 0 ? scales.length - 1 : scales.indexOf(1) + (small ? 0 : 1))
  if (query.has('scale')) { scales.splice(0, scales.length, Number(query.get('scale'))); level = 0 }
  function resize() {
    const w = Math.max(1, Math.round(innerWidth * scales[level])), h = Math.max(1, Math.round(innerHeight * scales[level]))
    renderer.setSize(w, h, false)
    post.resize(w, h)
    camera.aspect = w / h
    camera.fov = innerWidth < innerHeight ? 76 : look.fov
    camera.updateProjectionMatrix()
  }
  addEventListener('resize', resize)
  resize()
  const times = []
  let settled = 0, tried = 0
  function pace(ms, now) { // drops quickly, climbs carefully
    if (ms > 250 || now < settled) return
    times.push(ms)
    if (times.length < 50) return
    const typical = times.sort((a, b) => a - b)[Math.floor(times.length * 0.6)]
    times.length = 0
    if (typical > 21 && level > 0) { level--; tried = now + 20000 } else if (typical < 17.2 && level < scales.length - 1 && now > tried) { level++; tried = now + 9000 } else return
    settled = now + 700
    resize()
  }

  /// Captions

  let caption = -1
  function captions() {
    let best = -1, least = Infinity
    for (const s of exhibits.stages) {
      const x = s.spot[0] - eye.x, z = s.spot[2] - eye.z, d = Math.hypot(x, z)
      if (!s.title || d > (s.id === 44 ? 5 : 3.4) || (x * aim.x + z * aim.z) / Math.max(d, 0.1) < 0.35 || d >= least || !sight.sees(eye.x, eye.z, s.id)) continue
      // Not through a wall; a plinth in the way is fine.
      ray.fromArray(s.spot).sub(eye)
      const away = ray.length()
      if (rayBoxes(page.boxes, eye, ray.normalize(), away) < away - 1.3 && s.id !== 44) continue
      least = d
      best = s.id
    }
    if (best === caption) return
    caption = best
    $('caption').classList.toggle('on', best >= 0)
    if (best < 0) return
    $('title').textContent = exhibits.stages[best].title
    $('note').textContent = exhibits.stages[best].note
  }

  /// Frames

  const seenHere = id => sight.sees(eye.x, eye.z, id)
  const MEADOW = page.exhibits.length
  let last = 0, clock = 0, awake = true, onScreen = true, wind = 0.42, frame = 0, drift = 0
  new IntersectionObserver(e => { onScreen = e[e.length - 1].isIntersecting; wake() }).observe(canvas)
  const wake = () => {
    const on = onScreen && !document.hidden
    if (on === awake) return
    awake = on
    if (!on && entered) sound.rest(true)
    if (on) { if (inside) sound.rest(false); last = performance.now(); requestAnimationFrame(tick) }
  }
  document.addEventListener('visibilitychange', wake)
  const fixed = query.get('eye')?.split(',').map(Number), target = query.get('target')?.split(',').map(Number)

  let turnedFrom = [0, 0]
  function tick(now) {
    if (!awake) return
    requestAnimationFrame(tick)
    // Behind the title, half the frames are plenty.
    if (!inside && now - last < 30) return
    const ms = now - last, dt = Math.min(ms / 1000, 0.05)
    last = now
    clock += dt
    ++frame
    if (inside) pace(ms, now)

    input.read()
    if (tour) {
      tour.t += dt
      const x = tour.end - visitor.feet.x, z = -10.7 - visitor.feet.z, d = Math.hypot(x, z)
      if (d > 0.25 && tour.t < 14 && !input.ahead && !input.aside) {
        const t = (visitor.yaw * Math.PI) / 180, k = Math.min(0.75, d * 1.5)
        input.ahead = ((x * Math.cos(t) + z * Math.sin(t)) / d) * k
        input.aside = ((-x * Math.sin(t) + z * Math.cos(t)) / d) * k
      } else tour = null
    }
    if (inside) visitor.step(dt, input)
    else if (!entered) { // a slow look around while the title is up
      drift += calm ? 0 : dt
      eye.set(3.4 + 0.9 * Math.sin(drift * 0.11), 1.75 + 0.12 * Math.sin(drift * 0.17), 1.2 + 0.5 * Math.cos(drift * 0.09))
      visitor.yaw = -113 + 7 * Math.sin(drift * 0.08)
      visitor.pitch = -1 + 1.5 * Math.sin(drift * 0.13)
    }
    visitor.aim(aim)
    if (fixed) { eye.fromArray(fixed); aim.fromArray(target).sub(eye).normalize() }
    camera.position.copy(eye)
    camera.lookAt(ray.copy(eye).add(aim))
    camera.updateMatrixWorld()

    const clear = rayBoxes(boxes, eye, aim, 60)
    hovered = inside && !touch ? exhibits.pick(eye, aim, clear) : null
    $('reticle').classList.toggle('on', !!hovered)
    $('label').textContent = hovered?.label ?? ''
    /* Turning or running smears the picture anyway; a wide lens makes it worse. */
    const turned = Math.hypot(visitor.yaw - turnedFrom[0], visitor.pitch - turnedFrom[1]) / Math.max(dt, 1e-3)
    turnedFrom = [visitor.yaw, visitor.pitch]
    busy = Math.max(Math.min(turned / 140, 1), input.run && input.ahead ? 0.6 : 0)

    dayPasses(dt)
    if (exhibits.update(dt, clock, seenHere, hovered) && (small ? frame % 3 === 0 : true)) changed()
    bodies?.update(dt, visitor.feet)
    lamps.settle(eye)
    wind += (exhibits.state.wind - wind) * (1 - Math.exp(-1.2 * dt))
    grass.update(camera, clock, wind, visitor.feet, sight.sees(eye.x, eye.z, MEADOW))
    if (stale > 0) { renderer.shadowMap.needsUpdate = true; stale-- }
    renderer.info.reset()
    lighting.set('softness', Math.tan((look.softness[softness] * Math.PI) / 360), 1 / TIER.shadow, 1, 1)
    lighting.set('eye', eye.x, eye.y, eye.z, 1)
    lighting.upload()
    post.render(scene, camera, dt, busy)

    if (inside) {
      captions()
      sounds()
    }
  }
  function sounds() {
    const out = visitor.outside(), s = exhibits.state, at = id => { const [x, y, z] = page.exhibits[id].spot; return { x, y, z } }
    sound.listen(eye, aim, !out)
    if (frame % 6) return
    const night = day.night
    sound.loop('wind', 'wind0', (out ? 0.3 : 0.05) * (0.35 + wind))
    sound.loop('room', 'room0', out ? 0 : 0.05)
    sound.loop('crickets', 'crickets0', night * (out ? 0.22 : 0.04))
    sound.loop('groove', 'groove0', s.music ? 0.7 : 0, { at: at(22), near: 1.4 })
    sound.loop('coals', 'flame0', 0.25 + 0.5 * s.embers, { at: at(38), near: 0.7 })
    sound.loop('lantern', 'flame0', 0.5 * s.flame, { at: at(43), near: 0.8 })
    if (out && night < 0.4 && Math.random() < 0.02)
      sound.play(`bird${Math.floor(Math.random() * 3)}`, { gain: 0.4, near: 6, rate: 0.9 + Math.random() * 0.25,
        at: { x: eye.x + (Math.random() - 0.5) * 40, y: 6, z: eye.z + (Math.random() - 0.5) * 40 } })
  }

  if (query.has('hour')) { hour = Number(query.get('hour')); bounces[hour] ??= await bounced(hour, files(`bounce${hour}.bin`))
    Object.assign(day, mixable(page.hours[hour])); showBounce(shown = hour); aimSun(day.sun) }
  if (fixed) eye.fromArray(fixed)
  await renderer.compileAsync(scene, camera)
  $('bar').style.transform = 'scaleX(1)'
  requestAnimationFrame(t => { last = t; tick(t + 40) })
  document.body.classList.add('ready')
  $('enter').disabled = false
  $('enter').textContent = 'Walk in'
  $('enter').focus({ preventScroll: true })
  // What the title looks at; the rest waits until somebody walks in.
  const shownFirst = exhibits.load(fixed ? eye : new THREE.Vector3(0, 0, -4), id => (fixed ? seenHere(id) : id < 4), fixed ? Infinity : 3)
  if (query.has('eye') || query.has('test'))
    window.museum = { exhibits, visitor, input, post, renderer, sound, setHour, enter, loaded: shownFirst, get bodies() { return bodies }, get scale() { return scales[level] }, scene, camera, hint }
}

main().catch(e => {
  console.error(e)
  $('enter').hidden = true
  $('fail').hidden = false
  $('fail').textContent = document.createElement('canvas').getContext('webgl2')
    ? 'The museum could not be loaded. Reload the page to try again.'
    : 'This browser has no WebGL 2, which the museum needs.'
})
