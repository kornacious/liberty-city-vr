using System.Diagnostics;
using System.Text;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;

namespace LibertyManager;

public enum LauncherViewMode { Home, Configuration }
public enum ConfigSection { BuildAndInstall, Appearance, Mods, ManageMusic, TransferSaves, Update, Diagnostics, Settings }
public enum AppearanceTab { BaseAndMode, TriPack }
public enum SettingsToolTab { Android, Pcvr, Common }

public sealed partial class LauncherWindow : Window, IDisposable
{
    private readonly ResolvedLauncherProfile profile;
    private readonly SettingsStore store;
    private readonly string logsDirectory;
    private ManagerSettings settings;
    private ManagerSettings draft;

    private bool IsFullMode => profile.IsFull;
    private bool IsPcvrPortable => profile.IsPcvrPortable;
    private bool IsStandaloneOnly => profile.IsStandaloneHeadset;
    private bool HasSourceKit =>
        !string.IsNullOrWhiteSpace(settings.Repository) &&
        File.Exists(Path.Combine(settings.Repository, "overlay", "android", "app", "build.gradle.kts")) &&
        Directory.Exists(Path.Combine(settings.Repository, "patches"));
    private bool HasGitRepository =>
        !string.IsNullOrWhiteSpace(settings.Repository) &&
        (Directory.Exists(Path.Combine(settings.Repository, ".git")) || File.Exists(Path.Combine(settings.Repository, ".git")));

    private string CurrentVersionTag
    {
        get
        {
            var raw = !string.IsNullOrWhiteSpace(profile.InstalledTag)
                ? profile.InstalledTag!
                : ReleaseInstallers.DefaultReleaseTag(settings.Repository);
            return raw.StartsWith('v') || raw.StartsWith('V') ? raw : "v" + raw;
        }
    }

    // Portable PCVR release update cache
    private IReadOnlyList<PortableReleaseOption> portableReleases = [];
    private string? portableUpdateError;

    // Navigation state
    private LauncherViewMode viewMode = LauncherViewMode.Home;
    private ConfigSection configSection = ConfigSection.BuildAndInstall;
    private SettingsToolTab settingsTab = SettingsToolTab.Android;
    private bool advancedPcvrOverridesOpen;

    // Launcher Home & Build state
    private GameTarget launcherTarget;
    private IReadOnlyList<PcvrBuild> discoveredBuilds = [];
    private string selectedBuildDir = "";
    private PcvrAssetState? cachedPcvrAssets;
    private HeadsetAssetState? standaloneHeadsetState;
    private string? standaloneHeadsetSummary;
    private string? standaloneHeadsetModel;
    private InstalledApkVersion? standaloneInstalledApk;
    private bool standaloneReleaseSigning;
    private ActionOptions buildOptions;

    // Appearance / Pre-launch Assets state
    private GameTarget appearanceTarget;
    private AppearanceTab appearanceTab = AppearanceTab.BaseAndMode;
    private string? appearanceStatusBanner;

    // Game Asset validation redirect state
    private string? pcAssetError;
    private string? xboxAssetError;
    private bool redirectedFromBuild;

    // Update state
    private RepositoryUpdateOverview? updateOverview;
    private bool updateCheckRunning;
    private bool selectBleedingEdge;
    private string? selectedUpdateTag;
    private bool rebuildGameAfterRestart;

    // Mods state
    private GameTarget modTarget;
    private string upstateLocalArchive = "";
    private string triPackLocalArchive = "";
    private string? modStatusBanner;
    private ModStatus? cachedQuestUpstateStatus;

    // Manage Music state
    private readonly OrderedMusic playlist = new();
    private string? selectedTrackName;
    private string[] pendingMusicImports = [];
    private bool musicValidateOnly;
    private string musicBoardExport = "";
    private string? musicStatusBanner;

    // Transfer & Saves state
    private SaveProfile saveProfile = SaveProfile.Classic;
    private string? customSaveFolder;
    private SaveTransferDirection saveDirection = SaveTransferDirection.QuestToPc;
    private readonly HashSet<int> selectedSaveSlots = [1];
    private string? saveStatusBanner;
    private bool headsetSavesConnected;
    private bool headsetSavesChecking;
    private string? headsetSavesStatus;
    private SaveSlotInfo[]? headsetSaveSlots;

    // Diagnostics state
    private string? diagnosticsSummary;

    // Background execution & Activity Drawer
    private CancellationTokenSource? workCts;
    private bool closeAfterCancel;
    private bool activityLogExpanded;
    private readonly Queue<string> logLines = new();
    private string? lastLogPath;

    public LauncherWindow() : this(new LauncherStartupOptions(null, null, false)) { }

