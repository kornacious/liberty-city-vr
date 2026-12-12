using LibertyManager;
using LibertyManager.Mvvm;

namespace LibertySetup.ViewModels;

public sealed record SetupStepItem(int Index, string Title, string Marker, string StyleClass, string AutomationName);

public enum InstallStepVisualState { Pending, Active, Done, Failed }

public sealed record InstallStepRowState(
    InstallStep Step,
    InstallStepVisualState VisualState,
    string Icon,
    string CssState,
    string AutomationName);

public sealed record SetupProgressDisplay(
    string Label,
    string Detail,
    bool ShowDetail,
    bool IsIndeterminate,
    double Maximum,
    double Value,
    string CounterText,
    bool ShowCounter);

/// <summary>
/// Pure MVVM ViewModel for Liberty City VR Setup, holding all wizard navigation,
/// selection state, readiness/consent gating, progress formatting, and launcher lookup
/// independently of Avalonia UI controls.
/// </summary>
public sealed class SetupViewModel : ObservableObject
{
    public static readonly IReadOnlyList<string> StepNames =
        ["Where you’ll play", "Your game files", "Before you install", "Installation"];

    private readonly bool isWindowsHost;
    private readonly string baseDirectory;
    private GameTarget target = GameTarget.Quest;
    private string? pcFolder;
    private string? xboxImage;
    private bool installUpstate;
    private string? upstateArchive;
    private bool installTriPack;
    private string? triPackArchive;
    private string? triPackUrl;
    private string? legacyInstall;
    private string installRoot;
    private bool allowUnverifiedXboxIso;
    private bool forceReinstallAssets;
    private bool enableStandaloneUpdateCheck;
    private bool updateExistingQuestInstall;
    private ReleaseUpdateStatus? releaseUpdate;
    private int step;
    private bool helpOpen;
    private bool toolLocationsOpen;
    private bool accepted;
    private bool releaseSigning;
    private bool closeAfterWork;
    private string? error;
    private string? logPath;
    private SetupReadiness? readiness;
    private InstallProgress? progress;
    private InstallResult? result;
    private bool isBusy;
    private bool isCancellationRequested;
    private IReadOnlyList<InstallStep> installSteps = [];
    private int activeInstallStepIndex = -1;

    public SetupViewModel(
        ManagerSettings? loadedSettings = null,
        string? logsDirectory = null,
        string? baseDirectory = null,
        bool? isWindowsHost = null,
        string? settingsLoadError = null)
    {
        this.isWindowsHost = isWindowsHost ?? OperatingSystem.IsWindows();
        this.baseDirectory = baseDirectory ?? AppContext.BaseDirectory;
        installRoot = ManagerSettings.DefaultWorkplace(this.isWindowsHost) + "-PCVR";

        if (loadedSettings is not null)
        {
            Settings = loadedSettings;
            LogsDirectory = logsDirectory ?? Path.Combine(new SettingsStore().DirectoryPath, "logs");
            error = settingsLoadError;
        }
        else
        {
            var store = new SettingsStore();
            LogsDirectory = logsDirectory ?? Path.Combine(store.DirectoryPath, "logs");
            try
            {
                Settings = store.Load();
            }
            catch (Exception)
            {
                Settings = new ManagerSettings();
                error = "Your saved manager settings could not be read. Setup is using the defaults for this session.";
            }
        }

        // A packaged Setup travels with its matching source kit.
        if (!string.IsNullOrWhiteSpace(this.baseDirectory) && Directory.Exists(this.baseDirectory))
        {
            var setupLauncherName = this.isWindowsHost ? "SETUP.bat" : "SETUP.sh";
            for (var candidate = new DirectoryInfo(this.baseDirectory); candidate is not null; candidate = candidate.Parent)
            {
                if (File.Exists(Path.Combine(candidate.FullName, setupLauncherName)) &&
                    File.Exists(Path.Combine(candidate.FullName, "overlay", "android", "app", "build.gradle.kts")))
                {
                    Settings.Repository = candidate.FullName;
                    break;
                }
            }
        }

        var options = Settings.Actions.GetValueOrDefault(ManagerAction.BuildAndInstall);
        releaseSigning = options is { Target: GameTarget.Quest, Release: true };
        enableStandaloneUpdateCheck = options is { EnableStandaloneUpdateCheck: true };
        if (options?.Target == DesktopTarget) target = options.Target;
        if (Directory.Exists(Settings.GameDirectory)) pcFolder = Settings.GameDirectory;
        if (File.Exists(options?.XboxIsoPath)) xboxImage = options!.XboxIsoPath;
    }

