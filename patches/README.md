# Shared re3 patch series

The `patches/` directory holds the upstream-to-port diff against public re3
commit `b050e1cc63b1869e6b514ab2f1a00ef4969e0c84`. The base port is split into
four disjoint subsystem patches (`01`–`04`) so diffs stay reviewable without
base ordering conflicts, followed by optional layered feature patches (`05+`):

- `01-re3-core-platform.patch` — Core engine, platform, save, text, extras, math, collision, modelinfo, entities, objects.
- `02-re3-rendering-rw.patch` — Renderer (`src/renderer/`), RenderWare (`src/rw/`), and `src/fakerw/`.
- `03-re3-gameplay-vr.patch` — Gameplay, VR input, camera, peds, vehicles, weapons, and animation.
- `04-re3-audio.patch` — Audio subsystem (`src/audio/`).
- `05-render-debug-world.patch` — Layered render-debug world viewer hooks applied on top of `01`–`04`.
- `06-multiplayer-world.patch` — Layered V3 distributed multiplayer & shared `WorldSession` engine hooks applied on top of `01`–`05`.

Assembly applies every `*.patch` in lexical order before copying `overlay/`
and the bundled `librw` fork. The upstream checkout is never modified. Quest,
Windows, and Linux all assemble the same engine source, with platform
differences guarded in code and services provided by the overlay.

## Maintainer Dev CLI

Use `LibertyCli` (`CLI.bat` / `./CLI.sh` or `tools/cli`) to inspect, validate, or re-split the
patch series without external Python scripts:

```bash
dotnet run --project tools/cli -c Release -- --dev patch-status
dotnet run --project tools/cli -c Release -- --dev patch-check /path/to/re3-b050e1c
dotnet run --project tools/cli -c Release -- --dev patch-split /path/to/monolithic.patch
dotnet run --project tools/cli -c Release -- --dev doctor
```

To update the base patches (`01`–`04`), export the pinned upstream source to a private scratch
tree, apply the series, make engine changes, generate a
`git diff --binary --full-index --no-renames` against the base, run
`--dev patch-split` on it (removing or re-extracting layered patches like
`05-render-debug-world.patch` if their hunks were included in the diff), and
verify with `--dev patch-check` before building.
Never include `overlay/`, `librw/`, game assets, or local generated files.