    public LauncherWindow(LauncherStartupOptions startup)
    {
        InitializeComponent();
        profile = LauncherProfiles.Load(
            baseDirectory: AppContext.BaseDirectory,
            explicitProfilePath: startup.ProfilePath,
            modeOverride: startup.ModeOverride,
            installRootOverride: startup.InstallRootOverride);

        var effectiveSettingsDir = !string.IsNullOrWhiteSpace(startup.SettingsDirectory)
            ? startup.SettingsDirectory
            : profile.IsolatedSettingsDirectory;
        store = string.IsNullOrWhiteSpace(effectiveSettingsDir)
            ? new SettingsStore()
            : new SettingsStore(effectiveSettingsDir);
        logsDirectory = profile.IsolatedLogsDirectory ?? Path.Combine(store.DirectoryPath, "logs");

        try
        {
            settings = store.Load();
        }
        catch (Exception)
        {
            settings = new ManagerSettings();
        }

        // Apply profile-pinned paths and bundled helpers cleanly.
        ApplyProfileOverridesToSettings(settings);

        // If running from a bundled Setup/ folder inside a kit in Full mode, point Repository to the kit root.
        if (IsFullMode)
        {
            for (var candidate = new DirectoryInfo(AppContext.BaseDirectory); candidate is not null; candidate = candidate.Parent)
            {
                if (File.Exists(Path.Combine(candidate.FullName, "overlay", "android", "app", "build.gradle.kts")) &&
                    Directory.Exists(Path.Combine(candidate.FullName, "patches")))
                {
                    if (!Directory.Exists(settings.Repository) ||
                        !File.Exists(Path.Combine(settings.Repository, "overlay", "android", "app", "build.gradle.kts")))
                    {
                        settings.Repository = candidate.FullName;
                    }
                    break;
                }
            }
        }

        draft = settings with { Actions = new(settings.Actions) };
        if (IsPcvrPortable)
        {
            launcherTarget = profile.DesktopTarget;
            modTarget = profile.DesktopTarget;
            appearanceTarget = profile.DesktopTarget;
            configSection = ConfigSection.Appearance;
            settingsTab = SettingsToolTab.Common;
        }
        else if (IsStandaloneOnly)
        {
            launcherTarget = GameTarget.Quest;
            modTarget = GameTarget.Quest;
            appearanceTarget = GameTarget.Quest;
            configSection = ConfigSection.Appearance;
            settingsTab = SettingsToolTab.Android;
        }
        else
        {
            launcherTarget = settings.LauncherTarget is GameTarget.Quest or GameTarget.WindowsPcvr or GameTarget.LinuxPcvr
                ? settings.LauncherTarget
                : PcvrWorkflow.HostTarget;
            if (launcherTarget == GameTarget.LinuxPcvr && OperatingSystem.IsWindows()) launcherTarget = GameTarget.WindowsPcvr;
            if (launcherTarget == GameTarget.WindowsPcvr && OperatingSystem.IsLinux()) launcherTarget = GameTarget.LinuxPcvr;
            modTarget = PcvrWorkflow.HostTarget;
            appearanceTarget = launcherTarget;
        }

        buildOptions = settings.Actions.TryGetValue(ManagerAction.BuildAndInstall, out var savedBuild)
            ? savedBuild with { }
            : new ActionOptions { Target = IsStandaloneOnly ? GameTarget.Quest : PcvrWorkflow.HostTarget, InstallPcVariant = true };
        if (IsStandaloneOnly)
            buildOptions.Target = GameTarget.Quest;
        else if (buildOptions.Target == GameTarget.Quest && !settings.Actions.ContainsKey(ManagerAction.BuildAndInstall))
            buildOptions.Target = PcvrWorkflow.HostTarget;
        if (!string.IsNullOrWhiteSpace(settings.XboxIsoPath) && string.IsNullOrWhiteSpace(buildOptions.XboxIsoPath))
            buildOptions.XboxIsoPath = settings.XboxIsoPath;

        selectBleedingEdge = !IsPcvrPortable && settings.UpdateChannel == UpdateChannel.BleedingEdge;
        saveProfile = IsStandaloneOnly ? SaveProfile.Classic : SaveTransfer.ActivePcvrSaveProfile(settings, profile.DesktopTarget);
        RefreshDiscoveredBuilds();

        if (!string.IsNullOrWhiteSpace(startup.InitialPage))
            ApplyInitialPage(startup.InitialPage);

        ActivityToggleLogButton.Click += (_, _) =>
        {
            activityLogExpanded = !activityLogExpanded;
            ActivityLogBox.IsVisible = activityLogExpanded;
            ActivityToggleLogButton.Content = activityLogExpanded ? "Hide Log" : "Show Log";
        };
        ActivityActionButton.Click += (_, _) =>
        {
            if (workCts is not null)
            {
                workCts.Cancel();
                ActivityStatus.Text = "Cancelling; waiting for cleanup…";
                ActivityActionButton.IsEnabled = false;
            }
            else
            {
                ActivityDrawer.IsVisible = false;
            }
        };

        Closing += (_, e) =>
        {
            if (workCts is null) return;
            closeAfterCancel = true;
            e.Cancel = true;
            workCts.Cancel();
            ActivityStatus.Text = "Cancelling before exit…";
        };
        Closed += (_, _) => Dispose();

        UpdateWindowTitle();
        Render();

        Opened += (_, _) =>
        {
            if (settings.AutoCheckUpdates)
                _ = CheckUpdatesAsync(silent: true);

            if (startup.PostUpdateBuild || settings.PendingPostUpdateBuild)
            {
                settings.PendingPostUpdateBuild = false;
                draft.PendingPostUpdateBuild = false;
                TryPersistSettings(settings);
                _ = StartBuildFromCurrentOptionsAsync(fromLauncherHome: true);
            }
        };
    }