    public ManagerSettings Settings { get; }
    public string LogsDirectory { get; }
    public GameTarget DesktopTarget => isWindowsHost ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
    public bool IsQuest => target == GameTarget.Quest;

    public GameTarget Target
    {
        get => target;
        set
        {
            if (!SetProperty(ref target, value)) return;
            ResetChecks();
            OnPropertyChanged(nameof(IsQuest));
            OnPropertyChanged(nameof(TargetDisplayName));
            OnPropertyChanged(nameof(Selection));
            NotifyChromePropertiesChanged();
        }
    }

    public string? PcFolder
    {
        get => pcFolder;
        set { if (SetProperty(ref pcFolder, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public string? XboxImage
    {
        get => xboxImage;
        set
        {
            if (SetProperty(ref xboxImage, value))
            {
                allowUnverifiedXboxIso = false;
                OnPropertyChanged(nameof(AllowUnverifiedXboxIso));
                OnPropertyChanged(nameof(Selection));
            }
        }
    }

    public bool InstallUpstate
    {
        get => installUpstate;
        set { if (SetProperty(ref installUpstate, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public string? UpstateArchive
    {
        get => upstateArchive;
        set { if (SetProperty(ref upstateArchive, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public bool InstallTriPack
    {
        get => installTriPack;
        set
        {
            if (!SetProperty(ref installTriPack, value)) return;
            ResetChecks();
            OnPropertyChanged(nameof(Selection));
        }
    }

    public string? TriPackArchive
    {
        get => triPackArchive;
        set { if (SetProperty(ref triPackArchive, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public string? TriPackUrl
    {
        get => triPackUrl;
        set
        {
            if (!SetProperty(ref triPackUrl, value)) return;
            ResetChecks();
            OnPropertyChanged(nameof(Selection));
        }
    }

    public string? LegacyInstall
    {
        get => legacyInstall;
        set { if (SetProperty(ref legacyInstall, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public string InstallRoot
    {
        get => installRoot;
        set { if (SetProperty(ref installRoot, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public bool AllowUnverifiedXboxIso
    {
        get => allowUnverifiedXboxIso;
        set { if (SetProperty(ref allowUnverifiedXboxIso, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public bool ForceReinstallAssets
    {
        get => forceReinstallAssets;
        set
        {
            if (!SetProperty(ref forceReinstallAssets, value)) return;
            ResetChecks();
            OnPropertyChanged(nameof(Selection));
        }
    }

    public bool EnableStandaloneUpdateCheck
    {
        get => enableStandaloneUpdateCheck;
        set { if (SetProperty(ref enableStandaloneUpdateCheck, value)) OnPropertyChanged(nameof(Selection)); }
    }

    public bool UpdateExistingQuestInstall
    {
        get => updateExistingQuestInstall;
        set
        {
            if (!SetProperty(ref updateExistingQuestInstall, value)) return;
            ResetChecks();
            OnPropertyChanged(nameof(Selection));
        }
    }

    public ReleaseUpdateStatus? ReleaseUpdate
    {
        get => releaseUpdate;
        set => SetProperty(ref releaseUpdate, value);
    }

    public int Step
    {
        get => step;
        set
        {
            var clamped = Math.Clamp(value, 0, StepNames.Count - 1);
            if (!SetProperty(ref step, clamped)) return;
            NotifyChromePropertiesChanged();
        }
    }

    public bool HelpOpen
    {
        get => helpOpen;
        set
        {
            if (!SetProperty(ref helpOpen, value)) return;
            NotifyChromePropertiesChanged();
        }
    }

    public bool ToolLocationsOpen
    {
        get => toolLocationsOpen;
        set => SetProperty(ref toolLocationsOpen, value);
    }

    public bool AcceptedAndroidConsent
    {
        get => accepted;
        set
        {
            if (!SetProperty(ref accepted, value)) return;
            OnPropertyChanged(nameof(Selection));
            OnPropertyChanged(nameof(NextButtonEnabled));
            OnPropertyChanged(nameof(CanProceedToInstall));
        }
    }

    public bool ReleaseSigning
    {
        get => releaseSigning;
        set
        {
            if (!SetProperty(ref releaseSigning, value)) return;
            ResetChecks();
            OnPropertyChanged(nameof(Selection));
        }
    }

    public bool CloseAfterWork
    {
        get => closeAfterWork;
        set => SetProperty(ref closeAfterWork, value);
    }

    public string? Error
    {
        get => error;
        set => SetProperty(ref error, value);
    }

    public string? LogPath
    {
        get => logPath;
        set => SetProperty(ref logPath, value);
    }

    public SetupReadiness? Readiness
    {
        get => readiness;
        set
        {
            if (!SetProperty(ref readiness, value)) return;
            NotifyChromePropertiesChanged();
        }
    }

    public InstallProgress? Progress
    {
        get => progress;
        set => SetProperty(ref progress, value);
    }

    public InstallResult? Result
    {
        get => result;
        set
        {
            if (!SetProperty(ref result, value)) return;
            NotifyChromePropertiesChanged();
        }
    }

    public bool IsBusy
    {
        get => isBusy;
        private set
        {
            if (!SetProperty(ref isBusy, value)) return;
            NotifyChromePropertiesChanged();
        }
    }

    public bool IsCancellationRequested
    {
        get => isCancellationRequested;
        private set
        {
            if (!SetProperty(ref isCancellationRequested, value)) return;
            OnPropertyChanged(nameof(BackButtonEnabled));
        }
    }

    public IReadOnlyList<InstallStep> InstallSteps
    {
        get => installSteps;
        set => SetProperty(ref installSteps, value);
    }

    public int ActiveInstallStepIndex
    {
        get => activeInstallStepIndex;
        set => SetProperty(ref activeInstallStepIndex, value);
    }

    public SetupSelection Selection => new(
        target,
        pcFolder,
        xboxImage,
        accepted,
        releaseSigning,
        allowUnverifiedXboxIso,
        installUpstate,
        upstateArchive,
        IsQuest ? null : installRoot,
        IsQuest ? null : legacyInstall,
        target == GameTarget.WindowsPcvr && installTriPack,
        triPackArchive ?? triPackUrl,
        forceReinstallAssets,
        IsQuest && enableStandaloneUpdateCheck,
        IsQuest && updateExistingQuestInstall);

    public bool CanProceedToInstall =>
        readiness?.CanInstall == true && (!readiness.NeedsAndroidConsent || accepted);

    public bool HelpButtonEnabled => !isBusy;
    public string HelpButtonText => helpOpen ? "Close help" : "Setup help";
    public bool BackButtonVisible => !helpOpen && (step > 0 || isBusy);
    public string BackButtonText => isBusy ? "Cancel" : "Back";
    public bool BackButtonEnabled => !isCancellationRequested;

    public bool NextButtonVisible => !helpOpen && !(isBusy && step == 3);

    public bool NextButtonEnabled
    {
        get
        {
            if (isBusy) return false;
            if (step == 2 && readiness is { CanInstall: true, NeedsAndroidConsent: true } && !accepted)
                return false;
            return true;
        }
    }

    public string NextButtonText => step switch
    {
        2 when readiness is null || !readiness.CanInstall => "Check again",
        2 => "Install",
        3 when result?.Status == InstallStatus.Installed => "Done",
        3 => "Try again",
        _ => "Continue"
    };

    public string HeadingText => helpOpen ? "Setup help" : step switch
    {
        0 => "Where will you play?",
        1 => "Find your GTA III files",
        2 => "Check what’s needed",
        3 when result is not null => ResultTitle(result.Status),
        _ => "Installing Liberty City VR"
    };

    public string TargetDisplayName => target switch
    {
        GameTarget.Quest => "Quest standalone",
        GameTarget.WindowsPcvr => "Windows PCVR",
        _ => "Linux PCVR"
    };

    public IReadOnlyList<SetupStepItem> BuildStepSidebarItems()
    {
        var items = new SetupStepItem[StepNames.Count];
        for (var index = 0; index < StepNames.Count; index++)
        {
            var marker = index == step ? "●" : index < step ? "✓" : "○";
            var style = index == step ? "current" : index < step ? "step-done" : "caption";
            var automation = index == step ? $"{StepNames[index]}, current step" : StepNames[index];
            items[index] = new SetupStepItem(index, StepNames[index], marker, style, automation);
        }
        return items;
    }

    public void ToggleHelp()
    {
        if (isBusy) return;
        Error = null;
        HelpOpen = !HelpOpen;
    }

    public void ResetChecks()
    {
        Readiness = null;
        AcceptedAndroidConsent = false;
    }

    public void BeginWork()
    {
        isCancellationRequested = false;
        IsBusy = true;
    }

    public void MarkCancellationRequested()
    {
        if (!isBusy) return;
        IsCancellationRequested = true;
    }

    public void EndWork()
    {
        isCancellationRequested = false;
        IsBusy = false;
    }

    public bool TryStepBack()
    {
        if (isBusy) return false;
        Error = null;
        Step = Math.Max(0, step - 1);
        return true;
    }

    public void BeginInstallPlan(bool hasPrebuiltBundle)
    {
        installSteps = SetupInstaller.PlanSteps(Selection, hasPrebuiltBundle);
        activeInstallStepIndex = 0;
        result = null;
        progress = null;
        Step = 3;
        OnPropertyChanged(nameof(InstallSteps));
        OnPropertyChanged(nameof(ActiveInstallStepIndex));
        OnPropertyChanged(nameof(Result));
        OnPropertyChanged(nameof(Progress));
    }

    public SetupProgressDisplay ApplyProgress(InstallProgress update)
    {
        progress = update;
        activeInstallStepIndex = ResolveInstallStepIndex(update.Stage, Math.Max(0, activeInstallStepIndex));
        OnPropertyChanged(nameof(Progress));
        OnPropertyChanged(nameof(ActiveInstallStepIndex));

        var label = activeInstallStepIndex >= 0 && activeInstallStepIndex < installSteps.Count
            ? installSteps[activeInstallStepIndex].Title
            : StageTitle(update.Stage);
        var detail = update.Detail ?? "";
        var stepCounter = installSteps.Count > 0 && activeInstallStepIndex >= 0
            ? $"Step {Math.Min(activeInstallStepIndex + 1, installSteps.Count)} of {installSteps.Count}"
            : "";
        var detailCounter = update.Total > 0
            ? update.CountingFiles
                ? $"{update.Completed} of {update.Total} files verified for this copy"
                : $"{update.Completed} of {update.Total} game file sets installed"
            : "";
        var counterText = !string.IsNullOrEmpty(stepCounter) && !string.IsNullOrEmpty(detailCounter)
            ? $"{stepCounter}  ·  {detailCounter}"
            : stepCounter + detailCounter;

        return new SetupProgressDisplay(
            label,
            detail,
            !string.IsNullOrWhiteSpace(detail),
            update.Total == 0,
            Math.Max(1, update.Total),
            update.Completed,
            counterText,
            !string.IsNullOrEmpty(counterText));
    }

    public int ResolveInstallStepIndex(InstallStage stage, int minIndex)
    {
        if (installSteps.Count == 0) return -1;
        var start = Math.Clamp(minIndex, 0, installSteps.Count - 1);
        for (var i = start; i < installSteps.Count; i++)
        {
            if (installSteps[i].Stage == stage) return i;
            if (stage == InstallStage.PreparingGameFiles &&
                installSteps[i].Stage is InstallStage.PreparingPcFiles or InstallStage.PreparingXboxFiles or InstallStage.InstallingGameFiles)
                return i;
        }
        return start;
    }

    public IReadOnlyList<InstallStepRowState> ComputeStepRowStates(int? failedStepIndex)
    {
        var rows = new InstallStepRowState[installSteps.Count];
        for (var i = 0; i < installSteps.Count; i++)
        {
            var item = installSteps[i];
            InstallStepVisualState visual;
            if (failedStepIndex is int failed)
                visual = i < failed ? InstallStepVisualState.Done : i == failed ? InstallStepVisualState.Failed : InstallStepVisualState.Pending;
            else if (activeInstallStepIndex >= installSteps.Count)
                visual = InstallStepVisualState.Done;
            else
                visual = i < activeInstallStepIndex ? InstallStepVisualState.Done : i == activeInstallStepIndex ? InstallStepVisualState.Active : InstallStepVisualState.Pending;

            var (icon, css, suffix) = visual switch
            {
                InstallStepVisualState.Done => ("✓", "done", "completed"),
                InstallStepVisualState.Active => ("●", "active", "in progress"),
                InstallStepVisualState.Failed => ("✕", "failed", "failed"),
                _ => ("", "pending", "pending")
            };
            rows[i] = new InstallStepRowState(item, visual, icon, css, $"{item.Title}, {suffix}");
        }
        return rows;
    }

    public string? ResolveLauncherExecutable(string? preferredLauncherDir = null)
    {
        var exeName = isWindowsHost ? "LibertyVRLauncher.exe" : "LibertyVRLauncher";
        var candidates = new List<string>();
        if (!string.IsNullOrWhiteSpace(preferredLauncherDir))
            candidates.Add(Path.Combine(preferredLauncherDir, exeName));
        if (!string.IsNullOrWhiteSpace(baseDirectory))
            candidates.Add(Path.Combine(baseDirectory, exeName));
        if (!string.IsNullOrWhiteSpace(Settings.Repository))
        {
            candidates.Add(Path.Combine(Settings.Repository, "Setup", exeName));
            candidates.Add(Path.Combine(Settings.Repository, isWindowsHost ? "LAUNCHER.bat" : "LAUNCHER.sh"));
        }
        foreach (var candidate in candidates)
        {
            if (File.Exists(candidate)) return candidate;
        }
        return null;
    }

    public static string ResultTitle(InstallStatus status) => status switch
    {
        InstallStatus.Installed => "Liberty City VR is ready",
        InstallStatus.HeadsetPending => "Built locally. Headset installation pending",
        InstallStatus.Cancelled => "Installation cancelled",
        _ => "Setup couldn’t finish"
    };

    public static string StageTitle(InstallStage stage) => stage switch
    {
        InstallStage.PreparingGameFiles => "Preparing your game files",
        InstallStage.PreparingPcFiles => "Preparing PC game files",
        InstallStage.PreparingXboxFiles => "Preparing Original Xbox game files",
        InstallStage.BuildingGame => "Building Liberty City VR",
        InstallStage.ConnectingHeadset => "Connecting to your headset",
        InstallStage.InstallingApplication => "Installing Liberty City VR",
        InstallStage.InstallingGameFiles => "Installing your game files",
        InstallStage.InstallingTriPack => "Installing Tri-Pack III",
        InstallStage.InstallingUpstate => "Installing Upstate Liberty",
        InstallStage.Finalizing => "Finalizing installation",
        _ => "Checking setup"
    };

    private void NotifyChromePropertiesChanged()
    {
        OnPropertyChanged(nameof(HelpButtonEnabled));
        OnPropertyChanged(nameof(HelpButtonText));
        OnPropertyChanged(nameof(BackButtonVisible));
        OnPropertyChanged(nameof(BackButtonText));
        OnPropertyChanged(nameof(BackButtonEnabled));
        OnPropertyChanged(nameof(NextButtonVisible));
        OnPropertyChanged(nameof(NextButtonEnabled));
        OnPropertyChanged(nameof(NextButtonText));
        OnPropertyChanged(nameof(HeadingText));
        OnPropertyChanged(nameof(CanProceedToInstall));
    }
}
