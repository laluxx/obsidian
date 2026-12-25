# Obsidian How-to Studies

These are engine modules, not standalone Monad programs. They use live,
scene-owned engine objects and require Obsidian's embedded Monad runtime.
All Monad code lives under `monad/`; these examples live in `monad/howto/`.

These modules are short studies of the engine/Monad boundary, not generic
language exercises. Each should make one claim about ownership, policy,
lifetime, or a subsystem operation and show the smallest implementation that
makes that claim inspectable.

Examples use both the Scheme surface and the Wisp surface supported by the
embedded compiler. Use the syntax shown by the individual example; do not
translate between forms without rechecking types and effects. Keep host
capability borrows inside procedures so their ownership and lifetime are
visible. A capability API that explicitly requires module-initialization
registration (for example, keymap installation) is an exception and should
explain that lifecycle in its commentary.

The prose follows a paper-section structure: question, mechanism, assumptions
and boundary, then verification. Treat the code as the experiment and the
verification note as its evidence limit. A list returned from a frame
callback is a Monad value; it is not automatically printed or rendered.
Likewise, a visually plausible source file is not evidence of live execution.

## Core and host boundary

Monad Core defines language-level meaning; Obsidian supplies engine
capabilities. Each study should preserve that separation:

- `Effect.mon` assigns latent effect rows to function arrows. The current
  source surface cannot quantify over the effect row of a higher-order
  callback; a callback type such as `(() -> a)` denotes a pure callback.
  Obsidian's C dispatcher can invoke a retained Monad procedure, but that
  runtime fact does not establish a compiler-authorized effect contract.
  State-changing frame examples therefore need their own publication and
  dispatch evidence; do not infer static safety from the foreign callback ABI.
- `Audio.Synth` owns bounded 48 kHz PCM generation, and `Audio.Render`
  materializes finite sample lists. Obsidian validates and queues samples;
  the device callback remains native. A generated sample list is not evidence
  of playback.
- Core numeric APIs distinguish `Int` and `Float`; convert explicitly at
  boundaries. `Math.Angle` uses radians, while Obsidian's camera-angle
  bindings use degrees. Do not transfer units by name similarity.
- Frame, scene, mesh, and SDF tickets are engine-owned capabilities, not Core
  collection values. Explain their generation, lifetime, and mutation checks
  wherever a study borrows or changes them.

Each runnable how-to must state, before its code:
- its exact run command and required engine/runtime setup; a proposal must
  explicitly say that no run command is valid because its host API is absent;
- the observable behavior and any required scene, asset, input, or display;
- whether the example is runnable, blocked by a compiler/host prerequisite,
  or only proposes an API;
- what that status actually verifies. A parse/type check is not proof of a
  live host call, and successful publication is not proof of visual behavior.

Do not label an example runnable merely because it looks plausible or has
compiled in isolation. Keep the tier and the limitation next to the example,
and record the command/result when the example is exercised.

