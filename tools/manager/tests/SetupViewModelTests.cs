using System.IO.Compression;
using System.Text;
using LibertyManager;
using LibertySetup;
using LibertySetup.ViewModels;
using Xunit;
using XAssert = Xunit.Assert;

namespace LibertyManager.Tests;

public sealed class SetupViewModelTests
{
    private static string CreateTempRoot(string tag)
    {
        var root = Path.Combine(
            ManagerSettings.FindRepository(),
            ".cache",
            $"setup-vm-test-{tag}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(root);
        return root;
    }

    [Fact]
    public void InitializesSlimOfflineDefaultsAndTracksVariantChanges()
    {
        var vm = new SetupViewModel(baseDirectory: "", isWindowsHost: true, versionTag: "launcher-v1.0.0");
        XAssert.Equal("v1.0.0", vm.VersionTag);
        XAssert.Equal("Liberty City VR Setup — v1.0.0", vm.WindowTitle);
        XAssert.Equal(SlimSetupVariant.Pcvr, vm.Variant);
        XAssert.True(vm.IsPcvr);
        XAssert.False(vm.IsStandalone);
        XAssert.False(vm.IsBoth);
        XAssert.True(vm.CreateDesktopShortcut);
        XAssert.True(vm.LaunchAfterInstall);
        XAssert.Equal(SetupPageState.Configure, vm.PageState);
        XAssert.Equal("Install", vm.PrimaryButtonText);
        XAssert.Equal("Cancel", vm.SecondaryButtonText);
        XAssert.True(vm.SecondaryButtonVisible);

        vm.Variant = SlimSetupVariant.StandaloneHeadset;
        XAssert.True(vm.IsStandalone);
        XAssert.Equal(SlimSetupVariant.StandaloneHeadset, vm.Selection.Variant);

        vm.Variant = SlimSetupVariant.Both;
        XAssert.True(vm.IsBoth);
        XAssert.Equal(SlimSetupVariant.Both, vm.Selection.Variant);
    }

    [Fact]
    public void DestinationValidationRejectsRelativeRootAndLegacyPortable()
    {
        var root = CreateTempRoot("dest-validation");
        try
        {
            XAssert.NotNull(SlimSetupInstaller.ValidateDestination(""));
            XAssert.NotNull(SlimSetupInstaller.ValidateDestination("relative/path"));
            XAssert.NotNull(SlimSetupInstaller.ValidateDestination(Path.GetPathRoot(root)));

            var fresh = Path.Combine(root, "fresh-install");
            XAssert.Null(SlimSetupInstaller.ValidateDestination(fresh));

            var nonEmpty = Path.Combine(root, "unrelated");
            Directory.CreateDirectory(nonEmpty);
            File.WriteAllText(Path.Combine(nonEmpty, "notes.txt"), "hello");
            XAssert.NotNull(SlimSetupInstaller.ValidateDestination(nonEmpty));

            var legacyPortable = Path.Combine(root, "legacy-pcvr");
            var legacyLauncher = Path.Combine(legacyPortable, "launcher");
            Directory.CreateDirectory(legacyLauncher);
            LauncherProfiles.Write(Path.Combine(legacyLauncher, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.PcvrPortable),
                InstallRoot = ".."
            });
            var legacyErr = SlimSetupInstaller.ValidateDestination(legacyPortable);
            XAssert.NotNull(legacyErr);
            XAssert.Contains("Import / Migrate", legacyErr, StringComparison.Ordinal);

            var installedDir = Path.Combine(root, "existing-installed");
            var installedLauncher = Path.Combine(installedDir, "launcher");
            Directory.CreateDirectory(installedLauncher);
            LauncherProfiles.Write(Path.Combine(installedLauncher, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = ".."
            });
            XAssert.Null(SlimSetupInstaller.ValidateDestination(installedDir));
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void SlimSetupInstallsOfflineLayoutWithoutTouchingAppData()
    {
        var root = CreateTempRoot("slim-install");
        try
        {
            // Simulate single-file extracted temp payload (payload/launcher.zip + payload/tools)
            var payloadBase = Path.Combine(root, "extract-base");
            var payloadDir = Path.Combine(payloadBase, "payload");
            var launcherStage = Path.Combine(root, "launcher-stage");
            var payloadTools = Path.Combine(payloadDir, "tools");
            Directory.CreateDirectory(launcherStage);
            Directory.CreateDirectory(payloadTools);

            File.WriteAllText(Path.Combine(launcherStage, "hostfxr.dll"), "hostfxr");
            File.WriteAllText(Path.Combine(launcherStage, "coreclr.dll"), "coreclr");
            File.WriteAllText(Path.Combine(launcherStage, "Avalonia.Base.dll"), "avalonia-runtime");
            File.WriteAllText(Path.Combine(launcherStage, "LibertyVRLauncher.exe"), "launcher-exe");
            File.WriteAllText(Path.Combine(launcherStage, "LibertyVRLauncher.dll"), "launcher-dll");
            File.WriteAllText(Path.Combine(launcherStage, "NOTICE.md"), "notices");
            ZipFile.CreateFromDirectory(launcherStage, Path.Combine(payloadDir, "launcher.zip"), CompressionLevel.Optimal, includeBaseDirectory: false);
            File.WriteAllText(Path.Combine(payloadTools, "xbox-convert.exe"), "xbox-conv");
            File.WriteAllText(Path.Combine(payloadTools, "7za.exe"), "7zip");
            File.WriteAllText(Path.Combine(payloadTools, "7-Zip-LICENSE.txt"), "license");

            var installDir = Path.Combine(root, "LibertyCityVR");
            var desktopDir = Path.Combine(root, "Desktop");
            var result = SlimSetupInstaller.Install(
                new SlimSetupSelection(SlimSetupVariant.StandaloneHeadset, installDir, CreateDesktopShortcut: false, LaunchAfterInstall: true),
                payloadSourceDir: payloadBase,
                desktopTargetOverride: GameTarget.WindowsPcvr,
                versionTagOverride: "launcher-v1.0.0",
                desktopDirectoryOverride: desktopDir);

            XAssert.True(result.Succeeded, result.Message);
            XAssert.Equal(installDir, result.InstallRoot);
            XAssert.True(File.Exists(Path.Combine(installDir, "LAUNCHER.bat")));
            XAssert.True(File.Exists(Path.Combine(installDir, "launcher", "LibertyVRLauncher.exe")));
            XAssert.True(File.Exists(Path.Combine(installDir, "launcher", "hostfxr.dll")));
            XAssert.True(File.Exists(Path.Combine(installDir, "launcher", "coreclr.dll")));
            XAssert.True(File.Exists(Path.Combine(installDir, "launcher", "Avalonia.Base.dll")));
            XAssert.False(File.Exists(Path.Combine(installDir, "launcher", "LibertySetup.exe")));
            XAssert.True(File.Exists(Path.Combine(installDir, "tools", "bundled", "xbox-convert.exe")));
            XAssert.True(File.Exists(Path.Combine(installDir, "tools", "bundled", "7za.exe")));

            var loadedProfile = LauncherProfiles.Load(Path.Combine(installDir, "launcher"));
            XAssert.True(loadedProfile.IsInstalled);
            XAssert.Equal(installDir, loadedProfile.InstallRoot);
            XAssert.Equal("launcher-v1.0.0", loadedProfile.InstalledTag);
            XAssert.Equal(GameTarget.Quest, loadedProfile.PreferredInitialTarget);
            XAssert.Equal(Path.Combine(installDir, "tools", "bundled", "xbox-convert.exe"), loadedProfile.FindBundledXboxConverter());
            XAssert.Equal(Path.Combine(installDir, "tools", "bundled", "7za.exe"), loadedProfile.FindBundledSevenZip());

            var isolatedStore = new SettingsStore(loadedProfile.IsolatedSettingsDirectory);
            XAssert.True(File.Exists(isolatedStore.FilePath));
            var isolatedSettings = isolatedStore.Load();
            XAssert.Equal(Path.Combine(installDir, "tools"), isolatedSettings.Workplace);
            XAssert.Equal(GameTarget.Quest, isolatedSettings.LauncherTarget);
            XAssert.Equal(Path.Combine(installDir, "pcvr", "app"), isolatedSettings.PcvrInstallDirectory);
            XAssert.Equal(Path.Combine(installDir, "pcvr", "data"), isolatedSettings.PcvrDataDirectory);
            XAssert.Equal(Path.Combine(installDir, "pcvr", "user"), isolatedSettings.PcvrUserDirectory);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void TempCleanupGuardOnlyAllowsTempExtractionFolders()
    {
        var fakeTemp = Path.Combine(Path.GetTempPath(), "lcvr-guard-root-" + Guid.NewGuid().ToString("N"));
        XAssert.True(SlimSetupInstaller.IsTempExtractionDirectory(
            Path.Combine(fakeTemp, ".net", "LibertySetup", "abc123"), fakeTemp));
        XAssert.True(SlimSetupInstaller.IsTempExtractionDirectory(
            Path.Combine(fakeTemp, "lcvr-setup-xyz"), fakeTemp));

        // Never delete temp root itself, unrelated temp folders, or workspace folders.
        XAssert.False(SlimSetupInstaller.IsTempExtractionDirectory(fakeTemp, fakeTemp));
        XAssert.False(SlimSetupInstaller.IsTempExtractionDirectory(Path.Combine(fakeTemp, "other-app"), fakeTemp));
        XAssert.False(SlimSetupInstaller.IsTempExtractionDirectory(Path.Combine(fakeTemp, ".net", "OtherApp", "abc"), fakeTemp));
        XAssert.False(SlimSetupInstaller.IsTempExtractionDirectory(ManagerSettings.FindRepository(), fakeTemp));
    }

    [Fact]
    public void SetupViewModelStateMachineTransitionsCleanly()
    {
        var vm = new SetupViewModel(baseDirectory: "", isWindowsHost: true, versionTag: "v0.9.13");
        vm.BeginInstall();
        XAssert.Equal(SetupPageState.Installing, vm.PageState);
        XAssert.True(vm.IsBusy);
        XAssert.False(vm.PrimaryButtonEnabled);
        XAssert.False(vm.SecondaryButtonVisible);

        vm.ApplyProgress(new SlimSetupProgress(60, "Installing bundled tools…"));
        XAssert.Equal(60, vm.ProgressPercent);
        XAssert.Equal("Installing bundled tools…", vm.ProgressDetail);

        vm.CompleteInstall(new SlimSetupResult(false, "Disk full"));
        XAssert.Equal(SetupPageState.Complete, vm.PageState);
        XAssert.Equal("Disk full", vm.Error);
        XAssert.Equal("Try Again", vm.PrimaryButtonText);
        XAssert.Equal("Back", vm.SecondaryButtonText);

        vm.ResetToConfigure();
        XAssert.Equal(SetupPageState.Configure, vm.PageState);
        XAssert.Null(vm.Error);

        vm.CompleteInstall(new SlimSetupResult(true, "Installed", InstallRoot: "C:\\LibertyCityVR", LauncherExecutable: "C:\\LibertyCityVR\\launcher\\LibertyVRLauncher.exe"));
        XAssert.Equal("Open Launcher", vm.PrimaryButtonText);
        XAssert.Equal("Close", vm.SecondaryButtonText);
    }

    [Fact]
    public void SetupDesktopEntryEscapesPathsRejectsInvalidAndWritesAtomically()
    {
        var root = CreateTempRoot("desktop-entry");
        try
        {
            var content = SetupDesktopEntry.BuildEntryContent("/opt/my$dir/100% \"kit\"/LibertySetup", "/opt/icon.png");
            XAssert.Contains("[Desktop Entry]\n", content, StringComparison.Ordinal);
            XAssert.Contains("StartupWMClass=org.libertycityvr.Setup\n", content, StringComparison.Ordinal);
            XAssert.Contains("%%", content, StringComparison.Ordinal);
            XAssert.Contains("\\$", content, StringComparison.Ordinal);
            XAssert.DoesNotContain("\r\n", content, StringComparison.Ordinal);

            XAssert.Throws<IOException>(() => SetupDesktopEntry.BuildEntryContent("/opt/bad=path/LibertySetup", "/opt/icon.png"));
            XAssert.Throws<IOException>(() => SetupDesktopEntry.BuildEntryContent("/opt/bad\npath/LibertySetup", "/opt/icon.png"));

            var kitDir = Path.Combine(root, "linux-kit");
            var assetsDir = Path.Combine(kitDir, "Assets");
            var xdgData = Path.Combine(root, "xdg-data");
            Directory.CreateDirectory(assetsDir);

            XAssert.Throws<IOException>(() => SetupDesktopEntry.Register(kitDir, xdgData));

            File.WriteAllText(Path.Combine(kitDir, "LibertySetup"), "#!/bin/sh\n");
            File.WriteAllText(Path.Combine(assetsDir, "StreetMarker.png"), "png");

            var written = SetupDesktopEntry.Register(kitDir, xdgData);
            XAssert.True(File.Exists(written));
            XAssert.EndsWith("org.libertycityvr.Setup.desktop", written, StringComparison.Ordinal);
            var diskText = File.ReadAllText(written);
            XAssert.Contains("Name=Liberty City VR Setup", diskText, StringComparison.Ordinal);
            XAssert.Contains("Categories=Game;", diskText, StringComparison.Ordinal);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void ReleaseSourceManagerExtractsValidatesAndCleansStandaloneWorkspace()
    {
        var root = CreateTempRoot("release-source");
        try
        {
            var standalone = StandaloneWorkspacePaths.FromRoot(Path.Combine(root, "standalone"));
            var fakeGitHubDir = Path.Combine(root, "src-stage", "liberty-city-vr-0.9.14");
            Directory.CreateDirectory(Path.Combine(fakeGitHubDir, "overlay", "android", "app"));
            Directory.CreateDirectory(Path.Combine(fakeGitHubDir, "patches"));
            Directory.CreateDirectory(Path.Combine(fakeGitHubDir, "librw"));
            File.WriteAllText(Path.Combine(fakeGitHubDir, "overlay", "VERSION"), "VERSION_NAME=0.9.14\nVERSION_CODE=914\nMIN_LAUNCHER_VERSION=1.0.0\n");
            File.WriteAllText(Path.Combine(fakeGitHubDir, "overlay", "android", "app", "build.gradle.kts"), "versionCode = 914\n");
            File.WriteAllText(Path.Combine(fakeGitHubDir, "patches", "01-test.patch"), "diff\n");

            var zipPath = Path.Combine(root, "v0.9.14.zip");
            ZipFile.CreateFromDirectory(Path.Combine(root, "src-stage"), zipPath);

            using var log = new PrivateLog();
            var imported = ReleaseSourceManager.ImportLocalSourceArchive(zipPath, standalone, log, CancellationToken.None);
            XAssert.Equal("v0.9.14", imported.Tag);
            XAssert.Equal(914, imported.VersionCode);
            XAssert.Equal("v0.9.14", ReleaseSourceManager.ReadInstalledSourceTag(standalone));
            XAssert.True(Paths.IsRepository(standalone.SourceDirectory));

            // Pre-v0.9.14 source archives must be rejected.
            var oldStage = Path.Combine(root, "old-stage", "liberty-city-vr-0.9.13");
            Directory.CreateDirectory(Path.Combine(oldStage, "overlay", "android", "app"));
            Directory.CreateDirectory(Path.Combine(oldStage, "patches"));
            Directory.CreateDirectory(Path.Combine(oldStage, "librw"));
            File.WriteAllText(Path.Combine(oldStage, "overlay", "VERSION"), "VERSION_NAME=0.9.13\nVERSION_CODE=913\n");
            File.WriteAllText(Path.Combine(oldStage, "overlay", "android", "app", "build.gradle.kts"), "versionCode = 913\n");
            File.WriteAllText(Path.Combine(oldStage, "patches", "01-test.patch"), "diff\n");
            File.WriteAllText(Path.Combine(oldStage, "librw", "README.md"), "rw\n");
            var oldZipPath = Path.Combine(root, "v0.9.13.zip");
            ZipFile.CreateFromDirectory(Path.Combine(root, "old-stage"), oldZipPath);
            XAssert.Throws<InvalidDataException>(() => ReleaseSourceManager.ImportLocalSourceArchive(oldZipPath, standalone, log, CancellationToken.None));

            // Future MIN_LAUNCHER_VERSION requirement must be enforced cleanly.
            var futureStage = Path.Combine(root, "future-stage", "liberty-city-vr-0.9.99");
            Directory.CreateDirectory(Path.Combine(futureStage, "overlay", "android", "app"));
            Directory.CreateDirectory(Path.Combine(futureStage, "patches"));
            Directory.CreateDirectory(Path.Combine(futureStage, "librw"));
            File.WriteAllText(Path.Combine(futureStage, "overlay", "VERSION"), "VERSION_NAME=0.9.99\nVERSION_CODE=999\nMIN_LAUNCHER_VERSION=9.0.0\n");
            File.WriteAllText(Path.Combine(futureStage, "overlay", "android", "app", "build.gradle.kts"), "versionCode = 999\n");
            File.WriteAllText(Path.Combine(futureStage, "patches", "01-test.patch"), "diff\n");
            File.WriteAllText(Path.Combine(futureStage, "librw", "README.md"), "rw\n");
            var futureZipPath = Path.Combine(root, "v0.9.99.zip");
            ZipFile.CreateFromDirectory(Path.Combine(root, "future-stage"), futureZipPath);
            var minErr = XAssert.Throws<InvalidDataException>(() => ReleaseSourceManager.ImportLocalSourceArchive(futureZipPath, standalone, log, CancellationToken.None));
            XAssert.Contains("requires Launcher v9.0.0", minErr.Message, StringComparison.Ordinal);

            // Trusted GitHub source URL check
            XAssert.True(ReleaseSourceManager.IsTrustedSourceArchiveUrl(ReleaseSourceManager.GithubSourceTarballUrl("v0.9.14")));
            XAssert.True(ReleaseSourceManager.IsTrustedSourceArchiveUrl(ReleaseSourceManager.GithubSourceZipballUrl("v0.9.14")));
            XAssert.False(ReleaseSourceManager.IsTrustedSourceArchiveUrl("http://github.com/kornacious/liberty-city-vr/archive/refs/tags/v0.9.14.tar.gz"));
            XAssert.False(ReleaseSourceManager.IsTrustedSourceArchiveUrl("https://evil.example/archive.tar.gz"));

            // Cache inspection & cleaning preserves source/re3/apks while reclaiming build & staging
            Directory.CreateDirectory(standalone.BuildDirectory);
            Directory.CreateDirectory(standalone.StagingDirectory);
            Directory.CreateDirectory(standalone.ApksDirectory);
            File.WriteAllBytes(Path.Combine(standalone.BuildDirectory, "obj.bin"), new byte[4096]);
            File.WriteAllBytes(Path.Combine(standalone.StagingDirectory, "astc.bin"), new byte[2048]);
            File.WriteAllBytes(Path.Combine(standalone.ApksDirectory, "LibertyCityVR-v0.9.14-debug.apk"), new byte[1024]);

            var before = ReleaseSourceManager.InspectCache(standalone);
            XAssert.Equal(4096, before.BuildBytes);
            XAssert.Equal(2048, before.StagingBytes);
            XAssert.NotNull(before.LatestApkPath);

            var reclaimedBuild = ReleaseSourceManager.CleanStandaloneBuildCache(standalone, includeStaging: false);
            XAssert.Equal(4096, reclaimedBuild);
            XAssert.False(Directory.Exists(standalone.BuildDirectory));
            XAssert.True(Directory.Exists(standalone.StagingDirectory));
            XAssert.True(Directory.Exists(standalone.SourceDirectory));
            XAssert.True(Directory.Exists(standalone.ApksDirectory));

            var reclaimedStaging = ReleaseSourceManager.CleanStandaloneBuildCache(standalone, includeStaging: true);
            XAssert.Equal(2048, reclaimedStaging);
            XAssert.False(Directory.Exists(standalone.StagingDirectory));
            XAssert.True(Directory.Exists(standalone.SourceDirectory));
            XAssert.True(Directory.Exists(standalone.ApksDirectory));
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public async Task DecoupledLauncherSelfUpdateAndLeanGameOnlyPcvrUpdateStayIsolated()
    {
        var root = CreateTempRoot("decoupled-updates");
        try
        {
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            var target = GameTarget.WindowsPcvr;
            var installRoot = Path.Combine(root, "LibertyCityVR");
            var liveLauncher = Path.Combine(installRoot, "launcher");
            var liveConfig = Path.Combine(liveLauncher, "config");
            var liveLogs = Path.Combine(liveLauncher, "logs");
            var livePortFiles = Path.Combine(liveLauncher, "port-files", "overlay", "gamefiles");
            var liveApp = Path.Combine(installRoot, "pcvr", "app");
            var liveData = Path.Combine(installRoot, "pcvr", "data");
            var liveUser = Path.Combine(installRoot, "pcvr", "user");
            Directory.CreateDirectory(liveConfig);
            Directory.CreateDirectory(liveLogs);
            Directory.CreateDirectory(livePortFiles);
            Directory.CreateDirectory(liveApp);
            Directory.CreateDirectory(liveData);
            Directory.CreateDirectory(liveUser);

            // Seed Installed Launcher v1.0.0 + PCVR game v0.9.14 + user config/logs/port-files
            File.WriteAllText(Path.Combine(liveLauncher, "LibertyVRLauncher.exe"), "launcher-v1.0.0");
            File.WriteAllText(Path.Combine(liveConfig, "settings.json"), "{\"marker\":\"keep\"}");
            File.WriteAllText(Path.Combine(liveLogs, "run.log"), "keep-log");
            File.WriteAllText(Path.Combine(livePortFiles, "hud.txt"), "old-port");
            LauncherProfiles.Write(Path.Combine(liveLauncher, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = "..",
                Target = target.ToString(),
                InitialTarget = target.ToString(),
                Workplace = "../tools",
                InstalledTag = "launcher-v1.0.0",
                ToolsDirectory = "../tools/bundled",
                PortFilesDirectory = "port-files"
            });

            // Seed valid installed PCVR app (v0.9.14)
            void SeedAppDir(string dir, string marker)
            {
                Directory.CreateDirectory(Path.Combine(dir, "openxr-notices"));
                File.WriteAllText(Path.Combine(dir, "libertyvr-game.exe"), marker);
                File.WriteAllText(Path.Combine(dir, "openxr_loader.dll"), "oxr");
                File.WriteAllText(Path.Combine(dir, "openxr-notices", "LICENSE"), "lic");
                File.WriteAllText(Path.Combine(dir, "openxr-notices", "JsonCpp-LICENSE"), "lic");
                File.WriteAllText(Path.Combine(dir, "IMGUI_LICENSE.txt"), "lic");
                File.WriteAllText(Path.Combine(dir, "LIBRW_LICENSE.txt"), "lic");
                File.WriteAllText(Path.Combine(dir, "libertyvr-engine-classic.dll"), "classic-" + marker);
                File.WriteAllText(Path.Combine(dir, "libertyvr-engine-upstate.dll"), "upstate-" + marker);
                File.WriteAllText(Path.Combine(dir, PcvrMods.Capabilities), "portable-engine/1\nupstate-liberty/1\n");
                File.WriteAllText(Path.Combine(dir, ".portable-pcvr"), "WindowsPcvr\n");
            }
            SeedAppDir(liveApp, "engine-v0.9.14");
            File.WriteAllText(Path.Combine(liveApp, ".portable-pcvr"), target.ToString());
            File.WriteAllText(Path.Combine(liveApp, ".release-tag"), "v0.9.14\n");

            // 1. Package & apply decoupled Launcher v1.0.1 self-update archive
            var fakeRepo = Path.Combine(root, "fake-repo");
            Directory.CreateDirectory(Path.Combine(fakeRepo, "overlay", "gamefiles"));
            File.WriteAllText(Path.Combine(fakeRepo, "LICENSE"), "MIT");
            File.WriteAllText(Path.Combine(fakeRepo, "overlay", "VERSION"), "VERSION_NAME=0.9.15\nVERSION_CODE=915\nMIN_LAUNCHER_VERSION=1.0.1\n");
            File.WriteAllText(Path.Combine(fakeRepo, "overlay", "gamefiles", "hud.txt"), "new-port-v0.9.15");

            var newLauncherRuntime = Path.Combine(root, "new-launcher-rt");
            var newTools = Path.Combine(root, "new-tools");
            Directory.CreateDirectory(newLauncherRuntime);
            Directory.CreateDirectory(newTools);
            File.WriteAllText(Path.Combine(newLauncherRuntime, "LibertyVRLauncher.exe"), "launcher-v1.0.1");
            File.WriteAllText(Path.Combine(newTools, "xbox-convert.exe"), "xbox-v1.0.1");

            var launcherOut = Path.Combine(root, "out-launcher");
            var launcherStage = Path.Combine(root, "stage-launcher");
            Directory.CreateDirectory(launcherStage);
            var launcherPkg = await PcvrPortableUpdater.PackageLauncherReleaseArchive(
                newLauncherRuntime, newTools, fakeRepo, "launcher-v1.0.1", "abcdef1234567",
                target, launcherOut, launcherStage, runner, log, CancellationToken.None);

            XAssert.EndsWith("Liberty-City-VR-Launcher-v1.0.1-win-x64.zip", launcherPkg.ArchivePath, StringComparison.Ordinal);

            // First try applying a v0.9.15 PCVR archive that requires Launcher v1.0.1 while still on v1.0.0 -> must be blocked!
            var newAppDir = Path.Combine(root, "new-app");
            SeedAppDir(newAppDir, "engine-v0.9.15");
            var gameOut = Path.Combine(root, "out-game");
            var gameStage = Path.Combine(root, "stage-game");
            Directory.CreateDirectory(gameStage);
            var gamePkg = await PcvrPortableUpdater.PackagePcvrReleaseArchive(
                stagedAppDir: newAppDir,
                stagedLauncherRuntimeDir: null,
                stagedToolsDir: null,
                repository: fakeRepo,
                portAssetsManifestPath: null,
                tag: "v0.9.15",
                revision: "abcdef1234567",
                target: target,
                outputDir: gameOut,
                stagingDir: gameStage,
                runner: runner,
                log: log,
                token: CancellationToken.None);

            // Lean game-only PCVR archive must NOT contain a launcher/ directory
            using (var gz = ZipFile.OpenRead(gamePkg.ArchivePath))
            {
                XAssert.DoesNotContain(gz.Entries, e => e.FullName.Contains("/launcher/", StringComparison.OrdinalIgnoreCase));
                XAssert.Contains(gz.Entries, e => e.FullName.Contains("/port-files/overlay/gamefiles/hud.txt", StringComparison.OrdinalIgnoreCase));
            }

            var blocked = await XAssert.ThrowsAsync<InvalidDataException>(() =>
                PcvrPortableUpdater.ApplyUpdateFromArchiveAsync(
                    installRoot, target, gamePkg.ArchivePath, gamePkg.Sha256Path, "v0.9.15",
                    runner, log, CancellationToken.None, applyLauncherImmediately: true, isInstalledLayout: true));
            XAssert.Contains("requires Launcher v1.0.1", blocked.Message, StringComparison.Ordinal);

            // Now apply the decoupled Launcher v1.0.1 self-update -> preserves config, logs, port-files, and PCVR app!
            var launcherApplied = await PcvrPortableUpdater.ApplyLauncherUpdateFromArchiveAsync(
                installRoot, target, launcherPkg.ArchivePath, launcherPkg.Sha256Path, "launcher-v1.0.1",
                runner, log, CancellationToken.None, applyLauncherImmediately: true);
            XAssert.False(launcherApplied.AppUpdated);
            XAssert.Equal("launcher-v1.0.1", File.ReadAllText(Path.Combine(liveLauncher, "LibertyVRLauncher.exe")));
            XAssert.Equal("{\"marker\":\"keep\"}", File.ReadAllText(Path.Combine(liveConfig, "settings.json")));
            XAssert.Equal("keep-log", File.ReadAllText(Path.Combine(liveLogs, "run.log")));
            XAssert.Equal("old-port", File.ReadAllText(Path.Combine(livePortFiles, "hud.txt")));
            XAssert.Equal("xbox-v1.0.1", File.ReadAllText(Path.Combine(installRoot, "tools", "bundled", "xbox-convert.exe")));
            XAssert.Equal("launcher-v1.0.1", LauncherProfiles.Load(liveLauncher).InstalledTag);
            XAssert.Equal("engine-v0.9.14", File.ReadAllText(Path.Combine(liveApp, "libertyvr-game.exe")));

            // Now apply the lean game-only PCVR v0.9.15 archive -> updates pcvr/app + port-files WITHOUT touching Launcher!
            var gameApplied = await PcvrPortableUpdater.ApplyUpdateFromArchiveAsync(
                installRoot, target, gamePkg.ArchivePath, gamePkg.Sha256Path, "v0.9.15",
                runner, log, CancellationToken.None, applyLauncherImmediately: true, isInstalledLayout: true);
            XAssert.True(gameApplied.AppUpdated);
            XAssert.False(gameApplied.LauncherHandoffScheduled);
            XAssert.Equal("engine-v0.9.15", File.ReadAllText(Path.Combine(liveApp, "libertyvr-game.exe")));
            XAssert.Equal("new-port-v0.9.15", File.ReadAllText(Path.Combine(livePortFiles, "hud.txt")));
            XAssert.Equal("launcher-v1.0.1", File.ReadAllText(Path.Combine(liveLauncher, "LibertyVRLauncher.exe")));
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }
}
