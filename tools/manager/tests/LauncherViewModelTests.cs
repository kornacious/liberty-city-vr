using LibertyManager;
using LibertyManager.Mvvm;
using LibertyManager.ViewModels;
using Xunit;
using XAssert = Xunit.Assert;

namespace LibertyManager.Tests;

public sealed class LauncherViewModelTests
{
    private sealed class TestObservable : ObservableObject
    {
        private string text = "";
        public string Text { get => text; set => SetProperty(ref text, value); }
    }

    private static string CreateTempRoot(string tag)
    {
        var root = Path.Combine(
            ManagerSettings.FindRepository(),
            ".cache",
            $"launcher-vm-test-{tag}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(root);
        return root;
    }

    private static string CreateFakeRepo(string root, int versionCode = 912, string versionName = "0.9.12")
    {
        var repo = Path.Combine(root, "repo");
        Directory.CreateDirectory(Path.Combine(repo, "overlay", "android", "app"));
        Directory.CreateDirectory(Path.Combine(repo, "patches"));
        File.WriteAllText(
            Path.Combine(repo, "overlay", "VERSION"),
            $"VERSION_NAME={versionName}\nVERSION_CODE={versionCode}\nRELEASE_STAGE=RELEASE CANDIDATE\n");
        File.WriteAllText(
            Path.Combine(repo, "overlay", "android", "app", "build.gradle.kts"),
            $"versionCode = {versionCode}\nversionName = \"{versionName}\"\n");
        return repo;
    }

    private static ResolvedLauncherProfile MakeFullProfile(string baseDir, GameTarget desktopTarget) =>
        new(LauncherMode.Full, null, baseDir, null, desktopTarget, null, null, null, null, null);

    private static ResolvedLauncherProfile MakePortableProfile(string installRoot, GameTarget desktopTarget, string tag) =>
        new(LauncherMode.PcvrPortable, null, installRoot, installRoot, desktopTarget, null, null, tag, null, null);

    [Fact]
    public async Task MvvmPrimitivesNotifyAndGuardAsyncReentrancy()
    {
        var obs = new TestObservable();
        var notifications = new List<string?>();
        obs.PropertyChanged += (_, args) => notifications.Add(args.PropertyName);

        obs.Text = "hello";
        obs.Text = "hello";
        obs.Text = "world";
        XAssert.Equal(["Text", "Text"], notifications);

        var count = 0;
        var canRun = false;
        var cmd = new RelayCommand(() => count++, () => canRun);
        cmd.Execute(null);
        XAssert.Equal(0, count);
        canRun = true;
        cmd.Execute(null);
        XAssert.Equal(1, count);

        var gate = new TaskCompletionSource(TaskCreationOptions.RunContinuationsAsynchronously);
        var asyncRuns = 0;
        var asyncCmd = new AsyncRelayCommand(async () =>
        {
            Interlocked.Increment(ref asyncRuns);
            await gate.Task;
        });

        var first = asyncCmd.ExecuteAsync();
        XAssert.True(asyncCmd.IsRunning);
        XAssert.False(asyncCmd.CanExecute(null));
        var second = asyncCmd.ExecuteAsync();
        gate.SetResult();
        await Task.WhenAll(first, second);
        XAssert.Equal(1, asyncRuns);
        XAssert.False(asyncCmd.IsRunning);
        XAssert.True(asyncCmd.CanExecute(null));
    }

    [Fact]
    public void ActivityDrawerBuffersLogsTruncatesStatusAndExpandsOnFailure()
    {
        var drawer = new ActivityDrawerViewModel();
        XAssert.False(drawer.IsVisible);
        XAssert.Equal("Show Log", drawer.ToggleLogLabel);

        drawer.BeginWork("Building PCVR", "C:/logs/test.log");
        XAssert.True(drawer.IsVisible);
        XAssert.True(drawer.IsBusy);
        XAssert.True(drawer.IsIndeterminate);
        XAssert.Equal("Cancel", drawer.ActionLabel);
        XAssert.True(drawer.IsActionDanger);

        var longLine = new string('A', 150);
        drawer.AppendLogLine(longLine);
        XAssert.Equal(ActivityDrawerViewModel.MaxStatusLength - 2, drawer.Status.Length);
        XAssert.EndsWith("…", drawer.Status, StringComparison.Ordinal);

        for (var i = 0; i < 350; i++)
            drawer.AppendLogLine($"line-{i}\r\n");
        XAssert.Equal(ActivityDrawerViewModel.MaxBufferedLines, drawer.BufferedLineCount);
        XAssert.Contains("line-349", drawer.LogText, StringComparison.Ordinal);
        XAssert.DoesNotContain("line-0\n", drawer.LogText, StringComparison.Ordinal);

        drawer.ToggleLogCommand.Execute(null);
        XAssert.True(drawer.IsLogExpanded);
        XAssert.Equal("Hide Log", drawer.ToggleLogLabel);

        drawer.ToggleLogCommand.Execute(null);
        XAssert.False(drawer.IsLogExpanded);

        drawer.Dismiss();
        XAssert.True(drawer.IsVisible);

        drawer.CompleteWork(succeeded: false, "Failed: boom", expandLogOnFailure: true);
        XAssert.False(drawer.IsBusy);
        XAssert.True(drawer.IsLogExpanded);
        XAssert.Equal("Dismiss", drawer.ActionLabel);
        XAssert.False(drawer.IsActionDanger);
        XAssert.Equal(0, drawer.ProgressValue);
        XAssert.Contains("Failed: boom", drawer.LogText, StringComparison.Ordinal);

        drawer.Dismiss();
        XAssert.False(drawer.IsVisible);
    }

    [Fact]
    public void ProfilesConfigureNavigationTitlesAndInitialPages()
    {
        var root = CreateTempRoot("profiles");
        try
        {
            var repo = CreateFakeRepo(root, 912, "0.9.12");
            var settingsDir = Path.Combine(root, "settings");
            var store = new SettingsStore(settingsDir);
            store.Save(new ManagerSettings { Repository = repo, Workplace = Path.Combine(root, "work") });

            var desktopTarget = OperatingSystem.IsWindows() ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
            var fullVm = new LauncherViewModel(
                startup: new LauncherStartupOptions(SettingsDirectory: null, InitialPage: "mods", PostUpdateBuild: false),
                resolvedProfile: MakeFullProfile(root, desktopTarget),
                settingsStore: store,
                baseDirectory: root);

            XAssert.Equal(LauncherViewMode.Configuration, fullVm.ViewMode);
            XAssert.Equal(ConfigSection.Mods, fullVm.ConfigSection);
            XAssert.Contains("Configuration", fullVm.WindowTitle, StringComparison.Ordinal);
            XAssert.Contains("v0.9.12", fullVm.WindowTitle, StringComparison.Ordinal);
            XAssert.Equal(9, fullVm.GetVisibleNavItems().Count);
            XAssert.Contains(fullVm.GetVisibleNavItems(), n => n.Section == ConfigSection.Multiplayer);

            fullVm.ApplyInitialPage("multiplayer");
            XAssert.Equal(ConfigSection.Multiplayer, fullVm.ConfigSection);

            fullVm.ApplyInitialPage("Home");
            XAssert.Equal(LauncherViewMode.Home, fullVm.ViewMode);
            XAssert.DoesNotContain("Configuration", fullVm.WindowTitle, StringComparison.Ordinal);

            fullVm.ApplyInitialPage("tri-pack");
            XAssert.Equal(ConfigSection.Appearance, fullVm.ConfigSection);

            fullVm.ApplyInitialPage("saves");
            XAssert.Equal(ConfigSection.TransferSaves, fullVm.ConfigSection);

            var installRoot = Path.Combine(root, "portable");
            Directory.CreateDirectory(Path.Combine(installRoot, "app"));
            Directory.CreateDirectory(Path.Combine(installRoot, "data"));
            Directory.CreateDirectory(Path.Combine(installRoot, "user"));
            var portableVm = new LauncherViewModel(
                startup: new LauncherStartupOptions(null, null, false),
                resolvedProfile: MakePortableProfile(installRoot, GameTarget.WindowsPcvr, "v0.9.12"),
                settingsStore: new SettingsStore(Path.Combine(root, "portable-settings")),
                baseDirectory: installRoot);

            XAssert.True(portableVm.IsPcvrPortable);
            var portableNav = portableVm.GetVisibleNavItems();
            XAssert.DoesNotContain(portableNav, n => n.Section == ConfigSection.BuildAndInstall);
            XAssert.DoesNotContain(portableNav, n => n.Section == ConfigSection.ManageMusic);
            XAssert.Contains(portableNav, n => n.Section == ConfigSection.Multiplayer);
            XAssert.Contains("Portable PCVR", portableVm.SidebarFooterText, StringComparison.Ordinal);

            portableVm.PortableReleases =
            [
                new PortableReleaseOption(
                    "v0.9.13",
                    "Liberty City VR 0.9.13",
                    "https://example.invalid",
                    "update.zip",
                    "https://example.invalid/update.zip",
                    null,
                    IsLightweightUpdateArchive: true,
                    IsNewer: true)
            ];
            XAssert.True(portableVm.HasAvailableUpdate());
            XAssert.Equal("Update available: v0.9.13", portableVm.AvailableUpdateBannerText());
            XAssert.Equal("1", portableVm.GetVisibleNavItems().Single(n => n.Section == ConfigSection.Update).Badge);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void PrepareBuildStartBlocksQuestDowngradeAndRedirectsOnMissingAssets()
    {
        var root = CreateTempRoot("preflight");
        try
        {
            var repo = CreateFakeRepo(root, versionCode: 910, versionName: "0.9.10");
            var store = new SettingsStore(Path.Combine(root, "settings"));
            store.Save(new ManagerSettings
            {
                Repository = repo,
                Workplace = Path.Combine(root, "work"),
                GameDirectory = Path.Combine(root, "missing-gta3")
            });

            var vm = new LauncherViewModel(
                resolvedProfile: MakeFullProfile(root, GameTarget.WindowsPcvr),
                settingsStore: store,
                baseDirectory: root);

            vm.LauncherTarget = GameTarget.Quest;
            vm.StandaloneInstalledApk = new InstalledApkVersion(912, "0.9.12");

            var blocked = vm.PrepareBuildStart(fromLauncherHome: true);
            XAssert.Equal(BuildPreflightKind.DowngradeBlocked, blocked.Kind);
            XAssert.True(vm.Activity.IsVisible);
            XAssert.Equal("APK Downgrade Prevented", vm.Activity.Title);

            // BuildOnly bypasses downgrade block (no deployment), while full install with missing assets redirects to Settings
            vm.BuildOptions = vm.BuildOptions with { Target = GameTarget.Quest, BuildOnly = true, InstallPcVariant = true };
            var buildOnlyReady = vm.PrepareBuildStart(fromLauncherHome: false);
            XAssert.Equal(BuildPreflightKind.Ready, buildOnlyReady.Kind);

            vm.StandaloneInstalledApk = null;
            vm.BuildOptions = vm.BuildOptions with { Target = GameTarget.Quest, BuildOnly = false, InstallPcVariant = true };
            var invalid = vm.PrepareBuildStart(fromLauncherHome: false);
            XAssert.Equal(BuildPreflightKind.AssetsInvalid, invalid.Kind);
            XAssert.True(vm.RedirectedFromBuild);
            XAssert.Equal(LauncherViewMode.Configuration, vm.ViewMode);
            XAssert.Equal(ConfigSection.Settings, vm.ConfigSection);
            XAssert.True(vm.HasAssetErrors);
            XAssert.Equal("!", vm.GetVisibleNavItems().Single(n => n.Section == ConfigSection.Settings).Badge);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void ApplyHeadsetAssetStateUsesPrivacySafeDeviceLabelsAndWarnsOnDowngrade()
    {
        var root = CreateTempRoot("headset-state");
        try
        {
            var repo = CreateFakeRepo(root, versionCode: 910, versionName: "0.9.10");
            var store = new SettingsStore(Path.Combine(root, "settings"));
            store.Save(new ManagerSettings { Repository = repo, Workplace = Path.Combine(root, "work") });

            var vm = new LauncherViewModel(
                resolvedProfile: MakeFullProfile(root, GameTarget.WindowsPcvr),
                settingsStore: store,
                baseDirectory: root);

            var logged = new List<string>();
            using var log = new PrivateLog();
            log.Line += line => logged.Add(line);

            var variants = new AssetVariantStatus(
                PcInstalled: true,
                PcLegacy: false,
                XboxInstalled: true,
                ActiveVariant: "pc",
                RequestedModelSet: 0,
                SettingsPath: Path.Combine(root, "vr_settings.ini"));
            var state = new HeadsetAssetState(
                Model: "Quest 3",
                InstalledApk: new InstalledApkVersion(912, "v0.9.12"),
                Variants: variants,
                Upstate: new ModStatus(Installed: true, Enabled: true, Supported: true),
                PcAstcAvailable: true,
                XboxAstcAvailable: false,
                AstcRequested: true);

            vm.ApplyHeadsetAssetState(state, log);

            XAssert.True(vm.BuildOptions.CacheAstcTextures);
            XAssert.Equal("personal Quest 3 device · APK 0.9.12", vm.StandaloneHeadsetSummary);
            XAssert.Equal("Quest 3", vm.StandaloneHeadsetModel);
            XAssert.True(vm.CachedQuestUpstateStatus?.Installed);
            XAssert.Contains(logged, line => line.Contains("personal Quest 3 device", StringComparison.Ordinal));
            XAssert.Contains(logged, line => line.Contains("newer than source kit", StringComparison.Ordinal));
            XAssert.Contains(logged, line => line.Contains("ASTC cache", StringComparison.Ordinal));
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void SaveSettingsFromDraftValidatesAndSurfacesErrorsIntoActivityDrawer()
    {
        var root = CreateTempRoot("draft-save");
        try
        {
            var repo = CreateFakeRepo(root, versionCode: 912, versionName: "0.9.12");
            var store = new SettingsStore(Path.Combine(root, "settings"));
            var initial = new ManagerSettings { Repository = repo, Workplace = Path.Combine(root, "work") };
            store.Save(initial);

            var vm = new LauncherViewModel(
                resolvedProfile: MakeFullProfile(root, GameTarget.WindowsPcvr),
                settingsStore: store,
                baseDirectory: root);

            vm.Draft.Workplace = "";
            XAssert.False(vm.SaveSettingsFromDraft());
            XAssert.True(vm.Activity.IsVisible);
            XAssert.Equal("Settings Validation Error", vm.Activity.Title);

            var newWork = Path.Combine(root, "work-updated");
            vm.Draft.Workplace = newWork;
            XAssert.True(vm.SaveSettingsFromDraft());
            XAssert.Equal(newWork, vm.Settings.Workplace);
            XAssert.Equal(newWork, store.Load().Workplace);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void PcvrPortableSavesSettingsAndRunsNonSourceActionsWithoutSourceRepository()
    {
        var root = CreateTempRoot("pcvr-portable-no-repo");
        try
        {
            var installRoot = Path.Combine(root, "portable");
            var portFiles = Path.Combine(installRoot, "launcher", "port-files");
            var workplace = Path.Combine(installRoot, "tools");
            Directory.CreateDirectory(Path.Combine(installRoot, "app"));
            Directory.CreateDirectory(Path.Combine(installRoot, "data"));
            Directory.CreateDirectory(Path.Combine(installRoot, "user"));
            Directory.CreateDirectory(portFiles);

            var desktopTarget = OperatingSystem.IsWindows() ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
            var profile = new ResolvedLauncherProfile(
                Mode: LauncherMode.PcvrPortable,
                ProfilePath: null,
                BaseDirectory: Path.Combine(installRoot, "launcher"),
                InstallRoot: installRoot,
                DesktopTarget: desktopTarget,
                Workplace: workplace,
                Repository: null,
                InstalledTag: "v0.9.13",
                ToolsDirectory: null,
                PortFilesDirectory: portFiles);

            var store = new SettingsStore(Path.Combine(installRoot, "user", "configs", "launcher"));
            var vm = new LauncherViewModel(
                resolvedProfile: profile,
                settingsStore: store,
                baseDirectory: Path.Combine(installRoot, "launcher"));

            // Portable launcher points Repository at port-files (not a full source repo) and must still save & validate PCVR paths.
            XAssert.Equal(portFiles, vm.Settings.Repository);
            XAssert.True(vm.SaveSettingsFromDraft());
            PcvrPaths.From(vm.Settings, desktopTarget).Validate(vm.Settings);
            vm.Settings.Validate(requireRepository: false);

            // Runtime/player actions must not require a full source repository, while source-build actions still do.
            XAssert.False(Workflows.RequiresSourceRepository(ManagerAction.LaunchPcvr));
            XAssert.False(Workflows.RequiresSourceRepository(ManagerAction.DiagnosePcvr));
            XAssert.False(Workflows.RequiresSourceRepository(ManagerAction.LaunchRenderDebug));
            XAssert.False(Workflows.RequiresSourceRepository(ManagerAction.ManageMods));
            XAssert.False(Workflows.RequiresSourceRepository(ManagerAction.TransferSave));
            XAssert.False(Workflows.RequiresSourceRepository(ManagerAction.ManageMusic));
            XAssert.True(Workflows.RequiresSourceRepository(ManagerAction.BuildAndInstall));
            XAssert.True(Workflows.RequiresSourceRepository(ManagerAction.CreateInstallers));
            XAssert.True(Workflows.RequiresSourceRepository(ManagerAction.BuildVehicleEditor));
            XAssert.True(Workflows.RequiresSourceRepository(ManagerAction.Update));

            // Without port-files, a non-repo Repository equal to InstallRoot must be cleared so PcvrPaths.Validate passes.
            var noPortFilesProfile = profile with { PortFilesDirectory = null };
            var vmNoPortFiles = new LauncherViewModel(
                resolvedProfile: noPortFilesProfile,
                settingsStore: new SettingsStore(Path.Combine(root, "settings-noport")),
                baseDirectory: installRoot);
            vmNoPortFiles.Draft.Repository = installRoot;
            XAssert.True(vmNoPortFiles.SaveSettingsFromDraft());
            XAssert.Equal("", vmNoPortFiles.Settings.Repository);
            PcvrPaths.From(vmNoPortFiles.Settings, desktopTarget).Validate(vmNoPortFiles.Settings);

            // Setup must persist PC + Xbox asset paths into the portable launcher's isolated settings.json.
            var pcDir = Path.Combine(root, "gta3-pc");
            var xboxIso = Path.Combine(root, "gta3-xbox.iso");
            PortablePcvrSetup.PersistPortableLauncherSettings(
                installRoot,
                desktopTarget,
                new SetupSelection(desktopTarget, pcDir, xboxIso, InstallRoot: installRoot));
            var persisted = new SettingsStore(Path.Combine(installRoot, "user", "configs", "launcher")).Load();
            XAssert.Equal(Path.GetFullPath(pcDir), persisted.GameDirectory);
            XAssert.Equal(Path.GetFullPath(xboxIso), persisted.XboxIsoPath);
            XAssert.Equal(portFiles, persisted.Repository);

            // ResolveInstallation must validate portable DLL-based app folders without requiring libertyvr-pcvr(.exe) on both Windows and Linux.
            var portableWinApp = Path.Combine(root, "portable-win-app");
            foreach (var rel in new[]
            {
                "libertyvr-game.exe", "libertyvr-engine-classic.dll", "libertyvr-engine-upstate.dll",
                "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE",
                "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt"
            })
            {
                var full = Path.Combine(portableWinApp, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(full)!);
                File.WriteAllText(full, "fixture");
            }
            XAssert.True(PcvrWorkflow.IsPortableInstall(portableWinApp, GameTarget.WindowsPcvr));
            XAssert.Equal(Path.GetFullPath(portableWinApp), PcvrWorkflow.ResolveInstallation(portableWinApp, GameTarget.WindowsPcvr));

            var portableLinuxApp = Path.Combine(root, "portable-linux-app");
            foreach (var rel in new[]
            {
                "libertyvr-game", "libertyvr-engine-classic.so", "libertyvr-engine-upstate.so",
                "libopenxr_loader.so.1", "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt", "desktop-backend.txt",
                "libSDL3.so.0", "libavformat.so.63", "libavcodec.so.63", "libavutil.so.61", "libswresample.so.7",
                "dependency-notices/SDL_LICENSE.txt", "dependency-notices/FFMPEG_LICENSE.txt", "dependency-notices/config.mak"
            })
            {
                var full = Path.Combine(portableLinuxApp, rel);
                Directory.CreateDirectory(Path.GetDirectoryName(full)!);
                File.WriteAllText(full, "fixture");
            }
            XAssert.True(PcvrWorkflow.IsPortableInstall(portableLinuxApp, GameTarget.LinuxPcvr));
            XAssert.Equal(Path.GetFullPath(portableLinuxApp), PcvrWorkflow.ResolveInstallation(portableLinuxApp, GameTarget.LinuxPcvr));
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void FullModeEnclosingKitOverridesStaleGlobalRepositoryVersion()
    {
        var root = CreateTempRoot("kit-override");
        try
        {
            var repoV913 = CreateFakeRepo(Path.Combine(root, "v0913"), versionCode: 913, versionName: "0.9.13");
            var repoV911 = CreateFakeRepo(Path.Combine(root, "v0911"), versionCode: 911, versionName: "0.9.11");
            var kitSetupDir = Path.Combine(repoV911, "Setup");
            Directory.CreateDirectory(kitSetupDir);

            // Simulate global %APPDATA% settings pointing to v0.9.13 while launching from the v0.9.11 kit.
            var globalSettingsDir = Path.Combine(root, "global-appdata");
            var globalStore = new SettingsStore(globalSettingsDir);
            globalStore.Save(new ManagerSettings { Repository = repoV913, Workplace = Path.Combine(root, "work") });

            var vm = new LauncherViewModel(
                resolvedProfile: MakeFullProfile(kitSetupDir, GameTarget.WindowsPcvr),
                settingsStore: globalStore,
                baseDirectory: kitSetupDir);

            XAssert.Equal(repoV911, vm.Settings.Repository);
            XAssert.Equal("v0.9.11", vm.CurrentVersionTag);
            XAssert.Contains("v0.9.11", vm.WindowTitle, StringComparison.Ordinal);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void InstalledModeIsolatesSettingsSupportsBothTargetsAndLegacyPcvrMigration()
    {
        var root = CreateTempRoot("installed-mode");
        try
        {
            var installRoot = Path.Combine(root, "LibertyCityVR");
            var launcherDir = Path.Combine(installRoot, "launcher");
            var toolsBundled = Path.Combine(installRoot, "tools", "bundled");
            Directory.CreateDirectory(launcherDir);
            Directory.CreateDirectory(toolsBundled);

            var desktopTarget = PcvrWorkflow.HostTarget;
            LauncherProfiles.Write(Path.Combine(launcherDir, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = "..",
                Target = desktopTarget.ToString(),
                InitialTarget = nameof(GameTarget.Quest),
                Workplace = "../tools",
                InstalledTag = "launcher-v1.0.0",
                ToolsDirectory = "../tools/bundled",
                PortFilesDirectory = "port-files"
            });

            var resolved = LauncherProfiles.Load(launcherDir);
            XAssert.True(resolved.IsInstalled);
            XAssert.True(resolved.IsReleaseManaged);
            XAssert.Equal(Path.Combine(installRoot, "pcvr", "app"), resolved.PortablePcvrPaths!.Install);
            XAssert.Equal(Path.Combine(installRoot, "pcvr", "data"), resolved.PortablePcvrPaths!.Data);
            XAssert.Equal(Path.Combine(installRoot, "pcvr", "user"), resolved.PortablePcvrPaths!.User);
            XAssert.Equal(Path.Combine(installRoot, "standalone", "build"), resolved.StandalonePaths!.BuildDirectory);
            XAssert.Equal(Path.Combine(launcherDir, "config"), resolved.IsolatedSettingsDirectory);

            var vm = new LauncherViewModel(resolvedProfile: resolved, baseDirectory: launcherDir);
            XAssert.True(vm.IsInstalled);
            XAssert.Equal("launcher-v1.0.0", vm.CurrentLauncherTag);
            XAssert.Equal("v1.0.0", vm.CurrentLauncherDisplayVersion);
            XAssert.Equal("v1.0.0", vm.CurrentVersionTag);
            XAssert.Contains("v1.0.0", vm.WindowTitle, StringComparison.Ordinal);
            XAssert.False(vm.HasPcvrInstallation);
            XAssert.False(vm.HasSourceKit);
            XAssert.True(vm.SaveSettingsFromDraft());
            XAssert.True(File.Exists(Path.Combine(launcherDir, "config", "settings.json")));

            // Verify Install & Build nav item is visible in Installed mode.
            var nav = vm.GetVisibleNavItems();
            XAssert.Contains(nav, item => item.Section == ConfigSection.BuildAndInstall && item.Label == "Install & Build");

            // Verify slim Setup executable + Launcher self-update archive naming and publish args
            XAssert.Equal("Liberty-City-VR-Setup-v1.0.0-win-x64.exe", ReleaseInstallers.SetupExecutableName("launcher-v1.0.0", GameTarget.WindowsPcvr));
            XAssert.Equal("Liberty-City-VR-Setup-v1.0.0-linux-x64", ReleaseInstallers.SetupExecutableName("launcher-v1.0.0", GameTarget.LinuxPcvr));
            XAssert.Equal("Liberty-City-VR-Launcher-v1.0.0-win-x64.zip", ReleaseInstallers.LauncherArchiveName("launcher-v1.0.0", GameTarget.WindowsPcvr));
            XAssert.Equal("Liberty-City-VR-Launcher-v1.0.0-linux-x64.tar.gz", ReleaseInstallers.LauncherArchiveName("launcher-v1.0.0", GameTarget.LinuxPcvr));
            var publishArgs = ReleaseInstallers.BuildSlimSetupPublishArgs("setup.csproj", "win-x64", "out", "payload", crossPublish: false, launcherVersionOverride: "1.0.0");
            XAssert.Contains("-p:PublishSingleFile=true", publishArgs);
            XAssert.Contains("-p:IncludeAllContentForSelfExtract=true", publishArgs);
            XAssert.Contains("-p:EnableCompressionInSingleFile=true", publishArgs);
            XAssert.Contains("-p:SetupPayloadDir=payload", publishArgs);
            XAssert.Contains("-p:LauncherVersionName=1.0.0", publishArgs);

            // Verify dual update banners (Launcher vs Game)
            vm.LauncherReleases =
            [
                new LauncherReleaseOption("launcher-v1.1.0", "v1.1.0", "Launcher v1.1.0", "https://github.com/kornacious/liberty-city-vr/releases/tag/launcher-v1.1.0",
                    "Liberty-City-VR-Launcher-v1.1.0-win-x64.zip", "https://example.invalid/l.zip", "https://example.invalid/l.zip.sha256", null, IsNewer: true)
            ];
            XAssert.True(vm.HasAvailableUpdate());
            XAssert.Contains("Launcher update available: v1.1.0", vm.AvailableUpdateBannerText() ?? "", StringComparison.Ordinal);

            // RefreshWindowsPortFiles must succeed even when vehicle_placements.bundled.ini is absent in a lightweight port-files tree.
            var portOnlyRepo = Path.Combine(root, "port-only-repo");
            Directory.CreateDirectory(Path.Combine(portOnlyRepo, "overlay", "gamefiles", "models", "vrhands"));
            File.WriteAllText(Path.Combine(portOnlyRepo, "overlay", "gamefiles", "models", "vrhands", "BigHandsAlbedo.png"), "png");
            var pcvrDataOut = Path.Combine(root, "pcvr-data-out");
            Workflows.RefreshWindowsPortFiles(portOnlyRepo, pcvrDataOut, CancellationToken.None);
            XAssert.True(File.Exists(Path.Combine(pcvrDataOut, "models", "vrhands", "BigHandsAlbedo.png")));

            // Manage Music maintains independent PCVR and Standalone Headset playlists when switching MusicTarget
            vm.MusicTarget = GameTarget.WindowsPcvr;
            vm.Playlist.Load(new MusicLibrarySnapshot(new string('1', 64), [new MusicEntry { Name = "pcvr-a.mp3" }, new MusicEntry { Name = "pcvr-b.mp3" }]));
            vm.MusicTarget = GameTarget.Quest;
            vm.Playlist.Load(new MusicLibrarySnapshot(new string('2', 64), [new MusicEntry { Name = "quest-x.mp3" }]));
            XAssert.Single(vm.Playlist.Tracks);
            XAssert.Equal("quest-x.mp3", vm.Playlist.Tracks[0].Name);
            vm.MusicTarget = GameTarget.WindowsPcvr;
            XAssert.Equal(2, vm.Playlist.Tracks.Count);
            XAssert.True(vm.Playlist.Move(0, 1));
            XAssert.Equal("pcvr-b.mp3", vm.Playlist.Tracks[0].Name);
            XAssert.True(vm.Playlist.Dirty);
            XAssert.False(vm.HeadsetPlaylist.Dirty);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void BuildCompletionFeedbackSettingsDefaultOnAndPersist()
    {
        var root = CreateTempRoot("feedback-settings");
        try
        {
            var repo = CreateFakeRepo(root, 914, "0.9.14");
            var settingsDir = Path.Combine(root, "settings");
            var store = new SettingsStore(settingsDir);

            // Defaults are enabled on a fresh ManagerSettings instance.
            var fresh = new ManagerSettings { Repository = repo, Workplace = Path.Combine(root, "work") };
            XAssert.True(fresh.NotifyOnBuildComplete);
            XAssert.True(fresh.PlaySoundOnBuildComplete);

            // Legacy JSON without the new keys defaults both toggles to true.
            Directory.CreateDirectory(settingsDir);
            var legacyJson = $$"""
                {
                  "Version": 1,
                  "Repository": "{{repo.Replace("\\", "\\\\")}}",
                  "Workplace": "{{Path.Combine(root, "work").Replace("\\", "\\\\")}}"
                }
                """;
            File.WriteAllText(store.FilePath, legacyJson);
            var loadedLegacy = store.Load();
            XAssert.True(loadedLegacy.NotifyOnBuildComplete);
            XAssert.True(loadedLegacy.PlaySoundOnBuildComplete);

            // Explicit false values persist cleanly.
            loadedLegacy.NotifyOnBuildComplete = false;
            loadedLegacy.PlaySoundOnBuildComplete = false;
            store.Save(loadedLegacy);

            var reloaded = store.Load();
            XAssert.False(reloaded.NotifyOnBuildComplete);
            XAssert.False(reloaded.PlaySoundOnBuildComplete);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void BuildCompletionFeedbackEmbedsDistinctValidWavsAndResolvesCommands()
    {
        var successWav = BuildCompletionFeedback.LoadEmbeddedWav(succeeded: true);
        var failureWav = BuildCompletionFeedback.LoadEmbeddedWav(succeeded: false);

        XAssert.True(successWav.Length > 1000);
        XAssert.True(failureWav.Length > 1000);
        XAssert.Equal("RIFF", System.Text.Encoding.ASCII.GetString(successWav, 0, 4));
        XAssert.Equal("WAVE", System.Text.Encoding.ASCII.GetString(successWav, 8, 4));
        XAssert.Equal("RIFF", System.Text.Encoding.ASCII.GetString(failureWav, 0, 4));
        XAssert.Equal("WAVE", System.Text.Encoding.ASCII.GetString(failureWav, 8, 4));
        XAssert.False(successWav.AsSpan().SequenceEqual(failureWav));

        // Verify both PCM WAV payloads contain audible (non-silent) waveform samples.
        static int PeakPcm16(byte[] wav)
        {
            var peak = 0;
            for (var i = 44; i + 1 < wav.Length; i += 2)
            {
                var sample = Math.Abs((int)BitConverter.ToInt16(wav, i));
                if (sample > peak) peak = sample;
            }
            return peak;
        }
        XAssert.True(PeakPcm16(successWav) > 10000, "Success WAV cue must not be silent.");
        XAssert.True(PeakPcm16(failureWav) > 10000, "Failure WAV cue must not be silent.");

        var root = CreateTempRoot("feedback-wav-cache");
        try
        {
            var cachedSuccess = BuildCompletionFeedback.EnsureCachedWavFile(succeeded: true, cacheDirectory: root);
            var cachedFailure = BuildCompletionFeedback.EnsureCachedWavFile(succeeded: false, cacheDirectory: root);
            XAssert.True(File.Exists(cachedSuccess));
            XAssert.True(File.Exists(cachedFailure));
            XAssert.Equal(successWav.Length, new FileInfo(cachedSuccess).Length);
            XAssert.Equal(failureWav.Length, new FileInfo(cachedFailure).Length);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }

        // Notification formatting & sanitization
        var (okTitle, okBody) = BuildCompletionFeedback.FormatNotification("Build & Install PCVR", succeeded: true, detail: "Completed successfully.");
        XAssert.Equal("Build & Install PCVR — Succeeded", okTitle);
        XAssert.Equal("Completed successfully.", okBody);

        var (failTitle, failBody) = BuildCompletionFeedback.FormatNotification("Build & Deploy APK\n", succeeded: false, detail: "Line 1\r\nLine 2");
        XAssert.Equal("Build & Deploy APK — Failed", failTitle);
        XAssert.Equal("Line 1 Line 2", failBody);

        // Linux audio player priority: pw-play > paplay > aplay > ffplay
        var pw = BuildCompletionFeedback.ResolveLinuxAudioPlayerCommand(
            name => name is "pw-play" or "paplay" ? $"/usr/bin/{name}" : null, "/tmp/a.wav");
        XAssert.NotNull(pw);
        XAssert.Equal("/usr/bin/pw-play", pw!.Executable);
        XAssert.Equal(["/tmp/a.wav"], pw.Arguments);

        var pa = BuildCompletionFeedback.ResolveLinuxAudioPlayerCommand(
            name => name is "paplay" or "aplay" ? $"/usr/bin/{name}" : null, "/tmp/a.wav");
        XAssert.NotNull(pa);
        XAssert.Equal("/usr/bin/paplay", pa!.Executable);

        var aplay = BuildCompletionFeedback.ResolveLinuxAudioPlayerCommand(
            name => name == "aplay" ? "/usr/bin/aplay" : null, "/tmp/a.wav");
        XAssert.NotNull(aplay);
        XAssert.Equal(["-q", "/tmp/a.wav"], aplay!.Arguments);

        var ffplay = BuildCompletionFeedback.ResolveLinuxAudioPlayerCommand(
            name => name == "ffplay" ? "/usr/bin/ffplay" : null, "/tmp/a.wav");
        XAssert.NotNull(ffplay);
        XAssert.Contains("-autoexit", ffplay!.Arguments);

        XAssert.Null(BuildCompletionFeedback.ResolveLinuxAudioPlayerCommand(_ => null, "/tmp/a.wav"));

        // Linux notification priority: notify-send > gdbus > kdialog
        var ns = BuildCompletionFeedback.ResolveLinuxNotificationCommand(
            name => name is "notify-send" or "gdbus" ? $"/usr/bin/{name}" : null, "Title", "Body", succeeded: false);
        XAssert.NotNull(ns);
        XAssert.Equal("/usr/bin/notify-send", ns!.Executable);
        XAssert.Contains("--icon=dialog-error", ns.Arguments);
        XAssert.Contains("Title", ns.Arguments);
        XAssert.Contains("Body", ns.Arguments);

        var gdbus = BuildCompletionFeedback.ResolveLinuxNotificationCommand(
            name => name == "gdbus" ? "/usr/bin/gdbus" : null, "Title", "Body", succeeded: true);
        XAssert.NotNull(gdbus);
        XAssert.Equal("/usr/bin/gdbus", gdbus!.Executable);
        XAssert.Contains("dialog-information", gdbus.Arguments);

        var kdialog = BuildCompletionFeedback.ResolveLinuxNotificationCommand(
            name => name == "kdialog" ? "/usr/bin/kdialog" : null, "Title", "Body", succeeded: true);
        XAssert.NotNull(kdialog);
        XAssert.Equal("/usr/bin/kdialog", kdialog!.Executable);

        XAssert.Null(BuildCompletionFeedback.ResolveLinuxNotificationCommand(_ => null, "Title", "Body", succeeded: true));
    }

    [Fact]
    public void InstalledLauncherUpdatesSeparatePcvrAndStandaloneRootsInSettings()
    {
        var root = CreateTempRoot("installed-separate-roots");
        try
        {
            var installRoot = Path.Combine(root, "LauncherDir");
            var launcherDir = Path.Combine(installRoot, "launcher");
            var customPcvr = Path.Combine(root, "MyPcvr");
            var customStandalone = Path.Combine(root, "MyStandalone");
            var retailPc = Path.Combine(root, "GTA3Retail");
            Directory.CreateDirectory(launcherDir);
            Directory.CreateDirectory(retailPc);

            var desktopTarget = PcvrWorkflow.HostTarget;
            LauncherProfiles.Write(Path.Combine(launcherDir, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = "..",
                Target = desktopTarget.ToString(),
                InitialTarget = desktopTarget.ToString(),
                Workplace = "../tools",
                InstalledTag = "launcher-v1.1.0",
                ToolsDirectory = "../tools/bundled",
                PortFilesDirectory = "port-files"
            });

            var resolved = LauncherProfiles.Load(launcherDir);
            var vm = new LauncherViewModel(resolvedProfile: resolved, baseDirectory: launcherDir);
            XAssert.Equal("", vm.DraftPcvrRoot);
            XAssert.Equal("", vm.DraftStandaloneRoot);

            // Reject overlapping PCVR & Standalone roots
            vm.DraftPcvrRoot = customPcvr;
            vm.DraftStandaloneRoot = customPcvr;
            XAssert.False(vm.SaveSettingsFromDraft());

            // Reject overlap with retail GameDirectory
            vm.Draft.GameDirectory = retailPc;
            vm.DraftPcvrRoot = retailPc;
            vm.DraftStandaloneRoot = customStandalone;
            XAssert.False(vm.SaveSettingsFromDraft());

            // Save distinct custom roots
            vm.DraftPcvrRoot = customPcvr;
            vm.DraftStandaloneRoot = customStandalone;
            XAssert.True(vm.SaveSettingsFromDraft());

            XAssert.Equal(Path.Combine(customPcvr, "app"), vm.Profile.PortablePcvrPaths!.Install);
            XAssert.Equal(Path.Combine(customPcvr, "data"), vm.Profile.PortablePcvrPaths!.Data);
            XAssert.Equal(Path.Combine(customPcvr, "user"), vm.Profile.PortablePcvrPaths!.User);
            XAssert.Equal(Path.Combine(customStandalone, "source"), vm.Profile.StandalonePaths!.SourceDirectory);
            var expectedAppSetting = desktopTarget == GameTarget.LinuxPcvr
                ? vm.Settings.LinuxPcvrInstallDirectory
                : vm.Settings.PcvrInstallDirectory;
            XAssert.Equal(Path.Combine(customPcvr, "app"), expectedAppSetting);

            // Reload from disk to confirm persistence in launcher-profile.json
            var reloaded = LauncherProfiles.Load(launcherDir);
            XAssert.Equal(Path.GetFullPath(customPcvr), reloaded.EffectivePcvrRoot);
            XAssert.Equal(Path.GetFullPath(customStandalone), reloaded.EffectiveStandaloneRoot);

            // Clearing resets back to default <InstallRoot>/pcvr and <InstallRoot>/standalone
            vm.DraftPcvrRoot = "";
            vm.DraftStandaloneRoot = "";
            XAssert.True(vm.SaveSettingsFromDraft());
            XAssert.Equal(Path.Combine(installRoot, "pcvr", "app"), vm.Profile.PortablePcvrPaths!.Install);
            XAssert.Equal(Path.Combine(installRoot, "standalone", "source"), vm.Profile.StandalonePaths!.SourceDirectory);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void MultiplayerConfigStorePreservesExistingKeysAndFindsCompanions()
    {
        var root = CreateTempRoot("mp-config");
        try
        {
            var userDir = Path.Combine(root, "user");
            var appDir = Path.Combine(root, "app");
            Directory.CreateDirectory(userDir);
            Directory.CreateDirectory(appDir);

            var cfgPath = MultiplayerConfigStore.ResolveConfigPath(userDir);
            File.WriteAllText(cfgPath,
                "# Liberty City VR Multiplayer Configuration (auto-saved)\n" +
                "version=1\n" +
                "mode=10\n" +
                "coop_difficulty=2\n" +
                "voice_mode=1\n" +
                "direct_host_ip=127.0.0.1\n");

            var updated = new MultiplayerConfig
            {
                PlayerName = "ClaudeHost",
                DirectHostIp = "192.168.1.42",
                DirectPort = 24500,
                BrokerIp = "broker.libertyvr.example",
                BrokerPort = 24600,
                LobbyPassword = "CREW",
                InviteOnly = true,
                MaxPlayers = 8
            };
            MultiplayerConfigStore.Save(cfgPath, updated);

            var rawText = File.ReadAllText(cfgPath);
            XAssert.Contains("mode=10", rawText, StringComparison.Ordinal);
            XAssert.Contains("coop_difficulty=2", rawText, StringComparison.Ordinal);
            XAssert.Contains("voice_mode=1", rawText, StringComparison.Ordinal);

            var reloaded = MultiplayerConfigStore.Load(cfgPath);
            XAssert.Equal("ClaudeHost", reloaded.PlayerName);
            XAssert.Equal("192.168.1.42", reloaded.DirectHostIp);
            XAssert.Equal(24500, reloaded.DirectPort);
            XAssert.Equal("broker.libertyvr.example", reloaded.BrokerIp);
            XAssert.Equal(24600, reloaded.BrokerPort);
            XAssert.Equal("CREW", reloaded.LobbyPassword);
            XAssert.True(reloaded.InviteOnly);
            XAssert.Equal(8, reloaded.MaxPlayers);

            var target = OperatingSystem.IsWindows() ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
            var srvFile = Path.Combine(appDir, MultiplayerTools.ExecutableName(MultiplayerTools.DedicatedServerBaseName, target));
            File.WriteAllText(srvFile, "stub");
            XAssert.Equal(srvFile, MultiplayerTools.FindCompanionExecutable(appDir, MultiplayerTools.DedicatedServerBaseName, target));

            var srvArgs = MultiplayerTools.BuildServerLaunchArgs(reloaded, headless: true);
            XAssert.Contains("--headless", srvArgs);
            XAssert.Contains("--invite-only", srvArgs);
            XAssert.Contains("broker.libertyvr.example", srvArgs);

            var flatArgs = MultiplayerTools.BuildFlatClientLaunchArgs(reloaded);
            XAssert.Contains("--connect", flatArgs);
            XAssert.Contains("192.168.1.42", flatArgs);
            XAssert.Contains("ClaudeHost", flatArgs);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }
}
