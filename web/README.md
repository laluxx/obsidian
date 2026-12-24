# Web edition

The museum in WebGL 2: https://laluxx.github.io/obsidian/

The engine itself needs Vulkan mesh shaders and does not run in a browser. This is a separate renderer
(three.js) fed by the engine: `render-capture --export` writes the building, terrain, buttons, daylight and
baked light volumes, and `tools/sounds.c` plays the engine's synthesiser into one file.

- `make web` exports, compresses and bundles into `dist/`. Results are cached in `build/`.
- `node tools/build.mjs --code` rebuilds only the page's code after a full build.
- `make web-serve` serves it locally; `make web-publish` replaces the `gh-pages` branch.

Models without a known licence (`assets/new/`) are left out: only exhibits listed in `tools/models.mjs` ship.
`?test` exposes `window.museum`; `?eye=x,y,z&target=x,y,z&hour=0..3` fixes the view.
