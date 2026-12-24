<p align="center">
  <img src=".github/assets/hero.svg" width="100%" alt="Obsidian: a graphics engine and scene editor in C and Vulkan, scripted live in Monad">
</p>

<p align="center">
  <a href="https://laluxx.github.io/obsidian/"><b>Walk through the museum in your browser</b></a>
</p>

<p align="center">
  <a href="#quick-start">Quick start</a> ·
  <a href="#the-museum">Museum</a> ·
  <a href="#how-a-frame-is-drawn">Renderer</a> ·
  <a href="#live-monad">Monad</a> ·
  <a href="#tests">Tests</a> ·
  <a href="docs/MANUAL.org">Manual</a>
</p>

Obsidian draws, simulates and sounds a scene, and edits it in place. The engine
is C23 on Vulkan 1.3; application logic can be written in
[Monad](https://github.com/laluxx/monadc), compiled to native code while the
engine runs. It is under active development, and its API still changes.

![The first hall of the museum, sunlit through roof slots, with the meadow outside](.github/assets/hall.webp)

## Quick Start

You need Linux with X11, a GPU and driver with Vulkan 1.3 and
`VK_EXT_mesh_shader`, GCC with C23, and a built
[MonadC](https://github.com/laluxx/monadc) checkout at `../monadc`. The
[manual](docs/MANUAL.org#dependencies) lists the libraries. Install Git LFS
before cloning.

```sh
git clone --recurse-submodules https://github.com/laluxx/obsidian
cd obsidian
make                    # MONADC_ROOT=/path/to/monadc if it is elsewhere
./obsidian --museum     # walk through the museum
./obsidian              # or open the editor on a sample scene
```

The museum cooks its textures and bakes its light on the first start, which
takes about 20 seconds. `make bake` stores the result beside the executable.

## The Museum

Seven halls and a meadow show what the engine does. Every exhibit has buttons:
change the time of day, the glass of a dragon, the gait of a fox, or push the
first domino.

<p align="center">
  <img src=".github/assets/museum.svg" width="78%" alt="Floor plan drawn from the engine's own geometry: the halls Surfaces, Light, Motion, Sound, Matter, Objects and Workshop beside a meadow, with 42 exhibits">
</p>

| Input | Action |
| --- | --- |
| <kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd>, mouse | Walk and look |
| <kbd>Shift</kbd>, <kbd>C</kbd>, <kbd>Space</kbd> | Run, crouch, jump |
| Click | Press the button in view, otherwise throw a ball |
| Scroll | Move the focus nearer or farther |
| Right mouse and scroll | Open or close the lens |
| <kbd>F</kbd> | Autofocus, or depth of field off |
| <kbd>Esc</kbd> | Switch between playing and editing |

The [browser edition](https://laluxx.github.io/obsidian/) is a separate WebGL 2
renderer fed with the engine's geometry, baked light and synthesised sounds,
because browsers have no mesh shaders. See [`web/`](web).

## How a Frame Is Drawn

<p align="center">
  <img src=".github/assets/frame.svg" width="100%" alt="One frame in order: shadows, task shader, mesh shader, materials, air, lens, bloom, tone map">
</p>

- **Geometry the GPU chooses.** Task shaders reject clusters outside the view,
  facing away, or hidden behind the last frame's depth. Grass takes the same
  route, blade by blade.
- **Shadows that soften with distance.** Four cascades, filtered by how far the
  caster is, and kept while nothing moves.
- **Light that reaches indoors.** Environment lighting outside, and a baked
  volume of bounced light for the rooms.
- **A camera, not a filter.** Focus, aperture, exposure and bloom work on
  scene light before it is tone mapped.

![Coloured and dispersive glass dragons beside a chess set](.github/assets/glass.webp)

## More than Pictures

- **Sound from matter.** Footsteps and impacts are synthesised from a surface's
  colour, roughness, metalness and size. With `make steam-audio`, walls also
  muffle and echo.
- **Physics.** [Jolt](https://github.com/jrouwe/JoltPhysics) moves rigid bodies
  and stops the visitor at the walls.
- **An editor with Emacs manners.** Split panes, scene buffers, key chords,
  <kbd>M-x</kbd>, gizmos, an inspector and mesh editing.
  [Keys and commands](docs/MANUAL.org#working-with-monad).
- **Ready for other programs.** `make libs` builds `libobsidian`, which draws
  every frame of the [Glemax](https://github.com/laluxx/glemax) editor. A
  [headless C API](docs/AGENT-ABI.org) renders without a window.

![The meadow outside, grown on the GPU](.github/assets/meadow.webp)

## Live Monad

<p align="center">
  <img src=".github/assets/live.svg" width="100%" alt="Saving a file queues it, the engine compiles it between two frames, and the next frame calls the new native code">
</p>

```sh
OBSIDIAN_MONAD_BOOT=monad/obsidian/live-demo.mon OBSIDIAN_MONAD_WATCH=1 ./obsidian
```

```scheme
(define (obsidian_camera_step_mm [current : Int] -> Int)
  (+ current 500))
```

<kbd>C-M-→</kbd> moves the camera by the step this function returns. Change 500,
save, and press it again. Scripts never hold raw pointers: each reference to a
mesh, node or camera is checked by type and generation when it is used.

**Reloading is not transactional yet.** Compilation holds up the frame it runs
in, and a failed reload cannot restore every effect of the module it replaced.
[Reload semantics](docs/HOTRELOAD.org) lists what is guaranteed.
[`monad/howto/`](monad/howto) has small programs to start from.

## Tests

```sh
make test-native                  # headless C tests
python3 tests/build-contract.py   # what the build links
make test                         # native and tooling tests, plus SDK checks where available
```

Tests that need a GPU or a live Monad host are separate and report `SKIP` when
they cannot run. [Testing](docs/TESTING.org) explains what each one proves.

## Find Your Way

| Path | Contents |
| --- | --- |
| [`src/graphics`](src/graphics), [`shaders`](shaders) | Renderer, post-processing, text |
| [`src/scene`](src/scene), [`src/editor`](src/editor) | Scene graph, cameras, editor |
| [`src/assets`](src/assets), [`src/physics`](src/physics), [`src/audio`](src/audio) | glTF and textures, Jolt, sound |
| [`src/monad`](src/monad), [`monad`](monad) | Embedded runtime and Monad modules |
| [`src/app`](src/app), [`web`](web) | The sample, the museum, its browser edition |

[Manual](docs/MANUAL.org) · [Architecture](docs/ARCHITECTURE.org) ·
[Embedding](docs/EMBEDDING.org) ·
[Guidelines](AGENTS.md) · [Model credits](assets/gltf/CREDITS.md)
