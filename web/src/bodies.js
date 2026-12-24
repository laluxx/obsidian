/// bodies — crates, dominoes and balls, moved by the same Jolt the engine uses
import * as THREE from 'three'

export async function makeBodies({ url, boxes, field, parts, scene, sound, changed }) {
  const { default: init } = await import('jolt-physics/wasm')
  const J = await init({ locateFile: () => new URL(url, document.baseURI).href })
  const settings = new J.JoltSettings()
  settings.mMaxWorkerThreads = 0
  const pairs = new J.ObjectLayerPairFilterTable(2)
  pairs.EnableCollision(0, 1)
  pairs.EnableCollision(1, 1)
  const broad = new J.BroadPhaseLayerInterfaceTable(2, 2)
  broad.MapObjectToBroadPhaseLayer(0, new J.BroadPhaseLayer(0))
  broad.MapObjectToBroadPhaseLayer(1, new J.BroadPhaseLayer(1))
  settings.mObjectLayerPairFilter = pairs
  settings.mBroadPhaseLayerInterface = broad
  settings.mObjectVsBroadPhaseLayerFilter = new J.ObjectVsBroadPhaseLayerFilterTable(broad, 2, pairs, 2)
  const jolt = new J.JoltInterface(settings)
  J.destroy(settings)
  const system = jolt.GetPhysicsSystem(), world = system.GetBodyInterface()
  const at = new J.RVec3(0, 0, 0), turn = new J.Quat(0, 0, 0, 1), v = new J.Vec3(0, 0, 0)
  const zero = new J.Vec3(0, 0, 0)
  const add = (shape, x, y, z, q, motion, friction, bounce, awake) => {
    at.Set(x, y, z)
    turn.Set(q?.x ?? 0, q?.y ?? 0, q?.z ?? 0, q?.w ?? 1)
    const s = new J.BodyCreationSettings(shape, at, turn, motion, motion === J.EMotionType_Static ? 0 : 1)
    s.mFriction = friction
    s.mRestitution = bounce
    if (motion === J.EMotionType_Dynamic) s.mMotionQuality = J.EMotionQuality_LinearCast
    const body = world.CreateBody(s)
    J.destroy(s)
    world.AddBody(body.GetID(), awake ? J.EActivation_Activate : J.EActivation_DontActivate)
    return body
  }
  const box = (x, y, z) => {
    v.Set(x, y, z)
    return new J.BoxShape(v, Math.min(0.02, x * 0.4, y * 0.4, z * 0.4), null)
  }
  const wall = b => add(box((b[3] - b[0]) / 2, (b[4] - b[1]) / 2, (b[5] - b[2]) / 2),
    (b[0] + b[3]) / 2, (b[1] + b[4]) / 2, (b[2] + b[5]) / 2, null, J.EMotionType_Static, 0.7, 0.35)
  boxes.forEach(wall)
  { // the hills
    const n = 176, h = new J.HeightFieldShapeSettings()
    h.mOffset.Set(field.west, 0, field.north)
    h.mScale.Set(field.cell, 1, field.cell)
    h.mSampleCount = n
    h.mBlockSize = 4
    h.mHeightSamples.resize(n * n)
    const heights = new Float32Array(J.HEAPF32.buffer, J.getPointer(h.mHeightSamples.data()), n * n)
    for (let z = 0; z < n; ++z) for (let x = 0; x < n; ++x) heights[z * n + x] = field.samples[(z * field.nx + x) * 2]
    add(h.Create().Get(), 0, 0, 0, null, J.EMotionType_Static, 0.9, 0.2)
  }
  const visitor = add(new J.CapsuleShape(0.55, 0.32), 0, -30, 0, null, J.EMotionType_Kinematic, 0.4, 0)

  const things = parts.map(({ mesh, half, round }, i) => {
    const m = mesh, p = m.position.clone(), q = m.quaternion.clone()
    const crate = !round && half[0] > 0.1
    const body = add(round ? new J.SphereShape(half[0]) : box(...half), p.x, p.y, p.z, q,
      J.EMotionType_Dynamic, round ? 0.5 : crate ? 0.6 : 0.35, round ? 0.55 : 0.1)
    return { mesh: m, body, home: p, turn: q, size: half[0], kind: round ? 'ball' : crate ? 'crate' : 'domino', fast: new THREE.Vector3(), quiet: 0 }
  })
  const BALLS = 16, balls = []
  const shape = new J.SphereShape(0.11)
  shape.AddRef()
  const looks = [0xcc4a22, 0xe9e4da, 0x2b2b30, 0xd9a441].map(c => new THREE.MeshStandardMaterial({ color: c, roughness: 0.35 }))
  const round = new THREE.SphereGeometry(0.11, 24, 16)
  for (let i = 0; i < BALLS; ++i) {
    const mesh = new THREE.Mesh(round, looks[i % looks.length])
    mesh.visible = false
    mesh.castShadow = mesh.receiveShadow = true
    scene.add(mesh)
    balls.push({ mesh, body: null, size: 0.11, kind: 'ball', fast: new THREE.Vector3(), quiet: 0 })
  }
  let next = 0, light = false, spare = 0
  const place = t => {
    at.Set(t.home.x, t.home.y, t.home.z)
    turn.Set(t.turn.x, t.turn.y, t.turn.z, t.turn.w)
    const id = t.body.GetID()
    world.SetPositionAndRotation(id, at, turn, J.EActivation_DontActivate)
    world.SetLinearAndAngularVelocity(id, zero, zero)
    world.DeactivateBody(id)
    t.mesh.position.copy(t.home)
    t.mesh.quaternion.copy(t.turn)
    t.fast.set(0, 0, 0)
  }
  const now = new THREE.Vector3()
  return {
    wall,
    throwBall(eye, aim) {
      const b = balls[next++ % BALLS]
      const x = eye.x + aim.x * 0.5, y = eye.y + aim.y * 0.5 - 0.1, z = eye.z + aim.z * 0.5
      if (!b.body) b.body = add(shape, x, y, z, null, J.EMotionType_Dynamic, 0.5, 0.62, true)
      const id = b.body.GetID()
      at.Set(x, y, z)
      world.SetPosition(id, at, J.EActivation_Activate)
      v.Set(aim.x * 9, aim.y * 9 + (light ? 0.4 : 1.6), aim.z * 9)
      world.SetLinearVelocity(id, v)
      b.fast.set(v.GetX(), v.GetY(), v.GetZ())
      b.mesh.visible = true
    },
    stack() { things.filter(t => t.kind !== 'domino').forEach(place); changed() },
    clear() {
      for (const b of balls) {
        if (!b.body) continue
        world.RemoveBody(b.body.GetID())
        world.DestroyBody(b.body.GetID())
        b.body = null
        b.mesh.visible = false
      }
      changed()
    },
    get light() { return light },
    set light(on) {
      light = on
      v.Set(0, on ? -1.62 : -9.81, 0)
      system.SetGravity(v)
      for (const t of [...things, ...balls]) if (t.body) world.ActivateBody(t.body.GetID())
    },
    dominoes(push) {
      const all = things.filter(t => t.kind === 'domino')
      if (!push) return all.forEach(place), changed()
      const a = all[0], b = all[1]
      now.copy(b.home).sub(a.home).normalize().multiplyScalar(1.1)
      const id = a.body.GetID()
      world.ActivateBody(id)
      v.Set(now.z * 2.6, 0, -now.x * 2.6)
      const w = new J.Vec3(now.x, 0, now.z)
      world.SetLinearAndAngularVelocity(id, w, v)
      J.destroy(w)
    },
    update(dt, feet) {
      spare = Math.min(spare + dt, 0.1)
      if (spare < 1 / 60) return
      at.Set(feet.x, feet.y + 0.9, feet.z)
      turn.Set(0, 0, 0, 1)
      world.MoveKinematic(visitor.GetID(), at, turn, spare)
      jolt.Step(spare, spare > 1 / 40 ? 2 : 1)
      spare = 0
      let moved = false
      for (const t of [...things, ...balls]) {
        if (!t.body || !t.body.IsActive()) continue
        moved = true
        const p = t.body.GetPosition(), q = t.body.GetRotation(), s = t.body.GetLinearVelocity()
        t.mesh.position.set(p.GetX(), p.GetY(), p.GetZ())
        t.mesh.quaternion.set(q.GetX(), q.GetY(), q.GetZ(), q.GetW())
        now.set(s.GetX(), s.GetY(), s.GetZ())
        const jolted = now.distanceTo(t.fast) - 0.4
        t.quiet -= dt
        if (jolted > 0.7 && t.quiet <= 0) {
          sound.hit(t.mesh.position, t.kind === 'ball' ? (field.height(p.GetX(), p.GetZ()) > p.GetY() - 0.2 ? 1 : 0) : 1,
            Math.min(jolted / 9, 1), t.size, t)
          t.quiet = 0.07
        }
        t.fast.copy(now)
      }
      if (moved) changed()
    },
    balls,
  }
}
