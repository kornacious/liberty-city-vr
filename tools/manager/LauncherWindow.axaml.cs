using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LibertyManager.ViewModels;

namespace LibertyManager;

public enum LauncherViewMode { Home, Configuration }
public enum ConfigSection { BuildAndInstall, Appearance, Mods, Multiplayer, ManageMusic, TransferSaves, Update, Diagnostics, Settings }
public enum AppearanceTab { BaseAndMode, TriPack }
public enum ModsTab { Curated, Custom }
public enum SettingsToolTab { Android, Pcvr, Common }

public sealed partial class LauncherWindow : Window, IDisposable
{
    private readonly LauncherViewModel vm;

    private ResolvedLauncherProfile profile => vm.Profile;
    private SettingsStore store => vm.Store;
    private string logsDirectory => vm.LogsDirectory;
    private ManagerSettings settings { get => vm.Settings; set => vm.Settings = value; }
    private ManagerSettings draft { get => vm.Draft; set => vm.Draft = value; }

    private bool IsFullMode => vm.IsFullMode;
    private bool IsInstalled => vm.IsInstalled;
    private bool IsPcvrPortable => vm.IsPcvrPortable;
    private bool IsStandaloneOnly => vm.IsStandaloneOnly;
    private bool IsReleaseManaged => vm.IsReleaseManaged;
    private bool UsesPortablePcvrLayout => vm.UsesPortablePcvrLayout;
    private bool HasPcvrInstallation => vm.HasPcvrInstallation;
    private bool HasSourceKit => vm.HasSourceKit;
    private bool HasGitRepository => vm.HasGitRepository;
    private string CurrentVersionTag => vm.CurrentVersionTag;

    private IReadOnlyList<PortableReleaseOption> portableReleases { get => vm.PortableReleases; set => vm.PortableReleases = value; }
    private IReadOnlyList<LauncherReleaseOption> launcherReleases { get => vm.LauncherReleases; set => vm.LauncherReleases = value; }
    private IReadOnlyList<ReleaseCatalogEntry> releaseCatalog = [];
    private string? selectedCatalogTag;
    private string localPcvrArchivePath = "";
    private string localSourceArchivePath = "";
    private bool installPcvrUpstate;
    private bool installPcvrTriPack;
    private string? portableUpdateError { get => vm.PortableUpdateError; set => vm.PortableUpdateError = value; }

    private LauncherViewMode viewMode { get => vm.ViewMode; set => vm.ViewMode = value; }
    private ConfigSection configSection { get => vm.ConfigSection; set => vm.ConfigSection = value; }
    private SettingsToolTab settingsTab { get => vm.SettingsTab; set => vm.SettingsTab = value; }
    private bool advancedPcvrOverridesOpen { get => vm.AdvancedPcvrOverridesOpen; set => vm.AdvancedPcvrOverridesOpen = value; }

    private GameTarget launcherTarget { get => vm.LauncherTarget; set => vm.LauncherTarget = value; }
    private IReadOnlyList<PcvrBuild> discoveredBuilds { get => vm.DiscoveredBuilds; set => vm.DiscoveredBuilds = value; }
    private string selectedBuildDir { get => vm.SelectedBuildDir; set => vm.SelectedBuildDir = value; }
    private PcvrAssetState? cachedPcvrAssets { get => vm.CachedPcvrAssets; set => vm.CachedPcvrAssets = value; }
    private HeadsetAssetState? standaloneHeadsetState { get => vm.StandaloneHeadsetState; set => vm.StandaloneHeadsetState = value; }
    private string? standaloneHeadsetSummary { get => vm.StandaloneHeadsetSummary; set => vm.StandaloneHeadsetSummary = value; }
    private string? standaloneHeadsetModel { get => vm.StandaloneHeadsetModel; set => vm.StandaloneHeadsetModel = value; }
    private InstalledApkVersion? standaloneInstalledApk { get => vm.StandaloneInstalledApk; set => vm.StandaloneInstalledApk = value; }
    private bool standaloneReleaseSigning { get => vm.StandaloneReleaseSigning; set => vm.StandaloneReleaseSigning = value; }
    private ActionOptions buildOptions { get => vm.BuildOptions; set => vm.BuildOptions = value; }

    private GameTarget appearanceTarget { get => vm.AppearanceTarget; set => vm.AppearanceTarget = value; }
    private AppearanceTab appearanceTab { get => vm.AppearanceTab; set => vm.AppearanceTab = value; }
    private string? appearanceStatusBanner { get => vm.AppearanceStatusBanner; set => vm.AppearanceStatusBanner = value; }

