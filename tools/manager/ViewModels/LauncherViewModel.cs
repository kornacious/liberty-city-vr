using LibertyManager.Mvvm;

namespace LibertyManager.ViewModels;

public sealed record LauncherNavItem(
    ConfigSection Section,
    string Label,
    bool IsActive,
    string? Badge = null,
    string? BadgeStyle = null);

public enum BuildPreflightKind { Ready, DowngradeBlocked, AssetsInvalid }

public sealed record BuildPreflightResult(
    BuildPreflightKind Kind,
    GameTarget EffectiveTarget,
    ActionOptions EffectiveOptions,
    string ActivityLabel,
    string? ErrorTitle = null,
    string? ErrorMessage = null);

/// <summary>
/// Pure MVVM ViewModel for Liberty City VR Launcher. Encapsulates profile resolution,
/// navigation, build discovery, pre-flight build validation, settings persistence,
/// headset status formatting, and update state independently of Avalonia UI controls.
/// </summary>
public sealed class LauncherViewModel : ObservableObject
{
    private ResolvedLauncherProfile profile;
    private readonly SettingsStore store;
    private readonly string logsDirectory;
    private ManagerSettings settings;
    private ManagerSettings draft;
    private string draftPcvrRoot = "";
    private string draftStandaloneRoot = "";

    private IReadOnlyList<PortableReleaseOption> portableReleases = [];
    private IReadOnlyList<LauncherReleaseOption> launcherReleases = [];
    private string? portableUpdateError;

    private LauncherViewMode viewMode = LauncherViewMode.Home;
    private ConfigSection configSection = ConfigSection.BuildAndInstall;
    private SettingsToolTab settingsTab = SettingsToolTab.Android;
    private bool advancedPcvrOverridesOpen;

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

    private GameTarget appearanceTarget;
    private AppearanceTab appearanceTab = AppearanceTab.BaseAndMode;
    private string? appearanceStatusBanner;

    private string? pcAssetError;
    private string? xboxAssetError;
    private bool redirectedFromBuild;

    private RepositoryUpdateOverview? updateOverview;
    private bool updateCheckRunning;
    private bool selectBleedingEdge;
    private string? selectedUpdateTag;
    private bool rebuildGameAfterRestart;

    private GameTarget modTarget;
    private ModsTab modsTab = ModsTab.Curated;
    private string upstateLocalArchive = "";
    private string triPackLocalArchive = "";
    private string? modStatusBanner;
    private ModStatus? cachedQuestUpstateStatus;
    private IReadOnlyList<InstalledModInfo> pcvrCustomMods = [];
    private IReadOnlyList<InstalledModInfo> headsetCustomMods = [];
    private readonly HashSet<string> selectedPcvrModIds = new(StringComparer.OrdinalIgnoreCase);
    private readonly HashSet<string> selectedHeadsetModIds = new(StringComparer.OrdinalIgnoreCase);
    private bool headsetModsConnected;
    private bool headsetModsChecking;
    private string? headsetModsStatus;

    private GameTarget musicTarget;
    private readonly OrderedMusic headsetPlaylist = new();
    private readonly OrderedMusic pcvrPlaylist = new();
    private string? headsetSelectedTrackName;
    private string? pcvrSelectedTrackName;
    private bool pcvrMusicLoaded;
    private string[] pendingMusicImports = [];
    private bool musicValidateOnly;
    private string musicBoardExport = "";
    private string? musicStatusBanner;

    private SaveProfile saveProfile = SaveProfile.Classic;
    private string? customSaveFolder;
    private SaveTransferDirection saveDirection = SaveTransferDirection.QuestToPc;
    private SaveSyncPolicy saveSyncPolicy = SaveSyncPolicy.NewestWins;
    private SaveSyncResult? lastSaveSyncPreview;
    private readonly HashSet<int> selectedSaveSlots = [1];
    private readonly HashSet<int> selectedHeadsetSaveSlots = [1];
    private string? saveStatusBanner;
    private bool headsetSavesConnected;
    private bool headsetSavesChecking;
    private string? headsetSavesStatus;
    private SaveSlotInfo[]? headsetSaveSlots;

    private string? diagnosticsSummary;

