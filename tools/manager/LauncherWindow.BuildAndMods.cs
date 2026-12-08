using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    private Control BuildInstallPage()
    {
        if (IsStandaloneOnly)
            buildOptions.Target = GameTarget.Quest;
        var isPcvr = buildOptions.Target is GameTarget.WindowsPcvr or GameTarget.LinuxPcvr;

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(VStack(4,
            Copy(IsStandaloneOnly ? "Build & Deploy APK" : "Build & Install", "heading"),
            Copy(IsStandaloneOnly
                ? "Compile the standalone Android ARM64 APK locally and deploy to your connected Quest 3, Quest 2, or Pico 4 / 4 Pro over USB ADB."
                : "Compile Liberty City VR from source and prepare selected game variants. PCVR app, data, saves, and desktop SDL3/FFmpeg dependencies are managed automatically.", "caption")));
        var runBuildBtn = MakeAsyncButton(IsStandaloneOnly ? "Build & Deploy" : "Build & Install", () => StartBuildFromCurrentOptionsAsync(fromLauncherHome: false), "accent");
        runBuildBtn.VerticalAlignment = VerticalAlignment.Center;
        runBuildBtn.IsEnabled = !IsBusy;
        Grid.SetColumn(runBuildBtn, 1);
        header.Children.Add(runBuildBtn);

        // Target Platform selector (hidden in StandaloneHeadset mode)
        Border? targetCard = null;
        if (IsFullMode)
        {
            var targetGrid = new Grid
            {
                ColumnDefinitions = new ColumnDefinitions("*,*,*"),
                ColumnSpacing = 10
            };
            AddBuildTargetCard(targetGrid, 0, GameTarget.WindowsPcvr, "Windows PCVR", "Native x64 OpenXR + Vulkan");
            AddBuildTargetCard(targetGrid, 1, GameTarget.LinuxPcvr, "Linux PCVR", "Experimental x64 OpenXR");
            AddBuildTargetCard(targetGrid, 2, GameTarget.Quest, "Standalone VR", "Quest 3 / Quest 2 / Pico 4");
            targetCard = Card(VStack(10, Copy("TARGET PLATFORM", "section"), targetGrid));
        }

        // Build Options card (GPU/Audio tests and PCVR app/data/saves/deps prefix completely hidden!)
        var optionsPanel = VStack(10, Copy("BUILD OPTIONS", "section"));
        if (isPcvr)
        {
            var buildOnly = new CheckBox
            {
                Content = "Build only (skip local installation and variant preparation)",
                IsChecked = buildOptions.PcvrBuildOnly
            };
            var shortcut = new CheckBox
            {
                Content = "Create / update desktop shortcut to current build",
                IsChecked = buildOptions.PcvrDesktopShortcut,
                IsEnabled = !buildOptions.PcvrBuildOnly
            };
            var renderDebug = new CheckBox
            {
                Content = "Also build Renderer Debug Viewer (slower build)",
                IsChecked = buildOptions.PcvrBuildRenderDebug
            };
            buildOnly.IsCheckedChanged += (_, _) =>
            {
                buildOptions.PcvrBuildOnly = buildOnly.IsChecked == true;
                shortcut.IsEnabled = !buildOptions.PcvrBuildOnly;
            };
            shortcut.IsCheckedChanged += (_, _) => buildOptions.PcvrDesktopShortcut = shortcut.IsChecked == true;
            renderDebug.IsCheckedChanged += (_, _) => buildOptions.PcvrBuildRenderDebug = renderDebug.IsChecked == true;

            optionsPanel.Children.Add(buildOnly);
            optionsPanel.Children.Add(shortcut);
            optionsPanel.Children.Add(renderDebug);
            optionsPanel.Children.Add(Copy("App, data, saves, and desktop SDL3/FFmpeg prefix are handled automatically. Vulkan GPU & audio test suites are available via LibertyCli.", "dim"));
        }
        else
        {
            var buildOnly = new CheckBox { Content = "Build only (skip ADB headset installation)", IsChecked = buildOptions.BuildOnly };
            var release = new CheckBox { Content = "Release APK (requires your local signing configuration)", IsChecked = buildOptions.Release };
            var inGameUpdate = new CheckBox { Content = "Check for new GitHub releases in-game (adds Android Internet permission)", IsChecked = buildOptions.EnableStandaloneUpdateCheck };
            var convertRadio = new CheckBox { Content = "Convert and compress PC radio stations to AAC-LC / M4A (requires FFmpeg)", IsChecked = buildOptions.ConvertRadioStations };
            var astc = new CheckBox { Content = "Cache ASTC textures for standalone headset (Arm astcenc)", IsChecked = buildOptions.CacheAstcTextures };
            var licenses = new CheckBox { Content = "I accept Google’s Android SDK license terms (developer.android.com/studio/terms)", IsChecked = buildOptions.AcceptSdkLicenses };

            buildOnly.IsCheckedChanged += (_, _) => buildOptions.BuildOnly = buildOnly.IsChecked == true;
            release.IsCheckedChanged += (_, _) => buildOptions.Release = release.IsChecked == true;
            inGameUpdate.IsCheckedChanged += (_, _) => buildOptions.EnableStandaloneUpdateCheck = inGameUpdate.IsChecked == true;
            convertRadio.IsCheckedChanged += (_, _) => buildOptions.ConvertRadioStations = convertRadio.IsChecked == true;
            astc.IsCheckedChanged += (_, _) => buildOptions.CacheAstcTextures = astc.IsChecked == true;
            licenses.IsCheckedChanged += (_, _) => buildOptions.AcceptSdkLicenses = licenses.IsChecked == true;

            optionsPanel.Children.Add(buildOnly);
            optionsPanel.Children.Add(release);
            optionsPanel.Children.Add(inGameUpdate);
            optionsPanel.Children.Add(convertRadio);
            optionsPanel.Children.Add(astc);
            optionsPanel.Children.Add(licenses);
        }

        // Game Data Variants card (paths configured in Settings; invalid/missing redirects to Settings in red)
        var variantGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 12 };

        var pcCb = new CheckBox { Content = "Install PC Variant", IsChecked = VariantInstaller.WantsPc(buildOptions), FontWeight = Avalonia.Media.FontWeight.SemiBold };
        pcCb.IsCheckedChanged += (_, _) => { buildOptions.InstallPcVariant = pcCb.IsChecked == true; buildOptions.CopyGameData = false; buildOptions.PcvrPrepareData = false; };
        var pcStatusText = string.IsNullOrWhiteSpace(settings.GameDirectory)
            ? "Not configured — set in Settings → Game Assets"
            : settings.GameDirectory;
        var pcCard = Card(VStack(6, pcCb, Copy(pcStatusText, string.IsNullOrWhiteSpace(settings.GameDirectory) ? "dim" : "caption")), "card-subtle");

        var xboxCb = new CheckBox { Content = "Install Original Xbox Variant", IsChecked = buildOptions.InstallXboxVariant, FontWeight = Avalonia.Media.FontWeight.SemiBold };
        xboxCb.IsCheckedChanged += (_, _) => { buildOptions.InstallXboxVariant = xboxCb.IsChecked == true; Render(); };
        var xboxIso = !string.IsNullOrWhiteSpace(settings.XboxIsoPath) ? settings.XboxIsoPath : buildOptions.XboxIsoPath;
        var xboxStatusText = string.IsNullOrWhiteSpace(xboxIso)
            ? "Not configured — set in Settings → Game Assets"
            : xboxIso;
        var xboxContent = VStack(6, xboxCb, Copy(xboxStatusText, string.IsNullOrWhiteSpace(xboxIso) ? "dim" : "caption"));
        if (buildOptions.InstallXboxVariant)
        {
            var unverified = new CheckBox
            {
                Content = "Allow unverified US Xbox ISO for this import",
                IsChecked = buildOptions.AllowUnverifiedXboxIso
            };
            unverified.IsCheckedChanged += (_, _) => buildOptions.AllowUnverifiedXboxIso = unverified.IsChecked == true;
            xboxContent.Children.Add(unverified);
        }
        var xboxCard = Card(xboxContent, "card-subtle");

        Grid.SetColumn(pcCard, 0);
        Grid.SetColumn(xboxCard, 1);
        variantGrid.Children.Add(pcCard);
        variantGrid.Children.Add(xboxCard);

        var forceCb = new CheckBox
        {
            Content = "Force reinstall selected variants (skip existing file verification)",
            IsChecked = buildOptions.ForceReinstallAssets
        };
        forceCb.IsCheckedChanged += (_, _) => buildOptions.ForceReinstallAssets = forceCb.IsChecked == true;

        var variantHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        variantHeader.Children.Add(Copy("GAME DATA VARIANTS", "section"));
        var editAssetsBtn = MakeButton("Edit Game Assets in Settings →", () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.Settings));
        editAssetsBtn.MinHeight = 30;
        editAssetsBtn.Padding = new Thickness(10, 4);
        Grid.SetColumn(editAssetsBtn, 1);
        variantHeader.Children.Add(editAssetsBtn);

        var variantsCard = Card(VStack(10, variantHeader, variantGrid, forceCb,
            Copy("If a selected variant’s source path is missing or invalid when you build, the Launcher will automatically jump to Settings and highlight the required Game Asset(s).", "dim")));

        var buildPage = VStack(16, header);
        if (targetCard is not null) buildPage.Children.Add(targetCard);
        buildPage.Children.Add(Card(optionsPanel));
        buildPage.Children.Add(variantsCard);
        return buildPage;
    }

    private void AddBuildTargetCard(Grid grid, int col, GameTarget target, string title, string subtitle)
    {
        var active = buildOptions.Target == target;
        var btn = new Button
        {
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Left,
            Padding = new Thickness(14, 10),
            Classes = { active ? "tab-active" : "tab-idle" },
            Content = VStack(3,
                new TextBlock { Text = title, FontWeight = Avalonia.Media.FontWeight.Bold, FontSize = 14 },
                new TextBlock { Text = subtitle, FontSize = 12, Foreground = BrushRes("MutedBrush") })
        };
        btn.Click += (_, _) =>
        {
            if (buildOptions.Target == target) return;
            buildOptions.Target = target;
            Render();
        };
        Grid.SetColumn(btn, col);
        grid.Children.Add(btn);
    }

    private async Task StartBuildFromCurrentOptionsAsync(bool fromLauncherHome, GameTarget? forceTarget = null)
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

        // Pre-flight APK downgrade check directly in the Launcher before even starting Gradle/build work!
        if (effectiveTarget == GameTarget.Quest && !opts.BuildOnly && standaloneInstalledApk is not null)
        {
            var (sourceCode, sourceName) = Workflows.TryReadSourceKitVersion(settings.Repository);
            if (sourceCode > 0 && sourceCode < standaloneInstalledApk.VersionCode)
            {
                ActivityDrawer.IsVisible = true;
                ActivityTitle.Text = "APK Downgrade Prevented";
                ActivityStatus.Text = $"Headset already has {standaloneInstalledApk.VersionName} (code {standaloneInstalledApk.VersionCode}), newer than source {sourceName} (code {sourceCode}). Update repository first.";
                ActivityProgress.IsIndeterminate = false;
                ActivityProgress.Maximum = 1;
                ActivityProgress.Value = 0;
                ActivityActionButton.Content = "Dismiss";
                ActivityActionButton.Classes.Clear();
                Render();
                return;
            }
        }

        // Validate Game Assets BEFORE building — redirect straight to Settings with red highlights if missing/invalid!
        var validation = GameAssetValidator.ValidateForBuild(settings, opts);
        if (!validation.IsValid)
        {
            pcAssetError = validation.PcError;
            xboxAssetError = validation.XboxError;
            redirectedFromBuild = true;
            viewMode = LauncherViewMode.Configuration;
            configSection = ConfigSection.Settings;
            Render();
            return;
        }

        pcAssetError = null;
        xboxAssetError = null;
        redirectedFromBuild = false;
        buildOptions = opts with { };
        SaveBuildOptionsToSettings();

        var label = effectiveTarget switch
        {
            GameTarget.WindowsPcvr => "Building & Installing Windows PCVR",
            GameTarget.LinuxPcvr => "Building & Installing Linux PCVR",
            _ => "Building & Deploying Standalone VR APK"
        };

        await RunBackgroundWorkAsync(label, async (log, runner, token) =>
        {
            await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).Perform(ManagerAction.BuildAndInstall, opts, token);
        });
    }

    // ==================== MODS PAGE ====================

    private Control BuildModsPage()
    {
        var isPcvr = modTarget != GameTarget.Quest;
        var hostPcvr = PcvrWorkflow.HostTarget;

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(VStack(4,
            Copy("Curated Mods", "heading"),
            Copy(isPcvr
                ? "Manage curated mods for your current PCVR installation. Paths and variants are resolved automatically."
                : "Manage curated mods on your connected standalone VR headset.", "caption")));

        if (IsFullMode)
        {
            var pcvrBtn = MakeButton("Current PCVR Install", () => { modTarget = hostPcvr; modStatusBanner = null; Render(); }, isPcvr ? "tab-active" : "tab-idle");
            var questBtn = MakeButton("Standalone Headset", () => { modTarget = GameTarget.Quest; modStatusBanner = null; Render(); }, !isPcvr ? "tab-active" : "tab-idle");
            var toggleBox = new Border
            {
                Background = BrushRes("InputAutoBrush"),
                BorderBrush = BrushRes("LineBrush"),
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(8),
                Padding = new Thickness(3),
                VerticalAlignment = VerticalAlignment.Center,
                Child = HStack(4, pcvrBtn, questBtn)
            };
            Grid.SetColumn(toggleBox, 1);
            header.Children.Add(toggleBox);
        }

        var page = VStack(16, header);
        if (!string.IsNullOrWhiteSpace(modStatusBanner))
            page.Children.Add(Card(Copy(modStatusBanner, "caption"), "card-subtle"));

        // 1. Upstate Liberty Card
        ModStatus? upStatus = isPcvr ? TryReadPcvrUpstateStatus() : cachedQuestUpstateStatus;
        var (upBadgeText, upBadgeClass) = upStatus switch
        {
            { Installed: true, Enabled: true } => ("Installed & Enabled", "pill-green"),
            { Installed: true, Enabled: false } => ("Installed (Disabled)", "pill-amber"),
            { Installed: false } => ("Not Installed", "pill-muted"),
            null when !isPcvr => ("Click Check Status", "pill-cyan"),
            _ => ("PCVR Data Not Prepared", "pill-muted")
        };

        var upHeader = LabelWithPills("Upstate Liberty v1.1.2", Pill(upBadgeText, upBadgeClass));
        var upArchiveDisplay = string.IsNullOrWhiteSpace(upstateLocalArchive)
            ? "Auto-download verified UL.7z (v1.1.2, SHA-256 checked)"
            : upstateLocalArchive;
        var upArchiveBox = new Border
        {
            Classes = { string.IsNullOrWhiteSpace(upstateLocalArchive) ? "path-box-auto" : "path-box" },
            Child = Copy(upArchiveDisplay, string.IsNullOrWhiteSpace(upstateLocalArchive) ? "auto-path" : "caption")
        };
        var chooseUlBtn = MakeAsyncButton("Choose local .7z", async () =>
        {
            var picked = await PickOpenFileAsync("Select Upstate Liberty archive (UL.7z)", upstateLocalArchive,
                [new FilePickerFileType("7-Zip archive") { Patterns = ["*.7z"] }]);
            if (picked is not null) { upstateLocalArchive = picked; Render(); }
        });
        var archiveRow = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"), ColumnSpacing = 10 };
        var archiveLbl = Copy("Archive:", "caption");
        archiveLbl.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(archiveLbl, 0);
        Grid.SetColumn(upArchiveBox, 1);
        Grid.SetColumn(chooseUlBtn, 2);
        archiveRow.Children.Add(archiveLbl);
        archiveRow.Children.Add(upArchiveBox);
        archiveRow.Children.Add(chooseUlBtn);

        var upActions = new WrapPanel { Orientation = Orientation.Horizontal };
        if (upStatus is null or { Installed: false })
        {
            var installBtn = MakeAsyncButton("Install Upstate Liberty", () => RunModActionAsync(CuratedMods.Upstate.Id, ModOperation.Install), "accent");
            installBtn.Margin = new Thickness(0, 0, 8, 6);
            installBtn.IsEnabled = !IsBusy;
            upActions.Children.Add(installBtn);
        }
        else
        {
            if (upStatus.Enabled)
            {
                var disableBtn = MakeAsyncButton("Disable", () => RunModActionAsync(CuratedMods.Upstate.Id, ModOperation.Disable), "amber");
                disableBtn.Margin = new Thickness(0, 0, 8, 6);
                disableBtn.IsEnabled = !IsBusy;
                upActions.Children.Add(disableBtn);
            }
            else
            {
                var enableBtn = MakeAsyncButton("Enable", () => RunModActionAsync(CuratedMods.Upstate.Id, ModOperation.Enable), "accent");
                enableBtn.Margin = new Thickness(0, 0, 8, 6);
                enableBtn.IsEnabled = !IsBusy;
                upActions.Children.Add(enableBtn);
            }

            var verifyBtn = MakeAsyncButton("Verify Files", () => RunModActionAsync(CuratedMods.Upstate.Id, ModOperation.Validate));
            verifyBtn.Margin = new Thickness(0, 0, 8, 6);
            verifyBtn.IsEnabled = !IsBusy;
            upActions.Children.Add(verifyBtn);

            var reinstallBtn = MakeAsyncButton("Reinstall", () => RunModActionAsync(CuratedMods.Upstate.Id, ModOperation.Install, force: true));
            reinstallBtn.Margin = new Thickness(0, 0, 8, 6);
            reinstallBtn.IsEnabled = !IsBusy;
            upActions.Children.Add(reinstallBtn);

            var removeBtn = MakeAsyncButton("Remove Mod", () => RunModActionAsync(CuratedMods.Upstate.Id, ModOperation.Delete), "danger");
            removeBtn.Margin = new Thickness(0, 0, 8, 6);
            removeBtn.IsEnabled = !IsBusy;
            upActions.Children.Add(removeBtn);
        }

        if (!isPcvr)
        {
            var checkBtn = MakeAsyncButton("↻ Refresh Headset", RefreshStandaloneHeadsetAsync);
            checkBtn.Margin = new Thickness(0, 0, 8, 6);
            checkBtn.IsEnabled = !IsBusy;
            upActions.Children.Add(checkBtn);
        }

        page.Children.Add(Card(VStack(12,
            upHeader,
            Copy("Map expansion with isolated native engine limits and separate saves. Works with PC Classic and Original Xbox variants. Quit the game before changing mods.", "caption"),
            archiveRow,
            new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 },
            upActions)));

        // 2. Tri-Pack III Card (Windows PCVR only)
        if (isPcvr && OperatingSystem.IsWindows())
        {
            var triInstalled = false;
            try
            {
                var paths = PcvrPaths.From(settings, GameTarget.WindowsPcvr);
                triInstalled = PcvrTriPack.IsInstalled(paths.Data);
            }
            catch (Exception) { }

            var triHeader = LabelWithPills("Tri-Pack III",
                Pill(triInstalled ? "Installed" : "Not Installed", triInstalled ? "pill-green" : "pill-muted"));

            var triArchiveDisplay = string.IsNullOrWhiteSpace(triPackLocalArchive)
                ? "Auto-attempt source host download (or pick local Tri-Pack III .rar)"
                : triPackLocalArchive;
            var triBox = new Border
            {
                Classes = { string.IsNullOrWhiteSpace(triPackLocalArchive) ? "path-box-auto" : "path-box" },
                Child = Copy(triArchiveDisplay, string.IsNullOrWhiteSpace(triPackLocalArchive) ? "auto-path" : "caption")
            };
            var pickTriBtn = MakeAsyncButton("Choose local .rar", async () =>
            {
                var picked = await PickOpenFileAsync("Select Tri-Pack III archive (.rar)", triPackLocalArchive,
                    [new FilePickerFileType("RAR archive") { Patterns = ["*.rar"] }]);
                if (picked is not null) { triPackLocalArchive = picked; Render(); }
            });
            var triRow = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"), ColumnSpacing = 10 };
            var triLbl = Copy("Archive:", "caption");
            triLbl.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(triLbl, 0);
            Grid.SetColumn(triBox, 1);
            Grid.SetColumn(pickTriBtn, 2);
            triRow.Children.Add(triLbl);
            triRow.Children.Add(triBox);
            triRow.Children.Add(pickTriBtn);

            var triActions = new WrapPanel { Orientation = Orientation.Horizontal };
            if (!triInstalled)
            {
                var inst = MakeAsyncButton("Install Tri-Pack III", () => RunModActionAsync(PcvrTriPack.Id, ModOperation.Install), "accent");
                inst.Margin = new Thickness(0, 0, 8, 6);
                inst.IsEnabled = !IsBusy;
                triActions.Children.Add(inst);
            }
            else
            {
                var configure = MakeButton("Configure Appearance →", () => NavigateToAppearance(AppearanceTab.TriPack, GameTarget.WindowsPcvr), "accent");
                configure.Margin = new Thickness(0, 0, 8, 6);
                configure.IsEnabled = !IsBusy;
                triActions.Children.Add(configure);

                var verify = MakeAsyncButton("Verify Archive", () => RunModActionAsync(PcvrTriPack.Id, ModOperation.Validate));
                verify.Margin = new Thickness(0, 0, 8, 6);
                verify.IsEnabled = !IsBusy;
                triActions.Children.Add(verify);

                var reinst = MakeAsyncButton("Reinstall", () => RunModActionAsync(PcvrTriPack.Id, ModOperation.Install, force: true));
                reinst.Margin = new Thickness(0, 0, 8, 6);
                reinst.IsEnabled = !IsBusy;
                triActions.Children.Add(reinst);
            }
            var dlPage = MakeButton("Download Page ↗", () => OpenExternalUrl(PcvrTriPack.Page));
            dlPage.Margin = new Thickness(0, 0, 8, 6);
            triActions.Children.Add(dlPage);

            page.Children.Add(Card(VStack(12,
                triHeader,
                Copy("HD vehicles, weapons, HUD, fonts, particles, and Claude for PC Classic game data. Configure individual HD packs and vehicle liveries before launching on the Appearance page.", "caption"),
                triRow,
                new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 },
                triActions)));
        }

        return page;
    }

    private async Task RunModActionAsync(string modId, ModOperation op, bool force = false)
    {
        if (op == ModOperation.Delete)
        {
            var confirm = await ShowYesNoDialogAsync(
                "Remove Mod",
                "Remove Upstate Liberty mod files?",
                "This deletes the managed mod payload while preserving your base game data, archive cache, and all save files.",
                "Remove Mod",
                "Cancel",
                amberAccent: true);
            if (!confirm) return;
        }

        var opts = new ActionOptions
        {
            Target = modTarget,
            ModId = modId,
            ModOperation = op,
            ModArchive = upstateLocalArchive,
            TriPackArchive = string.IsNullOrWhiteSpace(triPackLocalArchive) ? null : triPackLocalArchive,
            ForceReinstallAssets = force
        };

        await RunBackgroundWorkAsync($"Curated Mods ({op})", async (log, runner, token) =>
        {
            var wf = new Workflows(settings, runner, log, ChooseHeadsetDialogAsync);
            await wf.Perform(ManagerAction.ManageMods, opts, token);
            if (modTarget == GameTarget.Quest && modId == CuratedMods.Upstate.Id && op != ModOperation.Validate)
            {
                var adb = new Toolchain(settings, runner, log).FindAdb();
                if (adb is not null)
                {
                    var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true);
                    if (device is not null)
                    {
                        var state = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
                        ApplyHeadsetAssetState(state, log);
                    }
                }
            }
            modStatusBanner = $"{modId}: {op} completed.";
        });
    }
}
