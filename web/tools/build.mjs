/// build — packs what the engine exported (build/raw) into a static site (dist)
import { execFile } from 'node:child_process'
import { createHash } from 'node:crypto'
import fs from 'node:fs/promises'
import { existsSync } from 'node:fs'
import os from 'node:os'
import path from 'node:path'
import { promisify } from 'node:util'
import { fileURLToPath } from 'node:url'
import zlib from 'node:zlib'
import esbuild from 'esbuild'
import sharp from 'sharp'
import { packBuilding, packModel, MODELS } from './models.mjs'
import { seenFrom } from './visibility.mjs'
import { engine } from './shaders.mjs'

const run = promisify(execFile)
const WEB = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..')
const ROOT = path.resolve(WEB, '..')
const RAW = path.join(WEB, 'build/raw'), WORK = path.join(WEB, 'build/cache')
const DIST = path.join(WEB, 'dist')
const dev = process.argv.includes('--code') // only the page's own code
const hash = (...parts) => {
  const h = createHash('sha256')
  for (const p of parts) h.update(p)
  return h.digest('hex').slice(0, 12)
}
const log = (name, bytes) => console.log(`${(bytes / 1024).toFixed(0).padStart(7)} KB  ${name}`)

/// Texture encoder

const KTX = 'KTX-Software-4.4.2-Linux-x86_64'
const KTX_SHA = 'a8781bad05f9624edbf910b7f258cd0a4ba7d3e63b49ecc0a0ab440bf6a0a245'
async function encoder() {
  if (process.env.TOKTX) return { bin: process.env.TOKTX, env: process.env }
  const home = path.join(WORK, 'ktx')
  const bin = path.join(home, KTX, 'bin/toktx')
  if (!existsSync(bin)) {
    const url = `https://github.com/KhronosGroup/KTX-Software/releases/download/v4.4.2/${KTX}.tar.bz2`
    const data = Buffer.from(await (await fetch(url)).arrayBuffer())
    if (createHash('sha256').update(data).digest('hex') !== KTX_SHA)
      throw new Error('the downloaded texture encoder is not the expected one')
    await fs.mkdir(home, { recursive: true })
    await fs.writeFile(path.join(home, 'ktx.tar.bz2'), data)
    await run('tar', ['xjf', path.join(home, 'ktx.tar.bz2'), '-C', home])
  }
  return { bin, env: { ...process.env, LD_LIBRARY_PATH: path.join(home, KTX, 'lib') } }
}

/// Files

const manifest = {}
await fs.mkdir(WORK, { recursive: true })
/* Named by content, so a browser may keep every file for ever. */
async function ship(name, data) {
  const ext = path.extname(name), base = path.basename(name, ext)
  const file = `data/${base}.${hash(data)}${ext}`
  await fs.mkdir(path.join(DIST, 'data'), { recursive: true })
  await fs.writeFile(path.join(DIST, file), data)
  manifest[name] = [file, data.length]
  log(name, data.length)
}
/* Runs `make` unless the same inputs were packed before. */
async function cached(name, key, make) {
  const file = path.join(WORK, `${key}-${name}`)
  if (existsSync(file)) return fs.readFile(file)
  const data = await make()
  await fs.writeFile(file + '.part', data)
  await fs.rename(file + '.part', file)
  return data
}

/// Light

/* Neighbours along x differ little; differences compress far better. */
function squeeze(texels, channels) {
  const out = new Uint8Array(texels.length)
  const n = texels.length / channels
  for (let c = 0, o = 0; c < channels; ++c)
    for (let i = 0, last = 0; i < n; ++i) {
      const v = texels[i * channels + c]
      out[o++] = v - last
      last = v
    }
  return zlib.gzipSync(out, { level: 9 })
}
const byte = v => Math.max(0, Math.min(255, Math.round(v * 255)))

/* Buried probes weigh nothing, which eight bits cannot divide by. Give those next
 * to open air a faint share of what their neighbours see. */
