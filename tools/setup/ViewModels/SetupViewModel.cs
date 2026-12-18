using LibertyManager;
using LibertyManager.Mvvm;

namespace LibertySetup.ViewModels;

public enum SetupPageState
{
    Configure = 0,
    Installing = 1,
    Complete = 2
}

/// <summary>
/// Pure MVVM ViewModel for the slim offline Liberty City VR Setup installer.
/// Handles variant selection, destination validation, progress reporting, and completion state
/// with zero network or ADB dependencies.
/// </summary>
public sealed class SetupViewModel : ObservableObject
{
    private readonly bool isWindowsHost;
    private readonly string baseDirectory;
    private readonly string versionTag;
    private SlimSetupVariant variant = SlimSetupVariant.Pcvr;
    private string installRoot;
    private string pcvrRoot = "";
    private string standaloneRoot = "";
    private bool createDesktopShortcut = true;
    private bool launchAfterInstall = true;
    private SetupPageState pageState = SetupPageState.Configure;
    private int progressPercent;
    private string progressDetail = "Ready to install.";
    private string? error;
    private SlimSetupResult? result;

    public SetupViewModel(
        string? baseDirectory = null,
        bool? isWindowsHost = null,
        string? versionTag = null)
    {
        this.isWindowsHost = isWindowsHost ?? OperatingSystem.IsWindows();
        this.baseDirectory = baseDirectory ?? AppContext.BaseDirectory;
        this.versionTag = string.IsNullOrWhiteSpace(versionTag)
            ? LauncherProfiles.GetEmbeddedLauncherVersion()
            : ReleaseUpdateChecker.FormatLauncherDisplayVersion(versionTag);
        installRoot = SlimSetupInstaller.DefaultInstallRoot(this.isWindowsHost);
    }

    public bool IsWindowsHost => isWindowsHost;
    public string BaseDirectory => baseDirectory;
    public GameTarget DesktopTarget => isWindowsHost ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
    public string DesktopTargetLabel => isWindowsHost ? "Windows PCVR" : "Linux PCVR (experimental)";
    public string VersionTag => versionTag;
    public string WindowTitle => $"Liberty City VR Setup — {VersionTag}";

    public SlimSetupVariant Variant
    {
        get => variant;
        set
        {
            if (!SetProperty(ref variant, value)) return;
            OnPropertyChanged(nameof(IsPcvr));
            OnPropertyChanged(nameof(IsStandalone));
            OnPropertyChanged(nameof(IsBoth));
            OnPropertyChanged(nameof(Selection));
        }
    }

    public bool IsPcvr => variant == SlimSetupVariant.Pcvr;
    public bool IsStandalone => variant == SlimSetupVariant.StandaloneHeadset;
    public bool IsBoth => variant == SlimSetupVariant.Both;

    public string InstallRoot
    {
        get => installRoot;
        set
        {
            if (!SetProperty(ref installRoot, value)) return;
            OnPropertyChanged(nameof(DestinationError));
            OnPropertyChanged(nameof(PcvrRootError));
            OnPropertyChanged(nameof(StandaloneRootError));
            OnPropertyChanged(nameof(DefaultPcvrRoot));
            OnPropertyChanged(nameof(DefaultStandaloneRoot));
            OnPropertyChanged(nameof(CanInstall));
            OnPropertyChanged(nameof(Selection));
            OnPropertyChanged(nameof(PrimaryButtonEnabled));
        }
    }

    public string PcvrRoot
    {
        get => pcvrRoot;
        set
        {
            if (!SetProperty(ref pcvrRoot, value)) return;
            OnPropertyChanged(nameof(PcvrRootError));
            OnPropertyChanged(nameof(StandaloneRootError));
            OnPropertyChanged(nameof(CanInstall));
            OnPropertyChanged(nameof(Selection));
            OnPropertyChanged(nameof(PrimaryButtonEnabled));
        }
    }

    public string StandaloneRoot
    {
        get => standaloneRoot;
        set
        {
            if (!SetProperty(ref standaloneRoot, value)) return;
            OnPropertyChanged(nameof(StandaloneRootError));
            OnPropertyChanged(nameof(PcvrRootError));
            OnPropertyChanged(nameof(CanInstall));
            OnPropertyChanged(nameof(Selection));
            OnPropertyChanged(nameof(PrimaryButtonEnabled));
        }
    }

    public string DefaultPcvrRoot => BuildDefaultSubfolder(installRoot, "pcvr");
    public string DefaultStandaloneRoot => BuildDefaultSubfolder(installRoot, "standalone");

    private static string BuildDefaultSubfolder(string root, string child)
    {
        if (string.IsNullOrWhiteSpace(root))
            return child;
        try
        {
            return Path.Combine(Path.TrimEndingDirectorySeparator(root.Trim()), child);
        }
        catch (ArgumentException)
        {
            return child;
        }
    }