**Evidence labels** (recorded in each module's commentary):

| Label | Meaning |
|---|---|
| `PUBLISHES` | Embedded-engine publication and the stated smoke completed. Currently only `camera-policy` and `orbit-policy`. |
| `DOCUMENTS INTENT` | The source explains the intended behavior but a named compiler/host constraint blocks publication or use. Examples: `animate-mesh` (`MONAD-C0004`) and `inspect-gltf-skeleton` (`MONAD-C0005`). |
| `NOT VERIFIED` | No current end-to-end run proves the described host behavior. This is not a success claim. |
| `PROPOSED API` | Required host binding does not exist. `text-print` and `scene-load` are interface designs, not runnable programs. |

`audio-play` has a native PCM validation path, but its Monad-module publication
and audible device output are not verified. `editor-plugin` mirrors
`monad/obsidian/editor.mon`; that reference does not prove that the tutorial
loads as a live plugin. `snake` is a head/food prototype, not a complete game;
the `MONADC-API-REQUESTS.org` entry records an earlier annotated callback
mismatch, then narrows it for the untyped source form. Neither result proves
that this exact module publishes through Obsidian.
The latest `sdf-sculpt` headless attempt also failed before evaluation because
the engine could not create an environment snapshot; its visual composition
has not been observed.

## Jolt physics

Obsidian exposes the Jolt capabilities currently implemented by its
scene-owned rigid-body bridge. Monad borrows a live mesh handle; it never sees
a Jolt pointer or body ID. `physics-ready?` reports whether Jolt is available.
`mesh-physics-configure!` replaces that mesh's body using its bounds and
transform; collider `0` removes it, `1` creates a box, and `2` a sphere.
Mass `0` creates a static body; positive mass creates a dynamic body.
Configuration validates mass as finite in `[0, 1e9]` and friction/restitution
in `[0,1]`, and restores the previous configuration if Jolt cannot create the
replacement body.

| Monad binding | Signature | Behavior |
|---|---|---|
| `physics-ready?` | `() -> Bool` | Jolt PhysicsSystem availability. |
| `mesh-collider-type`, `mesh-mass`, `mesh-friction`, `mesh-restitution` | `(mesh) -> Int/Float` | Read scene-owned collider configuration. |
| `mesh-toughness`, `mesh-toughness!` | `(mesh) -> Float` / `(mesh joules)` | Energy of a blow that breaks it; `0` is invincible, the default. |
| `mesh-shatter!`, `mesh-mend!` | `(mesh) -> Bool` | Break it now, or make it whole again. |
| `mesh-physics-body?` | `(mesh) -> Bool` | True when the mesh currently has a Jolt body. |
| `mesh-physics-configure!` | `(mesh collider mass friction restitution)` | Rebuild box/sphere/no collider; `0` mass is static, positive mass dynamic. |
| `mesh-physics-friction!`, `mesh-physics-restitution!` | `(mesh value)` | Change the stored coefficient and its live body when present; value in `[0,1]`. |
| `mesh-physics-active?`, `mesh-physics-active!` | `(mesh)` / `(mesh Bool)` | Read or set active state; activation applies to dynamic bodies. |
| `mesh-physics-sensor?`, `mesh-physics-sensor!` | `(mesh)` / `(mesh Bool)` | Read or set Jolt sensor mode. |
| `mesh-linear-velocity-x/y/z` | `(mesh) -> Float` | Read linear velocity in meters/second. |
| `mesh-angular-velocity-x/y/z` | `(mesh) -> Float` | Read angular velocity in radians/second. |
| `mesh-linear-velocity!`, `mesh-angular-velocity!` | `(mesh x y z)` | Set dynamic-body velocity; units as above. |
| `mesh-apply-force!`, `mesh-apply-impulse!` | `(mesh x y z)` | Apply newtons or newton-seconds to a dynamic body. |
| `mesh-apply-torque!`, `mesh-apply-angular-impulse!` | `(mesh x y z)` | Apply torque or angular impulse to a dynamic body. |
| `mesh-gravity-factor`, `mesh-gravity-factor!` | `(mesh)` / `(mesh value)` | Read or set body gravity multiplier; negative values invert gravity. |
| `mesh-motion-quality`, `mesh-motion-quality!` | `(mesh)` / `(mesh 0-or-1)` | `0` discrete, `1` linear-cast motion quality. |
| `physics-gravity-x/y/z` | `() -> Float` | Read world gravity in meters/second². |
| `physics-gravity!` | `(x y z)` | Set world gravity in meters/second². |
| `physics-body-create!` | `(shape px py pz dx dy dz mass friction restitution)` | Create a standalone sphere (`shape=1`, `dx=radius`) or box (`shape=2`, XYZ half-extents). `mass=0` is static. Returns an opaque engine-owned body handle. |
| `sphere` | `(sphere :radius r [:position (list x y z)] [:mass m] [:friction f] [:restitution r])` | Keyword constructor for a standalone sphere. `:radius` is required; omitted position is the origin, mass defaults to `1.0`, friction to `0.45`, restitution to `0.15`. |
| `box` | `(box :half-extents (list x y z) [:position (list x y z)] [:mass m] [:friction f] [:restitution r])` | Keyword constructor for a standalone box. `:half-extents` is required and means half-size on each axis; other defaults match `sphere`. |
| `physics-point-overlap?` | `(x y z) -> Bool` | Language helper; true when `physics-point-overlap-count` finds one or more shape results. |
| `physics-body-x/y/z`, `physics-body-vx/vy/vz` | `(body) -> Float` | Read position in meters or linear velocity in meters/second. |
| `physics-body-position!`, `physics-body-velocity!` | `(body x y z)` | Teleport or set dynamic-body velocity. |
| `physics-body-apply-force!`, `physics-body-apply-impulse!` | `(body x y z)` | Apply force in newtons or impulse in newton-seconds. |
| `physics-body-apply-torque!`, `physics-body-apply-angular-impulse!` | `(body x y z)` | Apply torque or angular impulse to a dynamic body. |
| `physics-body-active?`, `physics-body-active!` | `(body)` / `(body Bool)` | Read or change activation; writes require dynamic bodies. |
| `physics-body-destroy!` | `(body)` | Destroy an engine-owned standalone body and invalidate its Monad handle. |
| `physics-raycast-hit?` | `(ox oy oz dx dy dz max-distance) -> Bool` | True when a finite ray hits any physics body. Direction is normalized by the host. |
| `physics-raycast-distance` | `(ox oy oz dx dy dz max-distance) -> Float` | Nearest hit distance in meters, or `-1.0` on a miss. |
| `physics-point-overlap-count` | `(x y z) -> Int` | Count Jolt point-overlap shape results; compound subshapes may yield multiple results for a body. |

Body operations that need simulation state reject meshes without a live body;
velocity, force, impulse and activation writes also require a dynamic body.
Mesh configuration and world gravity are engine writes and are forbidden
during Monad publication. The engine advances Jolt from its normal frame
loop and copies dynamic-body transforms back to scene meshes.

Monad can also create engine-owned standalone sphere and box bodies, inspect
their position/velocity, teleport them, apply force/impulse/torque, manage
activation and destroy them. Handles are opaque and invalid after destroy or
Jolt subsystem reinitialization. `physics-raycast-hit?` and
`physics-raycast-distance` perform nearest-hit finite ray queries; a miss
returns false or -1.0. `physics-point-overlap-count` queries a world-space
point and reports matching shape results; one compound body can contribute
multiple subshape results. These standalone bodies are simulated but not rendered
or attached to scene meshes. Contact event handlers, joints/constraints,
shape casts, soft bodies, vehicles, arbitrary collision layers, and direct
simulation stepping remain unexposed. `jolt-physics-language.mon` demonstrates
standalone construction, controls, and ray queries; `physics.mon` supplies the
Glemax-inspired constructors and lexical/command macros.
`jolt-physics-bodies.mon` shows scene-mesh collider setup and placement;
`jolt-physics-controls.mon` covers mesh velocity, force, impulses, activation,
sensors, friction/restitution, gravity factor and motion quality.
`physics.mon` provides Scheme-style `sphere` and `box` constructors. Their
keyword parsing runs in the host physics bridge rather than in nested Monad
list helpers, because the live compiler does not reliably preserve keyword
values through those helper calls. The `make test-headless-editor-keymaps`
contract passes arbitrary option order, defaults, single evaluation,
required-option checks, duplicate/unknown rejection, and body position and
overlap assertions in the embedded host. This verifies the live-editor
constructor path; it does not independently exercise the static embedding
API's equivalent option callbacks.
The raw `physics-body-create!` positional binding remains available for
low-level callers; the positional `physics-sphere!` and `physics-box!` helpers
were removed. The existing Jolt host contract covers other standalone-body
operations, including destroy invalidation and raycast distance; it does not
prove the keyword constructors work.

`monad check` alone does not exercise host bindings; standalone linking
reports host callbacks as unresolved. In this checkout, the available
standalone checker also stops in `core/prelude/Spirv.mon` before reaching an
engine tutorial. A successful C build is not proof that Monad can call a
binding. The tier label must match reproducible evidence; do not generalize
one successful boot to other examples.

## Reproducing a verified module

```sh
./obsidian --eval-file monad/howto/camera-policy.mon --frames 2 \
  --output /tmp/camera.rgba --agent-report /tmp/camera.json \
  --width 320 --height 200
./obsidian --eval-file monad/howto/orbit-policy.mon --frames 2 \
  --output /tmp/orbit.rgba --agent-report /tmp/orbit.json \
  --width 320 --height 200
```

Both commands completed through the embedded engine and wrote a headless
image and report. `--eval-file` does not load arbitrary glTF scenes or return
arbitrary Monad values, so it cannot prove scene-dependent behavior.

For an interactive boot module, the engine invocation pattern is:

```sh
OBSIDIAN_MONAD_BOOT=monad/howto/MODULE.mon ./obsidian
```

This is a launch pattern, not a claim that every module publishes. Check the
module's verification note first. A custom root module replaces the default
camera/orbit policy; modules that need meshes require a scene loaded in the
editor. `OBSIDIAN_MONAD_EDITOR_BOOT` selects the editor-plugin path and is
distinct from root-module boot.

For these headless commands, success means the selected scalar module
published, completed the requested frames, and produced the RGBA image and
JSON report. It does not prove frame callbacks, editor input, audio output,
or scene-dependent behavior. Those require their own host-level scenario.

## Study map

| Study | Modules | Main question |
|---|---|---|
| Camera policy and motion | `camera-policy`, `orbit-policy`, `camera-fly`, `camera-state`, `gltf-orbit-360` | Which camera behavior is scalar policy, and which requires a live frame, camera, or loaded glTF? |
| Mesh and material ownership | `animate-mesh`, `mesh-reads`, `mesh-visibility`, `transform-place`, `material-reads`, `material-paint`, `material-on-mesh`, `material-preset-cycle`, `asset-inspect` | Which values are borrowed views, direct mutations, or independent scene-owned material snapshots? |
| Scene and glTF structure | `scene-stats`, `node-tree`, `gltf-nodes`, `inspect-gltf-skeleton`, `scene-load` | How do scene indices, hierarchy handles, node overlays, skeleton metadata, and loading requests differ? |
| Jolt physics | `jolt-physics-bodies`, `jolt-physics-controls`, `jolt-physics-language` | How does Monad configure scene colliders, create standalone bodies, apply forces, and query finite rays without owning native body handles? |
| SDF editing | `sdf-sculpt`, `sdf-pick-edit`, `sdf-gesture`, `sdf-appearance`, `sdf-reads` | How are primitive tickets, inspection, edit grouping, and appearance transfer mediated by the host? `sdf-sculpt` is the visual composition; the others isolate editing contracts. |
| Render policy | `render-quality`, `render-toggles` | Which renderer settings can be requested at runtime, and what host checks guard reconfiguration? |
| Input and editor | `input-observe`, `input-keys`, `key-command`, `editor-plugin`, `editor-frames` | Which responsibilities remain in C when Monad owns command or interaction policy? |
| Filesystem input | `filesystem-input.org` | How does the native file tree accept keyboard search, preserve a selected match, and dispatch file activation? |
| Runtime evidence | `frame-telemetry`, `frame-scope`, `dispatch-watch`, `publish-telemetry`, `native-catalog`, `effect-gate`, `reload-self` | What do lifetimes, counters, staging, and reload status actually establish? |
| Cross-subsystem and proposals | `audio-play`, `text-print`, `snake` | Where are audio effects generated, what host surface is missing, and what remains only a game prototype? |

The module commentary gives prerequisites and the exact verification
boundary; the table is a navigation map, not a blanket runnable claim.

`gltf-joint-count` counts joint entries per skin; it does not deduplicate
repeated node IDs across skins. A live instance without skin metadata returns
zero. A stale foreign instance is rejected. The corresponding tutorial is
currently blocked at the compiler's QTT resource-certificate gate.

No binding exposes custom shader uniforms, shader compilation, or pipeline
mutation. The transform example animates a mesh; it does not animate shader
code. Audio.Synth currently provides bounded sine notes and a two-octave
typing instrument; waveform selection, envelopes, and polyphony are future
core API extensions.