function spread(light, [nx, ny, nz], share = 0.1) {
  const out = light.slice()
  for (let z = 0, i = 0; z < nz; ++z)
    for (let y = 0; y < ny; ++y)
      for (let x = 0; x < nx; ++x, i += 4) {
        const weight = light.open[i >> 2]
        if (weight >= share) continue
        let total = 0
        const sum = [0, 0, 0, 0]
        for (let k = -1; k <= 1; ++k)
          for (let j = -1; j <= 1; ++j)
            for (let h = -1; h <= 1; ++h) {
              const a = x + h, b = y + j, c = z + k
              if (a < 0 || b < 0 || c < 0 || a >= nx || b >= ny || c >= nz) continue
              const o = (c * ny + b) * nx + a, w = light.open[o]
              total += w
              for (let q = 0; q < 4; ++q) sum[q] += light[o * 4 + q]
            }
        if (total > 0.5) for (let q = 0; q < 4; ++q) out[i + q] = (sum[q] / total) * share
      }
  return out
}

async function packLight(museum) {
  const raw = await fs.readFile(path.join(RAW, 'light.f16'))
  const all = new Float16Array(raw.buffer, raw.byteOffset, raw.length / 2)
  const [nx, ny, nz] = museum.grid.size, n = nx * ny * nz * 4
  const open = new Float32Array(n / 4), texels = new Uint8Array(n)
  for (let i = 0; i < open.length; ++i) open[i] = all[n + i * 4 + 3]
  const part = k => spread(Object.assign(Float32Array.from(all.subarray(n * k, n * (k + 1))), { open }), museum.grid.size)
  const seen = part(0)
  let reach = 0
  for (let i = 0; i < n; ++i) if (i % 4) reach = Math.max(reach, Math.abs(seen[i]))
  for (let i = 0; i < n; ++i) texels[i] = i % 4 ? 127 + Math.round((seen[i] / reach) * 127) : byte(seen[i])
  museum.grid.reach = reach
  museum.grid.brightest = []
  await ship('light.bin', squeeze(texels, 4))
  for (let h = 0; h < 4; ++h) {
    const bounce = part(h + 1)
    let peak = 0
    for (let i = 0; i < n; i += 4)
      if (bounce[i + 3] > 1e-3)
        for (let c = 0; c < 3; ++c) peak = Math.max(peak, bounce[i + c] / bounce[i + 3])
    for (let i = 0; i < n; i += 4) {
      const open = bounce[i + 3]
      for (let c = 0; c < 3; ++c)
        texels[i + c] = open > 1e-3 ? byte(Math.sqrt(bounce[i + c] / open / peak) * open) : 0
      texels[i + 3] = byte(open)
    }
    museum.grid.brightest.push(peak)
    await ship(`bounce${h}.bin`, squeeze(texels, 4))
  }
}

/// Sky

/* Radiance RGBE to eight bits on a logarithmic scale the page undoes. */
async function packSky(file) {
  const src = await fs.readFile(file)
  const end = src.indexOf('\n\n') + 2, line = src.indexOf('\n', end)
  const [, h, w] = /-Y (\d+) \+X (\d+)/.exec(src.toString('latin1', end, line)).map(Number)
  const W = 2048, H = 1024, step = w / W
  const sum = new Float32Array(W * H * 3), scan = new Uint8Array(w * 4)
  let p = line + 1
  for (let y = 0; y < h; ++y) {
    p += 4
    for (let c = 0; c < 4; ++c)
      for (let x = 0; x < w;) {
        let count = src[p++]
        if (count > 128) {
          scan.fill(src[p++], c * w + x, c * w + x + (count -= 128))
        } else {
          scan.set(src.subarray(p, p + count), c * w + x)
          p += count
        }
        x += count
      }
    const oy = Math.min(H - 1, Math.floor(y / (h / H)))
    for (let x = 0; x < w; ++x) {
      const e = 2 ** (scan[3 * w + x] - 136), o = (oy * W + Math.floor(x / step)) * 3
      for (let c = 0; c < 3; ++c) sum[o + c] += scan[c * w + x] * e
    }
  }
  const area = step * (h / H), out = Buffer.alloc(W * H * 3)
  for (let i = 0; i < out.length; ++i)
    out[i] = byte(Math.log2(1 + (Math.min(sum[i] / area, 60)) * 32) / Math.log2(1 + 60 * 32))
  return sharp(out, { raw: { width: W, height: H, channels: 3 } })
    .webp({ quality: 88, smartSubsample: true, effort: 6 }).toBuffer()
}

/* What the engine made of the same sky: light on matte and glossy surfaces, as
 * cube maps, and the table its reflections use. */
