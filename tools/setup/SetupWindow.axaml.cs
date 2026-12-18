using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;
using Avalonia.Threading;
using LibertyManager;
using LibertySetup.ViewModels;

namespace LibertySetup;

public sealed partial class SetupWindow : Window, IDisposable
{
    private readonly SetupViewModel vm;
    private CancellationTokenSource? installCts;
    private ProgressBar? progressBar;
    private TextBlock? progressLabel;

    public SetupWindow()
    {
        vm = new SetupViewModel();
        DataContext = vm;
        InitializeComponent();
        VersionBadge.Text = vm.VersionTag;
        PrimaryButton.Click += async (_, _) => await OnPrimaryClicked();
        SecondaryButton.Click += (_, _) => OnSecondaryClicked();
        Closing += OnClosing;
        Closed += (_, _) => Dispose();
        Render();
    }

    public void Dispose()
    {
        installCts?.Dispose();
        installCts = null;
    }

    private void OnClosing(object? sender, WindowClosingEventArgs e)
    {
        if (vm.IsBusy)
        {
            e.Cancel = true;
            installCts?.Cancel();
        }
    }

    private void OnSecondaryClicked()
    {
        if (vm.PageState == SetupPageState.Complete && vm.Result is { Succeeded: false })
        {
            vm.ResetToConfigure();
            Render();
            return;
        }
        Close();
    }

    private async Task OnPrimaryClicked()
    {
        if (vm.PageState == SetupPageState.Configure)
        {
            await RunInstallAsync();
            return;
        }

        if (vm.PageState == SetupPageState.Complete)
        {
            if (vm.Result is { Succeeded: true, LauncherExecutable: { Length: > 0 } exe })
            {
                Program.PendingLauncherExecutable = exe;
                Close();
            }
            else
            {
                vm.ResetToConfigure();
                Render();
            }
        }
    }

    private async Task RunInstallAsync()
    {
        if (!vm.CanInstall)
        {
            Render();
            return;
        }

        vm.BeginInstall();
        Render();

        installCts?.Dispose();
        installCts = new CancellationTokenSource();
        var selection = vm.Selection;
        var reporter = new Progress<SlimSetupProgress>(p => Dispatcher.UIThread.Post(() =>
        {
            vm.ApplyProgress(p);
            if (progressBar is not null) progressBar.Value = vm.ProgressPercent;
            if (progressLabel is not null) progressLabel.Text = vm.ProgressDetail;
        }));

        var result = await Task.Run(() => SlimSetupInstaller.Install(
            selection: selection,
            payloadSourceDir: vm.BaseDirectory,
            desktopTargetOverride: vm.DesktopTarget,
            versionTagOverride: vm.VersionTag,
            progress: reporter,
            token: installCts.Token));

        vm.CompleteInstall(result);

        if (result.Succeeded && selection.LaunchAfterInstall && !string.IsNullOrWhiteSpace(result.LauncherExecutable))
        {
            Program.PendingLauncherExecutable = result.LauncherExecutable;
            Close();
            return;
        }

        Render();
    }

    private void Render()
    {
        RenderSidebarSteps();
        Page.Children.Clear();
        progressBar = null;
        progressLabel = null;

        switch (vm.PageState)
        {
            case SetupPageState.Configure:
                RenderConfigurePage();
                break;
            case SetupPageState.Installing:
                RenderInstallingPage();
                break;
            case SetupPageState.Complete:
                RenderCompletePage();
                break;
        }
    }

    private void RenderSidebarSteps()
    {
        StepList.Children.Clear();
        var items = new (SetupPageState State, string Title)[]
        {
            (SetupPageState.Configure, "Choose install"),
            (SetupPageState.Installing, "Install Launcher"),
            (SetupPageState.Complete, "Ready")
        };

        foreach (var (state, title) in items)
        {
            var isCurrent = vm.PageState == state;
            var isDone = vm.PageState > state;
            var marker = isDone ? "✓" : isCurrent ? "•" : "○";
            var style = isCurrent ? "current" : isDone ? "step-done" : "caption";
            StepList.Children.Add(Copy($"{marker}  {title}", style));
        }
    }

