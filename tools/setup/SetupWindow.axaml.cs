using System.Diagnostics;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LibertyManager;

namespace LibertySetup;

public sealed partial class SetupWindow : Window
{
    private static readonly string[] Steps = ["Where you’ll play", "Your game files", "Before you install", "Installation"];
    private const string Documentation = "https://github.com/kornacious/liberty-city-vr/blob/main/";
    private const string AndroidTerms = "https://developer.android.com/studio/terms";
    private readonly ManagerSettings settings;
    private readonly string logsDirectory;
    private GameTarget target = GameTarget.Quest;
    private string? pcFolder;
    private string? xboxImage;
    private bool installUpstate;
    private string? upstateArchive;
    private bool installTriPack;
    private string? triPackArchive;
    private string? triPackUrl;
    private string? legacyInstall;
    private string installRoot = ManagerSettings.DefaultWorkplace(OperatingSystem.IsWindows()) + "-PCVR";
    private bool allowUnverifiedXboxIso;
    private bool forceReinstallAssets;
    private bool enableStandaloneUpdateCheck;
    private bool updateExistingQuestInstall;
    private ReleaseUpdateStatus? releaseUpdate;
    private int step;
    private bool helpOpen;
    private bool toolsOpen;
    private bool toolLocationsOpen;
    private SaveTransferDirection saveDirection = SaveTransferDirection.QuestToPc;
    private string savePcFolder = "";
    private readonly HashSet<int> selectedSaveSlots = [1];
    private string? saveStatus;
    private string? modStatusMessage;
    private string? placementStatus;
    private bool accepted;
    private bool releaseSigning;
    private bool closeAfterWork;
    private string? error;
    private string? logPath;
    private SetupReadiness? readiness;
    private InstallProgress? progress;
    private InstallResult? result;
    private CancellationTokenSource? work;
    private IReadOnlyList<InstallStep> installSteps = [];
    private int activeInstallStepIndex = -1;
    private readonly List<(InstallStep Step, Border Dot, TextBlock Icon, TextBlock Label)> installStepRows = [];
    private TextBlock? progressLabel;
    private TextBlock? progressDetail;
    private ProgressBar? progressBar;
    private TextBlock? progressCount;

    private bool Quest => target == GameTarget.Quest;
    private SetupSelection Selection => new(target, pcFolder, xboxImage, accepted, releaseSigning, allowUnverifiedXboxIso,
        installUpstate, upstateArchive, Quest ? null : installRoot, Quest ? null : legacyInstall,
        target == GameTarget.WindowsPcvr && installTriPack, triPackArchive ?? triPackUrl,
        forceReinstallAssets, Quest && enableStandaloneUpdateCheck, Quest && updateExistingQuestInstall);

    public SetupWindow()
    {
        InitializeComponent();
        var store = new SettingsStore();
        logsDirectory = Path.Combine(store.DirectoryPath, "logs");
        try { settings = store.Load(); }
        catch (Exception)
        {
            settings = new();
            error = "Your saved manager settings could not be read. Setup is using the defaults for this session.";
        }
        // A packaged Setup travels with its matching source kit.
        for (var candidate = new DirectoryInfo(AppContext.BaseDirectory); candidate is not null; candidate = candidate.Parent)
            if (File.Exists(Path.Combine(candidate.FullName, OperatingSystem.IsWindows() ? "SETUP.bat" : "SETUP.sh")) &&
                File.Exists(Path.Combine(candidate.FullName, "overlay/android/app/build.gradle.kts")))
            {
                settings.Repository = candidate.FullName;
                break;
            }
        var options = settings.Actions.GetValueOrDefault(ManagerAction.BuildAndInstall);
        releaseSigning = options is { Target: GameTarget.Quest, Release: true };
        enableStandaloneUpdateCheck = options is { EnableStandaloneUpdateCheck: true };
        if (options?.Target == SetupInstaller.DesktopTarget) target = options.Target;
        if (Directory.Exists(settings.GameDirectory)) pcFolder = settings.GameDirectory;
        if (File.Exists(options?.XboxIsoPath)) xboxImage = options!.XboxIsoPath;

        NextButton.Click += async (_, _) => await Next();
        BackButton.Click += (_, _) => Back();
        HelpButton.Click += (_, _) =>
        {
            error = null;
            helpOpen = !helpOpen;
            if (helpOpen) toolsOpen = false;
            Render();
        };
        ToolsButton.Click += (_, _) =>
        {
            error = null;
            toolsOpen = !toolsOpen;
            if (toolsOpen) helpOpen = false;
            if (string.IsNullOrWhiteSpace(savePcFolder))
                savePcFolder = SaveTransfer.DefaultPcDirectory(settings);
            Render();
        };
        Closing += (_, args) =>
        {
            if (work is null) return;
            closeAfterWork = true;
            args.Cancel = true;
            Stop();
        };
        Render();
        StartReleaseCheck();
    }

    private void StartReleaseCheck()
    {
        if (!settings.AllowToolDownloads) return;
        var current = ReleaseInstallers.DefaultReleaseTag(settings.Repository);
        _ = Task.Run(async () =>
        {
            var status = await ReleaseUpdateChecker.CheckAsync(current);
            if (status is { IsUpdateAvailable: true })
                Dispatcher.UIThread.Post(() =>
                {
                    releaseUpdate = status;
                    if (!helpOpen && step < 3 && work is null) Render(focusHeading: false);
                });
        });
    }

