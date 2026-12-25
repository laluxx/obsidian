/// shaders — the engine's own GLSL, reworded for WebGL 2 while the page is built
import fs from 'node:fs/promises'
import path from 'node:path'

/* Vulkan and OpenGL ES agree on nearly everything these files say. What differs
 * is where resources are bound, and the push constants, which become a plain
 * structure. The lighting block keeps its layout, so the page fills the very
 * bytes the engine does. */
export async function reword(dir, file, seen = new Set()) {
  const lines = (await fs.readFile(path.join(dir, file), 'utf8')).split('\n'), out = []
  for (const line of lines) {
    const include = /^#include "(.+)"/.exec(line)
    if (!include) out.push(line)
    else if (!seen.has(include[1])) { seen.add(include[1]); out.push(await reword(dir, include[1], seen)) }
  }
  return out.join('\n')
    .replace(/^#(version|extension).*\n/gm, '')
    .replace(/layout\((?:push_constant|set = \d+, binding = \d+)\) uniform (\w+) (\{[^}]*\}) (\w+);/g, 'struct $1 $2;\nuniform $1 $3;')
    .replace(/layout\(set = LIGHTING_SET, binding = 0\) uniform/, 'layout(std140) uniform')
    .replace(/layout\(set = \w+, binding = \d+\) uniform (\w+)/g, 'uniform highp $1')
    .replace(/layout\(location = \d+\) (?=(flat )?in )/g, '')
    .replace(/\bgl_VertexIndex\b/g, 'gl_VertexID')
}

const slim = code => code.replace(/\/\/.*$/gm, '').replace(/[ \t]+/g, ' ').replace(/^ | $/gm, '').replace(/\n{2,}/g, '\n')

export const engine = root => ({
  name: 'engine',
  setup(build) {
    const dir = path.join(root, 'shaders')
    build.onResolve({ filter: /^engine:/ }, a => ({ path: a.path.slice(7), namespace: 'engine' }))
    build.onLoad({ filter: /.*/, namespace: 'engine' }, async a => ({ contents: slim(await reword(dir, a.path)), loader: 'text' }))
  },
})