    private void ApplyInitialPage(string page)
    {
        if (page.Equals("Home", StringComparison.OrdinalIgnoreCase) || page.Equals("Launcher", StringComparison.OrdinalIgnoreCase))
        {
            viewMode = LauncherViewMode.Home;
            return;
        }
        viewMode = LauncherViewMode.Configuration;
        configSection = page.ToLowerInvariant() switch
        {
            "buildandinstall" or "build" => ConfigSection.BuildAndInstall,
            "appearance" or "assets" or "tripack" or "tri-pack" => ConfigSection.Appearance,
            "managemods" or "mods" => ConfigSection.Mods,
            "managemusic" or "music" => ConfigSection.ManageMusic,
            "transfersave" or "saves" or "questtopc" or "pctoquest" => ConfigSection.TransferSaves,
            "update" => ConfigSection.Update,
            "diagnosepcvr" or "diagnostics" => ConfigSection.Diagnostics,
            "settings" => ConfigSection.Settings,
            _ => ConfigSection.BuildAndInstall
        };
    }

    private void ApplyProfileOverridesToSettings(ManagerSettings target)
    {
        if (IsPcvrPortable && profile.PortablePcvrPaths is { } pp)
        {
            if (pp.Target == GameTarget.LinuxPcvr)
            {
                target.LinuxPcvrInstallDirectory = pp.Install;
                target.LinuxPcvrDataDirectory = pp.Data;
                target.LinuxPcvrUserDirectory = pp.User;
            }
            else
            {
                target.PcvrInstallDirectory = pp.Install;
                target.PcvrDataDirectory = pp.Data;
                target.PcvrUserDirectory = pp.User;
            }
            if (!string.IsNullOrWhiteSpace(profile.Workplace))
                target.Workplace = profile.Workplace;
            if (!string.IsNullOrWhiteSpace(profile.PortFilesDirectory) && Directory.Exists(profile.PortFilesDirectory))
                target.Repository = profile.PortFilesDirectory;
            if (string.IsNullOrWhiteSpace(target.SevenZip) && profile.FindBundledSevenZip() is { } bundled7z)
                target.SevenZip = bundled7z;
            target.LauncherTarget = pp.Target;
        }
        else if (IsStandaloneOnly)
        {
            if (!string.IsNullOrWhiteSpace(profile.Workplace))
                target.Workplace = profile.Workplace;
            if (!string.IsNullOrWhiteSpace(profile.Repository) && Directory.Exists(profile.Repository))
                target.Repository = profile.Repository;
            if (string.IsNullOrWhiteSpace(target.SevenZip) && profile.FindBundledSevenZip() is { } bundled7z)
                target.SevenZip = bundled7z;
            target.LauncherTarget = GameTarget.Quest;
        }
    }

    private void UpdateWindowTitle()
    {
        var ver = CurrentVersionTag;
        var baseName = IsPcvrPortable ? "Liberty City VR"
            : IsStandaloneOnly ? "Liberty City VR Headset Launcher"
            : "Liberty City VR Launcher";
        Title = viewMode == LauncherViewMode.Home
            ? $"{baseName} — {ver}"
            : $"{baseName} — Configuration ({ver})";
    }