    private void Render(bool focusHeading = true)
    {
        Page.Children.Clear();
        StepList.Children.Clear();
        for (var index = 0; index < Steps.Length; index++)
        {
            var marker = index == step ? "●" : index < step ? "✓" : "○";
            var style = index == step ? "current" : index < step ? "step-done" : "caption";
            var label = Copy($"{marker}  {Steps[index]}", style);
            AutomationProperties.SetName(label, index == step ? $"{Steps[index]}, current step" : Steps[index]);
            StepList.Children.Add(label);
        }

        HelpButton.IsEnabled = work is null;
        HelpButton.Content = helpOpen ? "Close help" : "Setup help";
        ToolsButton.IsEnabled = work is null;
        ToolsButton.Content = toolsOpen ? "Close tools" : "Tools";
        var overlayOpen = helpOpen || toolsOpen;
        BackButton.IsVisible = !overlayOpen && (step > 0 || work is not null);
        BackButton.Content = work is null ? "Back" : "Cancel";
        BackButton.IsEnabled = work?.IsCancellationRequested != true;
        NextButton.IsVisible = !overlayOpen;
        NextButton.IsEnabled = work is null;
        NextButton.Content = step switch
        {
            2 when readiness is null || !readiness.CanInstall => "Check again",
            2 => "Install",
            3 when result?.Status == InstallStatus.Installed => "Done",
            3 => "Try again",
            _ => "Continue"
        };
        if (step == 2 && readiness is { CanInstall: true, NeedsAndroidConsent: true } && !accepted)
            NextButton.IsEnabled = false;
        if (work is not null && step == 3) NextButton.IsVisible = false;

        var title = Copy(helpOpen ? "Setup help" : toolsOpen ? "Tools & Utilities" : step switch
        {
            0 => "Where will you play?",
            1 => "Find your GTA III files",
            2 => "Check what’s needed",
            3 when result is not null => ResultTitle(result.Status),
            _ => "Installing Liberty City VR"
        }, "heading");
        title.Focusable = true;
        title.IsTabStop = false;
        Page.Children.Add(title);
        if (!overlayOpen && step < 3 && releaseUpdate is { IsUpdateAvailable: true } update)
        {
            Page.Children.Add(Card(Column(
                Copy($"New GitHub release available: {update.LatestTag} (this Setup kit: {update.CurrentTag})", "label"),
                Link("Open release page", update.ReleaseUrl))));
        }
        if (error is not null) Page.Children.Add(Copy(error, "status"));
        if (helpOpen) RenderHelp();
        else if (toolsOpen) RenderTools();
        else
            switch (step)
            {
                case 0: RenderTargets(); break;
                case 1: RenderSources(); break;
                case 2: RenderChecklist(); break;
                case 3: RenderInstall(); break;
            }
        if (focusHeading)
        {
            PageScroll.Offset = default;
            Dispatcher.UIThread.Post(() => { if (title.Parent is not null) title.Focus(); }, DispatcherPriority.Loaded);
        }
    }

    private void RenderTargets()
    {
        Page.Children.Add(Copy("Choose where to install Liberty City VR."));
        AddTarget(GameTarget.Quest, "Standalone VR headset", "Quest 3, experimental Quest 2, and experimental Pico 4 / 4 Pro installation.");
        AddTarget(SetupInstaller.DesktopTarget, OperatingSystem.IsWindows() ? "Windows PCVR" : "Linux PCVR (experimental)",
            "Run the game on this computer and play through your connected headset.");
        const string warning = "Enabling Upstate Liberty may reduce performance on standalone headsets.";
        var upstate = new CheckBox { IsChecked = installUpstate, Content = Copy("Install Upstate Liberty", "label") };
        AutomationProperties.SetName(upstate, "Install Upstate Liberty");
        AutomationProperties.SetHelpText(upstate, warning);
        upstate.IsCheckedChanged += (_, _) => installUpstate = upstate.IsChecked == true;
        Page.Children.Add(Card(Column(upstate, Copy(warning, "caption"))));
        if (target == GameTarget.WindowsPcvr)
        {
            var triPack = new CheckBox { IsChecked = installTriPack, Content = Copy("Install Tri-Pack III", "label") };
            AutomationProperties.SetName(triPack, "Install Tri-Pack III");
            triPack.IsCheckedChanged += (_, _) => { installTriPack = triPack.IsChecked == true; ResetChecks(); };
            Page.Children.Add(Card(Column(triPack, Copy("HD vehicles, weapons, HUD, fonts, particles and Claude for PC Classic.", "caption"))));
        }
        if (Quest)
        {
            const string netNote = "Adds Android Internet permission to the built APK so the headset can check GitHub for newer releases. Leave unchecked for an offline APK.";
            var updateCheck = new CheckBox { IsChecked = enableStandaloneUpdateCheck, Content = Copy("Check for new GitHub releases in-game", "label") };
            AutomationProperties.SetName(updateCheck, "Check for new GitHub releases in-game");
            AutomationProperties.SetHelpText(updateCheck, netNote);
            updateCheck.IsCheckedChanged += (_, _) => enableStandaloneUpdateCheck = updateCheck.IsChecked == true;
            Page.Children.Add(Card(Column(updateCheck, Copy(netNote, "caption"))));
        }
        AddPath(Quest ? "Build folder" : "Install folder",
            Quest ? "Choose a writable folder for tools, build files and prepared game data."
                : "Choose an empty folder or an existing portable PCVR installation.",
            Quest ? settings.Workplace : installRoot, false, value =>
            {
                if (value is null) return;
                if (Quest) settings.Workplace = value;
                else installRoot = value;
            }, clearable: false);
    }

    private void AddTarget(GameTarget value, string name, string description)
    {
        var radio = new RadioButton
        {
            GroupName = "Target",
            IsChecked = target == value,
            Content = Column(Copy(name, "label"), Copy(description, "caption"))
        };
        AutomationProperties.SetName(radio, name);
        AutomationProperties.SetHelpText(radio, description);
        radio.IsCheckedChanged += (_, _) =>
        {
            if (radio.IsChecked != true || target == value) return;
            target = value;
            ResetChecks();
            Dispatcher.UIThread.Post(() => Render(focusHeading: false));
        };
        Page.Children.Add(Card(radio));
    }

