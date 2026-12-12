---
name: re3-patch-workflow
description: >-
  Use when inspecting or editing files under patches/*.patch or overlay/,
  checking patch overlaps, verifying clean patch application against upstream re3,
  splitting monolithic diffs, or assembling a patched re3 tree.
---

# re3 Patch & Overlay Workflow

## 1. Repository Layout

- **Upstream base**: clean `re3` checkout at pinned commit `b050e1cc63b1869e6b514ab2f1a00ef4969e0c84` (stored locally in the workplace, e.g., `<workplace>/re3-public-b050e1c`).
- **Subsystem patches** (`patches/*.patch`, applied in filename order, **LF line endings strictly required**):
  - `01-re3-core-platform.patch` — core engine & platform hooks
  - `02-re3-rendering-rw.patch` — rendering & RenderWare integration
  - `03-re3-gameplay-vr.patch` — VR gameplay, controls, HUD, physics
  - `04-re3-audio.patch` — audio subsystem patches
  - `05-render-debug-world.patch` — render-debug viewer hooks
- **Port-owned files**: `overlay/` (shared C++/VR/Android/desktop code and shaders) and `librw/` (bundled Vulkan RenderWare fork). Prefer adding new code under `overlay/` instead of growing `patches/*.patch`.

## 2. Core Commands

```text
CLI.bat dev patch-status                    # file counts, sizes, and overlap check
CLI.bat dev patch-show <file> [--list]      # extract diff hunks for one re3 file (avoids reading 250+ KB patches)
CLI.bat dev patch-check <re3-checkout>      # clean git apply check in temp copy
CLI.bat assemble <re3-checkout> <out-dir>   # assemble patched re3 + overlay + librw
CLI.bat dev patch-split <monolithic.patch>  # split a unified diff into 01..04
```

## 3. Validation Rules

- Always run `CLI.bat dev patch-status` after modifying any `.patch` file to ensure **0 base overlaps**.
- Run `CLI.bat dev patch-check <re3-checkout>` (or `CLI.bat test patches --re3 <re3-checkout>`) before finishing patch edits to confirm LF endings and clean application.
- Never modify the upstream `re3-public-*` checkout directly; always work in a fresh assembled tree or copy.
- Standalone C++17 tests in `tools/tests/CMakeLists.txt` (`CLI.bat test host`) need no assembled tree. Extraction-based tests (`CLI.bat tool <name> -- -StageRoot <assembled-tree>`) require a freshly assembled tree.
