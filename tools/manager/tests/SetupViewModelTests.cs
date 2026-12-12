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
    public void InitializesFromSavedSettingsAndBundledSourceKit()
    {
        var root = CreateTempRoot("init");
        try
        {
            var kit = Path.Combine(root, "kit");
            var nested = Path.Combine(kit, "Setup");
            var gameDir = Path.Combine(root, "gta3");
            var iso = Path.Combine(root, "gta3-xbox.iso");
            Directory.CreateDirectory(Path.Combine(kit, "overlay", "android", "app"));
            Directory.CreateDirectory(nested);
            Directory.CreateDirectory(gameDir);
            File.WriteAllText(Path.Combine(kit, "SETUP.bat"), "@echo off\n");
            File.WriteAllText(Path.Combine(kit, "overlay", "android", "app", "build.gradle.kts"), "versionCode = 912\n");
            File.WriteAllText(iso, "iso");

            var settings = new ManagerSettings { GameDirectory = gameDir };
            settings.Actions[ManagerAction.BuildAndInstall] = new ActionOptions
            {
                Target = GameTarget.WindowsPcvr,
                Release = false,
                EnableStandaloneUpdateCheck = true,
                XboxIsoPath = iso
            };

            var vm = new SetupViewModel(
                loadedSettings: settings,
                logsDirectory: Path.Combine(root, "logs"),
                baseDirectory: nested,
                isWindowsHost: true);

            XAssert.Equal(kit, vm.Settings.Repository);
            XAssert.Equal(GameTarget.WindowsPcvr, vm.Target);
            XAssert.False(vm.IsQuest);
            XAssert.Equal(gameDir, vm.PcFolder);
            XAssert.Equal(iso, vm.XboxImage);
            XAssert.True(vm.EnableStandaloneUpdateCheck);
            XAssert.Equal(0, vm.Step);
            XAssert.Equal("Where will you play?", vm.HeadingText);
            XAssert.Equal("Continue", vm.NextButtonText);
            XAssert.False(vm.BackButtonVisible);
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
    }

    [Fact]
    public void TargetSwitchingResetsReadinessAndUpdatesSelection()
    {
        var vm = new SetupViewModel(loadedSettings: new ManagerSettings(), logsDirectory: Path.GetTempPath(), baseDirectory: "", isWindowsHost: true);
        vm.Target = GameTarget.Quest;
        vm.Readiness = new SetupReadiness([], NeedsAndroidConsent: true);
        vm.AcceptedAndroidConsent = true;
        vm.InstallUpstate = true;
        vm.InstallTriPack = true;
        vm.TriPackUrl = "https://example.invalid/tripack.rar";
        vm.EnableStandaloneUpdateCheck = true;
        vm.UpdateExistingQuestInstall = true;

        var questSelection = vm.Selection;
        XAssert.Equal(GameTarget.Quest, questSelection.Target);
        XAssert.False(questSelection.InstallTriPack);
        XAssert.True(questSelection.EnableStandaloneUpdateCheck);
        XAssert.True(questSelection.UpdateExistingQuestInstall);
        XAssert.Null(questSelection.InstallRoot);

        vm.Target = GameTarget.WindowsPcvr;
        XAssert.Null(vm.Readiness);
        XAssert.False(vm.AcceptedAndroidConsent);

        var pcvrSelection = vm.Selection;
        XAssert.Equal(GameTarget.WindowsPcvr, pcvrSelection.Target);
        XAssert.True(pcvrSelection.InstallTriPack);
        XAssert.Equal("https://example.invalid/tripack.rar", pcvrSelection.TriPackArchive);
        XAssert.False(pcvrSelection.EnableStandaloneUpdateCheck);
        XAssert.False(pcvrSelection.UpdateExistingQuestInstall);
        XAssert.False(string.IsNullOrWhiteSpace(pcvrSelection.InstallRoot));
    }

    [Fact]
    public void ReadinessAndAndroidConsentGateInstallButton()
    {
        var vm = new SetupViewModel(loadedSettings: new ManagerSettings(), logsDirectory: Path.GetTempPath(), baseDirectory: "", isWindowsHost: true);
        vm.Step = 2;

        XAssert.Equal("Check again", vm.NextButtonText);
        XAssert.True(vm.NextButtonEnabled);
        XAssert.False(vm.CanProceedToInstall);

        vm.Readiness = new SetupReadiness([], NeedsAndroidConsent: true);
        XAssert.Equal("Install", vm.NextButtonText);
        XAssert.False(vm.NextButtonEnabled);
        XAssert.False(vm.CanProceedToInstall);

        vm.AcceptedAndroidConsent = true;
        XAssert.True(vm.NextButtonEnabled);
        XAssert.True(vm.CanProceedToInstall);

        vm.BeginWork();
        XAssert.False(vm.HelpButtonEnabled);
        XAssert.Equal("Cancel", vm.BackButtonText);
        XAssert.True(vm.BackButtonVisible);
        XAssert.False(vm.NextButtonEnabled);

        vm.MarkCancellationRequested();
        XAssert.False(vm.BackButtonEnabled);

        vm.EndWork();
        XAssert.True(vm.HelpButtonEnabled);
        XAssert.Equal("Back", vm.BackButtonText);
        XAssert.True(vm.BackButtonEnabled);
    }

    [Fact]
    public void HelpToggleAndBackNavigationBehaveCorrectly()
    {
        var vm = new SetupViewModel(loadedSettings: new ManagerSettings(), logsDirectory: Path.GetTempPath(), baseDirectory: "", isWindowsHost: true);
        vm.Step = 1;
        vm.Error = "Previous error";

        vm.ToggleHelp();
        XAssert.True(vm.HelpOpen);
        XAssert.Null(vm.Error);
        XAssert.Equal("Setup help", vm.HeadingText);
        XAssert.Equal("Close help", vm.HelpButtonText);
        XAssert.False(vm.BackButtonVisible);
        XAssert.False(vm.NextButtonVisible);

        vm.ToggleHelp();
        XAssert.False(vm.HelpOpen);
        XAssert.Equal("Find your GTA III files", vm.HeadingText);
        XAssert.True(vm.BackButtonVisible);
        XAssert.True(vm.NextButtonVisible);

        XAssert.True(vm.TryStepBack());
        XAssert.Equal(0, vm.Step);

        var sidebar = vm.BuildStepSidebarItems();
        XAssert.Equal(4, sidebar.Count);
        XAssert.Equal("●", sidebar[0].Marker);
        XAssert.Equal("current", sidebar[0].StyleClass);
        XAssert.Equal("○", sidebar[1].Marker);
    }

    [Fact]
    public void InstallPlanProgressAndStepVisualStatesTrackCorrectly()
    {
        var vm = new SetupViewModel(loadedSettings: new ManagerSettings(), logsDirectory: Path.GetTempPath(), baseDirectory: "", isWindowsHost: true);
        vm.Target = GameTarget.WindowsPcvr;
        vm.PcFolder = "C:/dummy-pc";
        vm.BeginInstallPlan(hasPrebuiltBundle: true);

        XAssert.Equal(3, vm.Step);
        XAssert.NotEmpty(vm.InstallSteps);
        XAssert.Equal(0, vm.ActiveInstallStepIndex);

        var prepDisplay = vm.ApplyProgress(new InstallProgress(InstallStage.PreparingGameFiles, Completed: 4, Total: 10, CountingFiles: true, Detail: "Copying"));
        XAssert.False(prepDisplay.IsIndeterminate);
        XAssert.Equal(10, prepDisplay.Maximum);
        XAssert.Equal(4, prepDisplay.Value);
        XAssert.Contains("4 of 10 files verified for this copy", prepDisplay.CounterText, StringComparison.Ordinal);

        var failedIndex = vm.ActiveInstallStepIndex;
        var failedRows = vm.ComputeStepRowStates(failedStepIndex: failedIndex);
        XAssert.Equal(InstallStepVisualState.Failed, failedRows[failedIndex].VisualState);
        XAssert.Equal("✕", failedRows[failedIndex].Icon);

        vm.Result = new InstallResult(InstallStatus.Installed, InstallStage.Finalizing, true, "Ready");
        XAssert.Equal("Liberty City VR is ready", vm.HeadingText);
        XAssert.Equal("Done", vm.NextButtonText);

        vm.ActiveInstallStepIndex = vm.InstallSteps.Count;
        var doneRows = vm.ComputeStepRowStates(failedStepIndex: null);
        XAssert.All(doneRows, row => XAssert.Equal(InstallStepVisualState.Done, row.VisualState));

        vm.Result = new InstallResult(InstallStatus.Failed, InstallStage.BuildingGame, false, "Build error");
        XAssert.Equal("Setup couldn’t finish", vm.HeadingText);
        XAssert.Equal("Try again", vm.NextButtonText);
    }

    [Fact]
    public void ResolveLauncherExecutableFollowsPriorityOrder()
    {
        var root = Path.Combine(Path.GetTempPath(), $"setup-vm-resolve-{Guid.NewGuid():N}");
        Directory.CreateDirectory(root);
        try
        {
            var preferred = Path.Combine(root, "preferred");
            var baseDir = Path.Combine(root, "base");
            var repo = Path.Combine(root, "repo");
            Directory.CreateDirectory(preferred);
            Directory.CreateDirectory(baseDir);
            Directory.CreateDirectory(Path.Combine(repo, "Setup"));

            var settings = new ManagerSettings { Repository = repo };
            var vm = new SetupViewModel(loadedSettings: settings, logsDirectory: root, baseDirectory: baseDir, isWindowsHost: true);

            XAssert.Null(vm.ResolveLauncherExecutable(preferred));

            var bat = Path.Combine(repo, "LAUNCHER.bat");
            File.WriteAllText(bat, "@echo off\n");
            XAssert.Equal(bat, vm.ResolveLauncherExecutable(preferred));

            var repoSetupExe = Path.Combine(repo, "Setup", "LibertyVRLauncher.exe");
            File.WriteAllText(repoSetupExe, "");
            XAssert.Equal(repoSetupExe, vm.ResolveLauncherExecutable(preferred));

            var baseExe = Path.Combine(baseDir, "LibertyVRLauncher.exe");
            File.WriteAllText(baseExe, "");
            XAssert.Equal(baseExe, vm.ResolveLauncherExecutable(preferred));

            var prefExe = Path.Combine(preferred, "LibertyVRLauncher.exe");
            File.WriteAllText(prefExe, "");
            XAssert.Equal(prefExe, vm.ResolveLauncherExecutable(preferred));
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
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
}