    private void RenderSources()
    {
        Page.Children.Add(Copy(Quest
            ? "Choose either copy or both. Setup prepares a separate copy and keeps your original files on this computer."
            : "Choose the game files to import. You can leave both blank when updating an existing portable installation."));
        if (work is not null)
        {
            Page.Children.Add(new ProgressBar { IsIndeterminate = true });
            Page.Children.Add(Copy(work.IsCancellationRequested ? "Stopping the checks…" : "Checking your game files…", "status"));
            return;
        }
        AddPath("PC copy", "Choose the folder that contains the data, models, and audio folders.", pcFolder, false, value => pcFolder = value);
        if (!Quest)
            AddPath("Copy from an existing installation", "Choose the existing PCVR install root or app folder to copy prepared data, saves and settings.",
                legacyInstall, false, value => legacyInstall = value);
        AddPath("Original Xbox copy", "Choose your GTA III US disc image (.iso or .xiso.iso).", xboxImage, true, value =>
        {
            xboxImage = value;
            allowUnverifiedXboxIso = false;
        },
            [new FilePickerFileType("Xbox disc image") { Patterns = ["*.iso", "*.ISO"] }]);
        if (installUpstate)
            AddPath("Upstate Liberty archive", "Choose the official v1.1.2 UL.7z or leave this blank to download it.",
                upstateArchive, true, value => upstateArchive = value,
                [new FilePickerFileType("Upstate Liberty archive") { Patterns = ["*.7z"] }]);
        if (target == GameTarget.WindowsPcvr && installTriPack)
        {
            AddPath("Tri-Pack III archive", "Choose the Tri-Pack III v1.0 RAR. Leave the file and URL blank to try the source host.",
                triPackArchive, true, value => triPackArchive = value,
                [new FilePickerFileType("Tri-Pack III archive") { Patterns = ["*.rar"] }]);
            if (triPackArchive is null)
            {
                var url = new TextBox { Text = triPackUrl, PlaceholderText = "https://" };
                AutomationProperties.SetName(url, "Direct Tri-Pack III archive URL");
                url.TextChanged += (_, _) => { triPackUrl = url.Text?.Trim(); ResetChecks(); };
                Page.Children.Add(Card(Column(Copy("Direct archive URL (optional)", "label"), url)));
            }
            Page.Children.Add(Link("Open download page", PcvrTriPack.Page));
        }
        if (Quest)
        {
            var updateOnlyBox = new CheckBox
            {
                IsChecked = updateExistingQuestInstall,
                Content = Copy("Update existing headset installation only (keep installed game files)", "label")
            };
            updateOnlyBox.IsCheckedChanged += (_, _) => { updateExistingQuestInstall = updateOnlyBox.IsChecked == true; ResetChecks(); };
            Page.Children.Add(Card(Column(updateOnlyBox, Copy("Allow updating the APK and port assets when your headset already has verified game files.", "caption"))));
        }
        var forceBox = new CheckBox
        {
            IsChecked = forceReinstallAssets,
            Content = Copy("Force reinstall selected game files and mods", "label")
        };
        forceBox.IsCheckedChanged += (_, _) => { forceReinstallAssets = forceBox.IsChecked == true; ResetChecks(); };
        Page.Children.Add(Card(Column(forceBox, Copy("Unchecked by default: verified game files and mods are kept and only missing, corrupt or outdated files are replaced.", "caption"))));
    }

    private void RenderChecklist()
    {
        var prebuilt = PcvrWorkflow.SetupBundle(settings.Repository, target) is not null;
        Page.Children.Add(Copy(Quest ? "Setup builds the game on this computer before installing it on your headset." :
            prebuilt ? "Setup installs the included PCVR build. Close the game first if you’re reinstalling." :
            "Setup builds the game on this computer. Close the game first if you’re reinstalling."));
        if (work is not null)
        {
            Page.Children.Add(new ProgressBar { IsIndeterminate = true });
            Page.Children.Add(Copy(work.IsCancellationRequested ? "Stopping the checks…" : "Checking the source kit and tools…", "status"));
            return;
        }
        if (readiness is null) return;
        if (readiness.NeedsAndroidConsent)
        {
            var consent = new CheckBox { Content = Copy("I accept Google’s Android SDK license terms"), IsChecked = accepted };
            AutomationProperties.SetName(consent, "I accept Google’s Android SDK license terms");
            consent.IsCheckedChanged += (_, _) =>
            {
                accepted = consent.IsChecked == true;
                NextButton.IsEnabled = accepted && readiness.CanInstall;
            };
            Page.Children.Add(Card(Column(Copy("Required to install on a Quest headset.", "caption"),
                Link("Read Android SDK license terms", AndroidTerms), consent)));
        }
        foreach (var check in readiness.Checks)
        {
            var status = check.Status switch
            {
                SetupCheckStatus.Ready => "Ready",
                SetupCheckStatus.Automatic => "During setup",
                _ => "Action needed"
            };
            Page.Children.Add(Card(Column(Copy($"{check.Title}  ·  {status}", check.Status == SetupCheckStatus.NeedsAttention ? "status" : "label"),
                Copy(check.Message, "caption"))));
        }
        if (readiness.CanInstall)
            Page.Children.Add(ButtonFor("Check again", async () => await Check(), HorizontalAlignment.Left));
    }