    public LauncherViewModel(
        LauncherStartupOptions? startup = null,
        ResolvedLauncherProfile? resolvedProfile = null,
        SettingsStore? settingsStore = null,
        string? baseDirectory = null)
    {
        startup ??= new LauncherStartupOptions(null, null, false);
        var effectiveBaseDir = baseDirectory ?? AppContext.BaseDirectory;

        profile = resolvedProfile ?? LauncherProfiles.Load(
            baseDirectory: effectiveBaseDir,
            explicitProfilePath: startup.ProfilePath,
            modeOverride: startup.ModeOverride,
            installRootOverride: startup.InstallRootOverride);

        var effectiveSettingsDir = !string.IsNullOrWhiteSpace(startup.SettingsDirectory)
            ? startup.SettingsDirectory
            : profile.IsolatedSettingsDirectory;
        store = settingsStore ?? (string.IsNullOrWhiteSpace(effectiveSettingsDir)
            ? new SettingsStore()
            : new SettingsStore(effectiveSettingsDir));
        logsDirectory = profile.IsolatedLogsDirectory ?? Path.Combine(store.DirectoryPath, "logs");

        try
        {
            settings = store.Load();
        }
        catch (Exception)
        {
            settings = new ManagerSettings();
        }

        ApplyProfileOverridesToSettings(settings);

        if (IsFullMode && !string.IsNullOrWhiteSpace(effectiveBaseDir) && Directory.Exists(effectiveBaseDir))
        {
            var isEnclosingSetupKit = string.Equals(Path.GetFileName(Path.TrimEndingDirectorySeparator(effectiveBaseDir)), "Setup", StringComparison.OrdinalIgnoreCase);
            for (var candidate = new DirectoryInfo(effectiveBaseDir); candidate is not null; candidate = candidate.Parent)
            {
                if (string.Equals(candidate.Name, ".cache", StringComparison.OrdinalIgnoreCase))
                    break;
                if (File.Exists(Path.Combine(candidate.FullName, "overlay", "android", "app", "build.gradle.kts")) &&
                    Directory.Exists(Path.Combine(candidate.FullName, "patches")))
                {
                    var isPackagedKit = isEnclosingSetupKit ||
                        File.Exists(Path.Combine(candidate.FullName, "PACKAGE-BUILD.txt")) ||
                        File.Exists(Path.Combine(candidate.FullName, "SOURCE-REVISION.txt"));
                    if (isPackagedKit ||
                        !Directory.Exists(settings.Repository) ||
                        !File.Exists(Path.Combine(settings.Repository, "overlay", "android", "app", "build.gradle.kts")))
                    {
                        settings.Repository = candidate.FullName;
                    }
                    break;
                }
            }
        }

        draft = settings with { Actions = new(settings.Actions) };
        if (IsInstalled && !string.IsNullOrWhiteSpace(profile.InstallRoot))
        {
            draftPcvrRoot = LauncherProfiles.FormatStoredInstalledRoot(profile.PcvrRoot, profile.InstallRoot, "pcvr") ?? "";
            draftStandaloneRoot = LauncherProfiles.FormatStoredInstalledRoot(profile.StandaloneRoot, profile.InstallRoot, "standalone") ?? "";
        }

        if (IsPcvrPortable)
        {
            launcherTarget = profile.DesktopTarget;
            modTarget = profile.DesktopTarget;
            appearanceTarget = profile.DesktopTarget;
            musicTarget = profile.DesktopTarget;
            configSection = ConfigSection.Appearance;
            settingsTab = SettingsToolTab.Common;
        }
        else if (IsStandaloneOnly)
        {
            launcherTarget = GameTarget.Quest;
            modTarget = GameTarget.Quest;
            appearanceTarget = GameTarget.Quest;
            musicTarget = GameTarget.Quest;
            configSection = ConfigSection.Appearance;
            settingsTab = SettingsToolTab.Android;
        }
        else if (IsInstalled)
        {
            launcherTarget = settings.LauncherTarget is GameTarget.Quest or GameTarget.WindowsPcvr or GameTarget.LinuxPcvr
                ? settings.LauncherTarget
                : profile.PreferredInitialTarget;
            if (launcherTarget == GameTarget.LinuxPcvr && OperatingSystem.IsWindows()) launcherTarget = GameTarget.WindowsPcvr;
            if (launcherTarget == GameTarget.WindowsPcvr && OperatingSystem.IsLinux()) launcherTarget = GameTarget.LinuxPcvr;
            modTarget = launcherTarget;
            appearanceTarget = launcherTarget;
            musicTarget = launcherTarget;
            configSection = ConfigSection.BuildAndInstall;
            settingsTab = launcherTarget == GameTarget.Quest ? SettingsToolTab.Android : SettingsToolTab.Common;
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
            musicTarget = launcherTarget;
        }

        buildOptions = settings.Actions.TryGetValue(ManagerAction.BuildAndInstall, out var savedBuild)
            ? savedBuild with { }
            : new ActionOptions { Target = IsStandaloneOnly ? GameTarget.Quest : launcherTarget, InstallPcVariant = true, CacheAstcTextures = true };
        if (IsStandaloneOnly)
            buildOptions.Target = GameTarget.Quest;
        else if (IsInstalled)
            buildOptions.Target = launcherTarget;
        else if (buildOptions.Target == GameTarget.Quest && !settings.Actions.ContainsKey(ManagerAction.BuildAndInstall))
            buildOptions.Target = PcvrWorkflow.HostTarget;
        if (!string.IsNullOrWhiteSpace(settings.XboxIsoPath) && string.IsNullOrWhiteSpace(buildOptions.XboxIsoPath))
            buildOptions.XboxIsoPath = settings.XboxIsoPath;

        selectBleedingEdge = IsFullMode && settings.UpdateChannel == UpdateChannel.BleedingEdge;
        saveProfile = IsStandaloneOnly ? SaveProfile.Classic : SaveTransfer.ActivePcvrSaveProfile(settings, profile.DesktopTarget);
        RefreshDiscoveredBuilds();

        if (!string.IsNullOrWhiteSpace(startup.InitialPage))
            ApplyInitialPage(startup.InitialPage);
    }

    public ActivityDrawerViewModel Activity { get; } = new();
    public ResolvedLauncherProfile Profile => profile;
    public SettingsStore Store => store;
    public string LogsDirectory => logsDirectory;

    public ManagerSettings Settings
    {
        get => settings;
        set
        {
            if (SetProperty(ref settings, value))
            {
                OnPropertyChanged(nameof(HasSourceKit));
                OnPropertyChanged(nameof(HasGitRepository));
                OnPropertyChanged(nameof(CurrentVersionTag));
                OnPropertyChanged(nameof(WindowTitle));
                OnPropertyChanged(nameof(SidebarFooterText));
            }
        }
    }

    public ManagerSettings Draft
    {
        get => draft;
        set => SetProperty(ref draft, value);
    }

    public string DraftPcvrRoot
    {
        get => draftPcvrRoot;
        set => SetProperty(ref draftPcvrRoot, value ?? "");
    }