async function packReflections() {
  const cache = await fs.readFile(path.join(os.homedir(), '.cache/obsidian/ibl/assets_hdr_meadow_2_4k_hdr.oibl'))
  if (cache.readUInt32LE(0) !== 0x3342494f) throw new Error('the engine stored its sky in another format')
  let at = 4 + 1024 * 1024 * 6 * 8 // past the sky itself
  const take = n => new Float16Array(cache.buffer.slice(cache.byteOffset + at, cache.byteOffset + (at += n * 2)))
  const texels = [take(32 * 32 * 6 * 4), ...[128, 64, 32, 16, 8].map(n => take(n * n * 6 * 4))]
  const table = take(512 * 512 * 2), count = texels.reduce((n, t) => n + t.length / 4, 0), N = 64
  const words = new Uint32Array(count), small = new Float16Array(N * N * 2)
  let o = 0
  for (const t of texels)
    for (let i = 0; i < t.length; i += 4) { // three colours that share an exponent
      const most = Math.max(t[i], t[i + 1], t[i + 2], 1e-6), e = Math.min(31, Math.max(0, Math.ceil(Math.log2(most * 512 / 511)) + 15))
      const [r, g, b] = [0, 1, 2].map(c => Math.min(511, Math.round(Math.max(t[i + c], 0) / 2 ** (e - 24))))
      words[o++] = (r | (g << 9) | (b << 18) | (e << 27)) >>> 0
    }
  for (let y = 0; y < N; ++y)
    for (let x = 0; x < N; ++x)
      for (let c = 0; c < 2; ++c) {
        let sum = 0
        for (let j = 0; j < 8; ++j) for (let i = 0; i < 8; ++i) sum += table[((y * 8 + j) * 512 + x * 8 + i) * 2 + c]
        small[(y * N + x) * 2 + c] = sum / 64
      }
  return zlib.gzipSync(Buffer.concat([Buffer.from(words.buffer), Buffer.from(small.buffer)]), { level: 9 })
}

/// Everything