    private void RefreshDiscoveredBuilds()
    {
        if (IsStandaloneOnly)
        {
            discoveredBuilds = [];
            selectedBuildDir = "";
            cachedPcvrAssets = null;
            return;
        }

        if (IsPcvrPortable && profile.PortablePcvrPaths is { } portablePaths)
        {
            var exe = Path.Combine(portablePaths.Install, portablePaths.Target == GameTarget.LinuxPcvr ? "libertyvr-game" : "libertyvr-game.exe");
            if (File.Exists(exe))
            {
                discoveredBuilds = [new PcvrBuild($"Portable — {CurrentVersionTag}", portablePaths.Install, portablePaths.Data, portablePaths.User)];
                selectedBuildDir = portablePaths.Install;
            }
            else
            {
                discoveredBuilds = [];
                selectedBuildDir = "";
            }
            RefreshPcvrAssetState();
            return;
        }

        try
        {
            var paths = PcvrPaths.From(settings, PcvrWorkflow.HostTarget);
            discoveredBuilds = PcvrBuilds.Discover(paths);
            if (!string.IsNullOrWhiteSpace(settings.SelectedPcvrVersion) &&
                discoveredBuilds.Any(b => b.Error is null && string.Equals(b.Directory, settings.SelectedPcvrVersion, Paths.Comparison)))
            {
                selectedBuildDir = settings.SelectedPcvrVersion;
            }
            else if (string.IsNullOrWhiteSpace(selectedBuildDir) ||
                     !discoveredBuilds.Any(b => b.Error is null && string.Equals(b.Directory, selectedBuildDir, Paths.Comparison)))
            {
                selectedBuildDir = discoveredBuilds.FirstOrDefault(b => b.Error is null)?.Directory ?? "";
            }
        }
        catch (Exception)
        {
            discoveredBuilds = [];
            selectedBuildDir = "";
        }
        RefreshPcvrAssetState();
    }

    private void RefreshPcvrAssetState()
    {
        if (IsStandaloneOnly)
        {
            cachedPcvrAssets = null;
            return;
        }
        try
        {
            cachedPcvrAssets = PreLaunchAssets.InspectPcvr(settings, profile.DesktopTarget, selectedBuildDir);
        }
        catch (Exception)
        {
            cachedPcvrAssets = null;
        }
    }

    private bool IsBusy => workCts is not null;

    public void Dispose()
    {
        var cts = Interlocked.Exchange(ref workCts, null);
        if (cts is null) return;
        try { cts.Cancel(); } catch (ObjectDisposedException) { }
        cts.Dispose();
    }

    private void Render()
    {
        UpdateWindowTitle();
        RootHost.Content = viewMode == LauncherViewMode.Home
            ? BuildLauncherHomeView()
            : BuildConfigurationShell();
    }

    private void NavigateTo(LauncherViewMode mode, ConfigSection? section = null)
    {
        if (section is { } s)
        {
            configSection = s;
            if (s == ConfigSection.Appearance)
            {
                appearanceTarget = launcherTarget;
                appearanceTab = AppearanceTab.BaseAndMode;
                appearanceStatusBanner = null;
            }
        }
        viewMode = mode;
        if (mode == LauncherViewMode.Home || configSection == ConfigSection.Appearance)
            RefreshDiscoveredBuilds();
        if (mode == LauncherViewMode.Configuration && configSection == ConfigSection.TransferSaves &&
            !IsPcvrPortable && !headsetSavesConnected && !headsetSavesChecking && headsetSavesStatus is null)
        {
            _ = RefreshHeadsetSavesAsync(silentIfUnavailable: true);
        }
        Render();
    }

    private void NavigateToAppearance(AppearanceTab tab, GameTarget? target = null)
    {
        appearanceTarget = target ?? launcherTarget;
        appearanceTab = appearanceTarget == GameTarget.Quest ? AppearanceTab.BaseAndMode : tab;
        appearanceStatusBanner = null;
        configSection = ConfigSection.Appearance;
        viewMode = LauncherViewMode.Configuration;
        RefreshDiscoveredBuilds();
        Render();
    }

    private Control BuildConfigurationShell()
    {
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("224,*") };