    public string DraftStandaloneRoot
    {
        get => draftStandaloneRoot;
        set => SetProperty(ref draftStandaloneRoot, value ?? "");
    }

    public string DefaultInstalledPcvrRoot =>
        !string.IsNullOrWhiteSpace(profile.InstallRoot) ? Paths.Child(profile.InstallRoot, "pcvr") : "";

    public string DefaultInstalledStandaloneRoot =>
        !string.IsNullOrWhiteSpace(profile.InstallRoot) ? Paths.Child(profile.InstallRoot, "standalone") : "";

    public bool IsFullMode => profile.IsFull;
    public bool IsInstalled => profile.IsInstalled;
    public bool IsPcvrPortable => profile.IsPcvrPortable;
    public bool IsStandaloneOnly => profile.IsStandaloneHeadset;
    public bool IsReleaseManaged => profile.IsReleaseManaged;
    public bool UsesPortablePcvrLayout => IsPcvrPortable || IsInstalled;

    public bool HasPcvrInstallation =>
        UsesPortablePcvrLayout && profile.PortablePcvrPaths is { } pp &&
        PortablePcvrSetup.OwnsApp(pp.Install, pp.Target);

    public string? EffectiveStandaloneSourceDirectory =>
        IsInstalled && profile.StandalonePaths is { } sp && Paths.IsRepository(sp.SourceDirectory)
            ? sp.SourceDirectory
            : Paths.IsRepository(settings.Repository)
                ? settings.Repository
                : null;

    public bool HasSourceKit => EffectiveStandaloneSourceDirectory is not null;

    public bool HasGitRepository =>
        IsFullMode &&
        !string.IsNullOrWhiteSpace(settings.Repository) &&
        (Directory.Exists(Path.Combine(settings.Repository, ".git")) || File.Exists(Path.Combine(settings.Repository, ".git")));

    public string CurrentLauncherTag
    {
        get
        {
            if (!string.IsNullOrWhiteSpace(profile.InstalledTag) &&
                ReleaseUpdateChecker.IsLauncherReleaseTag(profile.InstalledTag))
                return ReleaseUpdateChecker.FormatLauncherTag(profile.InstalledTag);
            return LauncherProfiles.GetEmbeddedLauncherTag();
        }
    }

    public string CurrentLauncherDisplayVersion =>
        ReleaseUpdateChecker.FormatLauncherDisplayVersion(CurrentLauncherTag);

    public string? InstalledPcvrGameTag =>
        profile.PortablePcvrPaths is { } p && Directory.Exists(p.Install)
            ? ReadInstalledPcvrTag(p.Install)
            : null;

    public string? InstalledStandaloneSourceTag =>
        profile.StandalonePaths is { } sp
            ? ReleaseSourceManager.ReadInstalledSourceTag(sp)
            : null;

    public string CurrentVersionTag
    {
        get
        {
            if (IsInstalled)
                return CurrentLauncherDisplayVersion;
            string raw;
            if (!string.IsNullOrWhiteSpace(profile.InstalledTag))
                raw = profile.InstalledTag!;
            else if (Paths.IsRepository(settings.Repository))
                raw = ReleaseInstallers.DefaultReleaseTag(settings.Repository);
            else
                raw = LauncherProfiles.GetEmbeddedBuildVersion();
            return raw.StartsWith('v') || raw.StartsWith('V') ? raw : "v" + raw;
        }
    }

    public string WindowTitle
    {
        get
        {
            var ver = CurrentVersionTag;
            var baseName = IsPcvrPortable ? "Liberty City VR"
                : IsStandaloneOnly ? "Liberty City VR Headset Launcher"
                : "Liberty City VR Launcher";
            return viewMode == LauncherViewMode.Home
                ? $"{baseName} — {ver}"
                : $"{baseName} — Configuration ({ver})";
        }
    }

    public string SidebarFooterText =>
        IsInstalled
            ? $"Launcher · {CurrentLauncherDisplayVersion}"
            : IsPcvrPortable
                ? $"Portable PCVR · {CurrentVersionTag}"
                : IsStandaloneOnly
                    ? $"Headset Companion · {CurrentVersionTag}"
                    : updateOverview is not null
                        ? $"Repo: {updateOverview.CurrentRefLabel} · {(updateOverview.IsClean ? "Clean" : "Modified")}"
                        : $"Version: {CurrentVersionTag}";

    public IReadOnlyList<PortableReleaseOption> PortableReleases
    {
        get => portableReleases;
        set => SetProperty(ref portableReleases, value);
    }

    public IReadOnlyList<LauncherReleaseOption> LauncherReleases
    {
        get => launcherReleases;
        set => SetProperty(ref launcherReleases, value);
    }

    public string? PortableUpdateError
    {
        get => portableUpdateError;
        set => SetProperty(ref portableUpdateError, value);
    }

    public LauncherViewMode ViewMode
    {
        get => viewMode;
        set
        {
            if (SetProperty(ref viewMode, value))
                OnPropertyChanged(nameof(WindowTitle));
        }
    }

    public ConfigSection ConfigSection
    {
        get => configSection;
        set => SetProperty(ref configSection, value);
    }

    public SettingsToolTab SettingsTab
    {
        get => settingsTab;
        set => SetProperty(ref settingsTab, value);
    }

    public bool AdvancedPcvrOverridesOpen
    {
        get => advancedPcvrOverridesOpen;
        set => SetProperty(ref advancedPcvrOverridesOpen, value);
    }

    public GameTarget LauncherTarget
    {
        get => launcherTarget;
        set => SetProperty(ref launcherTarget, value);
    }

