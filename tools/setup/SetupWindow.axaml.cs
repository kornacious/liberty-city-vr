using System.Diagnostics;
using Avalonia;
using Avalonia.Automation;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LibertyManager;
using LibertySetup.ViewModels;

namespace LibertySetup;

public sealed partial class SetupWindow : Window
{
    private const string Documentation = "https://github.com/kornacious/liberty-city-vr/blob/main/";
    private const string AndroidTerms = "https://developer.android.com/studio/terms";
    private readonly SetupViewModel vm;
    private CancellationTokenSource? work;
    private readonly List<(InstallStep Step, Border Dot, TextBlock Icon, TextBlock Label)> installStepRows = [];
    private TextBlock? progressLabel;
    private TextBlock? progressDetail;
    private ProgressBar? progressBar;
    private TextBlock? progressCount;

    public SetupWindow() : this(new SetupViewModel()) { }

    public SetupWindow(SetupViewModel viewModel)
    {
        vm = viewModel;
        InitializeComponent();
        DataContext = vm;

        NextButton.Click += async (_, _) => await Next();
        BackButton.Click += (_, _) => Back();
        HelpButton.Click += (_, _) =>
        {
            vm.ToggleHelp();
            Render();
        };
        Closing += (_, args) =>
        {
            if (work is null) return;
            vm.CloseAfterWork = true;
            args.Cancel = true;
            Stop();
        };
        Render();
        StartReleaseCheck();
    }

    private void StartReleaseCheck()
    {
        if (!vm.Settings.AllowToolDownloads) return;
        var current = ReleaseInstallers.DefaultReleaseTag(vm.Settings.Repository);
        _ = Task.Run(async () =>
        {
            var status = await ReleaseUpdateChecker.CheckAsync(current);
            if (status is { IsUpdateAvailable: true })
                Dispatcher.UIThread.Post(() =>
                {
                    vm.ReleaseUpdate = status;
                    if (!vm.HelpOpen && vm.Step < 3 && work is null) Render(focusHeading: false);
                });
        });
    }

    private void Render(bool focusHeading = true)
    {
        Page.Children.Clear();
        StepList.Children.Clear();
        foreach (var item in vm.BuildStepSidebarItems())
        {
            var label = Copy($"{item.Marker}  {item.Title}", item.StyleClass);
            AutomationProperties.SetName(label, item.AutomationName);
            StepList.Children.Add(label);
        }

        var title = Copy(vm.HeadingText, "heading");
        title.Focusable = true;
        title.IsTabStop = false;
        Page.Children.Add(title);
        if (!vm.HelpOpen && vm.Step < 3 && vm.ReleaseUpdate is { IsUpdateAvailable: true } update)
        {
            Page.Children.Add(Card(Column(
                Copy($"New GitHub release available: {update.LatestTag} (this Setup kit: {update.CurrentTag})", "label"),
                Link("Open release page", update.ReleaseUrl))));
        }
        if (vm.Error is not null) Page.Children.Add(Copy(vm.Error, "status"));
        if (vm.HelpOpen) RenderHelp();
        else
            switch (vm.Step)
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
        var upstate = new CheckBox { IsChecked = vm.InstallUpstate, Content = Copy("Install Upstate Liberty", "label") };
        AutomationProperties.SetName(upstate, "Install Upstate Liberty");
        AutomationProperties.SetHelpText(upstate, warning);
        upstate.IsCheckedChanged += (_, _) => vm.InstallUpstate = upstate.IsChecked == true;
        Page.Children.Add(Card(Column(upstate, Copy(warning, "caption"))));
        if (vm.Target == GameTarget.WindowsPcvr)
        {
            var triPack = new CheckBox { IsChecked = vm.InstallTriPack, Content = Copy("Install Tri-Pack III", "label") };
            AutomationProperties.SetName(triPack, "Install Tri-Pack III");
            triPack.IsCheckedChanged += (_, _) => vm.InstallTriPack = triPack.IsChecked == true;
            Page.Children.Add(Card(Column(triPack, Copy("HD vehicles, weapons, HUD, fonts, particles and Claude for PC Classic.", "caption"))));
        }
        if (vm.IsQuest)
        {
            const string netNote = "Adds Android Internet permission to the built APK so the headset can check GitHub for newer releases. Leave unchecked for an offline APK.";
            var updateCheck = new CheckBox { IsChecked = vm.EnableStandaloneUpdateCheck, Content = Copy("Check for new GitHub releases in-game", "label") };
            AutomationProperties.SetName(updateCheck, "Check for new GitHub releases in-game");
            AutomationProperties.SetHelpText(updateCheck, netNote);
            updateCheck.IsCheckedChanged += (_, _) => vm.EnableStandaloneUpdateCheck = updateCheck.IsChecked == true;
            Page.Children.Add(Card(Column(updateCheck, Copy(netNote, "caption"))));
        }
        AddPath(vm.IsQuest ? "Build folder" : "Install folder",
            vm.IsQuest ? "Choose a writable folder for tools, build files and prepared game data."
                : "Choose an empty folder or an existing portable PCVR installation.",
            vm.IsQuest ? vm.Settings.Workplace : vm.InstallRoot, false, value =>
            {
                if (value is null) return;
                if (vm.IsQuest) vm.Settings.Workplace = value;
                else vm.InstallRoot = value;
            }, clearable: false);
    }