const museum = JSON.parse(await fs.readFile(path.join(RAW, 'museum.json'), 'utf8'))
const recipe = hash(await fs.readFile(path.join(WEB, 'tools/models.mjs')))
const stamp = path.join(WORK, 'manifest.json')
if (dev) {
  Object.assign(manifest, JSON.parse(await fs.readFile(stamp, 'utf8')))
} else {
  await fs.rm(DIST, { recursive: true, force: true })
  const ktx = await encoder()
  await packLight(museum)

  const heights = await fs.readFile(path.join(RAW, 'field.f32'))
  const field = new Float32Array(heights.buffer, heights.byteOffset, heights.length / 4)
  const points = field.length / 2, packed = Buffer.alloc(points * 3)
  let low = Infinity, high = -Infinity
  for (let i = 0; i < points; ++i) {
    low = Math.min(low, field[i * 2])
    high = Math.max(high, field[i * 2])
  }
  for (let i = 0; i < points; ++i) {
    packed.writeUInt16LE(Math.round(((field[i * 2] - low) / (high - low)) * 65535), i * 2)
    packed[points * 2 + i] = byte(field[i * 2 + 1])
  }
  Object.assign(museum.field, { low, high })
  await ship('field.bin', zlib.gzipSync(packed, { level: 9 }))

  const hdr = path.join(ROOT, 'assets/hdr/meadow_2_4k.hdr')
  await ship('sky.webp', await cached('sky.webp', hash(await fs.readFile(hdr), 'sky2'), () => packSky(hdr)))
  await ship('reflections.bin', await packReflections())
  const wav = path.join(RAW, 'sounds.wav')
  await ship('sounds.mp3', await cached('sounds.mp3', hash(await fs.readFile(wav)), async () => {
    const mp3 = path.join(WORK, 'sounds.mp3')
    await run('ffmpeg', ['-v', 'error', '-y', '-i', wav, '-c:a', 'libmp3lame', '-q:a', '5', mp3])
    return fs.readFile(mp3)
  }))
  await ship('building.glb', await packBuilding(museum, RAW, ktx, WORK))

  const jobs = museum.exhibits.filter(e => MODELS[e.id])
  const packModels = async () => {
    for (let e; (e = jobs.shift());) {
      const source = path.join(ROOT, MODELS[e.id].from ?? e.path)
      const key = hash(await fs.readFile(source), recipe, String(e.id))
      e.file = `model${e.id}.glb`
      await ship(e.file, await cached(e.file, key, () => packModel(source, MODELS[e.id], ktx, WORK)))
    }
  }
  await Promise.all(Array.from({ length: Math.max(2, os.cpus().length >> 2) }, packModels))

  const sounds = JSON.parse(await fs.readFile(path.join(RAW, 'sounds.json'), 'utf8'))
  const geometry = await fs.readFile(path.join(RAW, 'geometry.bin'))
  /* Moving parts are boxes and balls: the page needs their extent only. */
  const half = m => {
    let most = [0, 0, 0]
    for (let i = 0; i < m.vertices; ++i)
      most = most.map((v, a) => Math.max(v, Math.abs(geometry.readFloatLE(m.at + i * 32 + a * 4))))
    return most.map(v => Number(v.toFixed(4)))
  }
  const page = {
    look: museum.look, grass: museum.grass, grid: museum.grid, boxes: museum.boxes, hours: museum.hours, field: museum.field, sounds,
    parts: museum.meshes.filter(m => m.role !== 'static' && !m.role.startsWith('cap'))
      .map(m => ({ role: m.role, matrix: m.matrix, color: m.color, rough: m.rough, metal: m.metal,
        finish: m.finish, half: half(m), round: m.vertices > 24 })),
    caps: museum.meshes.filter(m => m.role.startsWith('cap'))
      .map(m => [Number(m.role.slice(3)), m.matrix]),
    exhibits: museum.exhibits.map(({ path: _, ...e }) => e),
    buttons: museum.buttons.map((b, i) => [...b, i]).filter(b => b[1]),
    seen: seenFrom(museum),
  }
  await ship('museum.json', Buffer.from(JSON.stringify(page)))
  const libs = path.join(WEB, 'node_modules/three/examples/jsm/libs/basis')
  await fs.mkdir(path.join(DIST, 'basis'), { recursive: true })
  for (const f of ['basis_transcoder.js', 'basis_transcoder.wasm'])
    await fs.copyFile(path.join(libs, f), path.join(DIST, 'basis', f))
  await ship('jolt.wasm', await fs.readFile(
    path.join(WEB, 'node_modules/jolt-physics/dist/jolt-physics.wasm.wasm')))
  await fs.writeFile(stamp, JSON.stringify(manifest))
}

await run('make', ['-C', ROOT, 'web/build/lens.wasm'])
const bundle = await esbuild.build({
  entryPoints: { main: path.join(WEB, 'src/main.js') },
  bundle: true, splitting: true, minify: true, format: 'esm', target: 'es2022', write: true,
  outdir: path.join(DIST, 'js'), entryNames: '[name].[hash]', chunkNames: '[name].[hash]',
  plugins: [engine(ROOT)], loader: { '.wasm': 'binary' },
  define: { MANIFEST: JSON.stringify(manifest) }, metafile: true, legalComments: 'linked',
  external: ['fs', 'path', 'module', 'worker_threads', 'node:*'], logLevel: 'warning',
})
const main = Object.entries(bundle.metafile.outputs)
  .find(([, o]) => o.entryPoint?.endsWith('src/main.js'))[0]
for (const [f, o] of Object.entries(bundle.metafile.outputs)) if (f.endsWith('.js')) log(path.basename(f), o.bytes)
const preload = ['museum.json', 'building.glb', 'light.bin', 'bounce0.bin', 'field.bin', 'sky.webp', 'reflections.bin']
  .map(n => `<link rel="preload" href="${manifest[n][0]}" as="fetch" crossorigin>`).join('\n')
const html = (await fs.readFile(path.join(WEB, 'src/index.html'), 'utf8'))
  .replace('<!--PRELOAD-->', preload).replace('MAIN_JS', `js/${path.basename(main)}`)
await fs.writeFile(path.join(DIST, 'index.html'), html)
await fs.copyFile(path.join(WEB, 'src/credits.html'), path.join(DIST, 'credits.html'))
await fs.writeFile(path.join(DIST, '.nojekyll'), '')
if (existsSync(path.join(WEB, 'src/preview.jpg')))
  await fs.copyFile(path.join(WEB, 'src/preview.jpg'), path.join(DIST, 'preview.jpg'))
