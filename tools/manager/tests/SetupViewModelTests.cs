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
        var vm = new SetupViewModel(baseDirectory: "", isWindowsHost: true, versionTag: "0.9.13");
        XAssert.Equal("v0.9.13", vm.VersionTag);
        XAssert.Equal("Liberty City VR Setup — v0.9.13", vm.WindowTitle);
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
                versionTagOverride: "v0.9.13",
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
            XAssert.Equal("v0.9.13", loadedProfile.InstalledTag);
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
            var fakeGitHubDir = Path.Combine(root, "src-stage", "liberty-city-vr-0.9.13");
            Directory.CreateDirectory(Path.Combine(fakeGitHubDir, "overlay", "android", "app"));
            Directory.CreateDirectory(Path.Combine(fakeGitHubDir, "patches"));
            Directory.CreateDirectory(Path.Combine(fakeGitHubDir, "librw"));
            File.WriteAllText(Path.Combine(fakeGitHubDir, "overlay", "VERSION"), "VERSION_NAME=0.9.13\nVERSION_CODE=913\n");
            File.WriteAllText(Path.Combine(fakeGitHubDir, "overlay", "android", "app", "build.gradle.kts"), "versionCode = 913\n");
            File.WriteAllText(Path.Combine(fakeGitHubDir, "patches", "01-test.patch"), "diff\n");

            var zipPath = Path.Combine(root, "v0.9.13.zip");
            ZipFile.CreateFromDirectory(Path.Combine(root, "src-stage"), zipPath);

            using var log = new PrivateLog();
            var imported = ReleaseSourceManager.ImportLocalSourceArchive(zipPath, standalone, log, CancellationToken.None);
            XAssert.Equal("v0.9.13", imported.Tag);
            XAssert.Equal(913, imported.VersionCode);
            XAssert.Equal("v0.9.13", ReleaseSourceManager.ReadInstalledSourceTag(standalone));
            XAssert.True(Paths.IsRepository(standalone.SourceDirectory));

            // Trusted GitHub source URL check
            XAssert.True(ReleaseSourceManager.IsTrustedSourceArchiveUrl(ReleaseSourceManager.GithubSourceTarballUrl("v0.9.13")));
            XAssert.True(ReleaseSourceManager.IsTrustedSourceArchiveUrl(ReleaseSourceManager.GithubSourceZipballUrl("v0.9.13")));
            XAssert.False(ReleaseSourceManager.IsTrustedSourceArchiveUrl("http://github.com/kornacious/liberty-city-vr/archive/refs/tags/v0.9.13.tar.gz"));
            XAssert.False(ReleaseSourceManager.IsTrustedSourceArchiveUrl("https://evil.example/archive.tar.gz"));

            // Cache inspection & cleaning preserves source/re3/apks while reclaiming build & staging
            Directory.CreateDirectory(standalone.BuildDirectory);
            Directory.CreateDirectory(standalone.StagingDirectory);
            Directory.CreateDirectory(standalone.ApksDirectory);
            File.WriteAllBytes(Path.Combine(standalone.BuildDirectory, "obj.bin"), new byte[4096]);
            File.WriteAllBytes(Path.Combine(standalone.StagingDirectory, "astc.bin"), new byte[2048]);
            File.WriteAllBytes(Path.Combine(standalone.ApksDirectory, "LibertyCityVR-v0.9.13-debug.apk"), new byte[1024]);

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
}