    private void AddTarget(GameTarget value, string name, string description)
    {
        var radio = new RadioButton
        {
            GroupName = "Target",
            IsChecked = vm.Target == value,
            Content = Column(Copy(name, "label"), Copy(description, "caption"))
        };
        AutomationProperties.SetName(radio, name);
        AutomationProperties.SetHelpText(radio, description);
        radio.IsCheckedChanged += (_, _) =>
        {
            if (radio.IsChecked != true || vm.Target == value) return;
            vm.Target = value;
            Dispatcher.UIThread.Post(() => Render(focusHeading: false));
        };
        Page.Children.Add(Card(radio));
    }

    private void RenderSources()
    {
        Page.Children.Add(Copy(vm.IsQuest
            ? "Choose either copy or both. Setup prepares a separate copy and keeps your original files on this computer."
            : "Choose the game files to import. You can leave both blank when updating an existing portable installation."));
        if (work is not null)
        {
            Page.Children.Add(new ProgressBar { IsIndeterminate = true });
            Page.Children.Add(Copy(work.IsCancellationRequested ? "Stopping the checks…" : "Checking your game files…", "status"));
            return;
        }
        AddPath("PC copy", "Choose the folder that contains the data, models, and audio folders.", vm.PcFolder, false, value => vm.PcFolder = value);
        if (!vm.IsQuest)
            AddPath("Copy from an existing installation", "Choose the existing PCVR install root or app folder to copy prepared data, saves and settings.",
                vm.LegacyInstall, false, value => vm.LegacyInstall = value);
        AddPath("Original Xbox copy", "Choose your GTA III US disc image (.iso or .xiso.iso).", vm.XboxImage, true, value => vm.XboxImage = value,
            [new FilePickerFileType("Xbox disc image") { Patterns = ["*.iso", "*.ISO"] }]);
        if (vm.InstallUpstate)
            AddPath("Upstate Liberty archive", "Choose the official v1.1.2 UL.7z or leave this blank to download it.",
                vm.UpstateArchive, true, value => vm.UpstateArchive = value,
                [new FilePickerFileType("Upstate Liberty archive") { Patterns = ["*.7z"] }]);
        if (vm.Target == GameTarget.WindowsPcvr && vm.InstallTriPack)
        {
            AddPath("Tri-Pack III archive", "Choose the Tri-Pack III v1.0 RAR. Leave the file and URL blank to try the source host.",
                vm.TriPackArchive, true, value => vm.TriPackArchive = value,
                [new FilePickerFileType("Tri-Pack III archive") { Patterns = ["*.rar"] }]);
            if (vm.TriPackArchive is null)
            {
                var url = new TextBox { Text = vm.TriPackUrl, PlaceholderText = "https://" };
                AutomationProperties.SetName(url, "Direct Tri-Pack III archive URL");
                url.TextChanged += (_, _) => vm.TriPackUrl = url.Text?.Trim();
                Page.Children.Add(Card(Column(Copy("Direct archive URL (optional)", "label"), url)));
            }
            Page.Children.Add(Link("Open download page", PcvrTriPack.Page));
        }
        if (vm.IsQuest)
        {
            var updateOnlyBox = new CheckBox
            {
                IsChecked = vm.UpdateExistingQuestInstall,
                Content = Copy("Update existing headset installation only (keep installed game files)", "label")
            };
            updateOnlyBox.IsCheckedChanged += (_, _) => vm.UpdateExistingQuestInstall = updateOnlyBox.IsChecked == true;
            Page.Children.Add(Card(Column(updateOnlyBox, Copy("Allow updating the APK and port assets when your headset already has verified game files.", "caption"))));
        }
        var forceBox = new CheckBox
        {
            IsChecked = vm.ForceReinstallAssets,
            Content = Copy("Force reinstall selected game files and mods", "label")
        };
        forceBox.IsCheckedChanged += (_, _) => vm.ForceReinstallAssets = forceBox.IsChecked == true;
        Page.Children.Add(Card(Column(forceBox, Copy("Unchecked by default: verified game files and mods are kept and only missing, corrupt or outdated files are replaced.", "caption"))));
    }