    public bool CreateDesktopShortcut
    {
        get => createDesktopShortcut;
        set
        {
            if (SetProperty(ref createDesktopShortcut, value))
                OnPropertyChanged(nameof(Selection));
        }
    }

    public bool LaunchAfterInstall
    {
        get => launchAfterInstall;
        set
        {
            if (SetProperty(ref launchAfterInstall, value))
                OnPropertyChanged(nameof(Selection));
        }
    }

    public SetupPageState PageState
    {
        get => pageState;
        set
        {
            if (!SetProperty(ref pageState, value)) return;
            OnPropertyChanged(nameof(IsBusy));
            OnPropertyChanged(nameof(CanInstall));
            OnPropertyChanged(nameof(PrimaryButtonText));
            OnPropertyChanged(nameof(PrimaryButtonEnabled));
            OnPropertyChanged(nameof(SecondaryButtonText));
            OnPropertyChanged(nameof(SecondaryButtonVisible));
        }
    }

    public bool IsBusy => pageState == SetupPageState.Installing;

    public int ProgressPercent
    {
        get => progressPercent;
        set => SetProperty(ref progressPercent, Math.Clamp(value, 0, 100));
    }

    public string ProgressDetail
    {
        get => progressDetail;
        set => SetProperty(ref progressDetail, value);
    }

    public string? Error
    {
        get => error;
        set => SetProperty(ref error, value);
    }

    public SlimSetupResult? Result
    {
        get => result;
        set
        {
            if (!SetProperty(ref result, value)) return;
            OnPropertyChanged(nameof(PrimaryButtonText));
            OnPropertyChanged(nameof(PrimaryButtonEnabled));
            OnPropertyChanged(nameof(SecondaryButtonText));
            OnPropertyChanged(nameof(SecondaryButtonVisible));
        }
    }

    public string? DestinationError => SlimSetupInstaller.ValidateDestination(installRoot);
    public string? PcvrRootError => SlimSetupInstaller.ValidateTargetRoot(
        pcvrRoot, installRoot, standaloneRoot, "PCVR files folder", "pcvr", "standalone");
    public string? StandaloneRootError => SlimSetupInstaller.ValidateTargetRoot(
        standaloneRoot, installRoot, pcvrRoot, "Standalone files folder", "standalone", "pcvr");
    public bool CanInstall => pageState == SetupPageState.Configure &&
        DestinationError is null && PcvrRootError is null && StandaloneRootError is null;

    public SlimSetupSelection Selection => new(
        Variant: variant,
        InstallRoot: installRoot.Trim(),
        CreateDesktopShortcut: createDesktopShortcut,
        LaunchAfterInstall: launchAfterInstall,
        PcvrRoot: string.IsNullOrWhiteSpace(pcvrRoot) ? null : pcvrRoot.Trim(),
        StandaloneRoot: string.IsNullOrWhiteSpace(standaloneRoot) ? null : standaloneRoot.Trim());

    public string PrimaryButtonText => pageState switch
    {
        SetupPageState.Configure => "Install",
        SetupPageState.Installing => "Installing…",
        SetupPageState.Complete when result is { Succeeded: true } => "Open Launcher",
        _ => "Try Again"
    };

    public bool PrimaryButtonEnabled => pageState switch
    {
        SetupPageState.Configure => CanInstall,
        SetupPageState.Installing => false,
        SetupPageState.Complete => true,
        _ => false
    };

    public bool SecondaryButtonVisible => pageState is SetupPageState.Configure or SetupPageState.Complete;

    public string SecondaryButtonText => pageState switch
    {
        SetupPageState.Complete when result is { Succeeded: true } => "Close",
        SetupPageState.Complete => "Back",
        _ => "Cancel"
    };

    public void BeginInstall()
    {
        Error = null;
        Result = null;
        ProgressPercent = 5;
        ProgressDetail = "Starting installation…";
        PageState = SetupPageState.Installing;
    }

    public void ApplyProgress(SlimSetupProgress progress)
    {
        ProgressPercent = progress.Percent;
        ProgressDetail = progress.Detail;
    }

    public void CompleteInstall(SlimSetupResult installResult)
    {
        Result = installResult;
        ProgressPercent = installResult.Succeeded ? 100 : ProgressPercent;
        ProgressDetail = installResult.Message;
        Error = installResult.Succeeded ? null : installResult.Message;
        PageState = SetupPageState.Complete;
    }

    public void ResetToConfigure()
    {
        Result = null;
        Error = null;
        ProgressPercent = 0;
        ProgressDetail = "Ready to install.";
        PageState = SetupPageState.Configure;
    }
}
