/// models — building and exhibits as small glTF files: meshopt, simplified, Basis textures
import { execFile } from 'node:child_process'
import fs from 'node:fs/promises'
import path from 'node:path'
import { promisify } from 'node:util'
import { Document, NodeIO } from '@gltf-transform/core'
import { ALL_EXTENSIONS, KHRTextureBasisu } from '@gltf-transform/extensions'
import {
  dedup, flatten, join, listTextureSlots, meshopt, prune, resample, simplify, weld,
} from '@gltf-transform/functions'
import { MeshoptDecoder, MeshoptEncoder, MeshoptSimplifier } from 'meshoptimizer'
import sharp from 'sharp'

const run = promisify(execFile)
await Promise.all([MeshoptDecoder.ready, MeshoptEncoder.ready, MeshoptSimplifier.ready])
const io = new NodeIO().registerExtensions(ALL_EXTENSIONS)
  .registerDependencies({ 'meshopt.decoder': MeshoptDecoder, 'meshopt.encoder': MeshoptEncoder })

/* By exhibit number. `keep` is the share of triangles, `size` that of textures.
 * What is missing here has no web edition: exhibits made by code, and models
 * whose licence is unknown. */
export const MODELS = {
  1: { keep: 1 }, 2: { keep: 0.6 }, 3: { keep: 0.6 }, 6: { keep: 0.35, size: 512 },
  7: { keep: 0.35, size: 512 }, 8: { keep: 0.12, size: 512 }, 9: { keep: 1 },
  10: { moves: true }, 11: { moves: true }, 18: { moves: true, size: 512 },
  19: { keep: 0.35, size: 512 }, 22: { keep: 1 }, 23: { keep: 1 }, 24: { keep: 0.6 },
  25: { keep: 1 }, 26: { keep: 0.4, moves: true }, 27: { keep: 0.35, size: 512 },
  28: { keep: 0.3, size: 512 }, 29: { keep: 0.6 }, 30: { keep: 0.6 }, 31: { keep: 1 },
  32: { keep: 0.8 }, 33: { keep: 1 }, 34: { keep: 0.22, moves: true }, 38: { keep: 0.8 },
  39: { keep: 0.5, moves: true }, 40: { moves: true }, 41: { moves: true }, 43: { keep: 1 },
}

let serial = 0
async function encode(ktx, work, png, kind) {
  const stem = path.join(work, `tex-${process.pid}-${serial++}`)
  await fs.writeFile(stem + '.png', png)
  const how = kind === 'normal'
    ? ['--encode', 'uastc', '--uastc_quality', '2', '--uastc_rdo_l', '2', '--zcmp', '18']
    : ['--encode', 'etc1s', '--clevel', '3', '--qlevel', '170']
  await run(ktx.bin, ['--t2', '--genmipmap', '--threads', '2',
    '--assign_oetf', kind === 'color' ? 'srgb' : 'linear', '--assign_primaries', 'bt709',
    ...how, stem + '.ktx2', stem + '.png'], { env: ktx.env })
  const data = await fs.readFile(stem + '.ktx2')
  await Promise.all([fs.unlink(stem + '.png'), fs.unlink(stem + '.ktx2')])
  return data
}

function compressTextures(ktx, work, limit) {
  return async doc => {
    for (const t of doc.getRoot().listTextures()) {
      const slots = listTextureSlots(t)
      const kind = slots.some(s => /normal/i.test(s)) ? 'normal'
        : slots.some(s => /baseColor|emissive|sheenColor|specularColor|diffuseTransmissionColor/i.test(s)) ? 'color' : 'data'
      const image = sharp(t.getImage())
      const { width, height } = await image.metadata()
      const fit = v => Math.max(4, Math.min(limit, 2 ** Math.round(Math.log2(v))))
      const png = await image.resize(fit(width), fit(height), { fit: 'fill' }).png({ compressionLevel: 1 }).toBuffer()
      t.setImage(new Uint8Array(await encode(ktx, work, png, kind))).setMimeType('image/ktx2')
    }
    if (doc.getRoot().listTextures().length)
      doc.createExtension(KHRTextureBasisu).setRequired(true)
  }
}

export async function packModel(source, { keep = 1, size = 1024, moves = false }, ktx, work) {
  const doc = await io.read(source)
  const root = doc.getRoot()
  for (const node of root.listNodes())
    if (/backdrop/i.test(node.getName()) || /backdrop/i.test(node.getMesh()?.getName() ?? '')) node.dispose()
  for (const used of root.listExtensionsUsed())
    if (used.extensionName === 'KHR_lights_punctual' || used.extensionName === 'KHR_xmp_json_ld') used.dispose()
  const steps = [dedup(), prune()]
  if (moves) steps.push(resample())
  else steps.push(flatten(), join({ keepNamed: false }))
  if (keep < 1) steps.push(weld(), simplify({ simplifier: MeshoptSimplifier, ratio: keep, error: 0.002, lockBorder: false }))
  steps.push(prune(), compressTextures(ktx, work, size),
    meshopt({ encoder: MeshoptEncoder, level: 'high', quantizePosition: 14, quantizeTexcoord: 13 }))
  await doc.transform(...steps)
  return Buffer.from(await io.writeBinary(doc))
}