    private void RenderChecklist()
    {
        var prebuilt = PcvrWorkflow.SetupBundle(vm.Settings.Repository, vm.Target) is not null;
        Page.Children.Add(Copy(vm.IsQuest ? "Setup builds the game on this computer before installing it on your headset." :
            prebuilt ? "Setup installs the included PCVR build. Close the game first if you’re reinstalling." :
            "Setup builds the game on this computer. Close the game first if you’re reinstalling."));
        if (work is not null)
        {
            Page.Children.Add(new ProgressBar { IsIndeterminate = true });
            Page.Children.Add(Copy(work.IsCancellationRequested ? "Stopping the checks…" : "Checking the source kit and tools…", "status"));
            return;
        }
        if (vm.Readiness is null) return;
        if (vm.Readiness.NeedsAndroidConsent)
        {
            var consent = new CheckBox { Content = Copy("I accept Google’s Android SDK license terms"), IsChecked = vm.AcceptedAndroidConsent };
            AutomationProperties.SetName(consent, "I accept Google’s Android SDK license terms");
            consent.IsCheckedChanged += (_, _) => vm.AcceptedAndroidConsent = consent.IsChecked == true;
            Page.Children.Add(Card(Column(Copy("Required to install on a Quest headset.", "caption"),
                Link("Read Android SDK license terms", AndroidTerms), consent)));
        }
        foreach (var check in vm.Readiness.Checks)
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
        if (vm.Readiness.CanInstall)
            Page.Children.Add(ButtonFor("Check again", async () => await Check(), HorizontalAlignment.Left));
    }

