/// sound — the engine's own synthesised sounds, placed around the listener
export class Sound {
  constructor(url, list) {
    this.url = url
    this.list = list
    this.hrtf = true
    this.echo = true
    this.muted = false
    this.loops = {}
  }
  async start() { // browsers want a click first
    const c = this.context = new (window.AudioContext ?? window.webkitAudioContext)()
    this.out = c.createGain()
    this.out.gain.value = this.muted ? 0 : 0.8
    const limit = c.createDynamicsCompressor()
    this.out.connect(limit).connect(c.destination)
    this.room = c.createConvolver()
    const n = Math.floor(c.sampleRate * 1.3), ir = c.createBuffer(2, n, c.sampleRate)
    for (let ch = 0; ch < 2; ++ch) {
      const d = ir.getChannelData(ch)
      for (let i = 0, soft = 0; i < n; ++i) {
        const t = i / c.sampleRate, dull = Math.min(0.9, 0.35 + t)
        soft = soft * dull + (Math.random() * 2 - 1) * (1 - dull)
        d[i] = soft * Math.exp(-5.2 * t)
      }
    }
    this.room.buffer = ir
    this.wet = c.createGain()
    this.wet.gain.value = 0.25
    this.room.connect(this.wet).connect(this.out)
    this.data = await c.decodeAudioData(await fetch(this.url).then(r => r.arrayBuffer()))
    this.ready = true
  }
  play(name, { at = null, gain = 1, rate = 1, near = 1.5 } = {}) {
    const [from, long, loops] = this.list[name] ?? []
    if (!this.ready || !long || this.context.state !== 'running') return null
    const c = this.context, s = c.createBufferSource(), g = c.createGain()
    s.buffer = this.data
    s.playbackRate.value = rate
    g.gain.value = gain
    s.connect(g)
    let end = g, p = null
    if (at) {
      p = c.createPanner()
      p.panningModel = this.hrtf ? 'HRTF' : 'equalpower'
      p.distanceModel = 'inverse'
      p.refDistance = near
      p.positionX.value = at.x
      p.positionY.value = at.y
      p.positionZ.value = at.z
      g.connect(end = p)
    }
    end.connect(this.out)
    end.connect(this.room)
    if (loops) {
      s.loop = true
      s.loopStart = from
      s.loopEnd = from + long
      s.start(0, from)
    } else {
      s.start(0, from, long)
      s.onended = () => { end.disconnect(); g.disconnect() }
    }
    return { source: s, gain: g.gain, panner: p }
  }
  /* A loop that is only alive while it can be heard. */
  loop(key, name, gain, options = {}) {
    if (!this.ready) return
    let l = this.loops[key]
    if (gain > 0.002 && !l) l = this.loops[key] = this.play(name, { ...options, gain: 0 })
    if (!l) return
    l.gain.setTargetAtTime(gain, this.context.currentTime, 0.25)
    if (options.at && l.panner) this.move(l, options.at)
    if (gain <= 0.002 && l.gain.value < 0.003) {
      l.source.stop()
      delete this.loops[key]
    }
  }
  move(l, at) {
    const t = this.context.currentTime
    l.panner.positionX.setTargetAtTime(at.x, t, 0.03)
    l.panner.positionY.setTargetAtTime(at.y, t, 0.03)
    l.panner.positionZ.setTargetAtTime(at.z, t, 0.03)
  }
  listen(eye, aim, inside) {
    if (!this.ready) return
    const l = this.context.listener
    if (l.positionX) {
      l.positionX.value = eye.x; l.positionY.value = eye.y; l.positionZ.value = eye.z
      l.forwardX.value = aim.x; l.forwardY.value = aim.y; l.forwardZ.value = aim.z
    } else {
      l.setPosition(eye.x, eye.y, eye.z)
      l.setOrientation(aim.x, aim.y, aim.z, 0, 1, 0)
    }
    this.wet.gain.setTargetAtTime(this.echo && inside ? 0.28 : 0, this.context.currentTime, 0.2)
  }
  mute(on) {
    this.muted = on
    if (this.out) this.out.gain.setTargetAtTime(on ? 0 : 0.8, this.context.currentTime, 0.03)
  }
  rest(on) { if (this.context) on ? this.context.suspend() : this.context.resume() }
  hit(at, surface, force, size) {
    this.play(`hit${surface}`, { at, gain: 0.15 + 0.75 * force, rate: Math.min(2, Math.max(0.6, (0.11 / size) ** 0.3)) * (0.94 + Math.random() * 0.12) })
  }
}