    private string? pcAssetError { get => vm.PcAssetError; set => vm.PcAssetError = value; }
    private string? xboxAssetError { get => vm.XboxAssetError; set => vm.XboxAssetError = value; }
    private bool redirectedFromBuild { get => vm.RedirectedFromBuild; set => vm.RedirectedFromBuild = value; }

    private RepositoryUpdateOverview? updateOverview { get => vm.UpdateOverview; set => vm.UpdateOverview = value; }
    private bool updateCheckRunning { get => vm.UpdateCheckRunning; set => vm.UpdateCheckRunning = value; }
    private bool selectBleedingEdge { get => vm.SelectBleedingEdge; set => vm.SelectBleedingEdge = value; }
    private string? selectedUpdateTag { get => vm.SelectedUpdateTag; set => vm.SelectedUpdateTag = value; }
    private bool rebuildGameAfterRestart { get => vm.RebuildGameAfterRestart; set => vm.RebuildGameAfterRestart = value; }

    private GameTarget modTarget { get => vm.ModTarget; set => vm.ModTarget = value; }
    private ModsTab modsTab { get => vm.ModsTab; set => vm.ModsTab = value; }
    private string upstateLocalArchive { get => vm.UpstateLocalArchive; set => vm.UpstateLocalArchive = value; }
    private string triPackLocalArchive { get => vm.TriPackLocalArchive; set => vm.TriPackLocalArchive = value; }
    private string? modStatusBanner { get => vm.ModStatusBanner; set => vm.ModStatusBanner = value; }
    private ModStatus? cachedQuestUpstateStatus { get => vm.CachedQuestUpstateStatus; set => vm.CachedQuestUpstateStatus = value; }
    private IReadOnlyList<InstalledModInfo> pcvrCustomMods { get => vm.PcvrCustomMods; set => vm.PcvrCustomMods = value; }
    private IReadOnlyList<InstalledModInfo> headsetCustomMods { get => vm.HeadsetCustomMods; set => vm.HeadsetCustomMods = value; }
    private HashSet<string> selectedPcvrModIds => vm.SelectedPcvrModIds;
    private HashSet<string> selectedHeadsetModIds => vm.SelectedHeadsetModIds;
    private bool headsetModsConnected { get => vm.HeadsetModsConnected; set => vm.HeadsetModsConnected = value; }
    private bool headsetModsChecking { get => vm.HeadsetModsChecking; set => vm.HeadsetModsChecking = value; }
    private string? headsetModsStatus { get => vm.HeadsetModsStatus; set => vm.HeadsetModsStatus = value; }

    private GameTarget musicTarget { get => vm.MusicTarget; set => vm.MusicTarget = value; }
    private OrderedMusic playlist => vm.Playlist;
    private OrderedMusic headsetPlaylist => vm.HeadsetPlaylist;
    private OrderedMusic pcvrPlaylist => vm.PcvrPlaylist;
    private bool pcvrMusicLoaded { get => vm.PcvrMusicLoaded; set => vm.PcvrMusicLoaded = value; }
    private string? selectedTrackName { get => vm.SelectedTrackName; set => vm.SelectedTrackName = value; }
    private string[] pendingMusicImports { get => vm.PendingMusicImports; set => vm.PendingMusicImports = value; }
    private bool musicValidateOnly { get => vm.MusicValidateOnly; set => vm.MusicValidateOnly = value; }
    private string musicBoardExport { get => vm.MusicBoardExport; set => vm.MusicBoardExport = value; }
    private string? musicStatusBanner { get => vm.MusicStatusBanner; set => vm.MusicStatusBanner = value; }

    private SaveProfile saveProfile { get => vm.SaveProfile; set => vm.SaveProfile = value; }
    private string? customSaveFolder { get => vm.CustomSaveFolder; set => vm.CustomSaveFolder = value; }
    private SaveTransferDirection saveDirection { get => vm.SaveDirection; set => vm.SaveDirection = value; }
    private SaveSyncPolicy saveSyncPolicy { get => vm.SaveSyncPolicy; set => vm.SaveSyncPolicy = value; }
    private SaveSyncResult? lastSaveSyncPreview { get => vm.LastSaveSyncPreview; set => vm.LastSaveSyncPreview = value; }
    private HashSet<int> selectedSaveSlots => vm.SelectedSaveSlots;
    private HashSet<int> selectedHeadsetSaveSlots => vm.SelectedHeadsetSaveSlots;
    private string? saveStatusBanner { get => vm.SaveStatusBanner; set => vm.SaveStatusBanner = value; }
    private bool headsetSavesConnected { get => vm.HeadsetSavesConnected; set => vm.HeadsetSavesConnected = value; }
    private bool headsetSavesChecking { get => vm.HeadsetSavesChecking; set => vm.HeadsetSavesChecking = value; }
    private string? headsetSavesStatus { get => vm.HeadsetSavesStatus; set => vm.HeadsetSavesStatus = value; }
    private SaveSlotInfo[]? headsetSaveSlots { get => vm.HeadsetSaveSlots; set => vm.HeadsetSaveSlots = value; }