    private void RenderInstall()
    {
        installStepRows.Clear();
        if (installSteps.Count == 0)
            installSteps = SetupInstaller.PlanSteps(Selection, PcvrWorkflow.SetupBundle(settings.Repository, target) is not null);
        if (result is not null)
        {
            Page.Children.Add(Copy(result.Message));
            if (result.Status == InstallStatus.Installed)
            {
                activeInstallStepIndex = installSteps.Count;
                Page.Children.Add(BuildStepChecklist(failedStepIndex: null));
            }
            else
            {
                var stoppedIndex = ResolveInstallStepIndex(result.Stage, Math.Max(0, activeInstallStepIndex));
                Page.Children.Add(BuildStepChecklist(failedStepIndex: stoppedIndex));
                var stoppedTitle = stoppedIndex >= 0 && stoppedIndex < installSteps.Count
                    ? installSteps[stoppedIndex].Title
                    : StageTitle(result.Stage);
                Page.Children.Add(Copy($"Stopped at: {stoppedTitle}.", "status"));
            }
            if (result.Status == InstallStatus.Failed && Selection.InstallTriPack)
                Page.Children.Add(Link("Open download page", PcvrTriPack.Page));
            if (result.InstallFolder is { } folder)
            {
                Page.Children.Add(Link("Open install folder", folder));
                if (!Quest && result.Status == InstallStatus.Installed)
                {
                    var status = Copy("", "caption");
                    Page.Children.Add(ButtonFor("Create desktop shortcut", async () =>
                    {
                        try
                        {
                            await PcvrShortcuts.CreatePortable(folder, target, CancellationToken.None);
                            status.Text = "Desktop shortcut created.";
                        }
                        catch (Exception exception) { status.Text = "Couldn’t create the shortcut. " + exception.Message; }
                    }, HorizontalAlignment.Left));
                    Page.Children.Add(status);
                }
            }
            if (logPath is not null && File.Exists(logPath)) Page.Children.Add(Link("Open setup log", logPath));
            return;
        }
        Page.Children.Add(Copy($"Installing for {TargetName()}. Completed steps dim automatically as setup progresses."));
        Page.Children.Add(BuildStepChecklist(failedStepIndex: null));
        progressLabel = Copy("", "label");
        progressDetail = Copy("", "caption");
        progressBar = new ProgressBar();
        AutomationProperties.SetName(progressBar, "Installation stage progress");
        progressCount = Copy("", "caption");
        Page.Children.Add(Card(Column(progressLabel, progressDetail, progressBar, progressCount)));
        Page.Children.Add(Copy("You can cancel and return to setup. Keep your computer awake while the installation runs.", "caption"));
        UpdateProgress(progress ?? new InstallProgress(InstallStage.CheckingSetup));
    }

    private Border BuildStepChecklist(int? failedStepIndex)
    {
        var panel = new StackPanel { Spacing = 9 };
        foreach (var item in installSteps)
        {
            var icon = new TextBlock();
            var dot = new Border { Child = icon };
            var label = new TextBlock { Text = item.Title, VerticalAlignment = VerticalAlignment.Center };
            var row = new Grid
            {
                ColumnDefinitions = new ColumnDefinitions("Auto,*"),
                ColumnSpacing = 12
            };
            Grid.SetColumn(dot, 0);
            Grid.SetColumn(label, 1);
            row.Children.Add(dot);
            row.Children.Add(label);
            panel.Children.Add(row);
            installStepRows.Add((item, dot, icon, label));
        }
        ApplyStepRowVisuals(failedStepIndex);
        return Card(panel);
    }

    private void ApplyStepRowVisuals(int? failedStepIndex)
    {
        for (var i = 0; i < installStepRows.Count; i++)
        {
            var (item, dot, icon, label) = installStepRows[i];
            string state;
            if (failedStepIndex is int failed)
            {
                state = i < failed ? "done" : i == failed ? "failed" : "pending";
            }
            else if (activeInstallStepIndex >= installSteps.Count)
            {
                state = "done";
            }
            else
            {
                state = i < activeInstallStepIndex ? "done" : i == activeInstallStepIndex ? "active" : "pending";
            }
            icon.Text = state switch
            {
                "done" => "✓",
                "active" => "●",
                "failed" => "✕",
                _ => ""
            };
            dot.Classes.Clear();
            dot.Classes.Add("step-dot");
            dot.Classes.Add(state);
            label.Classes.Clear();
            label.Classes.Add("step-" + state);
            AutomationProperties.SetName(label, state switch
            {
                "done" => $"{item.Title}, completed",
                "active" => $"{item.Title}, in progress",
                "failed" => $"{item.Title}, failed",
                _ => $"{item.Title}, pending"
            });
        }
    }

    private int ResolveInstallStepIndex(InstallStage stage, int minIndex)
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

