/// visibility — which exhibits can be seen from which square metre, worked out ahead
const RAYS = 90
let state = 7
const random = () => ((state = Math.imul(state, 1664525) + 1013904223) >>> 0) / 4294967296

function blocked(boxes, a, b) {
  const d = [b[0] - a[0], b[1] - a[1], b[2] - a[2]]
  for (const box of boxes) {
    let near = 0, far = 1
    for (let i = 0; i < 3 && near < far; ++i) {
      if (Math.abs(d[i]) < 1e-9) {
        if (a[i] < box[i] || a[i] > box[i + 3]) far = -1
        continue
      }
      const s = (box[i] - a[i]) / d[i], t = (box[i + 3] - a[i]) / d[i]
      near = Math.max(near, Math.min(s, t))
      far = Math.min(far, Math.max(s, t))
    }
    if (near < far) return true
  }
  return false
}

/* One byte per eight targets for each cell; the last target is the meadow. */
export function seenFrom(museum) {
  const x0 = -22, z0 = -46, nx = 36, nz = 50, targets = museum.exhibits.length + 1
  const walls = museum.boxes.filter(b => b[4] - b[1] > 1.3 || b[1] > 3) // see over plinths
  const stride = Math.ceil(targets / 8), bits = Buffer.alloc(nx * nz * stride)
  for (let cz = 0; cz < nz; ++cz)
    for (let cx = 0; cx < nx; ++cx)
      for (let t = 0; t < targets; ++t) {
        const spot = museum.exhibits[t]?.spot
        for (let r = 0; r < RAYS; ++r) {
          const eye = [x0 + cx + random() * 1.2 - 0.1, 1.2 + random() * 1.2, z0 + cz + random() * 1.2 - 0.1]
          let to
          if (spot) {
            to = [0, 1, 2].map(i => spot[i] + (random() - 0.5) * 2.6)
          } else { // anywhere on the grass around the house
            const turn = random() * 6.2832, reach = 24 + random() * 14
            to = [-5 + Math.cos(turn) * reach, -0.2, -20 + Math.sin(turn) * reach]
          }
          if (!blocked(walls, eye, to)) {
            bits[(cz * nx + cx) * stride + (t >> 3)] |= 1 << (t & 7)
            break
          }
        }
      }
  return { x0, z0, nx, nz, stride, bits: bits.toString('base64') }
}