        // Left Sidebar (consistent width across all configuration pages)
        var sidebar = new Border
        {
            Background = BrushRes("SideBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(0, 0, 1, 0)
        };

        var navPanel = new StackPanel { Margin = new Thickness(16, 18, 16, 16), Spacing = 14 };
        var backBtn = MakeButton("←  Back to Launcher", () => NavigateTo(LauncherViewMode.Home));
        backBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
        backBtn.HorizontalContentAlignment = HorizontalAlignment.Left;
        navPanel.Children.Add(backBtn);

        var brand = new StackPanel { Spacing = 4, Margin = new Thickness(2, 4, 0, 2) };
        brand.Children.Add(new Border
        {
            Background = BrushRes("AmberBrush"),
            Height = 4,
            Width = 32,
            CornerRadius = new CornerRadius(2),
            HorizontalAlignment = HorizontalAlignment.Left,
            Margin = new Thickness(0, 0, 0, 4)
        });
        brand.Children.Add(new TextBlock { Text = "LIBERTY CITY VR", FontWeight = FontWeight.Black, FontSize = 18, LineHeight = 20 });
        brand.Children.Add(new TextBlock
        {
            Text = "CONFIGURE",
            FontWeight = FontWeight.Bold,
            Foreground = BrushRes("CyanBrush"),
            FontSize = 11,
            LetterSpacing = 2.5
        });
        navPanel.Children.Add(brand);
        navPanel.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1 });

        var navItems = new StackPanel { Spacing = 4 };
        var hasAssetErr = !string.IsNullOrEmpty(pcAssetError) || !string.IsNullOrEmpty(xboxAssetError);
        var hasUpdate = HasAvailableUpdate();

        if (IsFullMode)
        {
            AddNavItem(navItems, ConfigSection.BuildAndInstall, "Build & Install");
            AddNavItem(navItems, ConfigSection.Appearance, "Appearance");
            AddNavItem(navItems, ConfigSection.Mods, "Mods");
            AddNavItem(navItems, ConfigSection.ManageMusic, "Manage Music");
            AddNavItem(navItems, ConfigSection.TransferSaves, "Transfer & Saves");
            AddNavItem(navItems, ConfigSection.Update, "Update", hasUpdate ? "1" : null, "pill-amber");
            AddNavItem(navItems, ConfigSection.Diagnostics, "Diagnostics");
            AddNavItem(navItems, ConfigSection.Settings, "Settings", hasAssetErr ? "!" : null, "pill-red");
        }
        else if (IsPcvrPortable)
        {
            AddNavItem(navItems, ConfigSection.Appearance, "Appearance");
            AddNavItem(navItems, ConfigSection.Mods, "Mods");
            AddNavItem(navItems, ConfigSection.TransferSaves, "Transfer & Saves");
            AddNavItem(navItems, ConfigSection.Update, "Update", hasUpdate ? "1" : null, "pill-amber");
            AddNavItem(navItems, ConfigSection.Diagnostics, "Diagnostics");
            AddNavItem(navItems, ConfigSection.Settings, "Settings", hasAssetErr ? "!" : null, "pill-red");
        }
        else // StandaloneHeadset
        {
            if (HasSourceKit)
                AddNavItem(navItems, ConfigSection.BuildAndInstall, "Build & Deploy");
            AddNavItem(navItems, ConfigSection.Appearance, "Appearance");
            AddNavItem(navItems, ConfigSection.Mods, "Mods");
            AddNavItem(navItems, ConfigSection.ManageMusic, "Manage Music");
            AddNavItem(navItems, ConfigSection.TransferSaves, "Transfer & Saves");
            AddNavItem(navItems, ConfigSection.Update, "Update", hasUpdate ? "1" : null, "pill-amber");
            AddNavItem(navItems, ConfigSection.Settings, "Settings", hasAssetErr ? "!" : null, "pill-red");
        }
        navPanel.Children.Add(navItems);

        var repoFooter = new Border
        {
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(0, 1, 0, 0),
            Padding = new Thickness(16, 12)
        };
        var repoLabel = IsPcvrPortable
            ? $"Portable PCVR · {CurrentVersionTag}"
            : IsStandaloneOnly
                ? $"Headset Companion · {CurrentVersionTag}"
                : updateOverview is not null
                    ? $"Repo: {updateOverview.CurrentRefLabel} · {(updateOverview.IsClean ? "Clean" : "Modified")}"
                    : $"Version: {CurrentVersionTag}";
        repoFooter.Child = Copy(repoLabel, "dim");

        var sideDock = new DockPanel { LastChildFill = true };
        DockPanel.SetDock(repoFooter, Dock.Bottom);
        sideDock.Children.Add(repoFooter);
        sideDock.Children.Add(new ScrollViewer { Content = navPanel, HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled });
        sidebar.Child = sideDock;

        // Right page container (ScrollViewer inside fixed window size so pages never resize the window)
        var pageBody = configSection switch
        {
            ConfigSection.BuildAndInstall => BuildInstallPage(),
            ConfigSection.Appearance => BuildAppearancePage(),
            ConfigSection.Mods => BuildModsPage(),
            ConfigSection.ManageMusic => BuildMusicPage(),
            ConfigSection.TransferSaves => BuildTransferSavesPage(),
            ConfigSection.Update => BuildUpdatePage(),
            ConfigSection.Diagnostics => BuildDiagnosticsPage(),
            ConfigSection.Settings => BuildSettingsPage(),
            _ => BuildInstallPage()
        };

        var scroll = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            Content = new Border
            {
                Padding = new Thickness(28, 22, 28, 24),
                Child = pageBody
            }
        };

        Grid.SetColumn(sidebar, 0);
        Grid.SetColumn(scroll, 1);
        grid.Children.Add(sidebar);
        grid.Children.Add(scroll);
        return grid;
    }

    private void AddNavItem(StackPanel container, ConfigSection section, string label, string? badge = null, string? badgeStyle = null)
    {
        var active = configSection == section;
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        row.Children.Add(new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center });
        if (!string.IsNullOrEmpty(badge))
        {
            var pill = Pill(badge, badgeStyle ?? "pill-cyan");
            Grid.SetColumn(pill, 1);
            row.Children.Add(pill);
        }

        var btn = new Button
        {
            Content = row,
            Classes = { active ? "nav-active" : "nav" },
            IsEnabled = !IsBusy || active
        };
        btn.Click += (_, _) =>
        {
            if (configSection == section) return;
            configSection = section;
            if (section == ConfigSection.Appearance)
                RefreshPcvrAssetState();
            if (section == ConfigSection.Update && updateOverview is null && !updateCheckRunning)
                _ = CheckUpdatesAsync(silent: true);
            if (section == ConfigSection.TransferSaves && !IsPcvrPortable && !headsetSavesConnected && !headsetSavesChecking && headsetSavesStatus is null)
                _ = RefreshHeadsetSavesAsync(silentIfUnavailable: true);
            Render();
        };
        container.Children.Add(btn);
    }

    private async Task RunBackgroundWorkAsync(string title, Func<PrivateLog, CommandRunner, CancellationToken, Task> work, Action? onSuccess = null)
    {
        if (workCts is not null) return;
        workCts = new CancellationTokenSource();
        var token = workCts.Token;

        logLines.Clear();
        ActivityDrawer.IsVisible = true;
        ActivityTitle.Text = title;
        ActivityStatus.Text = "Starting…";
        ActivityProgress.IsIndeterminate = true;
        ActivityActionButton.Content = "Cancel";
        ActivityActionButton.Classes.Clear();
        ActivityActionButton.Classes.Add("danger");
        ActivityActionButton.IsEnabled = true;
        ActivityLogBox.Text = "";
        Render();

        Directory.CreateDirectory(logsDirectory);
        lastLogPath = Path.Combine(logsDirectory, $"launcher-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.log");

        var succeeded = false;
        string finalStatus;
        try
        {
            await Task.Run(async () =>
            {
                using var log = new PrivateLog(lastLogPath);
                log.Line += line =>
                {
                    Dispatcher.UIThread.Post(() =>
                    {
                        foreach (var part in line.Split('\n'))
                        {
                            var trimmed = part.TrimEnd('\r');
                            if (trimmed.Length == 0) continue;
                            logLines.Enqueue(trimmed);
                            while (logLines.Count > 300) logLines.Dequeue();
                            ActivityStatus.Text = trimmed.Length > 120 ? trimmed[..117] + "…" : trimmed;
                        }
                        UpdateActivityLogText();
                    });
                };
                var runner = new CommandRunner(log);
                await work(log, runner, token);
            }, token);
            succeeded = true;
            finalStatus = "Completed successfully.";
        }
        catch (OperationCanceledException)
        {
            finalStatus = "Cancelled. Completed build products are preserved.";
        }
        catch (Exception ex)
        {
            finalStatus = "Failed: " + ex.Message;
            activityLogExpanded = true;
            ActivityLogBox.IsVisible = true;
            ActivityToggleLogButton.Content = "Hide Log";
            logLines.Enqueue(finalStatus);
            UpdateActivityLogText();
        }
        finally
        {
            workCts.Dispose();
            workCts = null;
        }

        ActivityProgress.IsIndeterminate = false;
        ActivityProgress.Maximum = 1;
        ActivityProgress.Value = succeeded ? 1 : 0;
        ActivityStatus.Text = finalStatus;
        ActivityActionButton.Content = "Dismiss";
        ActivityActionButton.Classes.Clear();
        ActivityActionButton.IsEnabled = true;

        if (succeeded)
        {
            RefreshDiscoveredBuilds();
            onSuccess?.Invoke();
        }
        Render();

        if (closeAfterCancel) Close();
    }

    private void UpdateActivityLogText()
    {
        var hasSelection = ActivityLogBox.SelectionStart != ActivityLogBox.SelectionEnd;
        var text = string.Join('\n', logLines);
        ActivityLogBox.Text = text;
        if (!hasSelection && !ActivityLogBox.IsFocused)
            ActivityLogBox.CaretIndex = text.Length;
    }

    private Task<int?> ChooseHeadsetDialogAsync(IReadOnlyList<string> models)
    {
        var tcs = new TaskCompletionSource<int?>(TaskCreationOptions.RunContinuationsAsynchronously);
        Dispatcher.UIThread.Post(async () =>
        {
            try
            {
                var dialog = new Window
                {
                    Title = "Select Standalone Headset",
                    Width = 460,
                    SizeToContent = SizeToContent.Height,
                    CanResize = false,
                    WindowStartupLocation = WindowStartupLocation.CenterOwner
                };
                var panel = new StackPanel { Margin = new Thickness(22), Spacing = 12 };
                panel.Children.Add(Copy("Multiple eligible headsets are connected. Choose the headset to use:", "label"));
                for (var i = 0; i < models.Count; i++)
                {
                    var idx = i;
                    var btn = MakeButton($"personal {models[i]} device (#{i + 1})", () => dialog.Close(idx));
                    btn.HorizontalAlignment = HorizontalAlignment.Stretch;
                    panel.Children.Add(btn);
                }
                var cancel = MakeButton("Cancel", () => dialog.Close((int?)null));
                cancel.HorizontalAlignment = HorizontalAlignment.Right;
                panel.Children.Add(cancel);
                dialog.Content = panel;
                var picked = await dialog.ShowDialog<int?>(this);
                tcs.TrySetResult(picked);
            }
            catch (Exception) { tcs.TrySetResult(null); }
        });
        return tcs.Task;
    }

    private async Task<bool> ShowYesNoDialogAsync(string title, string heading, string message, string yesLabel = "Yes", string noLabel = "No", bool amberAccent = false)
    {
        var dialog = new Window
        {
            Title = title,
            Width = 480,
            SizeToContent = SizeToContent.Height,
            CanResize = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner
        };
        var noBtn = new Button { Content = noLabel, IsCancel = true, MinWidth = 90 };
        var yesBtn = new Button { Content = yesLabel, MinWidth = 110 };
        yesBtn.Classes.Add(amberAccent ? "amber" : "accent");
        noBtn.Click += (_, _) => dialog.Close(false);
        yesBtn.Click += (_, _) => dialog.Close(true);

        var actions = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            HorizontalAlignment = HorizontalAlignment.Right,
            Spacing = 10,
            Margin = new Thickness(0, 8, 0, 0),
            Children = { noBtn, yesBtn }
        };

        var body = new StackPanel
        {
            Margin = new Thickness(24),
            Spacing = 12,
            Children =
            {
                Copy(heading, "label"),
                Copy(message, "caption"),
                actions
            }
        };
        dialog.Content = body;
        dialog.Opened += (_, _) => yesBtn.Focus();
        return await dialog.ShowDialog<bool>(this);
    }

    private async Task<string?> PickFolderAsync(string title, string? initialPath)
    {
        IStorageFolder? start = null;
        if (!string.IsNullOrWhiteSpace(initialPath) && Directory.Exists(initialPath))
            start = await StorageProvider.TryGetFolderFromPathAsync(initialPath);
        using (start)
        {
            var picked = (await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
            {
                Title = title,
                SuggestedStartLocation = start,
                AllowMultiple = false
            })).FirstOrDefault();
            using (picked) return picked?.TryGetLocalPath();
        }
    }

    private async Task<string?> PickOpenFileAsync(string title, string? initialPath, IReadOnlyList<FilePickerFileType>? filters = null)
    {
        IStorageFolder? start = null;
        var dir = !string.IsNullOrWhiteSpace(initialPath)
            ? (Directory.Exists(initialPath) ? initialPath : Path.GetDirectoryName(initialPath))
            : null;
        if (!string.IsNullOrWhiteSpace(dir) && Directory.Exists(dir))
            start = await StorageProvider.TryGetFolderFromPathAsync(dir);
        using (start)
        {
            var picked = (await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
            {
                Title = title,
                SuggestedStartLocation = start,
                AllowMultiple = false,
                FileTypeFilter = filters
            })).FirstOrDefault();
            using (picked) return picked?.TryGetLocalPath();
        }
    }

    private async Task<string?> PickSaveFileAsync(string title, string suggestedFileName, string defaultExtension, IReadOnlyList<FilePickerFileType>? filters = null)
    {
        var picked = await StorageProvider.SaveFilePickerAsync(new FilePickerSaveOptions
        {
            Title = title,
            SuggestedFileName = suggestedFileName,
            DefaultExtension = defaultExtension,
            FileTypeChoices = filters
        });
        using (picked) return picked?.TryGetLocalPath();
    }

    private bool HasAvailableUpdate() =>
        IsPcvrPortable
            ? portableReleases.Any(r => r.IsNewer)
            : updateOverview is { HasUpdateForSelectedChannel: true };

    private string? AvailableUpdateBannerText()
    {
        if (IsPcvrPortable)
        {
            var latest = portableReleases.FirstOrDefault(r => r.IsNewer);
            return latest is null ? null : $"Update available: {latest.Tag}";
        }
        return updateOverview is { HasUpdateForSelectedChannel: true, UpdateBannerText.Length: > 0 } ? updateOverview.UpdateBannerText : null;
    }

    private bool TryPersistSettings(ManagerSettings target)
    {
        try
        {
            ApplyProfileOverridesToSettings(target);
            store.Save(target);
            settings = target with { Actions = new(target.Actions) };
            draft = settings with { Actions = new(settings.Actions) };
            return true;
        }
        catch (Exception)
        {
            return false;
        }
    }

    private void SaveBuildOptionsToSettings()
    {
        settings.Actions[ManagerAction.BuildAndInstall] = buildOptions with
        {
            AcceptSdkLicenses = false,
            AllowUnverifiedXboxIso = false,
            XboxIsoPath = settings.XboxIsoPath
        };
        draft.Actions[ManagerAction.BuildAndInstall] = settings.Actions[ManagerAction.BuildAndInstall];
        TryPersistSettings(settings);
    }

    private IBrush BrushRes(string key) =>
        Application.Current?.TryFindResource(key, out var value) == true && value is IBrush b ? b : Brushes.Transparent;

    private static TextBlock Copy(string text, string? styleClass = null)
    {
        var tb = new TextBlock { Text = text };
        if (!string.IsNullOrEmpty(styleClass)) tb.Classes.Add(styleClass);
        return tb;
    }

    private static Border Card(Control child, string cardClass = "card") =>
        new() { Classes = { cardClass }, Child = child };

    private static StackPanel VStack(double spacing, params Control[] children)
    {
        var sp = new StackPanel { Spacing = spacing };
        foreach (var c in children) sp.Children.Add(c);
        return sp;
    }

    private static StackPanel HStack(double spacing, params Control[] children)
    {
        var sp = new StackPanel { Orientation = Orientation.Horizontal, Spacing = spacing };
        foreach (var c in children) sp.Children.Add(c);
        return sp;
    }

    private Border Pill(string text, string pillClass)
    {
        var fg = pillClass switch
        {
            "pill-green" => BrushRes("GreenBrush"),
            "pill-amber" => BrushRes("AmberBrush"),
            "pill-cyan" => BrushRes("CyanBrush"),
            "pill-red" => BrushRes("FailedBrush"),
            _ => BrushRes("MutedBrush")
        };
        return new Border
        {
            Classes = { "pill", pillClass },
            VerticalAlignment = VerticalAlignment.Center,
            Child = new TextBlock
            {
                Text = text,
                FontSize = 11.5,
                LineHeight = 16,
                FontWeight = Avalonia.Media.FontWeight.SemiBold,
                Foreground = fg,
                VerticalAlignment = VerticalAlignment.Center,
                TextWrapping = TextWrapping.NoWrap
            }
        };
    }

    private static StackPanel LabelWithPills(string title, params Control[] pills)
    {
        var row = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            Spacing = 10,
            VerticalAlignment = VerticalAlignment.Center
        };
        var lbl = Copy(title, "label");
        lbl.VerticalAlignment = VerticalAlignment.Center;
        row.Children.Add(lbl);
        foreach (var pill in pills)
        {
            pill.VerticalAlignment = VerticalAlignment.Center;
            row.Children.Add(pill);
        }
        return row;
    }

    private static Button MakeButton(string text, Action onClick, string? cssClass = null)
    {
        var btn = new Button { Content = text };
        if (!string.IsNullOrEmpty(cssClass)) btn.Classes.Add(cssClass);
        btn.Click += (_, _) => onClick();
        return btn;
    }

    private static Button MakeAsyncButton(string text, Func<Task> onClick, string? cssClass = null)
    {
        var btn = new Button { Content = text };
        if (!string.IsNullOrEmpty(cssClass)) btn.Classes.Add(cssClass);
        btn.Click += async (_, _) => await onClick();
        return btn;
    }

    private static void OpenExternalUrl(string url)
    {
        try { Process.Start(new ProcessStartInfo(url) { UseShellExecute = true })?.Dispose(); }
        catch (Exception) { }
    }

    private static void OpenLocalFolder(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) return;
        try
        {
            Directory.CreateDirectory(path);
            Process.Start(new ProcessStartInfo(path) { UseShellExecute = true })?.Dispose();
        }
        catch (Exception) { }
    }
}