    private void RenderConfigurePage()
    {
        Page.Children.Add(Copy("Install Liberty City VR", "heading"));
        Page.Children.Add(Copy(
            "Install the Universal Liberty City VR Launcher and bundled helper tools offline. After setup finishes, the Launcher downloads releases, converts game assets, and manages PCVR and standalone headsets.",
            "caption"));

        var variantSection = new StackPanel { Spacing = 8 };
        variantSection.Children.Add(Copy("Starting platform", "label"));
        variantSection.Children.Add(VariantOption(
            SlimSetupVariant.Pcvr,
            vm.DesktopTargetLabel,
            "Focus the Launcher on desktop PCVR first (you can still switch to Standalone Headset anytime)."));
        variantSection.Children.Add(VariantOption(
            SlimSetupVariant.StandaloneHeadset,
            "Standalone VR headset",
            "Focus the Launcher on Quest 3, experimental Quest 2, and experimental Pico 4 / 4 Pro."));
        variantSection.Children.Add(VariantOption(
            SlimSetupVariant.Both,
            "Both (PCVR + Standalone headset)",
            "Manage both desktop PCVR and standalone headset builds in one organized install folder."));
        Page.Children.Add(variantSection);

        var pathBox = new TextBox
        {
            Text = vm.InstallRoot,
            PlaceholderText = SlimSetupInstaller.DefaultInstallRoot(vm.IsWindowsHost)
        };
        var browseBtn = new Button { Content = "Browse…" };
        var pathRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        pathRow.Children.Add(pathBox);
        Grid.SetColumn(browseBtn, 1);
        pathRow.Children.Add(browseBtn);

        var validationText = Copy(vm.DestinationError ?? "", "status");
        validationText.IsVisible = vm.DestinationError is not null;

        var pcvrBox = new TextBox
        {
            Text = vm.PcvrRoot,
            PlaceholderText = $"Default: {vm.DefaultPcvrRoot}"
        };
        var pcvrBrowseBtn = new Button { Content = "Browse…" };
        var pcvrResetBtn = new Button { Content = "Default", IsVisible = !string.IsNullOrWhiteSpace(vm.PcvrRoot) };
        var pcvrRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 8 };
        pcvrRow.Children.Add(pcvrBox);
        Grid.SetColumn(pcvrBrowseBtn, 1);
        pcvrRow.Children.Add(pcvrBrowseBtn);
        Grid.SetColumn(pcvrResetBtn, 2);
        pcvrRow.Children.Add(pcvrResetBtn);
        var pcvrValidationText = Copy(vm.PcvrRootError ?? "", "status");
        pcvrValidationText.IsVisible = vm.PcvrRootError is not null;

