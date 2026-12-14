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

        if (AvailableUpdateBannerText() is { Length: > 0 } banner)
        {
            var updateBtn = new Button
            {
                Content = Pill(banner, !IsPcvrPortable && settings.UpdateChannel == UpdateChannel.BleedingEdge ? "pill-cyan" : "pill-amber"),
                Background = Brushes.Transparent,
                BorderThickness = new Thickness(0),
                Padding = new Thickness(0),
                VerticalAlignment = VerticalAlignment.Bottom,
                Margin = new Thickness(0, 0, 0, 1)
            };
            updateBtn.Click += (_, _) => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Update);
            brandRow.Children.Add(updateBtn);
        }

        // Right controls: Target Switcher (Full & Installed modes) + Configuration + Settings
        var desktopName = OperatingSystem.IsLinux() ? "Linux PCVR" : "Windows PCVR";
        var defaultConfigSection = (IsFullMode || IsInstalled) ? ConfigSection.BuildAndInstall : ConfigSection.Appearance;
        var configBtn = MakeButton("Configuration", () => NavigateTo(LauncherViewMode.Configuration, defaultConfigSection));
        var settingsBtn = MakeButton("Settings", () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Settings));
        configBtn.IsEnabled = !IsBusy;
        settingsBtn.IsEnabled = !IsBusy;

        StackPanel topRight;
        if (IsFullMode || IsInstalled)
        {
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
            topRight = HStack(10, targetSwitcher, configBtn, settingsBtn);
        }
        else
        {
            var modePill = Pill(IsPcvrPortable ? $"Portable {desktopName}" : "Standalone Headset Companion", "pill-cyan");
            topRight = HStack(10, modePill, configBtn, settingsBtn);
        }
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
                ? "Launch any tracked PCVR installation with isolated data and saves, or configure base assets, Upstate Liberty, and Tri-Pack III before playing."
                : "Build the shared standalone APK locally, deploy over USB ADB, and refresh or switch your headset's base assets and Upstate Liberty mode on demand.",
            "caption");
        subtitle.MinHeight = 46;

        var pcvrAssets = isPcvr ? (cachedPcvrAssets ?? TryInspectPcvrAssets()) : null;

        var statusStrip = new WrapPanel { Orientation = Orientation.Horizontal, MinHeight = 42 };
        if (isPcvr)
        {
            var validCount = discoveredBuilds.Count(b => b.Error is null);
            if (IsInstalled)
            {
                var pcvrLabel = validCount > 0
                    ? (ViewModels.LauncherViewModel.ReadInstalledPcvrTag(profile.PortablePcvrPaths!.Install) ?? CurrentVersionTag)
                    : "Not installed — open Install & Build";
                statusStrip.Children.Add(MakeClickableStatusChip("PCVR Install:", pcvrLabel, validCount > 0 ? "GreenBrush" : "AmberBrush",
                    () => { buildOptions.Target = profile.DesktopTarget; NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall); }));
            }
            else if (IsPcvrPortable)
            {
                statusStrip.Children.Add(MakeStatusChip("Portable Install:", validCount > 0 ? CurrentVersionTag : "App missing", validCount > 0 ? "GreenBrush" : "AmberBrush"));
            }
            else
            {
                statusStrip.Children.Add(MakeStatusChip("Installed Builds:", validCount > 0 ? $"{validCount} tracked" : "Not built yet", validCount > 0 ? "GreenBrush" : "AmberBrush"));
            }

            var variantLabel = pcvrAssets?.Variants.ActiveDisplayName ?? "Not installed";
            var variantDot = pcvrAssets?.Variants.AnyInstalled == true ? "GreenBrush" : "AmberBrush";
            statusStrip.Children.Add(MakeClickableStatusChip("Base Assets:", variantLabel, variantDot, () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Appearance)));

            var upStatus = pcvrAssets?.Upstate;
            var upLabel = upStatus is { Installed: true, Enabled: true } ? "Upstate Liberty"
                : upStatus is { Installed: true } ? "Stock" : "Not installed";
            var upDot = upStatus is { Installed: true, Enabled: true } ? "GreenBrush" : "AmberBrush";
            statusStrip.Children.Add(MakeClickableStatusChip("Mode:", upLabel, upDot, () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Appearance)));
        }
        else
        {
            var effectiveSourceDir = vm.EffectiveStandaloneSourceDirectory;
            var (sourceCode, sourceName) = effectiveSourceDir is not null
                ? Workflows.TryReadSourceKitVersion(effectiveSourceDir)
                : (0, "");
            var refreshBtn = MakeAsyncButton("↻ Refresh Headset", RefreshStandaloneHeadsetAsync, "accent");
            refreshBtn.MinHeight = 32;
            refreshBtn.Padding = new Thickness(12, 5);
            refreshBtn.Margin = new Thickness(0, 0, 8, 8);
            refreshBtn.IsEnabled = !IsBusy;
            ToolTip.SetTip(refreshBtn, "Inspect connected headset model, installed APK version, PC/Xbox variants, active asset config, and Upstate Liberty status.");
            statusStrip.Children.Add(refreshBtn);

            var headsetText = standaloneHeadsetSummary ?? "Not checked — press Refresh";
            var isConnected = standaloneHeadsetState is not null;
            var isDowngrade = isConnected && standaloneInstalledApk is not null && sourceCode > 0 && sourceCode < standaloneInstalledApk.VersionCode;
            var headsetDot = isDowngrade ? "FailedBrush" : isConnected ? "GreenBrush" : "AmberBrush";
            statusStrip.Children.Add(MakeStatusChip("Headset:", headsetText, headsetDot));
            var sourceLabel = effectiveSourceDir is null
                ? "Not downloaded yet"
                : string.IsNullOrWhiteSpace(sourceName) ? ReleaseInstallers.DefaultReleaseTag(effectiveSourceDir) : sourceName;
            statusStrip.Children.Add(MakeClickableStatusChip("Source Kit:", sourceLabel, effectiveSourceDir is null ? "AmberBrush" : "CyanBrush",
                () => { buildOptions.Target = GameTarget.Quest; NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall); }));
            if (isDowngrade && standaloneInstalledApk is not null)
            {
                statusStrip.Children.Add(MakeStatusChip("Downgrade Blocked:", $"Headset has {standaloneInstalledApk.VersionName} (newer than {sourceName})", "FailedBrush"));
            }
        }

        var preLaunchCard = BuildHomePreLaunchCard(isPcvr, pcvrAssets);

        var leftCol = VStack(12, targetBadge, headline, subtitle, statusStrip, preLaunchCard);
        leftCol.VerticalAlignment = VerticalAlignment.Center;

        // Right Quick Access Card (identical size across all modes)
        var channelText = IsReleaseManaged
            ? $"GitHub Releases (≥ {ReleaseUpdateChecker.MinimumLauncherTag})"
            : settings.UpdateChannel == UpdateChannel.BleedingEdge ? "Bleeding Edge (main)" : $"Tagged (≥ {ReleaseUpdateChecker.MinimumLauncherTag})";
        var qaHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        qaHeader.Children.Add(Copy("QUICK ACCESS", "section"));
        var chanLabel = Copy(IsReleaseManaged ? "Releases: " + channelText : "Channel: " + channelText, "dim");
        Grid.SetColumn(chanLabel, 1);
        qaHeader.Children.Add(chanLabel);

        var qaGrid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,*"),
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto"),
            ColumnSpacing = 10,
            RowSpacing = 10
        };
        var updateTileSub = AvailableUpdateBannerText() ?? (IsReleaseManaged ? "Check GitHub Releases" : "Check GitHub tags / main");
        if (IsPcvrPortable)
        {
            AddQuickTile(qaGrid, 0, 0, "Appearance & Assets",
                pcvrAssets?.TriPack.Installed == true ? "PC / Xbox, Upstate & Tri-Pack III" : "PC / Xbox & Upstate Liberty",
                ConfigSection.Appearance);
            AddQuickTile(qaGrid, 0, 1, "Curated Mods", "Install Upstate Liberty & Tri-Pack", ConfigSection.Mods);
            AddQuickTile(qaGrid, 1, 0, "Transfer & Saves", "PCVR save slots & ZIP backups", ConfigSection.TransferSaves);
            AddQuickTile(qaGrid, 1, 1, "Version & Update", updateTileSub, ConfigSection.Update);
            AddQuickTile(qaGrid, 2, 0, "Diagnostics", "OpenXR, Vulkan & logs", ConfigSection.Diagnostics);
            AddQuickTile(qaGrid, 2, 1, "Settings", "Game assets & install folders", ConfigSection.Settings);
        }
        else if (IsStandaloneOnly)
        {
            AddQuickTile(qaGrid, 0, 0, "Appearance & Assets", "PC / Xbox, ASTC & Upstate", ConfigSection.Appearance);
            AddQuickTile(qaGrid, 0, 1, "Curated Mods", "Headset Upstate Liberty", ConfigSection.Mods);
            AddQuickTile(qaGrid, 1, 0, "Manage Music", "Custom headset radio playlists", ConfigSection.ManageMusic);
            AddQuickTile(qaGrid, 1, 1, "Transfer & Saves", "Headset saves & ZIP backups", ConfigSection.TransferSaves);
            AddQuickTile(qaGrid, 2, 0, "Version & Update", updateTileSub, ConfigSection.Update);
            if (HasSourceKit)
                AddQuickTile(qaGrid, 2, 1, "Build & Deploy", "Rebuild & deploy APK via USB", ConfigSection.BuildAndInstall);
            else
                AddQuickTile(qaGrid, 2, 1, "Settings", "Game assets & ADB tools", ConfigSection.Settings);
        }
        else
        {
            AddQuickTile(qaGrid, 0, 0, "Appearance & Assets",
                isPcvr && pcvrAssets?.TriPack.Installed == true ? "PC / Xbox, Upstate & Tri-Pack III" : "PC / Xbox, Upstate & textures",
                ConfigSection.Appearance);
            AddQuickTile(qaGrid, 0, 1, "Curated Mods", "Install Upstate Liberty & Tri-Pack", ConfigSection.Mods);
            AddQuickTile(qaGrid, 1, 0, "Transfer & Saves", "ZIP backup & headset sync", ConfigSection.TransferSaves);
            AddQuickTile(qaGrid, 1, 1, "Manage Music", "Custom radio playlists", ConfigSection.ManageMusic);
            AddQuickTile(qaGrid, 2, 0, "Version & Update", updateTileSub, ConfigSection.Update);
            AddQuickTile(qaGrid, 2, 1, "Diagnostics", "OpenXR, Vulkan & logs", ConfigSection.Diagnostics);
        }

        var quickCard = Card(VStack(14, qaHeader, qaGrid));
        quickCard.VerticalAlignment = VerticalAlignment.Center;

        Grid.SetColumn(leftCol, 0);
        Grid.SetColumn(quickCard, 1);
        heroGrid.Children.Add(leftCol);
        heroGrid.Children.Add(quickCard);
        heroHost.Children.Add(heroGrid);

        // 3. BOTTOM BAR
        var bottomBar = new Border
        {
            Background = BrushRes("SideBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(0, 1, 0, 0),
            Padding = new Thickness(24, 14)
        };
        var bottomGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };

        Control leftCorner;
        if (IsFullMode)
        {
            var editorInfo = AuxiliaryBuildDetector.DetectVehicleEditor(settings, settings.Actions.GetValueOrDefault(ManagerAction.BuildVehicleEditor));
            var renderDebugInfo = AuxiliaryBuildDetector.DetectRenderDebug(settings, PcvrWorkflow.HostTarget, selectedBuildDir);

            var editorBtn = MakeToolCornerButton("Vehicle Editor", editorInfo.IsBuilt, () => _ = LaunchOrBuildVehicleEditorAsync());
            var renderDebugBtn = MakeToolCornerButton("Renderer Debug", renderDebugInfo.IsBuilt, () => _ = LaunchOrBuildRenderDebugAsync());
            editorBtn.IsEnabled = !IsBusy;
            renderDebugBtn.IsEnabled = !IsBusy;
            leftCorner = HStack(10, editorBtn, renderDebugBtn);
        }
        else if ((IsPcvrPortable || IsInstalled) && !string.IsNullOrWhiteSpace(profile.InstallRoot))
        {
            var openInstallBtn = MakeButton("Open Install Folder", () => OpenLocalFolder(profile.InstallRoot));
            openInstallBtn.MinHeight = 38;
            var pathNote = Copy(profile.InstallRoot, "dim");
            pathNote.VerticalAlignment = VerticalAlignment.Center;
            leftCorner = HStack(12, openInstallBtn, pathNote);
        }
        else
        {
            var hsNote = Copy(
                HasSourceKit ? $"Companion workplace: {settings.Workplace}" : "Standalone Headset Companion · USB ADB tools",
                "dim");
            hsNote.VerticalAlignment = VerticalAlignment.Center;
            leftCorner = hsNote;
        }
        leftCorner.VerticalAlignment = VerticalAlignment.Center;

        var rightControls = HStack(10);
        rightControls.VerticalAlignment = VerticalAlignment.Center;

        if (isPcvr)
        {
            var validBuilds = discoveredBuilds.Where(b => b.Error is null).ToList();
            if (IsFullMode)
            {
                var buildBtn = MakeAsyncButton("Build", () => StartBuildFromCurrentOptionsAsync(fromLauncherHome: true));
                buildBtn.MinWidth = 92;
                buildBtn.MinHeight = 42;
                buildBtn.IsEnabled = !IsBusy;
                rightControls.Children.Add(buildBtn);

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
                rightControls.Children.Add(versionCombo);
            }

            if (IsInstalled && validBuilds.Count == 0)
            {
                var installPcvrBtn = MakeButton("Install PCVR…", () =>
                {
                    buildOptions.Target = profile.DesktopTarget;
                    NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall);
                }, "accent");
                installPcvrBtn.MinWidth = 176;
                installPcvrBtn.MinHeight = 42;
                installPcvrBtn.FontSize = 15;
                installPcvrBtn.IsEnabled = !IsBusy;
                rightControls.Children.Add(installPcvrBtn);
            }
            else
            {
                var playBtn = MakeAsyncButton("▶  Play", LaunchSelectedPcvrAsync, "accent");
                playBtn.MinWidth = (IsPcvrPortable || IsInstalled) ? 188 : 148;
                playBtn.MinHeight = 42;
                playBtn.FontSize = 15;
                playBtn.IsEnabled = !IsBusy && validBuilds.Count > 0;
                rightControls.Children.Add(playBtn);
            }
        }
        else
        {
            if (IsInstalled && !HasSourceKit)
            {
                var setupStandaloneBtn = MakeButton("Setup Standalone Release…", () =>
                {
                    buildOptions.Target = GameTarget.Quest;
                    NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall);
                }, "amber");
                setupStandaloneBtn.MinWidth = 210;
                setupStandaloneBtn.MinHeight = 42;
                setupStandaloneBtn.FontSize = 14;
                setupStandaloneBtn.IsEnabled = !IsBusy;
                rightControls.Children.Add(setupStandaloneBtn);
            }
            else if (HasSourceKit || IsFullMode)
            {
                var effectiveRepo = vm.EffectiveStandaloneSourceDirectory ?? settings.Repository;
                var buildBtn = MakeAsyncButton("Build", () => StartBuildFromCurrentOptionsAsync(fromLauncherHome: true));
                buildBtn.MinWidth = 92;
                buildBtn.MinHeight = 42;
                buildBtn.IsEnabled = !IsBusy;
                rightControls.Children.Add(buildBtn);

                var apkCombo = new ComboBox
                {
                    Width = 250,
                    MinHeight = 42,
                    VerticalContentAlignment = VerticalAlignment.Center,
                    IsEnabled = !IsBusy
                };
                var tag = profile.StandalonePaths is { } sp
                    ? (ReleaseSourceManager.ReadInstalledSourceTag(sp) ?? CurrentVersionTag)
                    : CurrentVersionTag;
                apkCombo.Items.Add($"Standalone APK — {tag} (Debug)");
                apkCombo.Items.Add($"Standalone APK — {tag} (Release signed)");
                apkCombo.SelectedIndex = standaloneReleaseSigning ? 1 : 0;
                apkCombo.SelectionChanged += (_, _) =>
                {
                    standaloneReleaseSigning = apkCombo.SelectedIndex == 1;
                    buildOptions.Release = standaloneReleaseSigning;
                };

                var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(effectiveRepo);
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
            else
            {
                var refreshBottom = MakeAsyncButton("↻ Refresh Headset", RefreshStandaloneHeadsetAsync, "accent");
                refreshBottom.MinWidth = 180;
                refreshBottom.MinHeight = 42;
                refreshBottom.IsEnabled = !IsBusy;
                rightControls.Children.Add(refreshBottom);
            }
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

    private Border BuildHomePreLaunchCard(bool isPcvr, PcvrAssetState? pcvrAssets)
    {
        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(Copy("PRE-LAUNCH ASSETS & MODE", "section"));
        var openAppearance = MakeButton(
            isPcvr ? "Appearance & Tri-Pack →" : "Full Appearance →",
            () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Appearance));
        openAppearance.Padding = new Thickness(10, 4);
        openAppearance.MinHeight = 28;
        openAppearance.FontSize = 11.5;
        openAppearance.IsEnabled = !IsBusy;
        Grid.SetColumn(openAppearance, 1);
        header.Children.Add(openAppearance);

        // Row 1: Base Game Assets (PC Classic vs Original Xbox)
        var variants = isPcvr ? pcvrAssets?.Variants : standaloneHeadsetState?.Variants;
        var baseSummary = isPcvr
            ? (variants?.InstalledSummary ?? "PCVR data not prepared yet")
            : (standaloneHeadsetState is null
                ? "Press Refresh Headset to inspect installed variants"
                : standaloneHeadsetState.Variants.InstalledSummary);

        var pcActive = variants?.ActiveVariant == "pc";
        var xboxActive = variants?.ActiveVariant == "xbox";
        var pcInstalled = variants?.PcInstalled == true;
        var xboxInstalled = variants?.XboxInstalled == true;

        var pcBtn = MakeAsyncButton("PC Classic",
            () => pcActive ? Task.CompletedTask : (isPcvr ? SwitchPcvrVariantAsync("pc") : SwitchHeadsetVariantAsync("pc")),
            pcActive ? "tab-active" : "tab-idle");
        pcBtn.IsEnabled = !IsBusy && pcInstalled;
        ToolTip.SetTip(pcBtn, pcInstalled
            ? (pcActive ? "PC Classic is currently active." : "Switch pre-launch base assets to PC Classic.")
            : (isPcvr ? "PC Classic variant is not installed. Install it under Build & Install." : "Connect headset & Refresh, or install PC Classic variant under Build & Install."));

        var xboxBtn = MakeAsyncButton("Original Xbox",
            () => xboxActive ? Task.CompletedTask : (isPcvr ? SwitchPcvrVariantAsync("xbox") : SwitchHeadsetVariantAsync("xbox")),
            xboxActive ? "tab-active" : "tab-idle");
        xboxBtn.IsEnabled = !IsBusy && xboxInstalled;
        ToolTip.SetTip(xboxBtn, xboxInstalled
            ? (xboxActive ? "Original Xbox is currently active." : "Switch pre-launch base assets to Original Xbox.")
            : (isPcvr ? "Original Xbox variant is not installed. Install it under Build & Install." : "Connect headset & Refresh, or install Original Xbox variant under Build & Install."));

        var variantRow = BuildPreLaunchRow("Base Assets", baseSummary, MakeEqualSegmentedBox(pcBtn, xboxBtn));

        // Row 2: Game Mode (Stock non-Upstate vs Upstate Liberty)
        var upStatus = isPcvr ? pcvrAssets?.Upstate : standaloneHeadsetState?.Upstate;
        var upInstalled = upStatus?.Installed == true;
        var upEnabled = upStatus is { Installed: true, Enabled: true };
        var upSupported = upStatus?.Supported == true;
        var hasModeState = isPcvr || standaloneHeadsetState is not null;
        var modeSummary = !isPcvr && standaloneHeadsetState is null
            ? "Press Refresh Headset to inspect Upstate Liberty"
            : upEnabled
                ? "Upstate Liberty v1.1.2 active (separate saves)"
                : upInstalled
                    ? (upSupported ? "Stock (Non-Upstate) active · Upstate installed" : "Stock active · Upstate runtime support required")
                    : "Stock (Non-Upstate) · Upstate Liberty not installed";

        var stockActive = hasModeState && !upEnabled;
        var stockBtn = MakeAsyncButton("Stock",
            () => !upEnabled ? Task.CompletedTask : (isPcvr ? SwitchPcvrUpstateAsync(false) : SwitchHeadsetUpstateAsync(false)),
            stockActive ? "tab-active" : "tab-idle");
        stockBtn.IsEnabled = !IsBusy && hasModeState;
        ToolTip.SetTip(stockBtn, upEnabled ? "Switch back to Stock (Non-Upstate Liberty) before launching." : "Stock (Non-Upstate) mode is already active.");

        var upBtn = MakeAsyncButton("Upstate Liberty",
            () => upEnabled ? Task.CompletedTask : (isPcvr ? SwitchPcvrUpstateAsync(true) : SwitchHeadsetUpstateAsync(true)),
            upEnabled ? "tab-active" : "tab-idle");
        upBtn.IsEnabled = !IsBusy && upInstalled && upSupported;
        ToolTip.SetTip(upBtn, upEnabled
            ? "Upstate Liberty is currently active."
            : !upInstalled
                ? "Install Upstate Liberty in Mods to enable."
                : !upSupported
                    ? "Rebuild/update engine with Upstate Liberty support first."
                    : "Switch to Upstate Liberty v1.1.2 before launching.");

        var modeRow = BuildPreLaunchRow("Game Mode", modeSummary, MakeEqualSegmentedBox(stockBtn, upBtn));

        // Row 3: Tri-Pack III (PCVR) / Texture Format (Standalone Headset)
        Grid row3;
        if (isPcvr)
        {
            var tri = pcvrAssets?.TriPack;
            var triInstalled = tri?.Installed == true;
            var triSummary = !OperatingSystem.IsWindows()
                ? "Tri-Pack III visual pack is Windows PCVR only"
                : !triInstalled
                    ? "Not installed (install from Curated Mods)"
                    : variants?.ActiveVariant == "xbox"
                        ? $"Installed ({tri!.ActivePackCount}/{tri.AvailablePackCount} enabled) · applies to PC Classic"
                        : $"Installed · {tri!.ActivePackCount} of {tri.AvailablePackCount} HD packs enabled";

            var triAction = triInstalled
                ? MakeButton("Configure Tri-Pack →", () => NavigateToAppearance(AppearanceTab.TriPack, PcvrWorkflow.HostTarget))
                : MakeButton("Install in Mods →", () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Mods));
            triAction.Width = PreLaunchControlWidth;
            triAction.Height = PreLaunchControlHeight;
            triAction.MinHeight = PreLaunchControlHeight;
            triAction.Padding = new Thickness(10, 4);
            triAction.HorizontalContentAlignment = HorizontalAlignment.Center;
            triAction.VerticalContentAlignment = VerticalAlignment.Center;
            triAction.IsEnabled = !IsBusy && (OperatingSystem.IsWindows() || !triInstalled);

            row3 = BuildPreLaunchRow("Tri-Pack III", triSummary, triAction);
        }
        else
        {
            var hs = standaloneHeadsetState;
            var astcAvail = hs?.AstcAvailableForActive == true;
            var astcOn = hs is not null && astcAvail && hs.AstcRequested;
            var texSummary = hs is null
                ? "Press Refresh Headset to check ASTC texture cache"
                : !astcAvail
                    ? "Original textures (no ASTC cache for active variant)"
                    : astcOn ? "ASTC texture cache enabled (default)" : "Original textures (ASTC cache available)";

            var origActive = hs is not null && !astcOn;
            var origTexBtn = MakeAsyncButton("Original",
                () => !astcOn ? Task.CompletedTask : SwitchHeadsetAstcAsync(false),
                origActive ? "tab-active" : "tab-idle");
            origTexBtn.IsEnabled = !IsBusy && hs is not null;

            var astcTexBtn = MakeAsyncButton("ASTC Cache",
                () => astcOn ? Task.CompletedTask : SwitchHeadsetAstcAsync(true),
                astcOn ? "tab-active" : "tab-idle");
            astcTexBtn.IsEnabled = !IsBusy && hs is not null && astcAvail;

            row3 = BuildPreLaunchRow("Headset Textures", texSummary, MakeEqualSegmentedBox(origTexBtn, astcTexBtn));
        }

        var card = Card(VStack(10,
            header,
            new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 },
            variantRow,
            modeRow,
            row3));
        card.MinHeight = 196;
        return card;
    }

    private const double PreLaunchControlWidth = 276;
    private const double PreLaunchControlHeight = 38;

    private Border MakeEqualSegmentedBox(Button leftBtn, Button rightBtn)
    {
        foreach (var b in new[] { leftBtn, rightBtn })
        {
            b.HorizontalAlignment = HorizontalAlignment.Stretch;
            b.VerticalAlignment = VerticalAlignment.Stretch;
            b.HorizontalContentAlignment = HorizontalAlignment.Center;
            b.VerticalContentAlignment = VerticalAlignment.Center;
            b.MinHeight = 30;
            b.Padding = new Thickness(8, 4);
        }
        var grid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,*"),
            ColumnSpacing = 4
        };
        Grid.SetColumn(leftBtn, 0);
        Grid.SetColumn(rightBtn, 1);
        grid.Children.Add(leftBtn);
        grid.Children.Add(rightBtn);

        return new Border
        {
            Width = PreLaunchControlWidth,
            Height = PreLaunchControlHeight,
            Background = BrushRes("InputAutoBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(3),
            Child = grid
        };
    }

    private Grid BuildPreLaunchRow(string label, string summary, Control rightControl)
    {
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        var left = VStack(1,
            new TextBlock { Text = label, FontSize = 12.5, LineHeight = 16, FontWeight = Avalonia.Media.FontWeight.SemiBold, Foreground = BrushRes("CreamBrush") },
            new TextBlock { Text = summary, FontSize = 11.5, LineHeight = 15, Foreground = BrushRes("MutedBrush"), TextTrimming = TextTrimming.CharacterEllipsis });
        left.VerticalAlignment = VerticalAlignment.Center;
        rightControl.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(left, 0);
        Grid.SetColumn(rightControl, 1);
        grid.Children.Add(left);
        grid.Children.Add(rightControl);
        return grid;
    }

    private Border MakeSegmentedBox(params Control[] buttons) => new()
    {
        Background = BrushRes("InputAutoBrush"),
        BorderBrush = BrushRes("LineBrush"),
        BorderThickness = new Thickness(1),
        CornerRadius = new CornerRadius(8),
        Padding = new Thickness(3),
        Child = HStack(4, buttons)
    };

    private PcvrAssetState? TryInspectPcvrAssets()
    {
        try { return PreLaunchAssets.InspectPcvr(settings, PcvrWorkflow.HostTarget, selectedBuildDir); }
        catch (Exception) { return null; }
    }

    private ModStatus? TryReadPcvrUpstateStatus()
    {
        try
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            return PcvrMods.Status(paths, CuratedMods.Upstate);
        }
        catch (Exception) { return null; }
    }

    private async Task SwitchPcvrVariantAsync(string variant)
    {
        try
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            PreLaunchAssets.SetPcvrVariant(paths, variant);
            RefreshPcvrAssetState();
            var label = variant == "xbox" ? "Original Xbox" : "PC Classic";
            appearanceStatusBanner = $"PCVR base assets switched to {label}.";
            ShowQuickNotice("Pre-Launch Assets", appearanceStatusBanner, isError: false);
            Render();
        }
        catch (Exception ex)
        {
            appearanceStatusBanner = "Could not switch base assets: " + ex.Message;
            ShowQuickNotice("Pre-Launch Assets", appearanceStatusBanner, isError: true);
            Render();
        }
        await Task.CompletedTask;
    }

    private async Task SwitchPcvrUpstateAsync(bool enable)
    {
        try
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            PreLaunchAssets.SetPcvrUpstate(paths, enable, CancellationToken.None);
            saveProfile = SaveTransfer.ActivePcvrSaveProfile(settings, PcvrWorkflow.HostTarget);
            RefreshPcvrAssetState();
            appearanceStatusBanner = enable
                ? "PCVR switched to Upstate Liberty v1.1.2."
                : "PCVR switched to Stock (Non-Upstate) mode.";
            ShowQuickNotice("Game Mode", appearanceStatusBanner, isError: false);
            Render();
        }
        catch (Exception ex)
        {
            appearanceStatusBanner = "Could not change Upstate Liberty mode: " + ex.Message;
            ShowQuickNotice("Game Mode", appearanceStatusBanner, isError: true);
            Render();
        }
        await Task.CompletedTask;
    }

    private async Task RefreshStandaloneHeadsetAsync()
    {
        await RunBackgroundWorkAsync("Refreshing Standalone Headset", async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb();
            if (adb is null)
            {
                standaloneHeadsetState = null;
                standaloneHeadsetModel = null;
                standaloneInstalledApk = null;
                standaloneHeadsetSummary = "ADB not found";
                cachedQuestUpstateStatus = null;
                log.Write("ADB is not configured or installed yet.");
                return;
            }
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true);
            if (device is null)
            {
                standaloneHeadsetState = null;
                standaloneHeadsetModel = null;
                standaloneInstalledApk = null;
                standaloneHeadsetSummary = "No authorized headset connected";
                cachedQuestUpstateStatus = null;
                log.Write(standaloneHeadsetSummary);
                return;
            }

            var state = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            ApplyHeadsetAssetState(state, log);
        });
    }

    private async Task SwitchHeadsetVariantAsync(string variant)
    {
        var label = variant == "xbox" ? "Original Xbox" : "PC Classic";
        await RunBackgroundWorkAsync($"Switching Headset Base Assets to {label}", async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb()
                ?? throw new IOException("ADB is not configured or installed yet.");
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true)
                ?? throw new IOException("No authorized standalone headset connected.");

            await PreLaunchAssets.SetHeadsetVariantAsync(device, variant, token);
            log.Write($"Updated headset vr_settings.ini to {label}.");
            var state = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            ApplyHeadsetAssetState(state, log);
            appearanceStatusBanner = $"Headset base assets switched to {state.Variants.ActiveDisplayName}.";
        });
    }

    private async Task SwitchHeadsetUpstateAsync(bool enable)
    {
        var title = enable ? "Enabling Upstate Liberty on Headset" : "Switching Headset to Stock Mode";
        await RunBackgroundWorkAsync(title, async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb()
                ?? throw new IOException("ADB is not configured or installed yet.");
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true)
                ?? throw new IOException("No authorized standalone headset connected.");

            await PreLaunchAssets.SetHeadsetUpstateAsync(device, settings, runner, log, enable, token);
            var state = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            ApplyHeadsetAssetState(state, log);
            appearanceStatusBanner = state.Upstate.Enabled
                ? "Headset switched to Upstate Liberty v1.1.2."
                : "Headset switched to Stock (Non-Upstate) mode.";
        });
    }

    private async Task SwitchHeadsetAstcAsync(bool enableAstc)
    {
        var label = enableAstc ? "ASTC Cache" : "Original";
        await RunBackgroundWorkAsync($"Setting Headset Texture Format to {label}", async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb()
                ?? throw new IOException("ADB is not configured or installed yet.");
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true)
                ?? throw new IOException("No authorized standalone headset connected.");

            await PreLaunchAssets.SetHeadsetAstcAsync(device, enableAstc, token);
            log.Write($"Updated headset texture format preference to {label}.");
            var state = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            ApplyHeadsetAssetState(state, log);
            appearanceStatusBanner = $"Headset texture format set to {(state.AstcRequested ? "ASTC Cache" : "Original")}.";
        });
    }

    private void ApplyHeadsetAssetState(HeadsetAssetState state, PrivateLog log) =>
        vm.ApplyHeadsetAssetState(state, log);

    private void ShowQuickNotice(string title, string message, bool isError) =>
        vm.Activity.ShowNotice(title, message, isError);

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
            vm.Activity.ShowNotice(friendlyName, $"Launched {System.IO.Path.GetFileName(executablePath)}.", isError: false);
        }
        catch (Exception ex)
        {
            vm.Activity.ShowNotice(friendlyName, "Could not launch: " + ex.Message, isError: true);
        }
    }
}
