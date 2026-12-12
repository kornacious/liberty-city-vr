---
name: quest-deploy
description: >-
  Use ONLY when the user explicitly requests a Quest or Pico Android APK build,
  ADB device deployment, Quest diagnostics/benchmark collection, or a fix specific
  to standalone Android headsets. Covers mandatory device privacy and APK checks.
---

# Quest / Standalone Headset Build & Deploy Runbook

> **Scope gate:** Do NOT build APKs or run ADB discovery during routine PCVR or shared-code work unless the user explicitly requested Quest validation/deployment or the task fixes Quest-specific behavior.

## 1. Mandatory Device Privacy Rules

- **Never** print, echo, log, or paste personal headset serials, device IDs, or raw `adb devices -l` output into chat, tool arguments, commit messages, or artifacts.
- Keep any resolved serial strictly inside a local shell variable within the command, and sanitize all output before it leaves the process.
- Refer to devices only as **personal Quest 3 device**, **personal Quest 2 device**, **personal Pico 4 device**, or **personal Pico 4 Pro device**.
- Never run ADB discovery or transfers in cloud execution.

## 2. Build & Deploy Workflow

1. **Build & deploy via `LibertyCli` (preferred — handles privacy sanitization & model checks automatically):**
   Create a temporary JSON request outside Git (e.g., in the scratch directory) with `Options.Target = 0` (`BuildOnly: false` to install, `BuildOnly: true` for compile-only):
   ```text
   CLI.bat run BuildAndInstall <request.json> --quiet
   ```
   Produced APK path: `<build-dir>/android/app/build/outputs/apk/debug/app-debug.apk` (or `release/app-release.apk`).
2. **Direct ADB install (only when installing an already-built APK explicitly):**
   - Resolve the single authorized Quest/Pico device into a local variable (never print the serial).
   - If multiple eligible headsets are connected, stop and ask the user which model to target without exposing identifiers.
   - Install with `install -r` only; **never** uninstall or clear app data/saves to work around signing or downgrade errors.
3. **APK & Java Verification:**
   - Java provider/variant unit tests: `CLI.bat test java`
   - Player APK ASan exclusion check: `CLI.bat tool tools/tests/test-asan-apk.ps1 -- -Apk <apk-path>` (add `-ExpectAsan` for diagnostic ASan builds).

## 3. Pre-Commit Privacy Gate

Before staging, committing, or pushing:
```text
CLI.bat privacy staged
CLI.bat privacy history
```
Keep Git privacy hooks installed via `CLI.bat privacy install-hooks`.