    private string? diagnosticsSummary { get => vm.DiagnosticsSummary; set => vm.DiagnosticsSummary = value; }

    // Background execution
    private readonly BuildCompletionFeedback completionFeedback = new();
    private CancellationTokenSource? workCts;
    private bool closeAfterCancel;
    private string? lastLogPath { get => vm.Activity.LastLogPath; set => vm.Activity.LastLogPath = value; }

    public LauncherWindow() : this(new LauncherStartupOptions(null, null, false)) { }

    public LauncherWindow(LauncherStartupOptions startup) : this(new LauncherViewModel(startup), startup) { }

    public LauncherWindow(LauncherViewModel viewModel, LauncherStartupOptions? startup = null)
    {
        vm = viewModel;
        var startupOptions = startup ?? new LauncherStartupOptions(null, null, false);
        InitializeComponent();
        DataContext = vm;

        ActivityActionButton.Click += (_, _) =>
        {
            if (workCts is not null)
            {
                workCts.Cancel();
                vm.Activity.MarkCancelling();
            }
            else
            {
                vm.Activity.Dismiss();
            }
        };

        Closing += (_, e) =>
        {
            if (workCts is null) return;
            closeAfterCancel = true;
            e.Cancel = true;
            workCts.Cancel();
            vm.Activity.MarkCancelling("Cancelling before exit…");
        };
        Closed += (_, _) => Dispose();

        Render();

        Opened += (_, _) =>
        {
            if (settings.AutoCheckUpdates)
                _ = CheckUpdatesAsync(silent: true);

            if (startupOptions.PostUpdateBuild || settings.PendingPostUpdateBuild)
            {
                settings.PendingPostUpdateBuild = false;
                draft.PendingPostUpdateBuild = false;
                TryPersistSettings(settings);
                _ = StartBuildFromCurrentOptionsAsync(fromLauncherHome: true);
            }
        };
    }

    private void RefreshDiscoveredBuilds() => vm.RefreshDiscoveredBuilds();
    private void RefreshPcvrAssetState() => vm.RefreshPcvrAssetState();
    private bool IsBusy => workCts is not null;

    public void Dispose()
    {
        completionFeedback.Dispose();
        var cts = Interlocked.Exchange(ref workCts, null);
        if (cts is null) return;
        try { cts.Cancel(); } catch (ObjectDisposedException) { }
        cts.Dispose();
    }

    private void Render()
    {
        RootHost.Content = viewMode == LauncherViewMode.Home
            ? BuildLauncherHomeView()
            : BuildConfigurationShell();
    }

    private void NavigateTo(LauncherViewMode mode, ConfigSection? section = null)
    {
        vm.NavigateTo(mode, section);
        if (mode == LauncherViewMode.Configuration && configSection == ConfigSection.TransferSaves &&
            !IsPcvrPortable && !headsetSavesConnected && !headsetSavesChecking && headsetSavesStatus is null)
        {
            _ = RefreshHeadsetSavesAsync(silentIfUnavailable: true);
        }
        if (mode == LauncherViewMode.Configuration && configSection == ConfigSection.ManageMusic &&
            musicTarget != GameTarget.Quest && !pcvrMusicLoaded && !IsBusy)
        {
            _ = RefreshPcvrMusicSilentAsync();
        }
        Render();
    }

    private void NavigateToAppearance(AppearanceTab tab, GameTarget? target = null)
    {
        vm.NavigateToAppearance(tab, target);
        Render();
    }

    private Control BuildConfigurationShell()
    {
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("224,*") };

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
        foreach (var item in vm.GetVisibleNavItems())
            AddNavItem(navItems, item.Section, item.Label, item.Badge, item.BadgeStyle);
        navPanel.Children.Add(navItems);