    public IReadOnlyList<PcvrBuild> DiscoveredBuilds
    {
        get => discoveredBuilds;
        set => SetProperty(ref discoveredBuilds, value);
    }

    public string SelectedBuildDir
    {
        get => selectedBuildDir;
        set => SetProperty(ref selectedBuildDir, value);
    }

    public PcvrAssetState? CachedPcvrAssets
    {
        get => cachedPcvrAssets;
        set => SetProperty(ref cachedPcvrAssets, value);
    }

    public HeadsetAssetState? StandaloneHeadsetState
    {
        get => standaloneHeadsetState;
        set => SetProperty(ref standaloneHeadsetState, value);
    }

    public string? StandaloneHeadsetSummary
    {
        get => standaloneHeadsetSummary;
        set => SetProperty(ref standaloneHeadsetSummary, value);
    }

    public string? StandaloneHeadsetModel
    {
        get => standaloneHeadsetModel;
        set => SetProperty(ref standaloneHeadsetModel, value);
    }

    public InstalledApkVersion? StandaloneInstalledApk
    {
        get => standaloneInstalledApk;
        set => SetProperty(ref standaloneInstalledApk, value);
    }

    public bool StandaloneReleaseSigning
    {
        get => standaloneReleaseSigning;
        set => SetProperty(ref standaloneReleaseSigning, value);
    }

    public ActionOptions BuildOptions
    {
        get => buildOptions;
        set => SetProperty(ref buildOptions, value);
    }

    public GameTarget AppearanceTarget
    {
        get => appearanceTarget;
        set => SetProperty(ref appearanceTarget, value);
    }

    public AppearanceTab AppearanceTab
    {
        get => appearanceTab;
        set => SetProperty(ref appearanceTab, value);
    }

    public string? AppearanceStatusBanner
    {
        get => appearanceStatusBanner;
        set => SetProperty(ref appearanceStatusBanner, value);
    }

    public string? PcAssetError
    {
        get => pcAssetError;
        set => SetProperty(ref pcAssetError, value);
    }

    public string? XboxAssetError
    {
        get => xboxAssetError;
        set => SetProperty(ref xboxAssetError, value);
    }

    public bool RedirectedFromBuild
    {
        get => redirectedFromBuild;
        set => SetProperty(ref redirectedFromBuild, value);
    }

    public RepositoryUpdateOverview? UpdateOverview
    {
        get => updateOverview;
        set
        {
            if (SetProperty(ref updateOverview, value))
                OnPropertyChanged(nameof(SidebarFooterText));
        }
    }

    public bool UpdateCheckRunning
    {
        get => updateCheckRunning;
        set => SetProperty(ref updateCheckRunning, value);
    }

    public bool SelectBleedingEdge
    {
        get => selectBleedingEdge;
        set => SetProperty(ref selectBleedingEdge, value);
    }

    public string? SelectedUpdateTag
    {
        get => selectedUpdateTag;
        set => SetProperty(ref selectedUpdateTag, value);
    }

    public bool RebuildGameAfterRestart
    {
        get => rebuildGameAfterRestart;
        set => SetProperty(ref rebuildGameAfterRestart, value);
    }

    public GameTarget ModTarget
    {
        get => modTarget;
        set => SetProperty(ref modTarget, value);
    }

    public ModsTab ModsTab
    {
        get => modsTab;
        set => SetProperty(ref modsTab, value);
    }

    public string UpstateLocalArchive
    {
        get => upstateLocalArchive;
        set => SetProperty(ref upstateLocalArchive, value);
    }

    public string TriPackLocalArchive
    {
        get => triPackLocalArchive;
        set => SetProperty(ref triPackLocalArchive, value);
    }

    public string? ModStatusBanner
    {
        get => modStatusBanner;
        set => SetProperty(ref modStatusBanner, value);
    }

    public ModStatus? CachedQuestUpstateStatus
    {
        get => cachedQuestUpstateStatus;
        set => SetProperty(ref cachedQuestUpstateStatus, value);
    }

    public IReadOnlyList<InstalledModInfo> PcvrCustomMods
    {
        get => pcvrCustomMods;
        set => SetProperty(ref pcvrCustomMods, value);
    }

    public IReadOnlyList<InstalledModInfo> HeadsetCustomMods
    {
        get => headsetCustomMods;
        set => SetProperty(ref headsetCustomMods, value);
    }

    public HashSet<string> SelectedPcvrModIds => selectedPcvrModIds;
    public HashSet<string> SelectedHeadsetModIds => selectedHeadsetModIds;

    public bool HeadsetModsConnected
    {
        get => headsetModsConnected;
        set => SetProperty(ref headsetModsConnected, value);
    }

    public bool HeadsetModsChecking
    {
        get => headsetModsChecking;
        set => SetProperty(ref headsetModsChecking, value);
    }

    public string? HeadsetModsStatus
    {
        get => headsetModsStatus;
        set => SetProperty(ref headsetModsStatus, value);
    }

    public GameTarget MusicTarget
    {
        get => musicTarget;
        set
        {
            if (SetProperty(ref musicTarget, value))
            {
                OnPropertyChanged(nameof(Playlist));
                OnPropertyChanged(nameof(SelectedTrackName));
            }
        }
    }

    public OrderedMusic HeadsetPlaylist => headsetPlaylist;
    public OrderedMusic PcvrPlaylist => pcvrPlaylist;
    public OrderedMusic Playlist => musicTarget == GameTarget.Quest ? headsetPlaylist : pcvrPlaylist;

    public bool PcvrMusicLoaded
    {
        get => pcvrMusicLoaded;
        set => SetProperty(ref pcvrMusicLoaded, value);
    }

