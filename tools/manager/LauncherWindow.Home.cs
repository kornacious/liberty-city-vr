using System.Diagnostics;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Controls.Shapes;
using Avalonia.Layout;
using Avalonia.Media;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    private Control BuildLauncherHomeView()
    {
        var isPcvr = launcherTarget != GameTarget.Quest;
        var root = new Grid { RowDefinitions = new RowDefinitions("Auto,*,Auto") };

        // Subtle atmospheric Liberty City street-grid vector background in the hero band
        var backdrop = new Canvas
        {
            Width = 520,
            Height = 200,
            IsHitTestVisible = false,
            Opacity = 0.25,
            HorizontalAlignment = HorizontalAlignment.Right,
            VerticalAlignment = VerticalAlignment.Bottom
        };
        backdrop.Children.Add(new Avalonia.Controls.Shapes.Path
        {
            Fill = new SolidColorBrush(Color.Parse("#142D45")),
            Data = Geometry.Parse("M0,108 L130,54 220,72 340,22 520,40 520,200 0,200 Z")
        });
        backdrop.Children.Add(new Avalonia.Controls.Shapes.Path
        {
            Fill = new SolidColorBrush(Color.Parse("#1A3850")),
            Data = Geometry.Parse("M0,140 L124,90 240,108 390,48 520,66 520,200 0,200 Z")
        });
        backdrop.Children.Add(new Avalonia.Controls.Shapes.Path
        {
            Stroke = new SolidColorBrush(Color.Parse("#2B5871")),
            StrokeThickness = 2,
            Data = Geometry.Parse("M-12,168 L138,108 250,126 410,66 532,80 M48,125 L82,172 145,200 M132,96 L184,158 228,200 M216,105 L248,154 308,200 M292,90 L345,160 396,200")
        });
        backdrop.Children.Add(new Avalonia.Controls.Shapes.Path
        {
            Stroke = new SolidColorBrush(Color.Parse("#72DFF1")),
            StrokeThickness = 2.5,
            Data = Geometry.Parse("M-8,156 L136,100 248,118 402,58 526,72")
        });
        var marker = new Ellipse { Width = 12, Height = 12, Fill = BrushRes("AmberBrush") };
        Canvas.SetLeft(marker, 242);
        Canvas.SetTop(marker, 112);
        backdrop.Children.Add(marker);

        // 1. TOP BAR (fixed vertical band)
        var topBar = new Border
        {
            Background = BrushRes("SideBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(0, 0, 0, 1),
            Padding = new Thickness(28, 16)
        };
        var topGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };

        var brandRow = HStack(14);
        brandRow.VerticalAlignment = VerticalAlignment.Center;
        var titleBlock = VStack(4,
            new Border { Background = BrushRes("AmberBrush"), Height = 4, Width = 34, CornerRadius = new CornerRadius(2), HorizontalAlignment = HorizontalAlignment.Left },
            HStack(10,
                new TextBlock { Text = "LIBERTY CITY VR", FontSize = 22, LineHeight = 28, FontWeight = Avalonia.Media.FontWeight.Black, VerticalAlignment = VerticalAlignment.Bottom },
                new TextBlock { Text = "LAUNCHER", FontSize = 12, LineHeight = 16, FontWeight = Avalonia.Media.FontWeight.Bold, Foreground = BrushRes("CyanBrush"), LetterSpacing = 2.8, VerticalAlignment = VerticalAlignment.Bottom, Margin = new Thickness(0, 0, 0, 3) }));
        brandRow.Children.Add(titleBlock);

        if (updateOverview is { HasUpdateForSelectedChannel: true, UpdateBannerText: { Length: > 0 } banner })
        {
            var updateBtn = new Button
            {
                Content = Pill(banner, settings.UpdateChannel == UpdateChannel.BleedingEdge ? "pill-cyan" : "pill-amber"),
                Background = Brushes.Transparent,
                BorderThickness = new Thickness(0),
                Padding = new Thickness(0),
                VerticalAlignment = VerticalAlignment.Center
            };
            updateBtn.Click += (_, _) => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Update);
            brandRow.Children.Add(updateBtn);
        }

        // Right controls: Target Switcher + Configuration + Settings
        var desktopName = OperatingSystem.IsLinux() ? "Linux PCVR" : "Windows PCVR";
        var pcvrTab = MakeButton(desktopName, () =>
        {
            if (launcherTarget == PcvrWorkflow.HostTarget) return;
            launcherTarget = PcvrWorkflow.HostTarget;
            settings.LauncherTarget = launcherTarget;
            TryPersistSettings(settings);
            RefreshDiscoveredBuilds();
            Render();
        }, isPcvr ? "tab-active" : "tab-idle");
        pcvrTab.MinWidth = 126;

        var standaloneTab = MakeButton("Standalone Headset", () =>
        {
            if (launcherTarget == GameTarget.Quest) return;
            launcherTarget = GameTarget.Quest;
            settings.LauncherTarget = launcherTarget;
            TryPersistSettings(settings);
            Render();
        }, !isPcvr ? "tab-active" : "tab-idle");
        standaloneTab.MinWidth = 152;

        var targetSwitcher = new Border
        {
            Background = BrushRes("InputAutoBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(3),
            Child = HStack(4, pcvrTab, standaloneTab)
        };

        var configBtn = MakeButton("Configuration", () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall));
        var settingsBtn = MakeButton("Settings", () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Settings));
        configBtn.IsEnabled = !IsBusy;
        settingsBtn.IsEnabled = !IsBusy;

        var topRight = HStack(10, targetSwitcher, configBtn, settingsBtn);
        topRight.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(brandRow, 0);
        Grid.SetColumn(topRight, 1);
        topGrid.Children.Add(brandRow);
        topGrid.Children.Add(topRight);
        topBar.Child = topGrid;

        // 2. CENTER HERO (fixed-proportion 2-column layout so toggling PCVR <-> Standalone causes ZERO layout shifting!)
        var heroHost = new Grid();
        heroHost.Children.Add(backdrop);

        var heroGrid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("1.25*,0.95*"),
            ColumnSpacing = 28,
            Margin = new Thickness(32, 28, 32, 24),
            VerticalAlignment = VerticalAlignment.Center
        };

        // Left Hero Column (fixed heights on badge, headline, copy, and status strip)
        var targetBadge = Pill(
            isPcvr ? $"{desktopName} · OpenXR + Vulkan" : "Standalone Android ARM64 · Quest 3 / Quest 2 / Pico 4",
            "pill-cyan");
        targetBadge.HorizontalAlignment = HorizontalAlignment.Left;

        var headline = Copy(
            isPcvr ? "Ready to return to\nLiberty City." : "Standalone Headset\nBuild & Deployment.",
            "hero");
        headline.MinHeight = 84;

        var subtitle = Copy(
            isPcvr
                ? "Launch any tracked PCVR installation with isolated data and saves, or open Configuration to manage builds, curated mods, custom radio music, saves, and updates."
                : "Build the shared standalone APK locally and deploy over USB ADB. Headset checks only run on demand and personal device identifiers are never exposed.",
            "caption");
        subtitle.MinHeight = 64;

        var statusStrip = new WrapPanel { Orientation = Orientation.Horizontal, MinHeight = 42 };
        if (isPcvr)
        {
            var validCount = discoveredBuilds.Count(b => b.Error is null);
            statusStrip.Children.Add(MakeStatusChip("Installed Builds:", validCount > 0 ? $"{validCount} tracked" : "Not built yet", validCount > 0 ? "GreenBrush" : "AmberBrush"));

            var upStatus = TryReadPcvrUpstateStatus();
            var upLabel = upStatus is { Installed: true, Enabled: true } ? "Enabled"
                : upStatus is { Installed: true } ? "Disabled" : "Not installed";
            var upDot = upStatus is { Installed: true, Enabled: true } ? "GreenBrush" : "AmberBrush";
            statusStrip.Children.Add(MakeClickableStatusChip("Upstate Liberty:", upLabel, upDot, () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Mods)));
            statusStrip.Children.Add(MakeClickableStatusChip("Diagnostics:", "OpenXR & Vulkan →", "CyanBrush", () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Diagnostics)));
        }
        else
        {
            var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(settings.Repository);
            var headsetText = standaloneHeadsetSummary ?? "Not checked (click to check)";
            var isConnected = standaloneHeadsetSummary is not null && standaloneHeadsetModel is not null;
            var isDowngrade = isConnected && standaloneInstalledApk is not null && sourceCode > 0 && sourceCode < standaloneInstalledApk.VersionCode;
            var headsetDot = isDowngrade ? "FailedBrush" : isConnected ? "GreenBrush" : "AmberBrush";
            statusStrip.Children.Add(MakeClickableStatusChip("Headset:", headsetText, headsetDot, () => _ = CheckStandaloneHeadsetAsync()));
            statusStrip.Children.Add(MakeStatusChip("Source Kit:", string.IsNullOrWhiteSpace(sourceName) ? ReleaseInstallers.DefaultReleaseTag(settings.Repository) : sourceName, "CyanBrush"));
            if (isDowngrade && standaloneInstalledApk is not null)
            {
                statusStrip.Children.Add(MakeStatusChip("Downgrade Blocked:", $"Headset has {standaloneInstalledApk.VersionName} (newer than {sourceName})", "FailedBrush"));
            }
        }

        var leftCol = VStack(14, targetBadge, headline, subtitle, statusStrip);
        leftCol.VerticalAlignment = VerticalAlignment.Center;

        // Right Quick Access Card (identical size across both targets)
        var channelText = settings.UpdateChannel == UpdateChannel.BleedingEdge ? "Bleeding Edge (main)" : "Tagged (≥ v0.9.11)";
        var qaHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        qaHeader.Children.Add(Copy("QUICK ACCESS", "section"));
        var chanLabel = Copy("Channel: " + channelText, "dim");
        Grid.SetColumn(chanLabel, 1);
        qaHeader.Children.Add(chanLabel);

        var qaGrid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,*"),
            RowDefinitions = new RowDefinitions("Auto,Auto"),
            ColumnSpacing = 10,
            RowSpacing = 10
        };
        AddQuickTile(qaGrid, 0, 0, "Curated Mods", "Upstate Liberty & Tri-Pack", ConfigSection.Mods);
        AddQuickTile(qaGrid, 0, 1, "Transfer & Saves", "ZIP backup & headset sync", ConfigSection.TransferSaves);
        AddQuickTile(qaGrid, 1, 0, "Manage Music", "Custom radio playlists", ConfigSection.ManageMusic);
        AddQuickTile(qaGrid, 1, 1, "Version & Update",
            updateOverview is { HasUpdateForSelectedChannel: true, UpdateBannerText: { } bt } ? bt : "Check GitHub tags / main",
            ConfigSection.Update);

        var quickCard = Card(VStack(14, qaHeader, qaGrid));
        quickCard.VerticalAlignment = VerticalAlignment.Center;

        Grid.SetColumn(leftCol, 0);
        Grid.SetColumn(quickCard, 1);
        heroGrid.Children.Add(leftCol);
        heroGrid.Children.Add(quickCard);
        heroHost.Children.Add(heroGrid);

        // 3. BOTTOM BAR: Left Corner (Vehicle Editor + Renderer Debug) | Right Side (Build + Version Selector FIRST + Play NEXT)
        var bottomBar = new Border
        {
            Background = BrushRes("SideBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(0, 1, 0, 0),
            Padding = new Thickness(24, 14)
        };
        var bottomGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };

        var editorInfo = AuxiliaryBuildDetector.DetectVehicleEditor(settings, settings.Actions.GetValueOrDefault(ManagerAction.BuildVehicleEditor));
        var renderDebugInfo = AuxiliaryBuildDetector.DetectRenderDebug(settings, PcvrWorkflow.HostTarget, selectedBuildDir);

        var editorBtn = MakeToolCornerButton("Vehicle Editor", editorInfo.IsBuilt, () => _ = LaunchOrBuildVehicleEditorAsync());
        var renderDebugBtn = MakeToolCornerButton("Renderer Debug", renderDebugInfo.IsBuilt, () => _ = LaunchOrBuildRenderDebugAsync());
        editorBtn.IsEnabled = !IsBusy;
        renderDebugBtn.IsEnabled = !IsBusy;

        var leftCorner = HStack(10, editorBtn, renderDebugBtn);
        leftCorner.VerticalAlignment = VerticalAlignment.Center;

        // Right side: Build button + fixed-width Version selector FIRST + fixed-width Play/Deploy button NEXT
        var buildBtn = MakeAsyncButton("Build", () => StartBuildFromCurrentOptionsAsync(fromLauncherHome: true));
        buildBtn.MinWidth = 92;
        buildBtn.MinHeight = 42;
        buildBtn.IsEnabled = !IsBusy;

        var rightControls = HStack(10, buildBtn);
        rightControls.VerticalAlignment = VerticalAlignment.Center;

        if (isPcvr)
        {
            var validBuilds = discoveredBuilds.Where(b => b.Error is null).ToList();
            var versionCombo = new ComboBox
            {
                Width = 250,
                MinHeight = 42,
                VerticalContentAlignment = VerticalAlignment.Center,
                IsEnabled = !IsBusy && validBuilds.Count > 0
            };

            if (validBuilds.Count == 0)
            {
                versionCombo.Items.Add("No PCVR build installed yet");
                versionCombo.SelectedIndex = 0;
            }
            else
            {
                var selectedIndex = 0;
                for (var i = 0; i < validBuilds.Count; i++)
                {
                    versionCombo.Items.Add(validBuilds[i].Label);
                    if (string.Equals(validBuilds[i].Directory, selectedBuildDir, Paths.Comparison))
                        selectedIndex = i;
                }
                versionCombo.SelectedIndex = selectedIndex;
                versionCombo.SelectionChanged += (_, _) =>
                {
                    if (versionCombo.SelectedIndex < 0 || versionCombo.SelectedIndex >= validBuilds.Count) return;
                    selectedBuildDir = validBuilds[versionCombo.SelectedIndex].Directory;
                    settings.SelectedPcvrVersion = selectedBuildDir;
                    TryPersistSettings(settings);
                    Render();
                };
            }

            var playBtn = MakeAsyncButton("▶  Play", LaunchSelectedPcvrAsync, "accent");
            playBtn.MinWidth = 148;
            playBtn.MinHeight = 42;
            playBtn.FontSize = 15;
            playBtn.IsEnabled = !IsBusy && validBuilds.Count > 0;

            rightControls.Children.Add(versionCombo);
            rightControls.Children.Add(playBtn);
        }
        else
        {
            var apkCombo = new ComboBox
            {
                Width = 250,
                MinHeight = 42,
                VerticalContentAlignment = VerticalAlignment.Center,
                IsEnabled = !IsBusy
            };
            var tag = ReleaseInstallers.DefaultReleaseTag(settings.Repository);
            apkCombo.Items.Add($"Standalone APK — {tag} (Debug)");
            apkCombo.Items.Add($"Standalone APK — {tag} (Release signed)");
            apkCombo.SelectedIndex = standaloneReleaseSigning ? 1 : 0;
            apkCombo.SelectionChanged += (_, _) =>
            {
                standaloneReleaseSigning = apkCombo.SelectedIndex == 1;
                buildOptions.Release = standaloneReleaseSigning;
            };

            var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(settings.Repository);
            var isDowngradeBlocked = standaloneInstalledApk is not null && sourceCode > 0 && sourceCode < standaloneInstalledApk.VersionCode;
            var deployBtn = MakeAsyncButton(
                isDowngradeBlocked ? "Downgrade Blocked" : "Deploy to Headset",
                () => StartBuildFromCurrentOptionsAsync(fromLauncherHome: true, forceTarget: GameTarget.Quest),
                isDowngradeBlocked ? "danger" : "amber");
            deployBtn.MinWidth = 148;
            deployBtn.MinHeight = 42;
            deployBtn.IsEnabled = !IsBusy && !isDowngradeBlocked;
            if (isDowngradeBlocked && standaloneInstalledApk is not null)
                ToolTip.SetTip(deployBtn, $"Headset already has version {standaloneInstalledApk.VersionName} installed (newer than source {sourceName}). Android blocks APK downgrades.");

            rightControls.Children.Add(apkCombo);
            rightControls.Children.Add(deployBtn);
        }

        Grid.SetColumn(leftCorner, 0);
        Grid.SetColumn(rightControls, 1);
        bottomGrid.Children.Add(leftCorner);
        bottomGrid.Children.Add(rightControls);
        bottomBar.Child = bottomGrid;

        Grid.SetRow(topBar, 0);
        Grid.SetRow(heroHost, 1);
        Grid.SetRow(bottomBar, 2);
        root.Children.Add(topBar);
        root.Children.Add(heroHost);
        root.Children.Add(bottomBar);
        return root;
    }

    private Button MakeToolCornerButton(string label, bool isBuilt, Action onClick)
    {
        var dot = new Ellipse
        {
            Width = 8,
            Height = 8,
            Fill = BrushRes(isBuilt ? "GreenBrush" : "DimBrush"),
            VerticalAlignment = VerticalAlignment.Center
        };
        var content = HStack(8, dot, new TextBlock { Text = label, VerticalAlignment = VerticalAlignment.Center });
        var btn = new Button
        {
            Content = content,
            MinHeight = 40,
            Padding = new Thickness(14, 8)
        };
        ToolTip.SetTip(btn, isBuilt ? $"{label} is built and ready to launch." : $"{label} is not built yet — click to build and start.");
        btn.Click += (_, _) => onClick();
        return btn;
    }

    private Border MakeStatusChip(string label, string value, string dotBrushKey)
    {
        var dot = new Ellipse { Width = 8, Height = 8, Fill = BrushRes(dotBrushKey), VerticalAlignment = VerticalAlignment.Center };
        var content = HStack(6,
            dot,
            new TextBlock { Text = label, FontSize = 12, Foreground = BrushRes("MutedBrush") },
            new TextBlock { Text = value, FontSize = 12, FontWeight = FontWeight.SemiBold, Foreground = BrushRes("CreamBrush") });
        return new Border
        {
            Classes = { "card-subtle" },
            Padding = new Thickness(10, 6),
            Margin = new Thickness(0, 0, 8, 8),
            Child = content
        };
    }

    private Button MakeClickableStatusChip(string label, string value, string dotBrushKey, Action onClick)
    {
        var dot = new Ellipse { Width = 8, Height = 8, Fill = BrushRes(dotBrushKey), VerticalAlignment = VerticalAlignment.Center };
        var content = HStack(6,
            dot,
            new TextBlock { Text = label, FontSize = 12, Foreground = BrushRes("MutedBrush") },
            new TextBlock { Text = value, FontSize = 12, FontWeight = FontWeight.SemiBold, Foreground = BrushRes("CyanBrush") });
        var btn = new Button
        {
            Content = content,
            Background = BrushRes("SubtlePanelBrush"),
            BorderBrush = BrushRes("LineBrush"),
            Padding = new Thickness(10, 6),
            MinHeight = 32,
            Margin = new Thickness(0, 0, 8, 8)
        };
        btn.Click += (_, _) => onClick();
        return btn;
    }

    private void AddQuickTile(Grid grid, int row, int col, string title, string subtitle, ConfigSection section)
    {
        var btn = new Button
        {
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Left,
            Padding = new Thickness(12, 10),
            MinHeight = 64,
            IsEnabled = !IsBusy,
            Content = VStack(3,
                new TextBlock { Text = title, FontSize = 13, FontWeight = FontWeight.Bold },
                new TextBlock { Text = subtitle, FontSize = 11.5, Foreground = BrushRes("MutedBrush") })
        };
        btn.Click += (_, _) => NavigateTo(LauncherViewMode.Configuration, section);
        Grid.SetRow(btn, row);
        Grid.SetColumn(btn, col);
        grid.Children.Add(btn);
    }

    private ModStatus? TryReadPcvrUpstateStatus()
    {
        try
        {
            var paths = PcvrPaths.From(settings, PcvrWorkflow.HostTarget);
            return PcvrMods.Status(paths, CuratedMods.Upstate);
        }
        catch (Exception) { return null; }
    }

    private async Task CheckStandaloneHeadsetAsync()
    {
        await RunBackgroundWorkAsync("Checking Standalone Headset", async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb();
            if (adb is null)
            {
                standaloneHeadsetModel = null;
                standaloneInstalledApk = null;
                standaloneHeadsetSummary = "ADB not found";
                log.Write("ADB is not configured or installed yet.");
                return;
            }
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true);
            if (device is null)
            {
                standaloneHeadsetModel = null;
                standaloneInstalledApk = null;
                standaloneHeadsetSummary = "No authorized headset connected";
                log.Write(standaloneHeadsetSummary);
                return;
            }

            standaloneHeadsetModel = device.Model;
            standaloneInstalledApk = await device.GetInstalledApkVersionAsync(token);
            if (standaloneInstalledApk is not null)
            {
                var verDisplay = standaloneInstalledApk.VersionName.TrimStart('v', 'V');
                standaloneHeadsetSummary = $"personal {device.Model} device · APK {verDisplay}";
                log.Write($"Connected to personal {device.Model} device (installed APK: {verDisplay}, versionCode {standaloneInstalledApk.VersionCode}).");
                var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(settings.Repository);
                if (sourceCode > 0 && sourceCode < standaloneInstalledApk.VersionCode)
                    log.Write($"Warning: installed APK {verDisplay} is newer than source kit {sourceName}. Android blocks downgrades without uninstalling.");
            }
            else
            {
                standaloneHeadsetSummary = $"personal {device.Model} device · APK not installed";
                log.Write($"Connected to personal {device.Model} device (Liberty City VR APK is not installed yet).");
            }
        });
    }

    private async Task LaunchSelectedPcvrAsync()
    {
        var selected = discoveredBuilds.FirstOrDefault(b => b.Error is null && string.Equals(b.Directory, selectedBuildDir, Paths.Comparison))
            ?? discoveredBuilds.FirstOrDefault(b => b.Error is null);
        if (selected is null) return;

        var launchOpts = new ActionOptions
        {
            Target = PcvrWorkflow.HostTarget,
            PcvrLaunchApp = selected.Directory,
            PcvrLaunchData = selected.Data,
            PcvrLaunchUser = selected.User
        };

        await RunBackgroundWorkAsync($"Playing Liberty City VR ({selected.Label})", async (log, runner, token) =>
        {
            await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).Perform(ManagerAction.LaunchPcvr, launchOpts, token);
        });
    }

    private async Task LaunchOrBuildVehicleEditorAsync()
    {
        var editorOpts = settings.Actions.TryGetValue(ManagerAction.BuildVehicleEditor, out var saved)
            ? saved with { }
            : new ActionOptions { PackageEditor = false };
        var detected = AuxiliaryBuildDetector.DetectVehicleEditor(settings, editorOpts);
        if (detected.IsBuilt && detected.ExecutablePath is not null)
        {
            StartDetachedExecutable(detected.ExecutablePath, detected.WorkingDirectory, "Vehicle Editor");
            return;
        }

        var proceed = await ShowYesNoDialogAsync(
            "Vehicle Editor Not Built",
            "Vehicle Editor is not built yet",
            "No compiled Vehicle Editor executable was found. Would you like to build it now and start it automatically once finished?",
            "Yes — Build & Start",
            "No");
        if (!proceed) return;

        await RunBackgroundWorkAsync("Building Vehicle Editor", async (log, runner, token) =>
        {
            await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).Perform(ManagerAction.BuildVehicleEditor, editorOpts, token);
        }, onSuccess: () =>
        {
            var built = AuxiliaryBuildDetector.DetectVehicleEditor(settings, editorOpts);
            if (built.IsBuilt && built.ExecutablePath is not null)
                StartDetachedExecutable(built.ExecutablePath, built.WorkingDirectory, "Vehicle Editor");
        });
    }

    private async Task LaunchOrBuildRenderDebugAsync()
    {
        var desktopTarget = PcvrWorkflow.HostTarget;
        var detected = AuxiliaryBuildDetector.DetectRenderDebug(settings, desktopTarget, selectedBuildDir);
        if (detected.IsBuilt)
        {
            await LaunchRenderDebugViewerAsync();
            return;
        }

        var proceed = await ShowYesNoDialogAsync(
            "Renderer Debug Viewer Not Built",
            "Renderer Debug Viewer is not built yet",
            "No compiled Renderer Debug Viewer executable was found for your active PCVR install. Would you like to build it now and start it automatically once finished?",
            "Yes — Build & Start",
            "No");
        if (!proceed) return;

        var buildViewerOpts = buildOptions with
        {
            Target = desktopTarget,
            PcvrBuildOnly = false,
            PcvrBuildRenderDebug = true,
            PcvrGpuTests = false,
            PcvrAudioTests = false,
            InstallPcVariant = false,
            InstallXboxVariant = false,
            CopyGameData = false,
            PcvrPrepareData = false
        };

        await RunBackgroundWorkAsync("Building Renderer Debug Viewer", async (log, runner, token) =>
        {
            await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).Perform(ManagerAction.BuildAndInstall, buildViewerOpts, token);
        }, onSuccess: () => _ = LaunchRenderDebugViewerAsync());
    }

    private async Task LaunchRenderDebugViewerAsync()
    {
        var selected = discoveredBuilds.FirstOrDefault(b => b.Error is null && string.Equals(b.Directory, selectedBuildDir, Paths.Comparison))
            ?? discoveredBuilds.FirstOrDefault(b => b.Error is null);
        var opts = new ActionOptions
        {
            Target = PcvrWorkflow.HostTarget,
            PcvrLaunchApp = selected?.Directory ?? "",
            PcvrLaunchData = selected?.Data ?? "",
            PcvrLaunchUser = selected?.User ?? ""
        };
        await RunBackgroundWorkAsync("Running Renderer Debug Viewer", async (log, runner, token) =>
        {
            await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).Perform(ManagerAction.LaunchRenderDebug, opts, token);
        });
    }

    private void StartDetachedExecutable(string executablePath, string? workingDir, string friendlyName)
    {
        try
        {
            Process.Start(new ProcessStartInfo(executablePath)
            {
                WorkingDirectory = workingDir ?? System.IO.Path.GetDirectoryName(executablePath) ?? "",
                UseShellExecute = false
            })?.Dispose();
            ActivityDrawer.IsVisible = true;
            ActivityTitle.Text = friendlyName;
            ActivityStatus.Text = $"Launched {System.IO.Path.GetFileName(executablePath)}.";
            ActivityProgress.IsIndeterminate = false;
            ActivityProgress.Maximum = 1;
            ActivityProgress.Value = 1;
            ActivityActionButton.Content = "Dismiss";
            ActivityActionButton.Classes.Clear();
        }
        catch (Exception ex)
        {
            ActivityDrawer.IsVisible = true;
            ActivityTitle.Text = friendlyName;
            ActivityStatus.Text = "Could not launch: " + ex.Message;
            ActivityActionButton.Content = "Dismiss";
            ActivityActionButton.Classes.Clear();
        }
    }
}
