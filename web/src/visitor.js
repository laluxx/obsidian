/// visitor — walking, looking and what fingers, mouse and keys mean
import * as THREE from 'three'

const RADIUS = 0.3, TALL = 1.75, EYES = 1.66, STEP = 0.42

export class Visitor {
  constructor(boxes, field) {
    this.boxes = boxes // [x0, y0, z0, x1, y1, z1], shared with whoever adds more
    this.field = field
    this.feet = new THREE.Vector3(0.5, field.height(0.5, 7.5), 7.5)
    this.eye = new THREE.Vector3()
    this.velocity = new THREE.Vector3()
    this.yaw = -90
    this.pitch = 2
    this.grounded = true
    this.crouch = 0
    this.lift = this.feet.y
    this.stride = 0
    this.bob = 0
    this.on = () => {}
  }
  outside() {
    const { x, z } = this.feet
    return x > 8.2 || z > 2.2 || x < -21.3 || z < -45.3 || (x < -8.2 && z > -8.9)
  }
  surface() {
    const { x, z, y } = this.feet
    if (y < this.field.height(x, z) + 0.05) return 2
    if (x > 8.4 && x < 12.45) return 1
    return this.floors?.(x, z) ?? 0
  }
  floor(x, y, z) {
    let top = this.field.height(x, z)
    const r = RADIUS * 0.6
    for (const b of this.boxes)
      if (b[4] > top && b[4] <= y + STEP && x + r > b[0] && x - r < b[3] && z + r > b[2] && z - r < b[5]) top = b[4]
    return top
  }
  slide(p) { // out of every wall, the nearest way
    const tall = TALL - 0.6 * this.crouch
    for (let again = 0; again < 3; ++again)
      for (const b of this.boxes) {
        if (b[4] <= p.y + STEP || b[1] >= p.y + tall) continue
        const nx = Math.min(Math.max(p.x, b[0]), b[3]), nz = Math.min(Math.max(p.z, b[2]), b[5])
        const dx = p.x - nx, dz = p.z - nz, d = Math.hypot(dx, dz)
        if (d >= RADIUS) continue
        if (d > 1e-5) {
          p.x = nx + (dx / d) * RADIUS
          p.z = nz + (dz / d) * RADIUS
        } else {
          const ways = [p.x - b[0], b[3] - p.x, p.z - b[2], b[5] - p.z], least = ways.indexOf(Math.min(...ways))
          if (least < 2) p.x = least ? b[3] + RADIUS : b[0] - RADIUS
          else p.z = least === 3 ? b[5] + RADIUS : b[2] - RADIUS
        }
      }
  }
  step(dt, input) {
    const turn = (this.yaw * Math.PI) / 180, c = Math.cos(turn), s = Math.sin(turn)
    const crouching = input.crouch
    this.crouch += ((crouching ? 1 : 0) - this.crouch) * (1 - Math.exp(-12 * dt))
    const pace = crouching ? 1.6 : input.run ? 6.2 : 3.1
    let ax = input.ahead, az = input.aside
    const most = Math.hypot(ax, az)
    if (most > 1) { ax /= most; az /= most }
    const wx = (c * ax - s * az) * pace, wz = (s * ax + c * az) * pace
    const grip = 1 - Math.exp(-(this.grounded ? (most > 0 ? 11 : 14) : 2) * dt)
    const v = this.velocity, p = this.feet
    v.x += (wx - v.x) * grip
    v.z += (wz - v.z) * grip
    if (input.jump && this.grounded) {
      v.y = 4.4
      this.grounded = false
      this.on('jump', this.surface())
    }
    input.jump = false
    // The plateau ends in a cliff; nobody has to fall off it.
    const nx = p.x + v.x * dt, nz = p.z + v.z * dt
    if (this.field.height(nx, nz) > -1.7) { p.x = nx; p.z = nz } else { v.x = v.z = 0 }
    this.slide(p)
    const ground = this.floor(p.x, p.y, p.z)
    if (this.grounded && p.y - ground < STEP && v.y <= 0) {
      p.y = ground
      v.y = 0
    } else {
      v.y -= 11.5 * dt
      p.y += v.y * dt
      this.grounded = false
      if (p.y <= ground && v.y <= 0) {
        if (v.y < -2) this.on('land', this.surface(), Math.min(-v.y / 9, 1))
        this.bob = Math.max(v.y * 0.018, -0.12)
        p.y = ground
        v.y = 0
        this.grounded = true
      }
    }
    const speed = Math.hypot(v.x, v.z)
    if (this.grounded && speed > 0.4) {
      const before = Math.floor(this.stride)
      this.stride += (speed * dt) / (0.62 + 0.17 * speed)
      if (Math.floor(this.stride) !== before) this.on('step', this.surface(), Math.min(speed / 6.2, 1))
    }
    this.bob *= Math.exp(-9 * dt)
    this.lift += (p.y - this.lift) * (1 - Math.exp(-(this.grounded ? 16 : 60) * dt))
    const sway = this.still ? 0 : Math.min(speed / 3, 1) * 0.013 * Math.cos(this.stride * Math.PI * 2)
    this.eye.set(p.x, this.lift + EYES - 0.62 * this.crouch + this.bob + sway, p.z)
  }
  aim(out) {
    const y = (this.yaw * Math.PI) / 180, p = (this.pitch * Math.PI) / 180
    return out.set(Math.cos(y) * Math.cos(p), Math.sin(p), Math.sin(y) * Math.cos(p))
  }
}