    public string? SelectedTrackName
    {
        get => musicTarget == GameTarget.Quest ? headsetSelectedTrackName : pcvrSelectedTrackName;
        set
        {
            if (musicTarget == GameTarget.Quest)
                SetProperty(ref headsetSelectedTrackName, value);
            else
                SetProperty(ref pcvrSelectedTrackName, value);
        }
    }

    public string[] PendingMusicImports
    {
        get => pendingMusicImports;
        set => SetProperty(ref pendingMusicImports, value);
    }

    public bool MusicValidateOnly
    {
        get => musicValidateOnly;
        set => SetProperty(ref musicValidateOnly, value);
    }

    public string MusicBoardExport
    {
        get => musicBoardExport;
        set => SetProperty(ref musicBoardExport, value);
    }

    public string? MusicStatusBanner
    {
        get => musicStatusBanner;
        set => SetProperty(ref musicStatusBanner, value);
    }

    public SaveProfile SaveProfile
    {
        get => saveProfile;
        set => SetProperty(ref saveProfile, value);
    }

    public string? CustomSaveFolder
    {
        get => customSaveFolder;
        set => SetProperty(ref customSaveFolder, value);
    }

    public SaveTransferDirection SaveDirection
    {
        get => saveDirection;
        set => SetProperty(ref saveDirection, value);
    }

    public SaveSyncPolicy SaveSyncPolicy
    {
        get => saveSyncPolicy;
        set => SetProperty(ref saveSyncPolicy, value);
    }

    public SaveSyncResult? LastSaveSyncPreview
    {
        get => lastSaveSyncPreview;
        set => SetProperty(ref lastSaveSyncPreview, value);
    }

    public HashSet<int> SelectedSaveSlots => selectedSaveSlots;
    public HashSet<int> SelectedHeadsetSaveSlots => selectedHeadsetSaveSlots;

    public string? SaveStatusBanner
    {
        get => saveStatusBanner;
        set => SetProperty(ref saveStatusBanner, value);
    }

    public bool HeadsetSavesConnected
    {
        get => headsetSavesConnected;
        set => SetProperty(ref headsetSavesConnected, value);
    }

    public bool HeadsetSavesChecking
    {
        get => headsetSavesChecking;
        set => SetProperty(ref headsetSavesChecking, value);
    }

    public string? HeadsetSavesStatus
    {
        get => headsetSavesStatus;
        set => SetProperty(ref headsetSavesStatus, value);
    }

    public SaveSlotInfo[]? HeadsetSaveSlots
    {
        get => headsetSaveSlots;
        set => SetProperty(ref headsetSaveSlots, value);
    }

    public string? DiagnosticsSummary
    {
        get => diagnosticsSummary;
        set => SetProperty(ref diagnosticsSummary, value);
    }

    public bool HasAssetErrors => !string.IsNullOrEmpty(pcAssetError) || !string.IsNullOrEmpty(xboxAssetError);

    public void ApplyInitialPage(string page)
    {
        if (page.Equals("Home", StringComparison.OrdinalIgnoreCase) || page.Equals("Launcher", StringComparison.OrdinalIgnoreCase))
        {
            ViewMode = LauncherViewMode.Home;
            return;
        }
        ViewMode = LauncherViewMode.Configuration;
        ConfigSection = page.ToLowerInvariant() switch
        {
            "buildandinstall" or "build" => ConfigSection.BuildAndInstall,
            "appearance" or "assets" or "tripack" or "tri-pack" => ConfigSection.Appearance,
            "managemods" or "mods" => ConfigSection.Mods,
            "multiplayer" or "mp" or "server" => ConfigSection.Multiplayer,
            "managemusic" or "music" => ConfigSection.ManageMusic,
            "transfersave" or "saves" or "questtopc" or "pctoquest" => ConfigSection.TransferSaves,
            "update" => ConfigSection.Update,
            "diagnosepcvr" or "diagnostics" => ConfigSection.Diagnostics,
            "settings" => ConfigSection.Settings,
            _ => ConfigSection.BuildAndInstall
        };
    }

