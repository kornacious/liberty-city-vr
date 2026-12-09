using System.IO.Compression;
using LibertyManager;

internal static class SetupChecks
{
    private static void Require(bool condition, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(condition))] string? assertion = null)
    {
        if (!condition) throw new Exception("Setup assertion failed: " + assertion);
    }

    private static async Task Reject<T>(Func<Task> action) where T : Exception
    {
        try { await action(); }
        catch (T) { return; }
        throw new Exception("Expected " + typeof(T).Name);
    }

    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        var repository = Path.Combine(root, "setup-kit");
        var workplace = Path.Combine(root, "setup-work");
        var settings = new ManagerSettings { Repository = repository, Workplace = workplace, AllowToolDownloads = false };
        using var log = new PrivateLog();
        var runner = new ProbeRunner();
        await test("Setup rejects changed Upstate archives and supports supplied or verified cached files", async () =>
        {
            var directory = Directory.CreateDirectory(Path.Combine(workplace, "mods")).FullName;
            var archive = Path.Combine(directory, "upstate-liberty-1.1.2.7z");
            var supplied = Path.Combine(root, "UL.7z");
            File.WriteAllText(supplied, "archive fixture");
            var mod = CuratedMods.Upstate with { Bytes = new FileInfo(supplied).Length, Sha256 = Digests.Sha256(supplied) };
            var mods = new CuratedMods(settings, runner, log);
            await Reject<IOException>(() => Task.Run(() => mods.CheckSetupArchive(mod, null)));
            Directory.CreateDirectory(Path.Combine(directory, "upstate-liberty-1.1.2"));
            Require(mods.CheckSetupArchive(mod, supplied));
            File.Copy(supplied, archive);
            Require(mods.CheckSetupArchive(mod, null));
            File.WriteAllText(supplied, "changed");
            await Reject<InvalidDataException>(() => Task.Run(() => mods.CheckSetupArchive(mod, supplied)));
            Require(File.ReadAllText(supplied) == "changed");
        });
        await test("Bundled Xbox converter uses host package, verified checksum and both self-tests", async () =>
        {
            var folder = Directory.CreateDirectory(Path.Combine(repository, "Setup/tools", SetupKitTools.HostRid)).FullName;
            var converter = Path.Combine(folder, OperatingSystem.IsWindows() ? "xbox-convert.exe" : "xbox-convert");
            Require(SetupKitTools.XboxConverter(repository) is null);
            File.WriteAllText(converter, "converter fixture");
            await Reject<InvalidDataException>(() => Task.Run(() => SetupKitTools.XboxConverter(repository)));
            File.WriteAllText(converter + ".sha256", Digests.Sha256(converter));
            Require(SetupKitTools.XboxConverter(repository) == converter);
            runner.Working.Add(converter);
            await SetupKitTools.TestXboxConverter(runner, converter, default);
            Require(runner.Calls.TakeLast(2).SequenceEqual(["--self-test", "--head-uv-test"]));
            File.AppendAllText(converter, "changed");
            await Reject<InvalidDataException>(() => Task.Run(() => SetupKitTools.XboxConverter(repository)));
        });
        await test("Setup FFmpeg handles missing or broken tools, disabled downloads and cached retry", async () =>
        {
            var configured = Path.Combine(root, "configured-ffmpeg");
            File.WriteAllText(configured, "broken fixture");
            var tools = new FfmpegTools(settings with { Ffmpeg = configured }, runner, log);
            await Reject<IOException>(() => tools.Check(default));
            var downloadsEnabled = new FfmpegTools(settings with { AllowToolDownloads = true, Ffmpeg = configured }, runner, log);
            Require(!await downloadsEnabled.Check(default));
            var package = "ffmpeg-n9.1-7-gb19b76de55-" + (OperatingSystem.IsWindows() ? "win64" : "linux64") + "-lgpl-9.1";
            var bin = Directory.CreateDirectory(Path.Combine(workplace, ".tools", package, "bin")).FullName;
            var suffix = OperatingSystem.IsWindows() ? ".exe" : "";
            var ffmpeg = Path.Combine(bin, "ffmpeg" + suffix);
            var ffprobe = Path.Combine(bin, "ffprobe" + suffix);
            foreach (var path in new[] { ffmpeg, ffprobe })
            {
                File.WriteAllText(path, "working fixture");
                runner.Working.Add(path);
            }
            Require(await tools.Check(default));
            var resolved = await tools.Resolve(default);
            Require(resolved.Ffmpeg == ffmpeg && resolved.Ffprobe == ffprobe);
            runner.Working.Add(configured);
            Require((await tools.Resolve(default)).Ffmpeg == configured);
            runner.Working.Remove(ffprobe);
            var downloads = Directory.CreateDirectory(Path.Combine(workplace, ".downloads")).FullName;
            File.WriteAllText(Path.Combine(downloads, package + (OperatingSystem.IsWindows() ? ".zip" : ".tar.xz")), "invalid archive");
            await Reject<InvalidDataException>(() => tools.Resolve(default));
            using var cancelled = new CancellationTokenSource();
            cancelled.Cancel();
            await Reject<OperationCanceledException>(() => tools.Resolve(cancelled.Token));
        });
        await test("Setup Quest activation requires a full dual-engine APK", async () =>
        {
            var path = Path.Combine(root, "setup-apk-fixture.apk");
            using (var archive = ZipFile.Open(path, ZipArchiveMode.Create))
            using (var engine = archive.CreateEntry("lib/arm64-v8a/liblibertyvr.so").Open())
                engine.WriteByte(1);
            await Reject<InvalidDataException>(() => Task.Run(() => Workflows.RequireUpstateApk(path)));
            using (var archive = ZipFile.Open(path, ZipArchiveMode.Update))
                foreach (var name in new[] { "classic", "upstate" })
                {
                    using var engine = archive.CreateEntry($"lib/arm64-v8a/liblibertyvr_{name}.so").Open();
                    engine.WriteByte(1);
                }
            Workflows.RequireUpstateApk(path);
        });
        await test("Portable PCVR Setup copies a legacy install, recovers interrupted publication and relocates", async () =>
        {
            var kit = Path.Combine(root, "portable-kit");
            var host = PcvrWorkflow.HostTarget;
            var suffix = OperatingSystem.IsWindows() ? ".exe" : "";
            var bundle = Directory.CreateDirectory(Path.Combine(kit, "PCVR", SetupKitTools.HostRid, "app")).FullName;
            var legacy = Path.Combine(root, "portable-legacy");
            var oldApp = Directory.CreateDirectory(Path.Combine(legacy, "app", "current")).FullName;
            var oldData = Directory.CreateDirectory(Path.Combine(legacy, "data")).FullName;
            var oldUser = Directory.CreateDirectory(Path.Combine(legacy, "user", "userfiles")).Parent!.FullName;
            var install = Path.GetFullPath(Path.Combine(root, "portable-installed"));
            var android = Directory.CreateDirectory(Path.Combine(kit, "overlay/android/app/src/main/assets")).FullName;
            Directory.CreateDirectory(Path.Combine(kit, "patches"));
            Directory.CreateDirectory(Path.Combine(kit, "overlay/gamefiles"));
            File.WriteAllText(Path.Combine(kit, "overlay/android/app/build.gradle.kts"), "");
            File.WriteAllText(Path.Combine(android, "vehicle_placements.bundled.ini"), "bundled");
            foreach (var notice in new[] { "LICENSE", "NOTICE.md" }) File.WriteAllText(Path.Combine(kit, notice), notice);
            var required = OperatingSystem.IsWindows()
                ? new[] { "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE" }
                : new[] { "libopenxr_loader.so.1", "desktop-backend.txt", "libSDL3.so.0", "libavformat.so.63",
                    "libavcodec.so.63", "libavutil.so.61", "libswresample.so.7", "dependency-notices/SDL_LICENSE.txt",
                    "dependency-notices/FFMPEG_LICENSE.txt", "dependency-notices/config.mak" };
            foreach (var app in new[] { bundle, oldApp })
                foreach (var name in required.Concat(["libertyvr-game" + suffix, "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt"]))
                {
                    var path = Path.Combine(app, name);
                    Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                    File.WriteAllText(path, name);
                }
            File.WriteAllText(Path.Combine(oldApp, "libertyvr-pcvr" + suffix), "");
            PcvrBuilds.WritePaths(oldApp, oldApp, oldData, oldUser);
            foreach (var mode in new[] { "classic", "upstate" }) File.WriteAllText(Path.Combine(bundle, PcvrMods.PortableEngine(host, mode)), "");
            File.WriteAllText(Path.Combine(bundle, PcvrMods.Capabilities), "upstate-liberty/1\nportable-engine/1\n");
            File.WriteAllText(Path.Combine(oldData, ".libertyvr-pcvr-data"), "");
            File.WriteAllText(Path.Combine(oldData, "vr_settings.ini"), "saved preference");
            File.WriteAllText(Path.Combine(oldUser, "userfiles/save.b"), "saved game");
            foreach (var name in VariantInstaller.Required)
            {
                var path = Path.Combine(oldData, "variants/pc", name);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, name);
            }
            VariantInstaller.Seal(Path.Combine(oldData, "variants/pc"), "pc");
            var setup = new SetupInstaller(settings with { Repository = kit, PcvrInstallDirectory = oldApp, LinuxPcvrInstallDirectory = oldApp }, log);
            var selection = new SetupSelection(host, null, null, InstallRoot: install, LegacyInstall: legacy);
            var attempts = await Task.WhenAll(
                Task.Run(() => setup.Install(selection, null, default)),
                Task.Run(() => setup.Install(selection, null, default)));
            Require(attempts.Count(attempt => attempt.Status == InstallStatus.Installed) == 1);
            var result = attempts.Single(attempt => attempt.Status == InstallStatus.Installed);
            if (result is not { Status: InstallStatus.Installed, Built: false } || result.InstallFolder != install)
                throw new Exception(result.Message);
            Require(Directory.GetDirectories(install).Select(Path.GetFileName).Order().SequenceEqual(["app", "data", "launcher", "user"]));
            Require(result.LauncherDirectory == Path.Combine(install, "launcher"));
            Require(File.Exists(Path.Combine(install, "launcher", LauncherProfile.FileName)));
            var parentScript = Path.Combine(install, host == GameTarget.LinuxPcvr ? "LAUNCHER.sh" : "LAUNCHER.bat");
            Require(File.Exists(parentScript) && File.ReadAllText(parentScript).Contains("launcher", StringComparison.Ordinal));
            var deployedProfile = LauncherProfiles.Load(Path.Combine(install, "launcher"));
            Require(deployedProfile.Mode == LauncherMode.PcvrPortable && deployedProfile.InstallRoot == install);
            Require(File.ReadAllText(Path.Combine(install, "user/configs/vr_settings.ini")) == "saved preference");
            Require(File.ReadAllText(Path.Combine(install, "user/userfiles/save.b")) == "saved game");
            Require(File.Exists(Path.Combine(oldData, "vr_settings.ini")) && !File.Exists(Path.Combine(install, "data/vr_settings.ini")));
            var scratch = Directory.CreateDirectory(Path.Combine(install, "tools")).FullName;
            File.WriteAllText(Path.Combine(scratch, ".setup-owned"), host.ToString());
            File.WriteAllText(Path.Combine(scratch, "publishing"), "");
            File.WriteAllText(Path.Combine(scratch, "moving-app"), "");
            Directory.CreateDirectory(Path.Combine(scratch, "previous"));
            Directory.CreateDirectory(Path.Combine(scratch, "incoming"));
            Directory.Move(Path.Combine(install, "app"), Path.Combine(scratch, "previous/app"));
            Directory.CreateDirectory(Path.Combine(install, "app"));
            var update = await setup.Install(selection with { LegacyInstall = null }, null, default);
            if (update.Status != InstallStatus.Installed) throw new Exception(update.Message);
            Require(!Directory.Exists(scratch) && File.ReadAllText(Path.Combine(install, "user/userfiles/save.b")) == "saved game");
            var relocated = Path.GetFullPath(Path.Combine(root, "portable-relocated"));
            Directory.Move(install, relocated);
            Require(PcvrBuilds.ReadPaths(Path.Combine(relocated, "app")) ==
                (Path.Combine(relocated, "data"), Path.Combine(relocated, "user")));
            var relocatedProfile = LauncherProfiles.Load(Path.Combine(relocated, "launcher"));
            Require(relocatedProfile.Mode == LauncherMode.PcvrPortable && relocatedProfile.InstallRoot == relocated);
        });
        await test("Portable PCVR update preserves personal configs, merges split-brain vr_settings.ini, and refreshes bundled placements", async () =>
        {
            var kit = Path.Combine(root, "merge-kit");
            var host = PcvrWorkflow.HostTarget;
            var suffix = OperatingSystem.IsWindows() ? ".exe" : "";
            var bundle = Directory.CreateDirectory(Path.Combine(kit, "PCVR", SetupKitTools.HostRid, "app")).FullName;
            var install = Path.GetFullPath(Path.Combine(root, "merge-installed"));
            var android = Directory.CreateDirectory(Path.Combine(kit, "overlay/android/app/src/main/assets")).FullName;
            Directory.CreateDirectory(Path.Combine(kit, "patches"));
            Directory.CreateDirectory(Path.Combine(kit, "overlay/gamefiles"));
            File.WriteAllText(Path.Combine(kit, "overlay/android/app/build.gradle.kts"), "");
            File.WriteAllText(Path.Combine(android, "vehicle_placements.bundled.ini"), "[Placement]\nVersion=2\n");
            foreach (var notice in new[] { "LICENSE", "NOTICE.md" }) File.WriteAllText(Path.Combine(kit, notice), notice);
            var required = OperatingSystem.IsWindows()
                ? new[] { "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE" }
                : new[] { "libopenxr_loader.so.1", "desktop-backend.txt", "libSDL3.so.0", "libavformat.so.63",
                    "libavcodec.so.63", "libavutil.so.61", "libswresample.so.7", "dependency-notices/SDL_LICENSE.txt",
                    "dependency-notices/FFMPEG_LICENSE.txt", "dependency-notices/config.mak" };
            foreach (var name in required.Concat(["libertyvr-game" + suffix, "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt"]))
            {
                var path = Path.Combine(bundle, name);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, name);
            }
            foreach (var mode in new[] { "classic", "upstate" }) File.WriteAllText(Path.Combine(bundle, PcvrMods.PortableEngine(host, mode)), "");
            File.WriteAllText(Path.Combine(bundle, PcvrMods.Capabilities), "upstate-liberty/1\nportable-engine/1\n");

            var appDir = Directory.CreateDirectory(Path.Combine(install, "app")).FullName;
            File.WriteAllText(Path.Combine(appDir, ".portable-pcvr"), host.ToString());
            var dataDir = Directory.CreateDirectory(Path.Combine(install, "data")).FullName;
            var userDir = Directory.CreateDirectory(Path.Combine(install, "user")).FullName;
            var configsDir = Directory.CreateDirectory(Path.Combine(userDir, "configs")).FullName;
            Directory.CreateDirectory(Path.Combine(userDir, "userfiles"));
            foreach (var name in VariantInstaller.Required)
            {
                var path = Path.Combine(dataDir, "variants/pc", name);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, name);
            }
            VariantInstaller.Seal(Path.Combine(dataDir, "variants/pc"), "pc");

            var userSettings = Path.Combine(configsDir, "vr_settings.ini");
            var straySettings = Path.Combine(dataDir, "vr_settings.ini");
            File.WriteAllText(userSettings, "[VR]\nModelSet = 1\nTriPackVehicles = 1\n");
            File.SetLastWriteTimeUtc(userSettings, new DateTime(2026, 1, 1, 0, 0, 0, DateTimeKind.Utc));
            File.WriteAllText(straySettings, "[VR]\nTurnSensitivityPercent = 140\nSnapTurnAngleDegrees = 45\n");
            File.SetLastWriteTimeUtc(straySettings, new DateTime(2026, 1, 2, 0, 0, 0, DateTimeKind.Utc));
            File.WriteAllText(Path.Combine(configsDir, "vehicle_placements.template.ini"), "user-template");
            File.WriteAllText(Path.Combine(configsDir, "vehicle_placements.personal.ini"), "user-personal");
            File.WriteAllText(Path.Combine(configsDir, "radio_board.ini"), "user-radio");
            File.WriteAllText(Path.Combine(configsDir, "vr_input_profiles.ini"), "user-profiles");
            File.WriteAllText(Path.Combine(dataDir, "vehicle_placements.bundled.ini"), "[Placement]\nVersion=1\n");

            var setup = new SetupInstaller(settings with { Repository = kit }, log);
            var update = await setup.Install(new(host, null, null, InstallRoot: install), null, default);
            if (update.Status != InstallStatus.Installed) throw new Exception(update.Message);
            var mergedText = File.ReadAllText(userSettings);
            Require(mergedText.Contains("ModelSet = 1") && mergedText.Contains("TriPackVehicles = 1"));
            Require(mergedText.Contains("TurnSensitivityPercent = 140") && mergedText.Contains("SnapTurnAngleDegrees = 45"));
            Require(File.Exists(userSettings + ".pre-merge.bak") && !File.Exists(straySettings));
            Require(File.ReadAllText(Path.Combine(dataDir, "vehicle_placements.bundled.ini")) == "[Placement]\nVersion=2\n");
            Require(File.ReadAllText(Path.Combine(configsDir, "vehicle_placements.template.ini")) == "user-template");
            Require(File.ReadAllText(Path.Combine(configsDir, "vehicle_placements.personal.ini")) == "user-personal");
            Require(File.ReadAllText(Path.Combine(configsDir, "radio_board.ini")) == "user-radio");
            Require(File.ReadAllText(Path.Combine(configsDir, "vr_input_profiles.ini")) == "user-profiles");
        });
        await test("Portable PCVR Setup skips verified variants, refreshes port assets, repairs corrupted files, and blocks corrupt update without source", async () =>
        {
            var kit = Path.Combine(root, "verify-kit");
            var host = PcvrWorkflow.HostTarget;
            var suffix = OperatingSystem.IsWindows() ? ".exe" : "";
            var bundle = Directory.CreateDirectory(Path.Combine(kit, "PCVR", SetupKitTools.HostRid, "app")).FullName;
            var install = Path.GetFullPath(Path.Combine(root, "verify-installed"));
            var retail = Path.Combine(root, "verify-retail");
            var android = Directory.CreateDirectory(Path.Combine(kit, "overlay/android/app/src/main/assets")).FullName;
            Directory.CreateDirectory(Path.Combine(kit, "patches"));
            Directory.CreateDirectory(Path.Combine(kit, "overlay/gamefiles/models/vrhands"));
            File.WriteAllText(Path.Combine(kit, "overlay/android/app/build.gradle.kts"), "");
            File.WriteAllText(Path.Combine(android, "vehicle_placements.bundled.ini"), "bundled-v1");
            File.WriteAllText(Path.Combine(kit, "overlay/gamefiles/models/vrhands/BigHandLeft.uxrh"), "hand-v1");
            foreach (var notice in new[] { "LICENSE", "NOTICE.md" }) File.WriteAllText(Path.Combine(kit, notice), notice);
            var required = OperatingSystem.IsWindows()
                ? new[] { "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE" }
                : new[] { "libopenxr_loader.so.1", "desktop-backend.txt", "libSDL3.so.0", "libavformat.so.63",
                    "libavcodec.so.63", "libavutil.so.61", "libswresample.so.7", "dependency-notices/SDL_LICENSE.txt",
                    "dependency-notices/FFMPEG_LICENSE.txt", "dependency-notices/config.mak" };
            foreach (var name in required.Concat(["libertyvr-game" + suffix, "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt"]))
            {
                var path = Path.Combine(bundle, name);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path, name);
            }
            foreach (var mode in new[] { "classic", "upstate" }) File.WriteAllText(Path.Combine(bundle, PcvrMods.PortableEngine(host, mode)), "");
            File.WriteAllText(Path.Combine(bundle, PcvrMods.Capabilities), "upstate-liberty/1\nportable-engine/1\n");
            foreach (var asset in Workflows.PortAssets(true))
            {
                var p = Paths.Child(kit, "overlay/gamefiles/" + asset);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                if (!File.Exists(p)) File.WriteAllText(p, "port-" + asset);
            }
            File.WriteAllText(Path.Combine(kit, "PCVR", SetupKitTools.HostRid, PortablePortAssets.Manifest), "{}");

            var retailDirs = new[] { "data", "TEXT", "anim", "models", "movies", "Audio" }
                .ToDictionary(d => d, d => Directory.CreateDirectory(Path.Combine(retail, d)).FullName, StringComparer.OrdinalIgnoreCase);
            foreach (var req in VariantInstaller.Required)
            {
                var slash = req.IndexOf('/');
                var retailPath = slash > 0 && retailDirs.TryGetValue(req[..slash], out var dir)
                    ? Path.Combine(dir, req[(slash + 1)..])
                    : Path.Combine(retail, req);
                Directory.CreateDirectory(Path.GetDirectoryName(retailPath)!);
                File.WriteAllText(retailPath, "retail-" + req);
            }

            var appDir = Directory.CreateDirectory(Path.Combine(install, "app")).FullName;
            File.WriteAllText(Path.Combine(appDir, ".portable-pcvr"), host.ToString());
            File.WriteAllText(Path.Combine(appDir, "sentinel.txt"), "old-app");
            var pcVariant = Directory.CreateDirectory(Path.Combine(install, "data/variants/pc")).FullName;
            foreach (var req in VariantInstaller.Required)
            {
                var p = Paths.Child(pcVariant, req);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, "retail-" + req);
            }
            var handFile = Paths.Child(pcVariant, "models/vrhands/bighandleft.uxrh");
            Directory.CreateDirectory(Path.GetDirectoryName(handFile)!);
            File.WriteAllText(handFile, "hand-v1");
            var bundledVariant = Paths.Child(pcVariant, "vehicle_placements.bundled.ini");
            File.WriteAllText(bundledVariant, "bundled-v1");
            foreach (var asset in Workflows.PortAssets(true))
            {
                var rel = asset.Replace('\\', '/').ToLowerInvariant();
                var p = Paths.Child(pcVariant, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, File.ReadAllText(Paths.Child(kit, "overlay/gamefiles/" + asset)));
            }
            VariantInstaller.Seal(pcVariant, "pc", VariantInstaller.BuildMetadata("pc", kit, null, false, false));
            Directory.CreateDirectory(Path.Combine(install, "user"));

            var mainScm = Paths.Child(pcVariant, "data/main.scm");
            var gtaImg = Paths.Child(pcVariant, "models/gta3.img");
            var fixedTime = new DateTime(2025, 6, 1, 0, 0, 0, DateTimeKind.Utc);
            File.SetLastWriteTimeUtc(mainScm, fixedTime);
            File.SetLastWriteTimeUtc(gtaImg, fixedTime);

            var setup = new SetupInstaller(settings with { Repository = kit }, log);
            var readiness = await setup.Check(new(host, retail, null, InstallRoot: install), default);
            Require(readiness.CanInstall && readiness.Checks.Any(c => c.Title == "Your game files" && c.Message.Contains("will keep")));

            // 1. Valid variant is skipped (timestamps preserved), and reported stages follow PlanSteps monotonically.
            var recorded = new List<InstallProgress>();
            var planned = SetupInstaller.PlanSteps(new(host, retail, null, InstallRoot: install), hasPrebuiltBundle: true);
            var skipResult = await setup.Install(new(host, retail, null, InstallRoot: install), new SyncProgress(recorded.Add), default);
            if (skipResult.Status != InstallStatus.Installed) throw new Exception(skipResult.Message);
            Require(File.GetLastWriteTimeUtc(mainScm) == fixedTime && File.GetLastWriteTimeUtc(gtaImg) == fixedTime);
            var lastStepIndex = 0;
            foreach (var p in recorded)
            {
                var found = -1;
                for (var i = lastStepIndex; i < planned.Count; i++)
                    if (planned[i].Stage == p.Stage) { found = i; break; }
                Require(found >= lastStepIndex);
                lastStepIndex = found;
            }
            Require(lastStepIndex == planned.Count - 1 && planned[lastStepIndex].Stage == InstallStage.Finalizing);

            // 2. Port asset update refreshes only port files without retail folder.
            File.WriteAllText(Path.Combine(kit, "overlay/gamefiles/models/vrhands/BigHandLeft.uxrh"), "hand-v2");
            var portResult = await setup.Install(new(host, null, null, InstallRoot: install), null, default);
            if (portResult.Status != InstallStatus.Installed) throw new Exception(portResult.Message);
            Require(File.ReadAllText(handFile) == "hand-v2");
            Require(File.GetLastWriteTimeUtc(mainScm) == fixedTime);

            // 3. Corrupt file with no source fails before replacing app.
            File.WriteAllText(mainScm, "corrupted");
            File.WriteAllText(Path.Combine(appDir, "sentinel.txt"), "old-app-before-fail");
            var noSourceCheck = await setup.Check(new(host, null, null, InstallRoot: install), default);
            Require(!noSourceCheck.CanInstall);
            var failed = await setup.Install(new(host, null, null, InstallRoot: install), null, default);
            Require(failed.Status == InstallStatus.Failed && File.ReadAllText(Path.Combine(appDir, "sentinel.txt")) == "old-app-before-fail");

            // 4. Corrupt file with source selected repairs only that file.
            var repaired = await setup.Install(new(host, retail, null, InstallRoot: install), null, default);
            if (repaired.Status != InstallStatus.Installed) throw new Exception(repaired.Message);
            Require(File.ReadAllText(mainScm) == "retail-data/main.scm");
            Require(File.GetLastWriteTimeUtc(gtaImg) == fixedTime);
        });
        await test("SetupInstaller.PlanSteps adapts ordered steps to target, build mode, sources, and mods", () =>
        {
            var winPrebuiltWithMods = SetupInstaller.PlanSteps(
                new(GameTarget.WindowsPcvr, "C:/pc", null, InstallUpstate: true, InstallRoot: "C:/install", InstallTriPack: true),
                hasPrebuiltBundle: true);
            Require(winPrebuiltWithMods.Select(s => s.Stage).SequenceEqual([
                InstallStage.CheckingSetup, InstallStage.PreparingPcFiles, InstallStage.InstallingApplication,
                InstallStage.InstallingTriPack, InstallStage.InstallingUpstate, InstallStage.Finalizing
            ]));

            var linuxSourceBoth = SetupInstaller.PlanSteps(
                new(GameTarget.LinuxPcvr, "/pc", "/xbox.iso", InstallRoot: "/install"),
                hasPrebuiltBundle: false);
            Require(linuxSourceBoth.Select(s => s.Stage).SequenceEqual([
                InstallStage.CheckingSetup, InstallStage.BuildingGame, InstallStage.PreparingPcFiles,
                InstallStage.PreparingXboxFiles, InstallStage.InstallingApplication, InstallStage.Finalizing
            ]));

            var pcvrUpdateOnly = SetupInstaller.PlanSteps(
                new(GameTarget.WindowsPcvr, null, null, InstallRoot: "C:/install"),
                hasPrebuiltBundle: true);
            Require(pcvrUpdateOnly.Select(s => s.Stage).SequenceEqual([
                InstallStage.CheckingSetup, InstallStage.InstallingGameFiles, InstallStage.InstallingApplication, InstallStage.Finalizing
            ]));

            var questFull = SetupInstaller.PlanSteps(
                new(GameTarget.Quest, "C:/pc", "C:/xbox.iso", InstallUpstate: true, EnableStandaloneUpdateCheck: true));
            Require(questFull.Select(s => s.Stage).SequenceEqual([
                InstallStage.CheckingSetup, InstallStage.PreparingPcFiles, InstallStage.PreparingXboxFiles,
                InstallStage.BuildingGame, InstallStage.ConnectingHeadset, InstallStage.InstallingApplication,
                InstallStage.InstallingGameFiles, InstallStage.InstallingUpstate, InstallStage.Finalizing
            ]));
            Require(questFull.Any(s => s.Stage == InstallStage.BuildingGame && s.Title.Contains("update check", StringComparison.OrdinalIgnoreCase)));

            var questUpdateOnly = SetupInstaller.PlanSteps(
                new(GameTarget.Quest, null, null, UpdateExistingQuestInstall: true));
            Require(questUpdateOnly.Select(s => s.Stage).SequenceEqual([
                InstallStage.CheckingSetup, InstallStage.BuildingGame, InstallStage.ConnectingHeadset,
                InstallStage.InstallingApplication, InstallStage.InstallingGameFiles, InstallStage.Finalizing
            ]));
            Require(questUpdateOnly.Any(s => s.Stage == InstallStage.InstallingGameFiles && s.Title.Contains("Verifying", StringComparison.Ordinal)));
            return Task.CompletedTask;
        });
    }

    private sealed class SyncProgress(Action<InstallProgress> onReport) : IProgress<InstallProgress>
    {
        public void Report(InstallProgress value) => onReport(value);
    }

    private sealed class ProbeRunner : ICommandRunner
    {
        public HashSet<string> Working { get; } = [];
        public List<string> Calls { get; } = [];
        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            token.ThrowIfCancellationRequested();
            Calls.Add(args.Single());
            return Task.FromResult(new CommandResult(Working.Contains(executable) ? 0 : 1, ""));
        }
    }
}