        var repoFooter = new Border
        {
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(0, 1, 0, 0),
            Padding = new Thickness(16, 12),
            Child = Copy(vm.SidebarFooterText, "dim")
        };

        var sideDock = new DockPanel { LastChildFill = true };
        DockPanel.SetDock(repoFooter, Dock.Bottom);
        sideDock.Children.Add(repoFooter);
        sideDock.Children.Add(new ScrollViewer { Content = navPanel, HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled });
        sidebar.Child = sideDock;

        var pageBody = configSection switch
        {
            ConfigSection.BuildAndInstall => BuildInstallPage(),
            ConfigSection.Appearance => BuildAppearancePage(),
            ConfigSection.Mods => BuildModsPage(),
            ConfigSection.Multiplayer => BuildMultiplayerPage(),
            ConfigSection.ManageMusic => BuildMusicPage(),
            ConfigSection.TransferSaves => BuildTransferSavesPage(),
            ConfigSection.Update => BuildUpdatePage(),
            ConfigSection.Diagnostics => BuildDiagnosticsPage(),
            ConfigSection.Settings => BuildSettingsPage(),
            _ => BuildInstallPage()
        };

        Control contentHost = configSection is ConfigSection.ManageMusic or ConfigSection.Mods
            ? new Border
            {
                Padding = new Thickness(28, 22, 28, 18),
                Child = pageBody
            }
            : new ScrollViewer
            {
                HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
                Content = new Border
                {
                    Padding = new Thickness(28, 22, 28, 24),
                    Child = pageBody
                }
            };

        Grid.SetColumn(sidebar, 0);
        Grid.SetColumn(contentHost, 1);
        grid.Children.Add(sidebar);
        grid.Children.Add(contentHost);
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
            pill.HorizontalAlignment = HorizontalAlignment.Right;
            pill.VerticalAlignment = VerticalAlignment.Center;
            pill.Margin = new Thickness(8, 0, 2, 0);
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

    private async Task RunBackgroundWorkAsync(
        string title,
        Func<PrivateLog, CommandRunner, CancellationToken, Task> work,
        Action? onSuccess = null,
        bool notifyCompletion = false)
    {
        if (workCts is not null) return;
        workCts = new CancellationTokenSource();
        var token = workCts.Token;

        Directory.CreateDirectory(logsDirectory);
        var currentLogPath = Path.Combine(logsDirectory, $"launcher-{DateTime.Now:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.log");
        vm.Activity.BeginWork(title, currentLogPath);
        Render();

        var succeeded = false;
        var failed = false;
        var expandOnFailure = false;
        string? failureDetail = null;
        string finalStatus;
        try
        {
            await Task.Run(async () =>
            {
                using var log = new PrivateLog(currentLogPath);
                log.Line += line =>
                {
                    Dispatcher.UIThread.Post(() =>
                    {
                        vm.Activity.AppendLogLine(line);
                        ScrollActivityLogToEndIfUnfocused();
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
            failed = true;
            failureDetail = ex.Message;
            finalStatus = "Failed: " + ex.Message;
            expandOnFailure = true;
        }
        finally
        {
            workCts.Dispose();
            workCts = null;
        }

        vm.Activity.CompleteWork(succeeded, finalStatus, expandLogOnFailure: expandOnFailure);
        ScrollActivityLogToEndIfUnfocused();

        if (notifyCompletion && (succeeded || failed))
        {
            var hwnd = TryGetPlatformHandle()?.Handle ?? 0;
            completionFeedback.NotifyBuildOrInstallResult(
                settings,
                title,
                succeeded,
                succeeded ? finalStatus : failureDetail,
                hwnd);
        }

        if (succeeded)
        {
            RefreshDiscoveredBuilds();
            onSuccess?.Invoke();
        }
        Render();

        if (closeAfterCancel) Close();
    }

    private void ScrollActivityLogToEndIfUnfocused()
    {
        var hasSelection = ActivityLogBox.SelectionStart != ActivityLogBox.SelectionEnd;
        if (!hasSelection && !ActivityLogBox.IsFocused)
            ActivityLogBox.CaretIndex = vm.Activity.LogText.Length;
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

    private bool HasAvailableUpdate() => vm.HasAvailableUpdate();
    private string? AvailableUpdateBannerText() => vm.AvailableUpdateBannerText();
    private bool TryPersistSettings(ManagerSettings target) => vm.TryPersistSettings(target);
    private void SaveBuildOptionsToSettings() => vm.SaveBuildOptionsToSettings();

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