    private void RenderTools()
    {
        Page.Children.Add(Copy("Manage saves, PCVR curated mods, diagnostics, and vehicle placement packs directly from Setup."));

        // 1. Save Transfer (Quest <-> PC)
        var dirRow = new StackPanel { Orientation = Orientation.Horizontal, Spacing = 12 };
        var qToPc = new RadioButton { GroupName = "SaveDir", Content = "Quest → PC", IsChecked = saveDirection == SaveTransferDirection.QuestToPc };
        var pcToQ = new RadioButton { GroupName = "SaveDir", Content = "PC → Quest", IsChecked = saveDirection == SaveTransferDirection.PcToQuest };
        qToPc.IsCheckedChanged += (_, _) => { if (qToPc.IsChecked == true) saveDirection = SaveTransferDirection.QuestToPc; };
        pcToQ.IsCheckedChanged += (_, _) => { if (pcToQ.IsChecked == true) saveDirection = SaveTransferDirection.PcToQuest; };
        dirRow.Children.Add(qToPc);
        dirRow.Children.Add(pcToQ);

        var slotPanel = new WrapPanel { Orientation = Orientation.Horizontal };
        for (var s = 1; s <= 9; s++)
        {
            var slot = s;
            var cb = new CheckBox
            {
                Content = SaveTransfer.SlotLabel(slot),
                IsChecked = selectedSaveSlots.Contains(slot),
                Margin = new Thickness(0, 0, 12, 4)
            };
            cb.IsCheckedChanged += (_, _) =>
            {
                if (cb.IsChecked == true) selectedSaveSlots.Add(slot);
                else selectedSaveSlots.Remove(slot);
            };
            slotPanel.Children.Add(cb);
        }

        var saveSection = Column(
            Copy("Save Transfer (Quest ↔ PC)", "label"),
            Copy("Close the game on both headset and PC before transferring. Existing destinations are backed up automatically.", "caption"),
            dirRow,
            slotPanel);
        AddTool(saveSection, "PC save folder", savePcFolder, v => savePcFolder = v, false);
        saveSection.Children.Add(ButtonFor("Transfer selected saves", async () =>
        {
            if (selectedSaveSlots.Count == 0)
            {
                saveStatus = "Select at least one save slot first.";
                Render(focusHeading: false);
                return;
            }
            saveStatus = "Transferring saves…";
            Render(focusHeading: false);
            try
            {
                var slots = selectedSaveSlots.OrderBy(x => x).ToArray();
                var opts = new ActionOptions
                {
                    SaveDirection = saveDirection,
                    SaveSlots = slots,
                    PcSaveDirectory = savePcFolder
                };
                var lines = new List<string>();
                await Task.Run(async () =>
                {
                    using var log = new PrivateLog();
                    log.Line += l => lines.Add(l);
                    var runner = new CommandRunner(log);
                    await new Workflows(settings, runner, log).Perform(ManagerAction.TransferSave, opts, CancellationToken.None);
                });
                saveStatus = lines.LastOrDefault() ?? $"Transferred {slots.Length} save slot(s).";
            }
            catch (Exception ex) { saveStatus = "Save transfer failed: " + ex.Message; }
            Render(focusHeading: false);
        }, HorizontalAlignment.Left));
        if (!string.IsNullOrWhiteSpace(saveStatus))
            saveSection.Children.Add(Copy(saveStatus, "caption"));
        Page.Children.Add(Card(saveSection));

        // 2. PCVR Curated Mods (Upstate Liberty & Tri-Pack III)
        var modSection = Column(Copy("PCVR Curated Mods", "label"));
        try
        {
            var desktopTarget = SetupInstaller.DesktopTarget;
            using var log = new PrivateLog();
            var pcvrPaths = new PcvrWorkflow(settings, new CommandRunner(log), log, desktopTarget).Layout();
            var upstate = CuratedMods.Upstate;
            var upStatus = PcvrMods.Status(pcvrPaths, upstate);
            modSection.Children.Add(Copy(
                $"Upstate Liberty: {(upStatus.Installed ? (upStatus.Enabled ? "Installed & Enabled" : "Installed (Disabled)") : "Not installed")}",
                "caption"));
            if (upStatus.Installed && upStatus.Supported)
            {
                var nextOp = upStatus.Enabled ? ModOperation.Disable : ModOperation.Enable;
                modSection.Children.Add(ButtonFor(upStatus.Enabled ? "Disable Upstate Liberty" : "Enable Upstate Liberty", () =>
                {
                    try
                    {
                        var updated = PcvrMods.Change(pcvrPaths, upstate, nextOp, CancellationToken.None);
                        modStatusMessage = $"Upstate Liberty is now {(updated.Enabled ? "enabled" : "disabled")}.";
                    }
                    catch (Exception ex) { modStatusMessage = "Could not toggle Upstate Liberty: " + ex.Message; }
                    Render(focusHeading: false);
                    return Task.CompletedTask;
                }, HorizontalAlignment.Left));
            }
            if (OperatingSystem.IsWindows())
            {
                var triInstalled = PcvrTriPack.IsInstalled(pcvrPaths.Data);
                modSection.Children.Add(Copy(
                    $"Tri-Pack III: {(triInstalled ? "Installed" : "Not installed")}",
                    "caption"));
            }
        }
        catch (Exception ex)
        {
            modSection.Children.Add(Copy("PCVR mod status unavailable: " + ex.Message, "caption"));
        }
        if (!string.IsNullOrWhiteSpace(modStatusMessage))
            modSection.Children.Add(Copy(modStatusMessage, "caption"));
        Page.Children.Add(Card(modSection));

        // 3. Diagnostics & Vehicle Placement Validator
        var utilSection = Column(Copy("Diagnostics & Utilities", "label"));
        var diagCaption = Copy("", "caption");
        diagCaption.IsVisible = false;
        utilSection.Children.Add(ButtonFor("Export redacted diagnostics bundle", () =>
        {
            try
            {
                var path = DiagnosticsBundle.DefaultOutputPath();
                var exported = DiagnosticsBundle.Export(settings, path, logsDirectory);
                diagCaption.Text = $"Saved redacted diagnostics bundle ({exported.EntryCount} files) to {exported.OutputPath}";
            }
            catch (Exception ex) { diagCaption.Text = "Couldn’t export diagnostics: " + ex.Message; }
            diagCaption.IsVisible = true;
            return Task.CompletedTask;
        }, HorizontalAlignment.Left));
        utilSection.Children.Add(diagCaption);

        utilSection.Children.Add(ButtonFor("Validate vehicle placement INI…", async () =>
        {
            try
            {
                var picked = (await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
                {
                    Title = "Select vehicle_placements.*.ini",
                    FileTypeFilter = [new FilePickerFileType("INI files") { Patterns = ["*.ini"] }]
                })).FirstOrDefault();
                using (picked)
                {
                    if (picked is null) return;
                    var local = picked.TryGetLocalPath() ?? throw new IOException("Choose a local INI file.");
                    var parsed = VehiclePlacementBridge.Parse(File.ReadAllText(local));
                    placementStatus = $"Valid vehicle placement pack: {parsed.Count} vehicle section(s) in {Path.GetFileName(local)}.";
                }
            }
            catch (Exception ex) { placementStatus = "Validation failed: " + ex.Message; }
            Render(focusHeading: false);
        }, HorizontalAlignment.Left));
        if (!string.IsNullOrWhiteSpace(placementStatus))
            utilSection.Children.Add(Copy(placementStatus, "caption"));
        Page.Children.Add(Card(utilSection));
    }

    private void RenderHelp()
    {
        Page.Children.Add(Copy("Use the matching source kit and keep it together. Setup uses the tools already installed when it can."));
        if (OperatingSystem.IsLinux())
        {
            var menuStatus = Copy("", "caption");
            Page.Children.Add(ButtonFor("Add Setup to app menu", () =>
            {
                try
                {
                    SetupDesktopEntry.Register();
                    menuStatus.Text = "Liberty City VR Setup was added to your app menu.";
                }
                catch (Exception exception) { menuStatus.Text = "Couldn’t add the shortcut. " + exception.Message; }
                menuStatus.IsVisible = true;
                return Task.CompletedTask;
            }, HorizontalAlignment.Left));
            menuStatus.IsVisible = false;
            Page.Children.Add(menuStatus);
        }
        Page.Children.Add(Link(Quest ? "Open the Quest setup guide" : "Open the PCVR prerequisites guide",
            Documentation + (Quest ? "BUILDING.md#quest-build-and-deployment" : "overlay/desktop/README.md#dependencies")));
        var diagnosticsStatus = Copy("", "caption");
        diagnosticsStatus.IsVisible = false;
        Page.Children.Add(ButtonFor("Export diagnostics bundle", () =>
        {
            try
            {
                var path = DiagnosticsBundle.DefaultOutputPath();
                var exported = DiagnosticsBundle.Export(settings, path, logsDirectory);
                diagnosticsStatus.Text = $"Saved redacted diagnostics bundle ({exported.EntryCount} files) to {exported.OutputPath}";
            }
            catch (Exception exception) { diagnosticsStatus.Text = "Couldn’t export diagnostics. " + exception.Message; }
            diagnosticsStatus.IsVisible = true;
            return Task.CompletedTask;
        }, HorizontalAlignment.Left));
        Page.Children.Add(diagnosticsStatus);
        var managerLauncher = Path.Combine(settings.Repository, OperatingSystem.IsWindows() ? "MANAGE.bat" : "MANAGE.sh");
        if (File.Exists(managerLauncher))
        {
            var managerStatus = Copy("", "caption");
            managerStatus.IsVisible = false;
            Page.Children.Add(ButtonFor("Open Liberty Manager (Save Transfer, Radio, Mods)", () =>
            {
                try
                {
                    Process.Start(new ProcessStartInfo(managerLauncher) { WorkingDirectory = settings.Repository, UseShellExecute = true })?.Dispose();
                    managerStatus.Text = "Opened Liberty Manager in a new terminal window.";
                }
                catch (Exception exception) { managerStatus.Text = "Couldn’t launch Liberty Manager. " + exception.Message; }
                managerStatus.IsVisible = true;
                return Task.CompletedTask;
            }, HorizontalAlignment.Left));
            Page.Children.Add(managerStatus);
        }
        AddPath("Liberty City VR source kit", "The folder you extracted. It contains the overlay and patches folders.", settings.Repository, false,
            value => settings.Repository = value ?? "", clearable: false);
        var downloads = new CheckBox { IsChecked = settings.AllowToolDownloads, Content = Copy("Allow verified downloads for Setup") };
        downloads.IsCheckedChanged += (_, _) => { settings.AllowToolDownloads = downloads.IsChecked == true; ResetChecks(); };
        Page.Children.Add(downloads);
        var toolPaths = Column();
        if (Quest)
        {
            AddTool(toolPaths, "Android SDK", settings.AndroidSdk, value => settings.AndroidSdk = value, false);
            AddTool(toolPaths, "Java 21 (JDK) folder", settings.JavaHome, value => settings.JavaHome = value, false);
            AddTool(toolPaths, "ADB executable", settings.Adb, value => settings.Adb = value);
            AddTool(toolPaths, "Texture preparation executable", settings.AstcEncoder, value => settings.AstcEncoder = value);
            var signing = new CheckBox { IsChecked = releaseSigning, Content = Copy("Reuse my existing release signing setup") };
            signing.IsCheckedChanged += (_, _) => { releaseSigning = signing.IsChecked == true; ResetChecks(); };
            toolPaths.Children.Add(Card(Column(signing, Copy("Use this if your current Quest installation was built with a private release key.", "caption"))));
        }
        else if (OperatingSystem.IsWindows())
        {
            AddTool(toolPaths, "Vulkan SDK folder", settings.VulkanSdk, value => settings.VulkanSdk = value, false);
            AddTool(toolPaths, "Desktop libraries folder", settings.PcvrDependencyPrefix, value => settings.PcvrDependencyPrefix = value, false);
        }
        else
        {
            AddTool(toolPaths, "Vulkan SDK folder", settings.VulkanSdk, value => settings.VulkanSdk = value, false);
            AddTool(toolPaths, "Desktop libraries folder", settings.LinuxPcvrDependencyPrefix, value => settings.LinuxPcvrDependencyPrefix = value, false);
        }
        AddTool(toolPaths, "CMake executable", settings.CMake, value => settings.CMake = value);
        AddTool(toolPaths, "FFmpeg executable", settings.Ffmpeg == "ffmpeg" ? "" : settings.Ffmpeg, value => settings.Ffmpeg = string.IsNullOrEmpty(value) ? "ffmpeg" : value);
        AddTool(toolPaths, "ffprobe executable", settings.Ffprobe == "ffprobe" ? "" : settings.Ffprobe, value => settings.Ffprobe = string.IsNullOrEmpty(value) ? "ffprobe" : value);
        AddTool(toolPaths, "7-Zip executable", settings.SevenZip, value => settings.SevenZip = value);
        if (target == GameTarget.WindowsPcvr)
            AddTool(toolPaths, "Python 3 executable", settings.Python, value => settings.Python = value);
        var locations = new Expander { Header = "Tool locations", Content = toolPaths, IsExpanded = toolLocationsOpen };
        locations.PropertyChanged += (_, args) =>
        {
            if (args.Property == Expander.IsExpandedProperty) toolLocationsOpen = locations.IsExpanded;
        };
        Page.Children.Add(locations);
    }

    private void AddTool(StackPanel panel, string name, string current, Action<string> action, bool file = true) =>
        AddPath(name, "When blank, Setup uses normal tool discovery.", current, file, value => action(value ?? ""), parent: panel);

    private void AddPath(string name, string description, string? path, bool file, Action<string?> set,
        IReadOnlyList<FilePickerFileType>? filter = null, bool clearable = true, StackPanel? parent = null)
    {
        var hasPath = !string.IsNullOrWhiteSpace(path);
        var choose = ButtonFor(hasPath ? "Change" : file ? "Choose file" : "Choose folder", async () =>
        {
            try
            {
                var startingFolder = hasPath && Path.IsPathFullyQualified(path!)
                    ? file ? Path.GetDirectoryName(path) : path
                    : null;
                using var start = startingFolder is not null && Directory.Exists(startingFolder)
                    ? await StorageProvider.TryGetFolderFromPathAsync(startingFolder) : null;
                IStorageItem? item;
                if (file)
                    item = (await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
                        { Title = name, SuggestedStartLocation = start, FileTypeFilter = filter })).FirstOrDefault();
                else
                    item = (await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
                        { Title = name, SuggestedStartLocation = start })).FirstOrDefault();
                using (item)
                {
                    if (item is null) return;
                    var local = item.TryGetLocalPath() ?? throw new IOException("Choose a file or folder on this computer.");
                    set(local);
                }
                error = null;
                ResetChecks();
            }
            catch (Exception exception) { error = exception.Message; }
            Render(focusHeading: !helpOpen);
        });
        AutomationProperties.SetName(choose, $"Choose {name}");
        var actions = new WrapPanel { ItemSpacing = 8, LineSpacing = 4, Children = { choose } };
        if (clearable && hasPath)
        {
            var remove = ButtonFor("Clear", () => { set(null); ResetChecks(); Render(focusHeading: !helpOpen); return Task.CompletedTask; });
            AutomationProperties.SetName(remove, $"Clear {name}");
            actions.Children.Add(remove);
        }
        (parent ?? Page).Children.Add(Card(Column(Copy(name, "label"), Copy(description, "caption"),
            Copy(hasPath ? path! : "Nothing selected", "caption"), actions)));
    }

    private async Task Next()
    {
        if (work is not null) return;
        error = null;
        switch (step)
        {
            case 0:
                step = 1;
                Render();
                break;
            case 1:
                await CheckSources();
                break;
            case 2 when readiness?.CanInstall == true && (!readiness.NeedsAndroidConsent || accepted):
                await Install();
                break;
            case 2:
                await Check();
                break;
            case 3 when result?.Status == InstallStatus.Installed:
                Close();
                break;
            case 3:
                step = 2;
                await Check();
                break;
        }
    }

    private void Back()
    {
        if (work is not null) { Stop(); return; }
        error = null;
        step = Math.Max(0, step - 1);
        Render();
    }

    private void ResetChecks()
    {
        readiness = null;
        accepted = false;
    }

    private async Task CheckSources()
    {
        allowUnverifiedXboxIso = false;
        var selection = Selection;
        string? mismatch = null;
        using var check = new CancellationTokenSource();
        work = check;
        Render();
        try
        {
            mismatch = await Task.Run(() => SetupInstaller.CheckGameFiles(selection, checkXboxIntegrity: true, token: check.Token), check.Token);
        }
        catch (OperationCanceledException) when (check.IsCancellationRequested) { }
        catch (Exception exception) { error = exception.Message; }
        finally { work = null; }
        if (closeAfterWork) { Close(); return; }
        if (check.IsCancellationRequested || error is not null) { Render(); return; }
        if (mismatch is not null)
        {
            allowUnverifiedXboxIso = await ConfirmUnverifiedXboxImport(mismatch);
            if (!allowUnverifiedXboxIso) { Render(); return; }
        }
        step = 2;
        ResetChecks();
        await Check();
    }

    private async Task<bool> ConfirmUnverifiedXboxImport(string mismatch)
    {
        var dialog = new Window
        {
            Title = "Xbox disc integrity check",
            Width = 520,
            SizeToContent = SizeToContent.Height,
            CanResize = false,
            WindowStartupLocation = WindowStartupLocation.CenterOwner
        };
        var cancel = new Button { Content = "Cancel", IsCancel = true };
        var proceed = new Button { Content = "Continue with unverified ISO" };
        cancel.Click += (_, _) => dialog.Close(false);
        proceed.Click += (_, _) => dialog.Close(true);
        var actions = new StackPanel
        {
            Orientation = Orientation.Horizontal,
            HorizontalAlignment = HorizontalAlignment.Right,
            Spacing = 8,
            Children = { cancel, proceed }
        };
        var content = Column(
            Copy($"The file {mismatch} differs from the verified GTA III US 1.0 disc."),
            Copy(OriginalXboxModels.UnverifiedImportNotice),
            actions);
        content.Margin = new Thickness(24);
        content.Spacing = 14;
        dialog.Content = content;
        dialog.Opened += (_, _) => cancel.Focus();
        return await dialog.ShowDialog<bool>(this);
    }

    private async Task Check()
    {
        if (work is not null) return;
        error = null;
        var selection = Selection;
        using var check = new CancellationTokenSource();
        work = check;
        Render();
        try
        {
            using var log = new PrivateLog();
            readiness = await Task.Run(() => new SetupInstaller(settings, log).Check(selection, check.Token), check.Token);
        }
        catch (OperationCanceledException) when (check.IsCancellationRequested) { readiness = null; }
        catch (Exception exception) { error = exception.Message; readiness = null; }
        finally { work = null; }
        if (closeAfterWork) Close(); else Render();
    }

    private async Task Install()
    {
        var selection = Selection;
        installSteps = SetupInstaller.PlanSteps(selection, PcvrWorkflow.SetupBundle(settings.Repository, selection.Target) is not null);
        activeInstallStepIndex = 0;
        step = 3;
        result = null;
        progress = null;
        logPath = Path.Combine(logsDirectory, $"setup-{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.log");
        using var install = new CancellationTokenSource();
        work = install;
        Render();
        var reporter = new Progress<InstallProgress>(value => { if (work == install) UpdateProgress(value); });
        try
        {
            using (var log = new PrivateLog(logPath))
                result = await Task.Run(() => new SetupInstaller(settings, log).Install(selection, reporter, install.Token));
            if (selection.Target != GameTarget.Quest && result is { Status: InstallStatus.Installed, InstallFolder: { } folder })
            {
                try
                {
                    var destination = Paths.Child(folder, "user/logs/" + Path.GetFileName(logPath));
                    File.Copy(logPath, destination);
                    if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(destination, UnixFileMode.UserRead | UnixFileMode.UserWrite);
                    logPath = destination;
                }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
        catch (Exception exception) { result = new(InstallStatus.Failed, InstallStage.CheckingSetup, false, exception.Message); }
        finally { work = null; }
        if (closeAfterWork) Close(); else Render();
    }

    private void Stop()
    {
        work?.Cancel();
        BackButton.IsEnabled = false;
        if (step == 3) progressLabel!.Text = "Stopping setup…";
        else Render(focusHeading: false);
    }

    private void UpdateProgress(InstallProgress update)
    {
        progress = update;
        if (work?.IsCancellationRequested == true || progressLabel is null || progressDetail is null || progressBar is null || progressCount is null) return;
        activeInstallStepIndex = ResolveInstallStepIndex(update.Stage, Math.Max(0, activeInstallStepIndex));
        ApplyStepRowVisuals(failedStepIndex: null);
        progressLabel.Text = activeInstallStepIndex >= 0 && activeInstallStepIndex < installSteps.Count
            ? installSteps[activeInstallStepIndex].Title
            : StageTitle(update.Stage);
        progressDetail.Text = update.Detail ?? "";
        progressDetail.IsVisible = !string.IsNullOrWhiteSpace(update.Detail);
        progressBar.IsIndeterminate = update.Total == 0;
        progressBar.Maximum = Math.Max(1, update.Total);
        progressBar.Value = update.Completed;
        var stepCounter = installSteps.Count > 0 && activeInstallStepIndex >= 0
            ? $"Step {Math.Min(activeInstallStepIndex + 1, installSteps.Count)} of {installSteps.Count}"
            : "";
        var detailCounter = update.Total > 0
            ? update.CountingFiles
                ? $"{update.Completed} of {update.Total} files verified for this copy"
                : $"{update.Completed} of {update.Total} game file sets installed"
            : "";
        progressCount.Text = !string.IsNullOrEmpty(stepCounter) && !string.IsNullOrEmpty(detailCounter)
            ? $"{stepCounter}  ·  {detailCounter}"
            : stepCounter + detailCounter;
        progressCount.IsVisible = !string.IsNullOrEmpty(progressCount.Text);
    }

    private Button Link(string name, string destination) => ButtonFor(name, () =>
    {
        try { Process.Start(new ProcessStartInfo(destination) { UseShellExecute = true }); }
        catch (Exception)
        {
            error = "Setup couldn’t open that location. You can open it manually: " + destination;
            Render();
        }
        return Task.CompletedTask;
    }, HorizontalAlignment.Left);

    private string TargetName() => target switch
    {
        GameTarget.Quest => "Quest standalone",
        GameTarget.WindowsPcvr => "Windows PCVR",
        _ => "Linux PCVR"
    };

    private static string ResultTitle(InstallStatus status) => status switch
    {
        InstallStatus.Installed => "Liberty City VR is ready",
        InstallStatus.HeadsetPending => "Built locally. Headset installation pending",
        InstallStatus.Cancelled => "Installation cancelled",
        _ => "Setup couldn’t finish"
    };

    private static string StageTitle(InstallStage stage) => stage switch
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

    private static TextBlock Copy(string content, string? style = null)
    {
        var text = new TextBlock { Text = content };
        if (style is not null) text.Classes.Add(style);
        return text;
    }

    private static Border Card(Control child) => new() { Classes = { "card" }, Child = child };
    private static StackPanel Column(params Control[] children)
    {
        var panel = new StackPanel { Spacing = 7 };
        foreach (var child in children) panel.Children.Add(child);
        return panel;
    }

    private static Button ButtonFor(string name, Func<Task> action, HorizontalAlignment alignment = HorizontalAlignment.Stretch)
    {
        var button = new Button { Content = name, HorizontalAlignment = alignment };
        button.Click += async (_, _) => await action();
        return button;
    }
}