/// Input

export class Input {
  constructor(canvas, visitor) {
    this.keys = new Set()
    this.ahead = this.aside = 0
    this.run = this.crouch = this.jump = false
    this.stick = null
    this.active = false
    this.locked = false
    this.act = () => {}
    this.focus = () => {}
    this.key = () => {}
    this.left = () => {}
    const look = (dx, dy, k) => {
      visitor.yaw += dx * k
      visitor.pitch = Math.max(-86, Math.min(86, visitor.pitch - dy * k))
    }
    document.addEventListener('pointerlockchange', () => {
      this.locked = document.pointerLockElement === canvas
      if (!this.locked) { this.keys.clear(); if (this.active && !this.touch) this.left() }
    })
    document.addEventListener('mousemove', e => {
      if (this.locked) look(Math.max(-150, Math.min(150, e.movementX)), Math.max(-150, Math.min(150, e.movementY)), 0.075)
    })
    // Fingers, and mice where the page may not capture the pointer.
    const held = new Map()
    canvas.addEventListener('pointerdown', e => {
      if (!this.active) return
      if (this.locked) return void (e.button === 0 && this.act(null))
      canvas.setPointerCapture(e.pointerId)
      const stick = e.pointerType === 'touch' && e.clientX < innerWidth * 0.4 && !this.stick
      held.set(e.pointerId, { x: e.clientX, y: e.clientY, x0: e.clientX, y0: e.clientY, at: performance.now(), stick })
      if (stick) this.stick = held.get(e.pointerId)
    })
    canvas.addEventListener('pointermove', e => {
      const h = held.get(e.pointerId)
      if (!h) return
      if (!h.stick) look(e.clientX - h.x, e.clientY - h.y, e.pointerType === 'touch' ? -0.28 : 0.16)
      h.x = e.clientX
      h.y = e.clientY
    })
    const up = e => {
      const h = held.get(e.pointerId)
      if (!h) return
      held.delete(e.pointerId)
      if (h.stick) this.stick = null
      if (e.type === 'pointerup' && performance.now() - h.at < 260 && Math.hypot(h.x - h.x0, h.y - h.y0) < 9)
        this.act({ x: (e.clientX / innerWidth) * 2 - 1, y: 1 - (e.clientY / innerHeight) * 2 })
    }
    canvas.addEventListener('pointerup', up)
    canvas.addEventListener('pointercancel', up)
    canvas.addEventListener('wheel', e => { if (this.active) { e.preventDefault(); this.focus(e.deltaY) } }, { passive: false })
    addEventListener('keydown', e => {
      if (!this.active || e.ctrlKey || e.metaKey || e.altKey) return
      if (/^(Key[WASDCF]|Arrow|Space|Shift|Digit|KeyE)/.test(e.code)) e.preventDefault()
      if (e.code === 'Escape' && !this.locked) this.left()
      if (!e.repeat) {
        if (e.code === 'Space') this.jump = true
        else if (e.code === 'KeyE') this.act(null)
        else this.key(e.code)
      }
      this.keys.add(e.code)
    })
    addEventListener('keyup', e => this.keys.delete(e.code))
    addEventListener('blur', () => this.keys.clear())
  }
  read() {
    const on = (...k) => (k.some(c => this.keys.has(c)) ? 1 : 0)
    this.ahead = on('KeyW', 'ArrowUp') - on('KeyS', 'ArrowDown')
    this.aside = on('KeyD', 'ArrowRight') - on('KeyA', 'ArrowLeft')
    this.run = on('ShiftLeft', 'ShiftRight') > 0
    this.crouch = on('KeyC') > 0
    if (this.stick) {
      const x = (this.stick.x - this.stick.x0) / 56, y = (this.stick.y - this.stick.y0) / 56, d = Math.max(1, Math.hypot(x, y))
      this.ahead = -y / d
      this.aside = x / d
      this.run = Math.hypot(x, y) > 1.7
    }
  }
}
