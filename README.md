<p align="center">
  <img src=".github/assets/hero.svg" width="100%" alt="Obsidian: an engine that draws, simulates and sounds a world, and lets you rewrite it while you stand in it">
</p>

<p align="center">
  <a href="#start-here"><b>Start here</b></a> ·
  <a href="#five-worlds">Worlds</a> ·
  <a href="#one-soft-shape">Soft world</a> ·
  <a href="#water">Water</a> ·
  <a href="#sound-from-matter">Sound</a> ·
  <a href="#how-a-frame-is-drawn">Renderer</a> ·
  <a href="#the-editor">Editor</a> ·
  <a href="#live-monad">Monad</a> ·
  <a href="docs/MANUAL.org">Manual</a>
</p>

Obsidian is a graphics engine and scene editor in C23 and Vulkan 1.3. Its logic
is written in [Monad](https://github.com/laluxx/monadc), compiled to native code
while the engine runs. The quickest way to see what it does is to walk through
its museum.

![A tall hall at dusk: coloured glass throws red and violet onto stone, bronze balls hang from a bridge, and a slab of obsidian stands in a long pool](.github/assets/nave.webp)

<table><tr>
<td width="50%"><img src=".github/assets/soft.webp" width="100%" alt="Caramel hills with pink arches, a violet cube melting into the ground and an enormous planet behind"><br><sub>A world that is one single shape</sub></td>
<td width="50%"><img src=".github/assets/gates.webp" width="100%" alt="A basin at dusk before a small house with four doorways edged in turquoise, amber, pink and green"><br><sub>Four gates, and each leads somewhere else</sub></td>
</tr></table>

## Start Here

<p align="center">
  <img src=".github/assets/start.svg" width="100%" alt="In a terminal: make clean, then make, then ./obsidian --museum">
</p>

```sh
make clean && make && ./obsidian --museum
```

That is all, once the engine has been cloned next to its compiler:

```sh
git lfs install
git clone --recurse-submodules https://github.com/laluxx/obsidian
git clone https://github.com/laluxx/monadc     # or MONADC_ROOT=/path/to/monadc
cd obsidian
```

You need Linux with X11, GCC with C23, and a GPU whose driver has Vulkan 1.3 and
`VK_EXT_mesh_shader`. The [manual](docs/MANUAL.org#dependencies) lists the
libraries. The first start cooks textures and bakes light, so it takes longer
than the next; `make bake` stores the result beside the executable. Without
`--museum`, the editor opens on a sample scene.

| Input | Action |
| --- | --- |
| <kbd>W</kbd> <kbd>A</kbd> <kbd>S</kbd> <kbd>D</kbd>, mouse | Walk and look; in deep water, swim where you look |
| <kbd>Shift</kbd>, <kbd>C</kbd>, <kbd>Space</kbd> | Run, crouch or dive, jump or surface |
| Click | Press the button in view, pick something up, or throw |
| Hold a knob and move the mouse, or scroll over it | Turn it; a click puts it back |
| Scroll | Move the focus nearer or farther |
| <kbd>Ctrl</kbd> + scroll | Zoom, up to twelve times closer |
| Right mouse and scroll | Open or close the lens |
| <kbd>T</kbd> | See how it works: boxes, clusters, ray steps, distances |
| <kbd>`</kbd> | A pane of curved glass with the frame, the memory, the sound and a map; drag it anywhere |
| <kbd>1</kbd> to <kbd>9</kbd>, <kbd>0</kbd> | Go to one of nine places at once; back to the beginning |
| Click a lamp, the sun or the moon | Switch it; let the day go on |
| <kbd>F</kbd> | Autofocus, or depth of field off |
| <kbd>Esc</kbd> | Switch between playing and editing |

No such GPU at hand? An earlier, smaller edition of the museum
[runs in the browser](https://laluxx.github.io/obsidian/).

## Five Worlds

A brass line runs through every hall. One end is in the workshop; the other
passes nine unlit lamps and ends before a house with four dark doorways. Keep
walking.

<table><tr>
<td width="50%"><img src=".github/assets/hall.webp" width="100%" alt="A bright hall with marble plinths, shafts of sun and a polished floor that mirrors the word obsidian"><br><sub>Where one comes in</sub></td>
<td width="50%"><img src=".github/assets/meadow.webp" width="100%" alt="A wooden deck beside a flowering meadow in golden evening light"><br><sub>Outside, an hour before dark</sub></td>
</tr></table>

Nine places are worth finding, and some hide well. Each one found lights its
lamp, and a lit post takes you back there. Something happens when all nine burn.

<p align="center">
  <img src=".github/assets/worlds.svg" width="100%" alt="The museum in the middle; one corridor leads to the flooded baths, one to the rose town on its island, one to two hundred lamps over black water, one to a world made of a single soft shape">
</p>

**The museum** is where things explain themselves. Change the time of day, the
glass of a dragon, or ask the fox to come along; take a bottle and drop it; put a
pane of glass under four hundred tonnes; pull white light apart with a prism in
your hand. Walk across a piano to a planetarium with the true constellations, and
to a study where the chess board plays back.

Behind the study is a listening room. Its desk has a fader for everything the
museum plays, and a row of buttons that make it sound like another place. A stair
leads from there to the roof, where a sundial shows the hour. Take its shadow and
the day turns with it. In the court, turn the rain up far enough and a storm
comes: the thunder follows its lightning as late as the distance asks.

Straight ahead from the entrance, past everything else and through a low dark
passage, is the nave: fourteen metres high, with the sun coming in through coloured
glass and alabaster. Fifteen bronze balls drift apart and meet again every minute.
Sand on a steel plate draws the shape of a note. Four rods lie in one fire, and only
some of them pass the heat on. At the far end a slab of obsidian stands in the water.

<table><tr>
<td width="50%"><img src=".github/assets/study.webp" width="100%" alt="A study with green walls, a red carpet, shelves of books and a marble chess board under a lamp"><br><sub>The study. It is your move</sub></td>
<td width="50%"><img src=".github/assets/planets.webp" width="100%" alt="A glowing sun on a brass stand, ringed by orbits, mirrored in a black floor under stars"><br><sub>The planetarium, with true constellations</sub></td>
</tr></table>

<p align="center">
  <img src=".github/assets/museum.svg" width="82%" alt="Floor plan drawn from the engine's own geometry: eight halls, a court with water, a dark wing with four liquids, a music room, a planetarium, a study and a listening room, the nave with its pool, a meadow, and a forecourt with four corridors to elsewhere">
</p>

**The baths** go on longer than they should. White tiles, warm water, a lamp
about to fail, a fall at the end of a hall. Nobody has been here for a while, but
the water is still running. One of the blind doors is not blind: behind it is a
round hammam, lit by stars cut in its dome.

![White tiled columns standing in still turquoise water, a red ball afloat between them, and a fall at the far end](.github/assets/baths.webp)

**The rose town** has its own sky, its own sea and grass of another colour, and
the picture itself turns to paint. One jumps higher there, too. Climb its stairs,
look back from the knoll, let a paper lantern go from the belvedere, or wade in
from the beach and swim.

<table><tr>
<td width="50%"><img src=".github/assets/town.webp" width="100%" alt="A town of pink brick on an island of rose-coloured grass, painted under a violet sky"><br><sub>The town from its hill</sub></td>
<td width="50%"><img src=".github/assets/shore.webp" width="100%" alt="A wave breaking along a painted beach, the wet sand mirroring the evening"><br><sub>Its shore</sub></td>
</tr></table>

**After dark** is made of light alone. Thirteen beams sound when something
crosses them, nine gates change colour around you, two hundred lamps breathe over
black water, one room mixes red, green and blue out of three discs, and the last
one has a hole in its roof and an evening that never ends.

![A dark walkway towards a ring of light, with two hundred warm lamps hanging over black water](.github/assets/lamps.webp)

**The soft world** is behind the green gate, and has a section to itself.

## One Soft Shape

Hills, arches, islands and creatures are one distance field, and so is whatever you
add to it. Click to throw a blob and it becomes ground where it lands. Hold to
draw, dig with the right button, change what you hold with <kbd>Q</kbd> and
<kbd>E</kbd>, and take it back with <kbd>Z</kbd>. You walk on the result.

<table><tr>
<td width="50%"><img src=".github/assets/melt.webp" width="100%" alt="The editor: a ring half melted into yellow ground, with its radius, thickness and smoothness in the Properties panel"><br><sub>A ring melting into the ground, and its numbers</sub></td>
<td width="50%"><img src=".github/assets/march.webp" width="100%" alt="The same hills coloured from blue to red"><br><sub>Red is where a ray had to ask most often</sub></td>
</tr></table>

- **Only the surface is stored.** Space is cut into bricks of 8³ distances on five
  grids around you, each coarser than the last. The GPU decides which bricks are
  needed, fills them, and refills only those that a change reaches.
- **Drawn as boxes, marched inside.** Mesh shaders draw each brick; a short march
  finds the surface in it. It writes real depth, so meshes, water and shadows meet
  it correctly.
- **Editable.** In the editor, <kbd>m</kbd> and a letter melts something in where
  you look: <kbd>b</kbd> ball, <kbd>x</kbd> box, <kbd>p</kbd> pill, <kbd>r</kbd>
  ring, <kbd>d</kbd> drum, <kbd>h</kbd> a hollow, <kbd>s</kbd> a stain. Click a
  shape to select it; drag, turn or stretch it, and the ground follows.

## Water

<p align="center">
  <img src=".github/assets/water.svg" width="100%" alt="A tank in section: waves, refraction, caustics, a floating ball, bubbles, and colour lost with depth">
</p>

- **Pools** are solved in frequencies, so every ripple travels at the speed its
  length gives it. Whatever falls in makes waves, and is carried by them.
- **Seas** are three cascades of a wind-driven spectrum, transformed on the GPU.
  Waves shrink over shallows, steepen, break, and run up the sand, which stays
  wet behind them.
- **Light** follows the surface: exact Fresnel, reflections of what is on screen
  and of the sky beyond it, refraction, absorption by depth, and caustics
  projected through the real waves.
- **Beside it**, the light it throws back dances on walls and ceilings; falls and
  stones send up drops, and rain leaves rings.
- **From below** you see the world above squeezed into Snell's window.

![A deep pool with lamps under water and a fall at its far end](.github/assets/deep.webp)

**Rain** is heard drop by drop. Each one that is seen to land sounds where it
landed and as what it fell on: a bubble in water, a tick on stone, a ring on metal.

**White water** has to be earned. Only what falls hard drives air under; it rises
as a pale cloud, floats as foam, and drifts off with the current.

**Four liquids in tanks**, in the dark wing behind the hall of force, are solved
in full: up to a hundred thousand particles each, on the GPU, with a pressure
that keeps their volume. Break the dam, rock the tank, turn gravity off, or drop
a steel ball: it sinks in water, takes its time in honey, and swims in mercury.

![Water racing up the side of a rocked tank, and honey barely moving in the next](.github/assets/liquids.webp)

Wind, murk, colour, foam and ripples are sliders under *World*, and names in
Monad: `(property! "sea.wind" 19.0)` raises a gale.

## Sound from Matter

Footsteps, impacts and breaking glass are computed from what things are made of:
colour, roughness, metalness, size. Water has a synthesiser of its own, because
what one hears of water is mostly its bubbles.

<p align="center">
  <img src=".github/assets/sound.svg" width="100%" alt="The smaller the bubble, the higher its note; one drop is a strike, a closing cavity, a ringing bubble and the room's answer">
</p>

Falls, rain, surf and wading are played live from hundreds of such bubbles. Put
your head under and the world outside goes dull. With `make steam-audio`,
[Steam Audio](https://valvesoftware.github.io/steam-audio/) lets walls muffle and
rooms echo.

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
- **Work only for what is seen.** A depth pass goes first, so hidden surfaces are
  never lit. Pools, falls and tanks ask the GPU whether anything of them was
  visible, and rest when nothing was.
- **Clean edges.** Four samples per pixel, and no filter over time to smear them.
- **A camera, not a filter.** Focus, aperture, exposure and bloom work on
  scene light before it is tone mapped.

![Coloured and dispersive glass dragons beside a chess set](.github/assets/glass.webp)

### See It Work

<kbd>T</kbd> in the museum, or <kbd>v</kbd> and a letter in the editor, turns the
picture into an explanation of itself. It spreads from where you stand and leaves
the same way.

<table><tr>
<td width="50%"><img src=".github/assets/gauge.webp" width="100%" alt="The soft world in violet with a white contour for every metre of distance"><br><sub>The gauge: a line each metre, a bright one each ten</sub></td>
<td width="50%"><img src=".github/assets/pane.webp" width="100%" alt="A curved pane of glass floating in the nave, showing a map with the current room lit"><br><sub>The glass: time, memory, sound, a lens, a map</sub></td>
</tr></table>

## The Editor

<kbd>Esc</kbd> stops the museum, or any scene, and everything in it can be
changed. What you edit is what you play.

- **Select what you see.** A click takes the topmost pixel, whatever drew it, and
  <kbd>Shift</kbd> adds to what is selected. <kbd>g</kbd> and <kbd>r</kbd> move and
  turn all of it, or what is under the pointer when nothing is.
- **Everything is a property**, with a name, a control and a place in Monad.
- **See the code of a button**, change it there, and keep working.
- **Emacs manners.** Split panes, buffers, key chords and <kbd>M-x</kbd>.
  <kbd>t</kbd> writes text on the wall under the pointer.

Rigid bodies move with [Jolt](https://github.com/jrouwe/JoltPhysics), and shatter
when the blow is hard enough, unless you make them invincible.
`make libs` builds `libobsidian` for other programs, and a
[headless C API](docs/AGENT-ABI.org) renders without a window.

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

The town is [Fantasy Town](https://sketchfab.com/3d-models/fantasy-town-0db322fa7a614975b83753a37c4e7350)
by [Eh](https://sketchfab.com/Just_Eh), CC BY-NC 4.0: not for commercial use.