        var standaloneBox = new TextBox
        {
            Text = vm.StandaloneRoot,
            PlaceholderText = $"Default: {vm.DefaultStandaloneRoot}"
        };
        var standaloneBrowseBtn = new Button { Content = "Browse…" };
        var standaloneResetBtn = new Button { Content = "Default", IsVisible = !string.IsNullOrWhiteSpace(vm.StandaloneRoot) };
        var standaloneRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 8 };
        standaloneRow.Children.Add(standaloneBox);
        Grid.SetColumn(standaloneBrowseBtn, 1);
        standaloneRow.Children.Add(standaloneBrowseBtn);
        Grid.SetColumn(standaloneResetBtn, 2);
        standaloneRow.Children.Add(standaloneResetBtn);
        var standaloneValidationText = Copy(vm.StandaloneRootError ?? "", "status");
        standaloneValidationText.IsVisible = vm.StandaloneRootError is not null;

        void RefreshValidation()
        {
            validationText.Text = vm.DestinationError ?? "";
            validationText.IsVisible = vm.DestinationError is not null;
            pcvrBox.PlaceholderText = $"Default: {vm.DefaultPcvrRoot}";
            pcvrValidationText.Text = vm.PcvrRootError ?? "";
            pcvrValidationText.IsVisible = vm.PcvrRootError is not null;
            pcvrResetBtn.IsVisible = !string.IsNullOrWhiteSpace(vm.PcvrRoot);
            standaloneBox.PlaceholderText = $"Default: {vm.DefaultStandaloneRoot}";
            standaloneValidationText.Text = vm.StandaloneRootError ?? "";
            standaloneValidationText.IsVisible = vm.StandaloneRootError is not null;
            standaloneResetBtn.IsVisible = !string.IsNullOrWhiteSpace(vm.StandaloneRoot);
        }

        pathBox.TextChanged += (_, _) =>
        {
            vm.InstallRoot = pathBox.Text ?? "";
            RefreshValidation();
        };
        browseBtn.Click += async (_, _) =>
        {
            var picked = await PickFolderAsync("Choose installation folder");
            if (!string.IsNullOrWhiteSpace(picked))
                pathBox.Text = picked;
        };

        pcvrBox.TextChanged += (_, _) =>
        {
            vm.PcvrRoot = pcvrBox.Text ?? "";
            RefreshValidation();
        };
        pcvrBrowseBtn.Click += async (_, _) =>
        {
            var picked = await PickFolderAsync("Choose PCVR files folder (app, data, user)");
            if (!string.IsNullOrWhiteSpace(picked))
                pcvrBox.Text = picked;
        };
        pcvrResetBtn.Click += (_, _) => pcvrBox.Text = "";

        standaloneBox.TextChanged += (_, _) =>
        {
            vm.StandaloneRoot = standaloneBox.Text ?? "";
            RefreshValidation();
        };
        standaloneBrowseBtn.Click += async (_, _) =>
        {
            var picked = await PickFolderAsync("Choose Standalone headset files folder");
            if (!string.IsNullOrWhiteSpace(picked))
                standaloneBox.Text = picked;
        };
        standaloneResetBtn.Click += (_, _) => standaloneBox.Text = "";

        Page.Children.Add(Card(
            Copy("Launcher install location", "label"),
            Copy("Installs launcher/ and tools/ here. Leave the target folders below blank to store pcvr/ and standalone/ inside this folder as well.", "caption"),
            pathRow,
            validationText));

        var customPathsPanel = new StackPanel
        {
            Spacing = 8,
            Children =
            {
                Copy("PCVR files folder (app, data, user)", "label"),
                pcvrRow,
                pcvrValidationText,
                Copy("Standalone headset files folder (source, build, apks)", "label"),
                standaloneRow,
                standaloneValidationText
            }
        };
        var customPathsExpander = new Expander
        {
            Header = "Separate PCVR & Standalone storage folders (optional)",
            IsExpanded = !string.IsNullOrWhiteSpace(vm.PcvrRoot) || !string.IsNullOrWhiteSpace(vm.StandaloneRoot),
            HorizontalAlignment = HorizontalAlignment.Stretch,
            Content = customPathsPanel
        };
        Page.Children.Add(Card(customPathsExpander));

        var shortcutCb = new CheckBox
        {
            IsChecked = vm.CreateDesktopShortcut,
            Content = Copy("Create a Desktop shortcut for Liberty City VR", "caption")
        };
        shortcutCb.IsCheckedChanged += (_, _) => vm.CreateDesktopShortcut = shortcutCb.IsChecked == true;

        var autoLaunchCb = new CheckBox
        {
            IsChecked = vm.LaunchAfterInstall,
            Content = Copy("Launch Liberty City VR Launcher automatically when finished", "caption")
        };
        autoLaunchCb.IsCheckedChanged += (_, _) => vm.LaunchAfterInstall = autoLaunchCb.IsChecked == true;

        Page.Children.Add(Card(shortcutCb, autoLaunchCb));
    }

    private void RenderInstallingPage()
    {
        Page.Children.Add(Copy("Installing Launcher…", "heading"));
        Page.Children.Add(Copy($"Destination: {vm.InstallRoot}", "caption"));

        progressBar = new ProgressBar
        {
            Minimum = 0,
            Maximum = 100,
            Value = vm.ProgressPercent,
            Height = 10
        };
        progressLabel = Copy(vm.ProgressDetail, "label");

        Page.Children.Add(Card(progressLabel, progressBar));
    }

    private void RenderCompletePage()
    {
        var succeeded = vm.Result is { Succeeded: true };
        Page.Children.Add(Copy(succeeded ? "Installation Complete" : "Installation Failed", "heading"));
        Page.Children.Add(Copy(vm.Result?.Message ?? vm.Error ?? "", succeeded ? "caption" : "status"));

        if (succeeded && vm.Result?.InstallRoot is { Length: > 0 } root)
        {
            Page.Children.Add(Card(
                Copy("Installed folder", "label"),
                Copy(root, "caption"),
                Copy("Open Liberty City VR Launcher to download a release, select your GTA III game files, and set up PCVR or your standalone headset.", "caption")));
        }
    }

    private Control VariantOption(SlimSetupVariant option, string title, string subtitle)
    {
        var radio = new RadioButton
        {
            GroupName = "SetupVariant",
            IsChecked = vm.Variant == option,
            Content = new StackPanel
            {
                Spacing = 2,
                Children =
                {
                    Copy(title, "label"),
                    Copy(subtitle, "caption")
                }
            }
        };
        radio.IsCheckedChanged += (_, _) =>
        {
            if (radio.IsChecked == true)
                vm.Variant = option;
        };
        return Card(radio);
    }

    private async Task<string?> PickFolderAsync(string title)
    {
        var folders = await StorageProvider.OpenFolderPickerAsync(new FolderPickerOpenOptions
        {
            Title = title,
            AllowMultiple = false
        });
        return folders.Count > 0 ? folders[0].TryGetLocalPath() : null;
    }

    private static Border Card(params Control[] children)
    {
        var panel = new StackPanel { Spacing = 8 };
        foreach (var child in children)
            panel.Children.Add(child);
        return new Border
        {
            Classes = { "card" },
            Child = panel
        };
    }

    private static TextBlock Copy(string text, string? styleClass = null)
    {
        var tb = new TextBlock { Text = text };
        if (!string.IsNullOrWhiteSpace(styleClass))
            tb.Classes.Add(styleClass);
        return tb;
    }
}