    private void RenderInstall()
    {
        installStepRows.Clear();
        if (vm.InstallSteps.Count == 0)
            vm.InstallSteps = SetupInstaller.PlanSteps(vm.Selection, PcvrWorkflow.SetupBundle(vm.Settings.Repository, vm.Target) is not null);
        if (vm.Result is { } installResult)
        {
            Page.Children.Add(Copy(installResult.Message));
            if (installResult.Status == InstallStatus.Installed)
            {
                vm.ActiveInstallStepIndex = vm.InstallSteps.Count;
                Page.Children.Add(BuildStepChecklist(failedStepIndex: null));
            }
            else
            {
                var stoppedIndex = vm.ResolveInstallStepIndex(installResult.Stage, Math.Max(0, vm.ActiveInstallStepIndex));
                Page.Children.Add(BuildStepChecklist(failedStepIndex: stoppedIndex));
                var stoppedTitle = stoppedIndex >= 0 && stoppedIndex < vm.InstallSteps.Count
                    ? vm.InstallSteps[stoppedIndex].Title
                    : SetupViewModel.StageTitle(installResult.Stage);
                Page.Children.Add(Copy($"Stopped at: {stoppedTitle}.", "status"));
            }
            if (installResult.Status == InstallStatus.Failed && vm.Selection.InstallTriPack)
                Page.Children.Add(Link("Open download page", PcvrTriPack.Page));
            if (installResult.InstallFolder is { } folder)
            {
                Page.Children.Add(Link("Open install folder", folder));
                if (!vm.IsQuest && installResult.Status == InstallStatus.Installed)
                {
                    var status = Copy("", "caption");
                    Page.Children.Add(ButtonFor("Create desktop shortcut", async () =>
                    {
                        try
                        {
                            await PcvrShortcuts.CreatePortable(folder, vm.Target, CancellationToken.None);
                            status.Text = $"Desktop shortcut '{PcvrShortcuts.PcvrDisplayName}' created.";
                        }
                        catch (Exception exception) { status.Text = "Couldn’t create the shortcut. " + exception.Message; }
                    }, HorizontalAlignment.Left));
                    Page.Children.Add(status);
                }
            }
            if (vm.IsQuest && installResult.Status == InstallStatus.Installed && installResult.LauncherDirectory is { } headsetLauncherDir && Directory.Exists(headsetLauncherDir))
            {
                Page.Children.Add(Link("Open Headset Launcher folder", headsetLauncherDir));
                var hsShortcutStatus = Copy("", "caption");
                Page.Children.Add(ButtonFor("Create desktop shortcut to Headset Launcher", async () =>
                {
                    try
                    {
                        await PcvrShortcuts.CreateHeadsetLauncherShortcut(headsetLauncherDir, CancellationToken.None);
                        hsShortcutStatus.Text = $"Desktop shortcut '{PcvrShortcuts.StandaloneDisplayName}' created.";
                    }
                    catch (Exception exception) { hsShortcutStatus.Text = "Couldn’t create the shortcut. " + exception.Message; }
                }, HorizontalAlignment.Left));
                Page.Children.Add(hsShortcutStatus);
            }
            if (installResult.Status == InstallStatus.Installed)
                AddLauncherButton(Page, installResult.LauncherDirectory);
            if (vm.LogPath is not null && File.Exists(vm.LogPath)) Page.Children.Add(Link("Open setup log", vm.LogPath));
            return;
        }
        Page.Children.Add(Copy($"Installing for {vm.TargetDisplayName}. Completed steps dim automatically as setup progresses."));
        Page.Children.Add(BuildStepChecklist(failedStepIndex: null));
        progressLabel = Copy("", "label");
        progressDetail = Copy("", "caption");
        progressBar = new ProgressBar();
        AutomationProperties.SetName(progressBar, "Installation stage progress");
        progressCount = Copy("", "caption");
        Page.Children.Add(Card(Column(progressLabel, progressDetail, progressBar, progressCount)));
        Page.Children.Add(Copy("You can cancel and return to setup. Keep your computer awake while the installation runs.", "caption"));
        UpdateProgress(vm.Progress ?? new InstallProgress(InstallStage.CheckingSetup));
    }

    private Border BuildStepChecklist(int? failedStepIndex)
    {
        var panel = new StackPanel { Spacing = 9 };
        foreach (var item in vm.InstallSteps)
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
        var states = vm.ComputeStepRowStates(failedStepIndex);
        for (var i = 0; i < installStepRows.Count && i < states.Count; i++)
        {
            var (_, dot, icon, label) = installStepRows[i];
            var rowState = states[i];
            icon.Text = rowState.Icon;
            dot.Classes.Clear();
            dot.Classes.Add("step-dot");
            dot.Classes.Add(rowState.CssState);
            label.Classes.Clear();
            label.Classes.Add("step-" + rowState.CssState);
            AutomationProperties.SetName(label, rowState.AutomationName);
        }
    }