    public void ApplyProfileOverridesToSettings(ManagerSettings target)
    {
        if (IsInstalled && profile.PortablePcvrPaths is { } ip)
        {
            if (ip.Target == GameTarget.LinuxPcvr)
            {
                target.LinuxPcvrInstallDirectory = ip.Install;
                target.LinuxPcvrDataDirectory = ip.Data;
                target.LinuxPcvrUserDirectory = ip.User;
            }
            else
            {
                target.PcvrInstallDirectory = ip.Install;
                target.PcvrDataDirectory = ip.Data;
                target.PcvrUserDirectory = ip.User;
            }
            if (!string.IsNullOrWhiteSpace(profile.Workplace))
                target.Workplace = profile.Workplace;
            if (profile.StandalonePaths is { } sp && Paths.IsRepository(sp.SourceDirectory))
                target.Repository = sp.SourceDirectory;
            else if (!string.IsNullOrWhiteSpace(profile.PortFilesDirectory) && Directory.Exists(profile.PortFilesDirectory))
                target.Repository = profile.PortFilesDirectory;
            else
                target.Repository = "";
            if (!string.IsNullOrWhiteSpace(target.SevenZip) &&
                profile.FindBundledSevenZip() is { } bundled7z &&
                Path.GetFileName(bundled7z).Equals("7za.exe", StringComparison.OrdinalIgnoreCase) &&
                string.Equals(Path.GetFullPath(target.SevenZip), Path.GetFullPath(bundled7z), Paths.Comparison))
            {
                // Migrate away from hardcoded 7za.exe so full 7z.exe (RAR support for Tri-Pack III) can be auto-detected.
                target.SevenZip = "";
            }
        }
        else if (IsPcvrPortable && profile.PortablePcvrPaths is { } pp)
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
            else if (!Paths.IsRepository(target.Repository))
                target.Repository = "";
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

    public IReadOnlyList<LauncherNavItem> GetVisibleNavItems()
    {
        var items = new List<LauncherNavItem>();
        var hasAssetErr = HasAssetErrors;
        var hasUpdate = HasAvailableUpdate();

        void Add(ConfigSection section, string label, string? badge = null, string? badgeStyle = null) =>
            items.Add(new LauncherNavItem(section, label, configSection == section, badge, badgeStyle));

        if (IsFullMode || IsInstalled)
        {
            Add(ConfigSection.BuildAndInstall, IsInstalled ? "Install & Build" : "Build & Install");
            Add(ConfigSection.Appearance, "Appearance");
            Add(ConfigSection.Mods, "Mods");
            Add(ConfigSection.Multiplayer, "Multiplayer");
            Add(ConfigSection.ManageMusic, "Manage Music");
            Add(ConfigSection.TransferSaves, "Transfer & Saves");
            Add(ConfigSection.Update, "Update", hasUpdate ? "1" : null, "pill-amber");
            Add(ConfigSection.Diagnostics, "Diagnostics");
            Add(ConfigSection.Settings, "Settings", hasAssetErr ? "!" : null, "pill-red");
        }
        else if (IsPcvrPortable)
        {
            Add(ConfigSection.Appearance, "Appearance");
            Add(ConfigSection.Mods, "Mods");
            Add(ConfigSection.Multiplayer, "Multiplayer");
            Add(ConfigSection.TransferSaves, "Transfer & Saves");
            Add(ConfigSection.Update, "Update", hasUpdate ? "1" : null, "pill-amber");
            Add(ConfigSection.Diagnostics, "Diagnostics");
            Add(ConfigSection.Settings, "Settings", hasAssetErr ? "!" : null, "pill-red");
        }
        else
        {
            if (HasSourceKit)
                Add(ConfigSection.BuildAndInstall, "Build & Deploy");
            Add(ConfigSection.Appearance, "Appearance");
            Add(ConfigSection.Mods, "Mods");
            Add(ConfigSection.ManageMusic, "Manage Music");
            Add(ConfigSection.TransferSaves, "Transfer & Saves");
            Add(ConfigSection.Update, "Update", hasUpdate ? "1" : null, "pill-amber");
            Add(ConfigSection.Settings, "Settings", hasAssetErr ? "!" : null, "pill-red");
        }
        return items;
    }

    public void NavigateTo(LauncherViewMode mode, ConfigSection? section = null)
    {
        if (section is { } s)
        {
            ConfigSection = s;
            if (s == ConfigSection.Appearance)
            {
                AppearanceTarget = launcherTarget;
                AppearanceTab = AppearanceTab.BaseAndMode;
                AppearanceStatusBanner = null;
            }
            else if (s == ConfigSection.ManageMusic)
            {
                MusicTarget = IsStandaloneOnly ? GameTarget.Quest : launcherTarget;
                MusicStatusBanner = null;
            }
        }
        ViewMode = mode;
        if (mode == LauncherViewMode.Home || configSection == ConfigSection.Appearance)
            RefreshDiscoveredBuilds();
    }

    public void NavigateToAppearance(AppearanceTab tab, GameTarget? target = null)
    {
        AppearanceTarget = target ?? launcherTarget;
        AppearanceTab = appearanceTarget == GameTarget.Quest ? AppearanceTab.BaseAndMode : tab;
        AppearanceStatusBanner = null;
        ConfigSection = ConfigSection.Appearance;
        ViewMode = LauncherViewMode.Configuration;
        RefreshDiscoveredBuilds();
    }

    public void RefreshDiscoveredBuilds()
    {
        if (IsStandaloneOnly)
        {
            DiscoveredBuilds = [];
            SelectedBuildDir = "";
            CachedPcvrAssets = null;
            return;
        }

        if (UsesPortablePcvrLayout && profile.PortablePcvrPaths is { } portablePaths)
        {
            var exe = Path.Combine(portablePaths.Install, portablePaths.Target == GameTarget.LinuxPcvr ? "libertyvr-game" : "libertyvr-game.exe");
            if (File.Exists(exe))
            {
                var pcvrTag = ReadInstalledPcvrTag(portablePaths.Install) ?? CurrentVersionTag;
                var prefix = IsInstalled ? "PCVR" : "Portable";
                DiscoveredBuilds = [new PcvrBuild($"{prefix} — {pcvrTag}", portablePaths.Install, portablePaths.Data, portablePaths.User)];
                SelectedBuildDir = portablePaths.Install;
            }
            else
            {
                DiscoveredBuilds = [];
                SelectedBuildDir = "";
            }
            RefreshPcvrAssetState();
            return;
        }

        try
        {
            var paths = PcvrPaths.From(settings, PcvrWorkflow.HostTarget);
            DiscoveredBuilds = PcvrBuilds.Discover(paths);
            if (!string.IsNullOrWhiteSpace(settings.SelectedPcvrVersion) &&
                discoveredBuilds.Any(b => b.Error is null && string.Equals(b.Directory, settings.SelectedPcvrVersion, Paths.Comparison)))
            {
                SelectedBuildDir = settings.SelectedPcvrVersion;
            }
            else if (string.IsNullOrWhiteSpace(selectedBuildDir) ||
                     !discoveredBuilds.Any(b => b.Error is null && string.Equals(b.Directory, selectedBuildDir, Paths.Comparison)))
            {
                SelectedBuildDir = discoveredBuilds.FirstOrDefault(b => b.Error is null)?.Directory ?? "";
            }
        }
        catch (Exception)
        {
            DiscoveredBuilds = [];
            SelectedBuildDir = "";
        }
        RefreshPcvrAssetState();
    }

    public void RefreshPcvrAssetState()
    {
        if (IsStandaloneOnly)
        {
            CachedPcvrAssets = null;
            return;
        }
        try
        {
            CachedPcvrAssets = PreLaunchAssets.InspectPcvr(settings, profile.DesktopTarget, selectedBuildDir);
        }
        catch (Exception)
        {
            CachedPcvrAssets = null;
        }
    }

    public static string? ReadInstalledPcvrTag(string appDir)
    {
        try
        {
            var tagFile = Path.Combine(appDir, ".release-tag");
            if (!File.Exists(tagFile)) return null;
            var raw = File.ReadAllText(tagFile).Trim();
            if (string.IsNullOrWhiteSpace(raw)) return null;
            return raw.StartsWith('v') || raw.StartsWith('V') ? raw : "v" + raw;
        }
        catch (Exception)
        {
            return null;
        }
    }

    public bool HasAvailableUpdate() =>
        IsInstalled
            ? launcherReleases.Any(r => r.IsNewer) || portableReleases.Any(r => r.IsNewer)
            : IsReleaseManaged
                ? portableReleases.Any(r => r.IsNewer)
                : updateOverview is { HasUpdateForSelectedChannel: true };

    public string? AvailableUpdateBannerText()
    {
        if (IsInstalled)
        {
            var newerLauncher = launcherReleases.FirstOrDefault(r => r.IsNewer);
            var newerGame = portableReleases.FirstOrDefault(r => r.IsNewer);
            if (newerLauncher is not null && newerGame is not null)
                return $"Updates: Launcher {newerLauncher.DisplayVersion} & Game {newerGame.Tag}";
            if (newerLauncher is not null)
                return $"Launcher update available: {newerLauncher.DisplayVersion}";
            if (newerGame is not null)
                return $"Game update available: {newerGame.Tag}";
            return null;
        }
        if (IsReleaseManaged)
        {
            var latest = portableReleases.FirstOrDefault(r => r.IsNewer);
            return latest is null ? null : $"Update available: {latest.Tag}";
        }
        return updateOverview is { HasUpdateForSelectedChannel: true, UpdateBannerText.Length: > 0 } ? updateOverview.UpdateBannerText : null;
    }

    public BuildPreflightResult PrepareBuildStart(bool fromLauncherHome, GameTarget? forceTarget = null)
    {
        var effectiveTarget = forceTarget ?? (fromLauncherHome ? launcherTarget : buildOptions.Target);
        var opts = buildOptions with
        {
            Target = effectiveTarget,
            PcvrGpuTests = false,
            PcvrAudioTests = false,
            XboxIsoPath = !string.IsNullOrWhiteSpace(settings.XboxIsoPath) ? settings.XboxIsoPath : buildOptions.XboxIsoPath
        };
        if (effectiveTarget == GameTarget.Quest && fromLauncherHome)
            opts.Release = standaloneReleaseSigning;

        var label = effectiveTarget switch
        {
            GameTarget.WindowsPcvr => "Building & Installing Windows PCVR",
            GameTarget.LinuxPcvr => "Building & Installing Linux PCVR",
            _ => "Building & Deploying Standalone VR APK"
        };

        if (effectiveTarget == GameTarget.Quest && !opts.BuildOnly && standaloneInstalledApk is not null)
        {
            var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(settings.Repository);
            if (sourceCode > 0 && sourceCode < standaloneInstalledApk.VersionCode)
            {
                var message = $"Headset already has {standaloneInstalledApk.VersionName} (code {standaloneInstalledApk.VersionCode}), newer than source {sourceName} (code {sourceCode}). Update repository first.";
                Activity.ShowNotice("APK Downgrade Prevented", message, isError: true);
                return new BuildPreflightResult(BuildPreflightKind.DowngradeBlocked, effectiveTarget, opts, label, "APK Downgrade Prevented", message);
            }
        }

        var validation = GameAssetValidator.ValidateForBuild(settings, opts);
        if (!validation.IsValid)
        {
            PcAssetError = validation.PcError;
            XboxAssetError = validation.XboxError;
            RedirectedFromBuild = true;
            ViewMode = LauncherViewMode.Configuration;
            ConfigSection = ConfigSection.Settings;
            return new BuildPreflightResult(BuildPreflightKind.AssetsInvalid, effectiveTarget, opts, label);
        }

        PcAssetError = null;
        XboxAssetError = null;
        RedirectedFromBuild = false;
        BuildOptions = opts with { };
        SaveBuildOptionsToSettings();
        return new BuildPreflightResult(BuildPreflightKind.Ready, effectiveTarget, opts, label);
    }

    public void ApplyHeadsetAssetState(HeadsetAssetState state, PrivateLog log)
    {
        StandaloneHeadsetState = state;
        StandaloneHeadsetModel = state.Model;
        StandaloneInstalledApk = state.InstalledApk;
        CachedQuestUpstateStatus = state.Upstate;

        if (state.InstalledApk is not null)
        {
            var verDisplay = state.InstalledApk.VersionName.TrimStart('v', 'V');
            StandaloneHeadsetSummary = $"personal {state.Model} device · APK {verDisplay}";
            log.Write($"Connected to personal {state.Model} device (installed APK: {verDisplay}, versionCode {state.InstalledApk.VersionCode}).");
            var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(settings.Repository);
            if (sourceCode > 0 && sourceCode < state.InstalledApk.VersionCode)
                log.Write($"Warning: installed APK {verDisplay} is newer than source kit {sourceName}. Android blocks downgrades without uninstalling.");
        }
        else
        {
            StandaloneHeadsetSummary = $"personal {state.Model} device · APK not installed";
            log.Write($"Connected to personal {state.Model} device (Liberty City VR APK is not installed yet).");
        }

        log.Write($"Base assets: {state.Variants.ActiveDisplayName} ({state.Variants.InstalledSummary}).");
        log.Write($"Upstate Liberty: {state.Upstate}.");
        if (state.AstcAvailableForActive)
            log.Write($"Texture format: {(state.AstcRequested ? "ASTC cache" : "Original textures")}.");
    }

    public bool TryPersistSettings(ManagerSettings target)
    {
        try
        {
            ApplyProfileOverridesToSettings(target);
            store.Save(target, requireRepository: !IsReleaseManaged);
            Settings = target with { Actions = new(target.Actions) };
            Draft = settings with { Actions = new(settings.Actions) };
            return true;
        }
        catch (Exception)
        {
            return false;
        }
    }

    public void SaveBuildOptionsToSettings()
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

    public bool SaveSettingsFromDraft()
    {
        try
        {
            if (IsInstalled && !string.IsNullOrWhiteSpace(profile.InstallRoot))
                ApplyDraftInstalledStorageRoots();
            ApplyProfileOverridesToSettings(draft);
            draft.Validate(requireRepository: !IsReleaseManaged);
            store.Save(draft, requireRepository: !IsReleaseManaged);
            Settings = draft with { Actions = new(draft.Actions) };
            Draft = settings with { Actions = new(settings.Actions) };
            RefreshDiscoveredBuilds();
            return true;
        }
        catch (Exception ex)
        {
            Activity.ShowNotice("Settings Validation Error", ex.Message, isError: true);
            return false;
        }
    }

    private void ApplyDraftInstalledStorageRoots()
    {
        var installRoot = profile.InstallRoot!;
        var pcvrErr = SlimSetupInstaller.ValidateTargetRoot(
            draftPcvrRoot, installRoot, draftStandaloneRoot, "PCVR files folder", "pcvr", "standalone");
        if (pcvrErr is not null) throw new InvalidDataException(pcvrErr);

        var standaloneErr = SlimSetupInstaller.ValidateTargetRoot(
            draftStandaloneRoot, installRoot, draftPcvrRoot, "Standalone files folder", "standalone", "pcvr");
        if (standaloneErr is not null) throw new InvalidDataException(standaloneErr);

        var storedPcvr = LauncherProfiles.FormatStoredInstalledRoot(draftPcvrRoot, installRoot, "pcvr");
        var storedStandalone = LauncherProfiles.FormatStoredInstalledRoot(draftStandaloneRoot, installRoot, "standalone");
        var effectivePcvr = storedPcvr ?? Paths.Child(installRoot, "pcvr");
        var effectiveStandalone = storedStandalone ?? Paths.Child(installRoot, "standalone");

        foreach (var (rootPath, label) in new[] { (effectivePcvr, "PCVR files folder"), (effectiveStandalone, "Standalone files folder") })
        {
            foreach (var asset in new[] { draft.GameDirectory, draft.XboxIsoPath }.Where(p => !string.IsNullOrWhiteSpace(p)))
            {
                var fullAsset = Path.GetFullPath(asset.Trim());
                if (Paths.Within(rootPath, fullAsset) || Paths.Within(fullAsset, rootPath))
                    throw new InvalidDataException($"{label} cannot overlap your GTA III PC folder or Xbox ISO path.");
            }
        }

        var changed = !string.Equals(effectivePcvr, profile.EffectivePcvrRoot, Paths.Comparison) ||
                      !string.Equals(effectiveStandalone, profile.EffectiveStandaloneRoot, Paths.Comparison);
        if (changed)
        {
            var profilePath = profile.ProfilePath ?? Paths.Child(profile.BaseDirectory, LauncherProfile.FileName);
            var existingRaw = File.Exists(profilePath)
                ? System.Text.Json.JsonSerializer.Deserialize<LauncherProfile>(
                    File.ReadAllText(profilePath),
                    new System.Text.Json.JsonSerializerOptions { PropertyNameCaseInsensitive = true })
                : null;
            var updatedRaw = (existingRaw ?? new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = "..",
                Target = profile.DesktopTarget.ToString(),
                InitialTarget = profile.InitialTarget,
                Workplace = "../tools",
                InstalledTag = profile.InstalledTag,
                ToolsDirectory = "../tools/bundled",
                PortFilesDirectory = "port-files"
            }) with
            {
                PcvrRoot = storedPcvr,
                StandaloneRoot = storedStandalone
            };
            LauncherProfiles.Write(profilePath, updatedRaw);

            profile = profile with
            {
                ProfilePath = profilePath,
                PcvrRoot = effectivePcvr,
                StandaloneRoot = effectiveStandalone
            };
            OnPropertyChanged(nameof(Profile));
            OnPropertyChanged(nameof(HasPcvrInstallation));
            OnPropertyChanged(nameof(EffectiveStandaloneSourceDirectory));
            OnPropertyChanged(nameof(HasSourceKit));
            OnPropertyChanged(nameof(InstalledPcvrGameTag));
            OnPropertyChanged(nameof(InstalledStandaloneSourceTag));
        }

        DraftPcvrRoot = storedPcvr ?? "";
        DraftStandaloneRoot = storedStandalone ?? "";
    }
}