/// Building

const TILE = 512
/* All that never moves, one mesh per finish, coloured by vertex. */
export async function packBuilding(museum, raw, ktx, work) {
  const geometry = await fs.readFile(path.join(raw, 'geometry.bin'))
  const tiles = await fs.readFile(path.join(raw, 'finishes.rgba'))
  const doc = new Document(), buffer = doc.createBuffer(), scene = doc.createScene()
  const field = museum.field.nx * museum.field.nz
  const groups = new Map()
  for (const m of museum.meshes) {
    if (m.role !== 'static' || m.vertices === field) continue
    const [mx, my, mz] = m.matrix.slice(12)
    if (Math.abs(mx + 15.9) < 0.2 && Math.abs(mz + 33) < 0.2) continue // buttons of the workshop
    const key = `${m.finish}/${m.rough.toFixed(2)}/${m.metal}`
    if (!groups.has(key)) groups.set(key, { ...m, at: [], normal: [], uv: [], color: [], index: [] })
    const g = groups.get(key), v = new Float32Array(geometry.buffer.slice(
      geometry.byteOffset + m.at, geometry.byteOffset + m.at + m.vertices * 32))
    const first = g.at.length / 3, M = m.matrix
    for (let i = 0; i < m.vertices; ++i) {
      const [x, y, z, a, b, c, s, t] = v.subarray(i * 8, i * 8 + 8)
      g.at.push(M[0] * x + M[4] * y + M[8] * z + mx, M[1] * x + M[5] * y + M[9] * z + my,
        M[2] * x + M[6] * y + M[10] * z + mz)
      const n = [M[0] * a + M[4] * b + M[8] * c, M[1] * a + M[5] * b + M[9] * c, M[2] * a + M[6] * b + M[10] * c]
      const len = Math.hypot(...n) || 1
      g.normal.push(...n.map(k => k / len))
      g.uv.push(s, t)
      g.color.push(...m.color.map(k => Math.round(Math.min(k, 1) * 65535)))
    }
    const at = geometry.byteOffset + m.at + m.vertices * 32
    for (const i of new Uint32Array(geometry.buffer.slice(at, at + m.indices * 4))) g.index.push(first + i)
  }
  const maps = {}
  const finish = async f => maps[f] ??= await Promise.all(['color', 'normal', 'data'].map(async (kind, map) => {
    const from = ((f - 1) * 3 + map) * TILE * TILE * 4
    const png = await sharp(tiles.subarray(from, from + TILE * TILE * 4),
      { raw: { width: TILE, height: TILE, channels: 4 } }).removeAlpha().png().toBuffer()
    return doc.createTexture(`finish${f}-${kind}`).setImage(new Uint8Array(png)).setMimeType('image/png')
  }))
  for (const [key, g] of groups) {
    const accessor = (array, type, normalized = false) =>
      doc.createAccessor().setArray(array).setType(type).setNormalized(normalized).setBuffer(buffer)
    const material = doc.createMaterial(key).setMetallicFactor(g.metal).setRoughnessFactor(g.rough)
    if (g.finish) {
      const [color, normal, rough] = await finish(g.finish)
      material.setBaseColorTexture(color).setNormalTexture(normal).setMetallicRoughnessTexture(rough)
    }
    const prim = doc.createPrimitive().setMaterial(material)
      .setAttribute('POSITION', accessor(new Float32Array(g.at), 'VEC3'))
      .setAttribute('NORMAL', accessor(new Float32Array(g.normal), 'VEC3'))
      .setAttribute('COLOR_0', accessor(new Uint16Array(g.color), 'VEC3', true))
      .setIndices(accessor(new Uint32Array(g.index), 'SCALAR'))
    if (g.finish) prim.setAttribute('TEXCOORD_0', accessor(new Float32Array(g.uv), 'VEC2'))
    scene.addChild(doc.createNode(key).setMesh(doc.createMesh(key).addPrimitive(prim)))
  }
  await doc.transform(weld(), compressTextures(ktx, work, TILE),
    meshopt({ encoder: MeshoptEncoder, level: 'high', quantizePosition: 16, quantizeTexcoord: 14 }))
  return Buffer.from(await io.registerExtensions(ALL_EXTENSIONS).writeBinary(doc))
}
