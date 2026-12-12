using LibertyManager.Mvvm;

namespace LibertyManager.ViewModels;

/// <summary>
/// ViewModel for the Launcher's bottom Activity Drawer, owning progress state,
/// rolling 300-line log buffer, status truncation, and log visibility toggling.
/// </summary>
public sealed class ActivityDrawerViewModel : ObservableObject
{
    public const int MaxBufferedLines = 300;
    public const int MaxStatusLength = 120;

    private readonly Queue<string> logLines = new();
    private bool isVisible;
    private string title = "Working…";
    private string status = "";
    private bool isIndeterminate = true;
    private double progressMaximum = 1;
    private double progressValue;
    private bool isLogExpanded;
    private string actionLabel = "Cancel";
    private bool isActionDanger = true;
    private bool isActionEnabled = true;
    private string logText = "";
    private string? lastLogPath;
    private bool isBusy;

    public ActivityDrawerViewModel()
    {
        ToggleLogCommand = new RelayCommand(ToggleLog);
    }

    public RelayCommand ToggleLogCommand { get; }

    public bool IsVisible
    {
        get => isVisible;
        set => SetProperty(ref isVisible, value);
    }

    public string Title
    {
        get => title;
        set => SetProperty(ref title, value);
    }

    public string Status
    {
        get => status;
        set => SetProperty(ref status, value);
    }

    public bool IsIndeterminate
    {
        get => isIndeterminate;
        set => SetProperty(ref isIndeterminate, value);
    }

    public double ProgressMaximum
    {
        get => progressMaximum;
        set => SetProperty(ref progressMaximum, value);
    }

    public double ProgressValue
    {
        get => progressValue;
        set => SetProperty(ref progressValue, value);
    }

    public bool IsLogExpanded
    {
        get => isLogExpanded;
        set
        {
            if (SetProperty(ref isLogExpanded, value))
                OnPropertyChanged(nameof(ToggleLogLabel));
        }
    }

    public string ToggleLogLabel => isLogExpanded ? "Hide Log" : "Show Log";

    public string ActionLabel
    {
        get => actionLabel;
        set => SetProperty(ref actionLabel, value);
    }

    public bool IsActionDanger
    {
        get => isActionDanger;
        set => SetProperty(ref isActionDanger, value);
    }

    public bool IsActionEnabled
    {
        get => isActionEnabled;
        set => SetProperty(ref isActionEnabled, value);
    }

    public string LogText
    {
        get => logText;
        private set => SetProperty(ref logText, value);
    }

    public string? LastLogPath
    {
        get => lastLogPath;
        set => SetProperty(ref lastLogPath, value);
    }

    public bool IsBusy
    {
        get => isBusy;
        private set => SetProperty(ref isBusy, value);
    }

    public int BufferedLineCount => logLines.Count;

    public void ToggleLog() => IsLogExpanded = !IsLogExpanded;

    public void BeginWork(string workTitle, string? logFilePath = null)
    {
        logLines.Clear();
        LastLogPath = logFilePath;
        IsBusy = true;
        IsVisible = true;
        Title = workTitle;
        Status = "Starting…";
        IsIndeterminate = true;
        ProgressMaximum = 1;
        ProgressValue = 0;
        ActionLabel = "Cancel";
        IsActionDanger = true;
        IsActionEnabled = true;
        LogText = "";
    }

    public void AppendLogLine(string rawLine)
    {
        if (string.IsNullOrEmpty(rawLine)) return;
        var changed = false;
        foreach (var part in rawLine.Split('\n'))
        {
            var trimmed = part.TrimEnd('\r');
            if (trimmed.Length == 0) continue;
            logLines.Enqueue(trimmed);
            while (logLines.Count > MaxBufferedLines)
                logLines.Dequeue();
            Status = trimmed.Length > MaxStatusLength ? trimmed[..(MaxStatusLength - 3)] + "…" : trimmed;
            changed = true;
        }
        if (changed)
            LogText = string.Join('\n', logLines);
    }

    public void MarkCancelling(string message = "Cancelling; waiting for cleanup…")
    {
        Status = message;
        IsActionEnabled = false;
    }

    public void CompleteWork(bool succeeded, string finalStatus, bool expandLogOnFailure = false)
    {
        IsBusy = false;
        if (!succeeded && expandLogOnFailure)
        {
            IsLogExpanded = true;
            logLines.Enqueue(finalStatus);
            while (logLines.Count > MaxBufferedLines)
                logLines.Dequeue();
            LogText = string.Join('\n', logLines);
        }
        IsIndeterminate = false;
        ProgressMaximum = 1;
        ProgressValue = succeeded ? 1 : 0;
        Status = finalStatus;
        ActionLabel = "Dismiss";
        IsActionDanger = false;
        IsActionEnabled = true;
    }

    public void ShowNotice(string noticeTitle, string message, bool isError)
    {
        IsVisible = true;
        Title = noticeTitle;
        Status = message;
        IsIndeterminate = false;
        ProgressMaximum = 1;
        ProgressValue = isError ? 0 : 1;
        ActionLabel = "Dismiss";
        IsActionDanger = false;
        IsActionEnabled = true;
    }

    public void Dismiss()
    {
        if (IsBusy) return;
        IsVisible = false;
    }
}
