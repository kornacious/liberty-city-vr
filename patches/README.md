# Shared re3 patch series

The `patches/` directory holds the upstream-to-port diff against public re3
commit `b050e1cc63b1869e6b514ab2f1a00ef4969e0c84`, split into disjoint
subsystem patches so diffs stay reviewable without reintroducing ordering
conflicts:

- `01-re3-core-platform.patch` — Core engine, platform, save, text, extras, math, collision, modelinfo, entities, objects.
- `02-re3-rendering-rw.patch` — Renderer (`src/renderer/`), RenderWare (`src/rw/`), and `src/fakerw/`.
- `03-re3-gameplay-vr.patch` — Gameplay, VR input, camera, peds, vehicles, weapons, and animation.
- `04-re3-audio.patch` — Audio subsystem (`src/audio/`).
- `05-render-debug-world.patch` — Render-debug world viewer hooks.

Assembly applies every `*.patch` in lexical order before copying `overlay/`
and the bundled `librw` fork. The upstream checkout is never modified. Quest,
Windows, and Linux all assemble the same engine source, with platform
differences guarded in code and services provided by the overlay.

## Maintainer Dev CLI

Use the built-in Manager CLI (`--dev`) to inspect, validate, or re-split the
patch series without external Python scripts:

```bash
dotnet run --project tools/manager -c Release -- --dev patch-status
dotnet run --project tools/manager -c Release -- --dev patch-check /path/to/re3-b050e1c
dotnet run --project tools/manager -c Release -- --dev patch-split /path/to/monolithic.patch
dotnet run --project tools/manager -c Release -- --dev doctor
```

To update the patches, export the pinned upstream source to a private scratch
tree, apply the series, make engine changes, generate a
`git diff --binary --full-index --no-renames` against the base, run
`--dev patch-split` on it, and verify with `--dev patch-check` before building.
Never include `overlay/`, `librw/`, game assets, or local generated files.