    private void AddLauncherButton(StackPanel container, string? preferredLauncherDir = null)
    {
        var launcherExe = vm.ResolveLauncherExecutable(preferredLauncherDir);
        if (launcherExe is null) return;
        var launcherLabel = vm.IsQuest && !string.IsNullOrWhiteSpace(preferredLauncherDir)
            ? "Open Headset Launcher"
            : "Open Liberty City VR Launcher";
        var launcherStatus = Copy("", "caption");
        launcherStatus.IsVisible = false;
        container.Children.Add(ButtonFor(launcherLabel, () =>
        {
            try
            {
                var workingDir = Path.GetDirectoryName(launcherExe) ?? vm.Settings.Repository;
                Process.Start(new ProcessStartInfo(launcherExe) { WorkingDirectory = workingDir, UseShellExecute = true })?.Dispose();
                launcherStatus.Text = $"Opened {launcherLabel.Replace("Open ", "")}.";
            }
            catch (Exception exception) { launcherStatus.Text = $"Couldn’t launch {launcherLabel.Replace("Open ", "")}. " + exception.Message; }
            launcherStatus.IsVisible = true;
            return Task.CompletedTask;
        }, HorizontalAlignment.Left));
        container.Children.Add(launcherStatus);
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
        Page.Children.Add(Link(vm.IsQuest ? "Open the Quest setup guide" : "Open the PCVR prerequisites guide",
            Documentation + (vm.IsQuest ? "docs/BUILDING.md#quest-build-and-deployment" : "overlay/desktop/README.md#dependencies")));
        var diagnosticsStatus = Copy("", "caption");
        diagnosticsStatus.IsVisible = false;
        Page.Children.Add(ButtonFor("Export diagnostics bundle", () =>
        {
            try
            {
                var path = DiagnosticsBundle.DefaultOutputPath();
                var exported = DiagnosticsBundle.Export(vm.Settings, path, vm.LogsDirectory);
                diagnosticsStatus.Text = $"Saved redacted diagnostics bundle ({exported.EntryCount} files) to {exported.OutputPath}";
            }
            catch (Exception exception) { diagnosticsStatus.Text = "Couldn’t export diagnostics. " + exception.Message; }
            diagnosticsStatus.IsVisible = true;
            return Task.CompletedTask;
        }, HorizontalAlignment.Left));
        Page.Children.Add(diagnosticsStatus);
        AddLauncherButton(Page);
        AddPath("Liberty City VR source kit", "The folder you extracted. It contains the overlay and patches folders.", vm.Settings.Repository, false,
            value => vm.Settings.Repository = value ?? "", clearable: false);
        var downloads = new CheckBox { IsChecked = vm.Settings.AllowToolDownloads, Content = Copy("Allow verified downloads for Setup") };
        downloads.IsCheckedChanged += (_, _) => { vm.Settings.AllowToolDownloads = downloads.IsChecked == true; vm.ResetChecks(); };
        Page.Children.Add(downloads);
        var toolPaths = Column();
        if (vm.IsQuest)
        {
            AddTool(toolPaths, "Android SDK", vm.Settings.AndroidSdk, value => vm.Settings.AndroidSdk = value, false);
            AddTool(toolPaths, "Java 21 (JDK) folder", vm.Settings.JavaHome, value => vm.Settings.JavaHome = value, false);
            AddTool(toolPaths, "ADB executable", vm.Settings.Adb, value => vm.Settings.Adb = value);
            AddTool(toolPaths, "Texture preparation executable", vm.Settings.AstcEncoder, value => vm.Settings.AstcEncoder = value);
            var signing = new CheckBox { IsChecked = vm.ReleaseSigning, Content = Copy("Reuse my existing release signing setup") };
            signing.IsCheckedChanged += (_, _) => vm.ReleaseSigning = signing.IsChecked == true;
            toolPaths.Children.Add(Card(Column(signing, Copy("Use this if your current Quest installation was built with a private release key.", "caption"))));
        }
        else if (OperatingSystem.IsWindows())
        {
            AddTool(toolPaths, "Vulkan SDK folder", vm.Settings.VulkanSdk, value => vm.Settings.VulkanSdk = value, false);
            AddTool(toolPaths, "Desktop libraries folder", vm.Settings.PcvrDependencyPrefix, value => vm.Settings.PcvrDependencyPrefix = value, false);
        }
        else
        {
            AddTool(toolPaths, "Vulkan SDK folder", vm.Settings.VulkanSdk, value => vm.Settings.VulkanSdk = value, false);
            AddTool(toolPaths, "Desktop libraries folder", vm.Settings.LinuxPcvrDependencyPrefix, value => vm.Settings.LinuxPcvrDependencyPrefix = value, false);
        }
        AddTool(toolPaths, "CMake executable", vm.Settings.CMake, value => vm.Settings.CMake = value);
        AddTool(toolPaths, "FFmpeg executable", vm.Settings.Ffmpeg == "ffmpeg" ? "" : vm.Settings.Ffmpeg, value => vm.Settings.Ffmpeg = string.IsNullOrEmpty(value) ? "ffmpeg" : value);
        AddTool(toolPaths, "ffprobe executable", vm.Settings.Ffprobe == "ffprobe" ? "" : vm.Settings.Ffprobe, value => vm.Settings.Ffprobe = string.IsNullOrEmpty(value) ? "ffprobe" : value);
        AddTool(toolPaths, "7-Zip executable", vm.Settings.SevenZip, value => vm.Settings.SevenZip = value);
        if (vm.Target == GameTarget.WindowsPcvr)
            AddTool(toolPaths, "Python 3 executable", vm.Settings.Python, value => vm.Settings.Python = value);
        var locations = new Expander { Header = "Tool locations", Content = toolPaths, IsExpanded = vm.ToolLocationsOpen };
        locations.PropertyChanged += (_, args) =>
        {
            if (args.Property == Expander.IsExpandedProperty) vm.ToolLocationsOpen = locations.IsExpanded;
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
                vm.Error = null;
                vm.ResetChecks();
            }
            catch (Exception exception) { vm.Error = exception.Message; }
            Render(focusHeading: !vm.HelpOpen);
        });
        AutomationProperties.SetName(choose, $"Choose {name}");
        var actions = new WrapPanel { ItemSpacing = 8, LineSpacing = 4, Children = { choose } };
        if (clearable && hasPath)
        {
            var remove = ButtonFor("Clear", () => { set(null); vm.ResetChecks(); Render(focusHeading: !vm.HelpOpen); return Task.CompletedTask; });
            AutomationProperties.SetName(remove, $"Clear {name}");
            actions.Children.Add(remove);
        }
        (parent ?? Page).Children.Add(Card(Column(Copy(name, "label"), Copy(description, "caption"),
            Copy(hasPath ? path! : "Nothing selected", "caption"), actions)));
    }

    private async Task Next()
    {
        if (work is not null) return;
        vm.Error = null;
        switch (vm.Step)
        {
            case 0:
                vm.Step = 1;
                Render();
                break;
            case 1:
                await CheckSources();
                break;
            case 2 when vm.CanProceedToInstall:
                await Install();
                break;
            case 2:
                await Check();
                break;
            case 3 when vm.Result?.Status == InstallStatus.Installed:
                Close();
                break;
            case 3:
                vm.Step = 2;
                await Check();
                break;
        }
    }

    private void Back()
    {
        if (work is not null) { Stop(); return; }
        vm.TryStepBack();
        Render();
    }

    private async Task CheckSources()
    {
        vm.AllowUnverifiedXboxIso = false;
        var selection = vm.Selection;
        string? mismatch = null;
        using var check = new CancellationTokenSource();
        work = check;
        vm.BeginWork();
        Render();
        try
        {
            mismatch = await Task.Run(() => SetupInstaller.CheckGameFiles(selection, checkXboxIntegrity: true, token: check.Token), check.Token);
        }
        catch (OperationCanceledException) when (check.IsCancellationRequested) { }
        catch (Exception exception) { vm.Error = exception.Message; }
        finally
        {
            work = null;
            vm.EndWork();
        }
        if (vm.CloseAfterWork) { Close(); return; }
        if (check.IsCancellationRequested || vm.Error is not null) { Render(); return; }
        if (mismatch is not null)
        {
            vm.AllowUnverifiedXboxIso = await ConfirmUnverifiedXboxImport(mismatch);
            if (!vm.AllowUnverifiedXboxIso) { Render(); return; }
        }
        vm.Step = 2;
        vm.ResetChecks();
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
        vm.Error = null;
        var selection = vm.Selection;
        using var check = new CancellationTokenSource();
        work = check;
        vm.BeginWork();
        Render();
        try
        {
            using var log = new PrivateLog();
            vm.Readiness = await Task.Run(() => new SetupInstaller(vm.Settings, log).Check(selection, check.Token), check.Token);
        }
        catch (OperationCanceledException) when (check.IsCancellationRequested) { vm.Readiness = null; }
        catch (Exception exception) { vm.Error = exception.Message; vm.Readiness = null; }
        finally
        {
            work = null;
            vm.EndWork();
        }
        if (vm.CloseAfterWork) Close(); else Render();
    }

    private async Task Install()
    {
        var selection = vm.Selection;
        vm.BeginInstallPlan(PcvrWorkflow.SetupBundle(vm.Settings.Repository, selection.Target) is not null);
        vm.LogPath = Path.Combine(vm.LogsDirectory, $"setup-{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid():N}.log");
        using var install = new CancellationTokenSource();
        work = install;
        vm.BeginWork();
        Render();
        var reporter = new Progress<InstallProgress>(value => { if (work == install) UpdateProgress(value); });
        try
        {
            using (var log = new PrivateLog(vm.LogPath))
                vm.Result = await Task.Run(() => new SetupInstaller(vm.Settings, log).Install(selection, reporter, install.Token));
            if (selection.Target != GameTarget.Quest && vm.Result is { Status: InstallStatus.Installed, InstallFolder: { } folder })
            {
                try
                {
                    var destination = Paths.Child(folder, "user/logs/" + Path.GetFileName(vm.LogPath));
                    File.Copy(vm.LogPath, destination);
                    if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(destination, UnixFileMode.UserRead | UnixFileMode.UserWrite);
                    vm.LogPath = destination;
                }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
        catch (Exception exception) { vm.Result = new(InstallStatus.Failed, InstallStage.CheckingSetup, false, exception.Message); }
        finally
        {
            work = null;
            vm.EndWork();
        }
        if (vm.CloseAfterWork) Close(); else Render();
    }

    private void Stop()
    {
        work?.Cancel();
        vm.MarkCancellationRequested();
        if (vm.Step == 3 && progressLabel is not null) progressLabel.Text = "Stopping setup…";
        else Render(focusHeading: false);
    }

    private void UpdateProgress(InstallProgress update)
    {
        if (work?.IsCancellationRequested == true) return;
        var display = vm.ApplyProgress(update);
        if (progressLabel is null || progressDetail is null || progressBar is null || progressCount is null) return;
        ApplyStepRowVisuals(failedStepIndex: null);
        progressLabel.Text = display.Label;
        progressDetail.Text = display.Detail;
        progressDetail.IsVisible = display.ShowDetail;
        progressBar.IsIndeterminate = display.IsIndeterminate;
        progressBar.Maximum = display.Maximum;
        progressBar.Value = display.Value;
        progressCount.Text = display.CounterText;
        progressCount.IsVisible = display.ShowCounter;
    }

    private Button Link(string name, string destination) => ButtonFor(name, () =>
    {
        try { Process.Start(new ProcessStartInfo(destination) { UseShellExecute = true }); }
        catch (Exception)
        {
            vm.Error = "Setup couldn’t open that location. You can open it manually: " + destination;
            Render();
        }
        return Task.CompletedTask;
    }, HorizontalAlignment.Left);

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
