# Liberty City VR Launcher — Third-Party Notices

The Liberty City VR Launcher (`tools/manager`, `LibertyVRLauncher`) is a .NET 10
Avalonia desktop application. It shares `LibertyCore` (`tools/core`) and uses
the same Avalonia Fluent UI stack as `LibertySetup` (`tools/setup`):

- **Avalonia** (`Avalonia.Desktop`, `Avalonia.Themes.Fluent` 12.1.6) — MIT License.
- **SkiaSharp** / **HarfBuzzSharp** / **MicroCom.Runtime** / **Tmds.DBus.Protocol** —
  Transitive dependencies locked in `packages.lock.json` under their respective
  permissive open-source licenses (MIT / BSD / Apache-2.0).

Self-contained publishes include the .NET 10 runtime (MIT License).
See the repository root `NOTICE.md` for full third-party attribution across the
entire Liberty City VR project.
