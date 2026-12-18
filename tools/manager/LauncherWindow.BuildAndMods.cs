using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    private Control BuildInstallPage()
    {
        if (IsInstalled)
            return BuildInstalledReleaseManagePage();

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
            var bc7 = new CheckBox
            {
                Content = "Cache BC7 textures for PCVR (Classic PC & Original Xbox, built-in encoder)",
                IsChecked = buildOptions.CacheBc7Textures,
                IsEnabled = !buildOptions.PcvrBuildOnly
            };
            buildOnly.IsCheckedChanged += (_, _) =>
            {
                buildOptions.PcvrBuildOnly = buildOnly.IsChecked == true;
                shortcut.IsEnabled = !buildOptions.PcvrBuildOnly;
                bc7.IsEnabled = !buildOptions.PcvrBuildOnly;
            };
            shortcut.IsCheckedChanged += (_, _) => buildOptions.PcvrDesktopShortcut = shortcut.IsChecked == true;
            renderDebug.IsCheckedChanged += (_, _) => buildOptions.PcvrBuildRenderDebug = renderDebug.IsChecked == true;
            bc7.IsCheckedChanged += (_, _) => buildOptions.CacheBc7Textures = bc7.IsChecked == true;

            optionsPanel.Children.Add(buildOnly);
            optionsPanel.Children.Add(shortcut);
            optionsPanel.Children.Add(bc7);
            optionsPanel.Children.Add(renderDebug);
            optionsPanel.Children.Add(Copy("App, data, saves, and desktop SDL3/FFmpeg prefix are handled automatically. Vulkan GPU & audio test suites are available via LibertyCli.", "dim"));
        }
        else
        {
            var buildOnly = new CheckBox { Content = "Build only (skip ADB headset installation)", IsChecked = buildOptions.BuildOnly };
            var release = new CheckBox { Content = "Release APK (requires your local signing configuration)", IsChecked = buildOptions.Release };
            var convertRadio = new CheckBox { Content = "Convert and compress PC radio stations to AAC-LC / M4A (requires FFmpeg)", IsChecked = buildOptions.ConvertRadioStations };
            var astc = new CheckBox { Content = "Cache ASTC textures for standalone headset (Arm astcenc)", IsChecked = buildOptions.CacheAstcTextures };
            var licenses = new CheckBox { Content = "I accept Google’s Android SDK license terms (developer.android.com/studio/terms)", IsChecked = buildOptions.AcceptSdkLicenses };

            buildOnly.IsCheckedChanged += (_, _) => buildOptions.BuildOnly = buildOnly.IsChecked == true;
            release.IsCheckedChanged += (_, _) => buildOptions.Release = release.IsChecked == true;
            convertRadio.IsCheckedChanged += (_, _) => buildOptions.ConvertRadioStations = convertRadio.IsChecked == true;
            astc.IsCheckedChanged += (_, _) => buildOptions.CacheAstcTextures = astc.IsChecked == true;
            licenses.IsCheckedChanged += (_, _) => buildOptions.AcceptSdkLicenses = licenses.IsChecked == true;

            optionsPanel.Children.Add(buildOnly);
            optionsPanel.Children.Add(release);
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

    private Control BuildInstalledReleaseManagePage()
    {
        var desktopTarget = profile.DesktopTarget;
        var desktopLabel = desktopTarget == GameTarget.LinuxPcvr ? "Linux PCVR" : "Windows PCVR";
        var isPcvr = buildOptions.Target != GameTarget.Quest;
        if (isPcvr) buildOptions.Target = desktopTarget;

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        header.Children.Add(VStack(4,
            Copy(isPcvr ? $"Install & Manage {desktopLabel}" : "Standalone Headset Build & Deploy", "heading"),
            Copy(isPcvr
                ? "Install or repair PCVR from an official GitHub Release archive (or local .zip/.tar.gz), prepare GTA III PC / Original Xbox variants, or migrate an older PCVR install."
                : "Download a GitHub Release source archive (.tar.gz/.zip) or import one locally, compile the standalone APK in a clean single-build workspace, and deploy over USB ADB.",
                "caption")));

        var primaryBtn = isPcvr
            ? MakeAsyncButton(HasPcvrInstallation ? "Install / Repair PCVR" : "Install PCVR", StartInstalledPcvrInstallAsync, "accent")
            : MakeAsyncButton("Build & Deploy", () => StartBuildFromCurrentOptionsAsync(fromLauncherHome: false, forceTarget: GameTarget.Quest), "accent");
        primaryBtn.VerticalAlignment = VerticalAlignment.Center;
        primaryBtn.IsEnabled = !IsBusy;
        Grid.SetColumn(primaryBtn, 1);
        header.Children.Add(primaryBtn);

        // Target switcher (PCVR vs Standalone Headset)
        var targetGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 10 };
        AddBuildTargetCard(targetGrid, 0, desktopTarget, desktopLabel, "Prebuilt GitHub Release (.zip / .tar.gz)");
        AddBuildTargetCard(targetGrid, 1, GameTarget.Quest, "Standalone VR Headset", "Quest 3 / Quest 2 / Pico 4 (from Release Source)");
        var targetCard = Card(VStack(10, Copy("TARGET PLATFORM", "section"), targetGrid));

        // Game Data Variants card (shared by both PCVR and Standalone)
        var variantsCard = BuildVariantsSelectionCard();

        if (isPcvr)
        {
            // PCVR Release Archive & Local Import card
            var relHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
            relHeader.Children.Add(Copy("PCVR RELEASE ARCHIVE", "section"));
            var fetchBtn = MakeAsyncButton(updateCheckRunning ? "Checking…" : "↻ Fetch Releases", () => CheckUpdatesAsync(silent: false));
            fetchBtn.IsEnabled = !updateCheckRunning && !IsBusy;
            Grid.SetColumn(fetchBtn, 1);
            relHeader.Children.Add(fetchBtn);

            var relCombo = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch, IsEnabled = !IsBusy };
            var pcvrOptions = releaseCatalog.Where(r => r.PcvrArchiveUrl is not null && r.PcvrSha256Url is not null).ToList();
            if (pcvrOptions.Count == 0)
            {
                relCombo.Items.Add(updateCheckRunning
                    ? "Fetching GitHub Releases…"
                    : "Click Fetch Releases (or pick a local PCVR archive below)");
                relCombo.SelectedIndex = 0;
                relCombo.IsEnabled = false;
            }
            else
            {
                var idx = 0;
                for (var i = 0; i < pcvrOptions.Count; i++)
                {
                    relCombo.Items.Add($"{pcvrOptions[i].Tag} — {pcvrOptions[i].PcvrArchiveName}");
                    if (string.Equals(pcvrOptions[i].Tag, selectedCatalogTag, StringComparison.OrdinalIgnoreCase))
                        idx = i;
                }
                selectedCatalogTag ??= pcvrOptions[0].Tag;
                relCombo.SelectedIndex = idx;
                relCombo.SelectionChanged += (_, _) =>
                {
                    if (relCombo.SelectedIndex >= 0 && relCombo.SelectedIndex < pcvrOptions.Count)
                        selectedCatalogTag = pcvrOptions[relCombo.SelectedIndex].Tag;
                };
            }

            var localDisplay = string.IsNullOrWhiteSpace(localPcvrArchivePath)
                ? "Optional: choose a local PCVR release .zip or .tar.gz instead of downloading"
                : localPcvrArchivePath;
            var localBox = new Border
            {
                Classes = { string.IsNullOrWhiteSpace(localPcvrArchivePath) ? "path-box-auto" : "path-box" },
                Child = Copy(localDisplay, string.IsNullOrWhiteSpace(localPcvrArchivePath) ? "auto-path" : "caption")
            };
            var pickLocalBtn = MakeAsyncButton("Choose Local Archive…", async () =>
            {
                var picked = await PickOpenFileAsync("Select PCVR Release Archive (.zip or .tar.gz)", localPcvrArchivePath,
                    [new FilePickerFileType("PCVR release archive") { Patterns = ["*.zip", "*.tar.gz", "*.tgz"] }]);
                if (picked is not null) { localPcvrArchivePath = picked; Render(); }
            });
            var clearLocalBtn = MakeButton("Clear", () => { localPcvrArchivePath = ""; Render(); });
            clearLocalBtn.IsVisible = !string.IsNullOrWhiteSpace(localPcvrArchivePath);
            var localRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 8 };
            Grid.SetColumn(localBox, 0);
            Grid.SetColumn(pickLocalBtn, 1);
            Grid.SetColumn(clearLocalBtn, 2);
            localRow.Children.Add(localBox);
            localRow.Children.Add(pickLocalBtn);
            localRow.Children.Add(clearLocalBtn);

            var upstateCb = new CheckBox { Content = "Install Upstate Liberty v1.1.2 (map expansion)", IsChecked = installPcvrUpstate };
            upstateCb.IsCheckedChanged += (_, _) => installPcvrUpstate = upstateCb.IsChecked == true;
            var triPackCb = new CheckBox { Content = "Install Tri-Pack III v1.0 (HD textures & vehicles)", IsChecked = installPcvrTriPack };
            triPackCb.IsCheckedChanged += (_, _) => installPcvrTriPack = triPackCb.IsChecked == true;

            var releaseCard = Card(VStack(10,
                relHeader,
                relCombo,
                localRow,
                HStack(18, upstateCb, triPackCb)));

            // Optional Legacy PCVR Migration card
            var migrateBtn = MakeAsyncButton("Import / Migrate Existing PCVR Install…", MigrateLegacyPcvrAsync);
            migrateBtn.IsEnabled = !IsBusy;
            var migrateCard = Card(VStack(8,
                Copy("MIGRATE AN OLDER PCVR INSTALLATION (OPTIONAL)", "section"),
                Copy("Non-destructively copies saves, personal configs, validated PC / Xbox variants, and installed mods from an earlier Liberty City VR PCVR folder into pcvr/data and pcvr/user. Your original folder stays untouched.", "caption"),
                migrateBtn), "card-subtle");

            return VStack(14, header, targetCard, releaseCard, variantsCard, migrateCard);
        }

        // STANDALONE HEADSET (Installed Release Mode)
        var sp = profile.StandalonePaths!;
        var cache = ReleaseSourceManager.InspectCache(sp);
        var sourceTagText = cache.InstalledSourceTag is { Length: > 0 } installedSrc
            ? $"Active standalone source: {installedSrc} ({sp.SourceDirectory})"
            : "No standalone release source downloaded yet. Select a GitHub release below or import a local source archive.";

        var srcHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        srcHeader.Children.Add(LabelWithPills("STANDALONE RELEASE SOURCE",
            Pill(cache.InstalledSourceTag ?? "Not Downloaded", cache.InstalledSourceTag is not null ? "pill-green" : "pill-amber")));
        var fetchSrcBtn = MakeAsyncButton(updateCheckRunning ? "Checking…" : "↻ Fetch Releases", () => CheckUpdatesAsync(silent: false));
        fetchSrcBtn.IsEnabled = !updateCheckRunning && !IsBusy;
        Grid.SetColumn(fetchSrcBtn, 1);
        srcHeader.Children.Add(fetchSrcBtn);

        var srcCombo = new ComboBox { HorizontalAlignment = HorizontalAlignment.Stretch, IsEnabled = !IsBusy };
        if (releaseCatalog.Count == 0)
        {
            srcCombo.Items.Add(updateCheckRunning
                ? "Fetching GitHub Releases…"
                : "Click Fetch Releases to list GitHub source archives");
            srcCombo.SelectedIndex = 0;
            srcCombo.IsEnabled = false;
        }
        else
        {
            var idx = 0;
            for (var i = 0; i < releaseCatalog.Count; i++)
            {
                srcCombo.Items.Add($"{releaseCatalog[i].Tag} — GitHub Source (.tar.gz / .zip)");
                if (string.Equals(releaseCatalog[i].Tag, selectedCatalogTag, StringComparison.OrdinalIgnoreCase))
                    idx = i;
            }
            selectedCatalogTag ??= releaseCatalog[0].Tag;
            srcCombo.SelectedIndex = idx;
            srcCombo.SelectionChanged += (_, _) =>
            {
                if (srcCombo.SelectedIndex >= 0 && srcCombo.SelectedIndex < releaseCatalog.Count)
                    selectedCatalogTag = releaseCatalog[srcCombo.SelectedIndex].Tag;
            };
        }

        var downloadSrcBtn = MakeAsyncButton("Download Release Source", DownloadSelectedStandaloneSourceAsync, "accent");
        downloadSrcBtn.IsEnabled = !IsBusy && releaseCatalog.Count > 0;
        var importSrcBtn = MakeAsyncButton("Import Local Source (.zip / .tar.gz)…", ImportLocalStandaloneSourceAsync);
        importSrcBtn.IsEnabled = !IsBusy;

        var srcRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 8 };
        Grid.SetColumn(srcCombo, 0);
        Grid.SetColumn(downloadSrcBtn, 1);
        Grid.SetColumn(importSrcBtn, 2);
        srcRow.Children.Add(srcCombo);
        srcRow.Children.Add(downloadSrcBtn);
        srcRow.Children.Add(importSrcBtn);

        var sourceCard = Card(VStack(10, srcHeader, Copy(sourceTagText, "caption"), srcRow));

        // Standalone Build Options
        var buildOnly = new CheckBox { Content = "Build only (skip ADB headset installation)", IsChecked = buildOptions.BuildOnly };
        var release = new CheckBox { Content = "Release APK (requires your local signing configuration)", IsChecked = buildOptions.Release };
        var convertRadio = new CheckBox { Content = "Convert and compress PC radio stations to AAC-LC / M4A (requires FFmpeg)", IsChecked = buildOptions.ConvertRadioStations };
        var astc = new CheckBox { Content = "Cache ASTC textures for standalone headset (Arm astcenc)", IsChecked = buildOptions.CacheAstcTextures };
        var licenses = new CheckBox { Content = "I accept Google’s Android SDK license terms (developer.android.com/studio/terms)", IsChecked = buildOptions.AcceptSdkLicenses };
        buildOnly.IsCheckedChanged += (_, _) => buildOptions.BuildOnly = buildOnly.IsChecked == true;
        release.IsCheckedChanged += (_, _) => buildOptions.Release = release.IsChecked == true;
        convertRadio.IsCheckedChanged += (_, _) => buildOptions.ConvertRadioStations = convertRadio.IsChecked == true;
        astc.IsCheckedChanged += (_, _) => buildOptions.CacheAstcTextures = astc.IsChecked == true;
        licenses.IsCheckedChanged += (_, _) => buildOptions.AcceptSdkLicenses = licenses.IsChecked == true;
        var standaloneOptionsCard = Card(VStack(10, Copy("STANDALONE BUILD OPTIONS", "section"), buildOnly, release, convertRadio, astc, licenses));

        // Clean Build Cache card
        var buildMb = cache.BuildBytes / (1024.0 * 1024.0);
        var stagingMb = cache.StagingBytes / (1024.0 * 1024.0);
        var apkInfo = cache.LatestApkPath is not null
            ? $"Latest APK: {Path.GetFileName(cache.LatestApkPath)}"
            : "No standalone APK built yet.";
        var cleanBuildBtn = MakeButton($"Clean Build Cache ({buildMb:F0} MiB)", () => CleanStandaloneCache(includeStaging: false));
        cleanBuildBtn.IsEnabled = !IsBusy && cache.BuildBytes > 0;
        var cleanAllBtn = MakeButton($"Clean Build + Staging ({(buildMb + stagingMb):F0} MiB)", () => CleanStandaloneCache(includeStaging: true));
        cleanAllBtn.IsEnabled = !IsBusy && cache.TotalCacheBytes > 0;
        var openStandaloneBtn = MakeButton("Open Standalone Folder", () => OpenLocalFolder(sp.Root));

        var cacheCard = Card(VStack(8,
            Copy("STANDALONE WORKSPACE & CACHE", "section"),
            Copy($"Single reusable build folder ({buildMb:F0} MiB) · Cached headset staging/ASTC ({stagingMb:F0} MiB) · {apkInfo}", "caption"),
            HStack(8, cleanBuildBtn, cleanAllBtn, openStandaloneBtn)), "card-subtle");

        return VStack(14, header, targetCard, sourceCard, standaloneOptionsCard, variantsCard, cacheCard);
    }

    private Control BuildVariantsSelectionCard()
    {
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

        return Card(VStack(10, variantHeader, variantGrid, forceCb,
            Copy("If a selected variant’s source path is missing or invalid when you install or build, the Launcher will jump to Settings and highlight the required Game Asset(s).", "dim")));
    }

    private async Task StartInstalledPcvrInstallAsync()
    {
        var opts = new InstalledPcvrInstallOptions(
            PcFolder: VariantInstaller.WantsPc(buildOptions) ? settings.GameDirectory : null,
            XboxIsoPath: buildOptions.InstallXboxVariant ? (!string.IsNullOrWhiteSpace(settings.XboxIsoPath) ? settings.XboxIsoPath : buildOptions.XboxIsoPath) : null,
            AllowUnverifiedXboxIso: buildOptions.AllowUnverifiedXboxIso,
            InstallUpstate: installPcvrUpstate,
            UpstateArchive: string.IsNullOrWhiteSpace(upstateLocalArchive) ? null : upstateLocalArchive,
            InstallTriPack: installPcvrTriPack,
            TriPackArchive: string.IsNullOrWhiteSpace(triPackLocalArchive) ? null : triPackLocalArchive,
            ForceReinstallAssets: buildOptions.ForceReinstallAssets);

        // Validate selected game asset paths if any are requested.
        if (VariantInstaller.WantsPc(buildOptions) || buildOptions.InstallXboxVariant)
        {
            var validation = GameAssetValidator.ValidateForBuild(settings, buildOptions with
            {
                Target = profile.DesktopTarget,
                XboxIsoPath = opts.XboxIsoPath ?? ""
            });
            if (!validation.IsValid)
            {
                pcAssetError = validation.PcError;
                xboxAssetError = validation.XboxError;
                redirectedFromBuild = true;
                NavigateTo(LauncherViewMode.Configuration, ConfigSection.Settings);
                return;
            }
        }

        if (!string.IsNullOrWhiteSpace(localPcvrArchivePath))
        {
            var localPath = localPcvrArchivePath;
            await RunBackgroundWorkAsync("Installing PCVR from Local Archive", async (log, runner, token) =>
            {
                await PcvrPortableUpdater.InstallPcvrFromArchiveAsync(
                    profile, settings, localPath, sha256Path: null, tagOverride: null, opts, runner, log, token);
            }, onSuccess: () =>
            {
                RefreshDiscoveredBuilds();
                vm.Activity.ShowNotice("PCVR Ready", "Liberty City VR PCVR is installed. Return to Home to play.", isError: false);
            }, notifyCompletion: true);
            return;
        }

        var selected = releaseCatalog.FirstOrDefault(r =>
            r.PcvrArchiveUrl is not null && r.PcvrSha256Url is not null &&
            string.Equals(r.Tag, selectedCatalogTag, StringComparison.OrdinalIgnoreCase))
            ?? releaseCatalog.FirstOrDefault(r => r.PcvrArchiveUrl is not null && r.PcvrSha256Url is not null);

        if (selected is null)
        {
            vm.Activity.ShowNotice("Select PCVR Release", "Click Fetch Releases to load GitHub Releases, or choose a local PCVR .zip/.tar.gz archive.", isError: true);
            Render();
            return;
        }

        var releaseOpt = new PortableReleaseOption(
            selected.Tag, selected.Title, selected.ReleaseUrl,
            selected.PcvrArchiveName ?? ReleaseInstallers.ArchiveName(selected.Tag, profile.DesktopTarget),
            selected.PcvrArchiveUrl, selected.PcvrSha256Url, selected.IsLightweightPcvrArchive, selected.IsNewer);

        await RunBackgroundWorkAsync($"Installing PCVR {selected.Tag}", async (log, runner, token) =>
        {
            await PcvrPortableUpdater.DownloadAndInstallPcvrAsync(profile, settings, releaseOpt, opts, runner, log, token);
        }, onSuccess: () =>
        {
            RefreshDiscoveredBuilds();
            vm.Activity.ShowNotice("PCVR Ready", $"Liberty City VR PCVR {selected.Tag} is installed.", isError: false);
        }, notifyCompletion: true);
    }

    private async Task MigrateLegacyPcvrAsync()
    {
        var folder = await PickFolderAsync("Select Existing Liberty City VR PCVR Install Folder", "");
        if (string.IsNullOrWhiteSpace(folder)) return;

        LegacyPcvrMigrationResult? migrated = null;
        await RunBackgroundWorkAsync("Migrating Existing PCVR Install", (log, _, token) =>
        {
            migrated = PcvrPortableUpdater.MigrateLegacyPcvrIntoInstalled(profile, folder, log, token);
            return Task.CompletedTask;
        }, onSuccess: () =>
        {
            RefreshDiscoveredBuilds();
            if (migrated is not null)
                vm.Activity.ShowNotice("Migration Complete", $"Copied {migrated.CopiedVariants} variant(s), saves={(migrated.CopiedSaves ? "yes" : "none")}. Now click Install PCVR to finish installing the app binaries.", isError: false);
        });
    }

    private async Task DownloadSelectedStandaloneSourceAsync()
    {
        if (profile.StandalonePaths is not { } sp) return;
        var selected = releaseCatalog.FirstOrDefault(r => string.Equals(r.Tag, selectedCatalogTag, StringComparison.OrdinalIgnoreCase))
            ?? releaseCatalog.FirstOrDefault();
        if (selected is null)
        {
            vm.Activity.ShowNotice("No Release Selected", "Click Fetch Releases first.", isError: true);
            return;
        }

        StandaloneSourceImportResult? imported = null;
        await RunBackgroundWorkAsync($"Downloading Source {selected.Tag}", async (log, _, token) =>
        {
            var downloads = Paths.Child(settings.Workplace, ".downloads");
            imported = await ReleaseSourceManager.DownloadAndExtractSourceAsync(selected, sp, downloads, log, token);
        }, onSuccess: () =>
        {
            if (imported is not null)
            {
                settings.Repository = imported.SourceDirectory;
                draft.Repository = imported.SourceDirectory;
                TryPersistSettings(settings);
                vm.Activity.ShowNotice("Standalone Source Ready", $"Prepared {imported.Tag} source kit for standalone APK builds.", isError: false);
            }
        });
    }

    private async Task ImportLocalStandaloneSourceAsync()
    {
        if (profile.StandalonePaths is not { } sp) return;
        var picked = await PickOpenFileAsync("Select Liberty City VR Source Archive (.zip or .tar.gz)", localSourceArchivePath,
            [new FilePickerFileType("Source archive") { Patterns = ["*.zip", "*.tar.gz", "*.tgz"] }]);
        if (string.IsNullOrWhiteSpace(picked)) return;
        localSourceArchivePath = picked;

        StandaloneSourceImportResult? imported = null;
        await RunBackgroundWorkAsync("Importing Standalone Source Archive", (log, _, token) =>
        {
            imported = ReleaseSourceManager.ImportLocalSourceArchive(picked, sp, log, token);
            return Task.CompletedTask;
        }, onSuccess: () =>
        {
            if (imported is not null)
            {
                settings.Repository = imported.SourceDirectory;
                draft.Repository = imported.SourceDirectory;
                TryPersistSettings(settings);
                vm.Activity.ShowNotice("Standalone Source Ready", $"Imported {imported.Tag} source kit for standalone APK builds.", isError: false);
            }
        });
    }

    private void CleanStandaloneCache(bool includeStaging)
    {
        if (profile.StandalonePaths is not { } sp) return;
        try
        {
            var reclaimed = ReleaseSourceManager.CleanStandaloneBuildCache(sp, includeStaging);
            var mb = reclaimed / (1024.0 * 1024.0);
            vm.Activity.ShowNotice("Cache Cleaned", $"Reclaimed {mb:F1} MiB from standalone workspace.", isError: false);
        }
        catch (Exception ex)
        {
            vm.Activity.ShowNotice("Cache Cleanup Failed", ex.Message, isError: true);
        }
        Render();
    }

    private async Task StartBuildFromCurrentOptionsAsync(bool fromLauncherHome, GameTarget? forceTarget = null)
    {
        var effectiveTarget = forceTarget ?? (fromLauncherHome ? launcherTarget : buildOptions.Target);
        if (IsInstalled && effectiveTarget != GameTarget.Quest)
        {
            await StartInstalledPcvrInstallAsync();
            return;
        }

        if (IsInstalled && effectiveTarget == GameTarget.Quest)
        {
            if (profile.StandalonePaths is { } sp && Paths.IsRepository(sp.SourceDirectory))
            {
                settings.Repository = sp.SourceDirectory;
                draft.Repository = sp.SourceDirectory;
            }
            else
            {
                vm.Activity.ShowNotice("Standalone Source Required", "Download a GitHub Release source archive or import a local source .zip/.tar.gz first.", isError: true);
                buildOptions.Target = GameTarget.Quest;
                NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall);
                return;
            }
        }

        var preflight = vm.PrepareBuildStart(fromLauncherHome, forceTarget);
        if (preflight.Kind != ViewModels.BuildPreflightKind.Ready)
        {
            Render();
            return;
        }

        await RunBackgroundWorkAsync(preflight.ActivityLabel, async (log, runner, token) =>
        {
            if (IsInstalled && preflight.EffectiveTarget == GameTarget.Quest && profile.StandalonePaths is { } sp)
            {
                var converter = profile.FindBundledXboxConverter();
                await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync)
                    .Build(preflight.EffectiveOptions, updateOnly: false, token, standalonePaths: sp, xboxConverter: converter);
            }
            else
            {
                await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync)
                    .Perform(ManagerAction.BuildAndInstall, preflight.EffectiveOptions, token);
            }
        }, notifyCompletion: true);
    }

    // ==================== MODS PAGE ====================

    private Control BuildModsPage()
    {
        var isPcvr = modTarget != GameTarget.Quest;
        var hostPcvr = PcvrWorkflow.HostTarget;
        var isCustomTab = modsTab == ModsTab.Custom;

        if (!IsStandaloneOnly)
            RefreshPcvrCustomModsFromDisk();

        var headerCaption = Copy(isCustomTab
            ? "Install .zip, .7z, .rar archives or folders, drag rows to set load order (top wins), and transfer selected mods between PCVR and your standalone headset."
            : isPcvr
                ? "Manage built-in curated mods (Upstate Liberty & Tri-Pack III) for your current PCVR installation. Their engine layers remain locked."
                : "Manage Upstate Liberty on your connected standalone VR headset. Its engine base layer remains locked.", "caption");
        headerCaption.MinHeight = 36;

        var headerLeft = VStack(4, Copy("Mods & Load Order", "heading"), headerCaption);
        headerLeft.VerticalAlignment = VerticalAlignment.Top;

        var header = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,Auto"),
            ColumnSpacing = 16,
            MinHeight = 68
        };
        header.Children.Add(headerLeft);

        static void StyleHeaderActionButton(Button btn)
        {
            btn.MinWidth = 158;
            btn.MinHeight = 34;
            btn.Padding = new Thickness(12, 6);
            btn.HorizontalContentAlignment = HorizontalAlignment.Center;
            btn.VerticalContentAlignment = VerticalAlignment.Center;
        }

        if (!isCustomTab && (IsFullMode || IsInstalled))
        {
            var pcvrBtn = MakeButton("Current PCVR Install", () => { modTarget = hostPcvr; modStatusBanner = null; Render(); }, isPcvr ? "tab-active" : "tab-idle");
            var questBtn = MakeButton("Standalone Headset", () => { modTarget = GameTarget.Quest; modStatusBanner = null; Render(); }, !isPcvr ? "tab-active" : "tab-idle");
            StyleHeaderActionButton(pcvrBtn);
            StyleHeaderActionButton(questBtn);
            var toggleBox = MakeSegmentedBox(pcvrBtn, questBtn);
            toggleBox.VerticalAlignment = VerticalAlignment.Top;
            toggleBox.Margin = new Thickness(0, 2, 0, 0);
            Grid.SetColumn(toggleBox, 1);
            header.Children.Add(toggleBox);
        }
        else if (isCustomTab)
        {
            var buttons = new List<Control>();
            if (!IsStandaloneOnly)
            {
                var refPcvr = MakeButton("↻ Refresh PCVR", () =>
                {
                    RefreshPcvrCustomModsFromDisk();
                    modStatusBanner = $"PCVR custom mods refreshed ({pcvrCustomMods.Count} installed).";
                    Render();
                });
                StyleHeaderActionButton(refPcvr);
                refPcvr.IsEnabled = !IsBusy;
                buttons.Add(refPcvr);
            }
            if (!IsPcvrPortable)
            {
                var refHs = MakeAsyncButton(
                    headsetModsChecking ? "Checking Headset…" : "↻ Refresh Headset",
                    RefreshHeadsetCustomModsAsync,
                    headsetModsConnected ? null : "accent");
                StyleHeaderActionButton(refHs);
                refHs.IsEnabled = !IsBusy && !headsetModsChecking;
                buttons.Add(refHs);
            }
            var actionBox = new Border
            {
                Padding = new Thickness(3),
                BorderThickness = new Thickness(1),
                BorderBrush = Avalonia.Media.Brushes.Transparent,
                VerticalAlignment = VerticalAlignment.Top,
                Margin = new Thickness(0, 2, 0, 0),
                Child = HStack(4, buttons.ToArray())
            };
            Grid.SetColumn(actionBox, 1);
            header.Children.Add(actionBox);
        }

        // Dedicated tab strip: Built-in Curated Mods vs Custom Mods (VrModLoader)
        var totalCustomCount = pcvrCustomMods.Count + (headsetModsConnected ? headsetCustomMods.Count : 0);
        var customTabLabel = totalCustomCount > 0 ? $"Custom Mods ({totalCustomCount})" : "Custom Mods";

        var curatedTabBtn = MakeButton("Curated Mods", () =>
        {
            if (modsTab == ModsTab.Curated) return;
            modsTab = ModsTab.Curated;
            modStatusBanner = null;
            Render();
        }, !isCustomTab ? "tab-active" : "tab-idle");
        StyleHeaderActionButton(curatedTabBtn);

        var customTabBtn = MakeButton(customTabLabel, () =>
        {
            if (modsTab == ModsTab.Custom) return;
            modsTab = ModsTab.Custom;
            modStatusBanner = null;
            Render();
        }, isCustomTab ? "tab-active" : "tab-idle");
        StyleHeaderActionButton(customTabBtn);

        var tabStrip = MakeSegmentedBox(curatedTabBtn, customTabBtn);
        tabStrip.HorizontalAlignment = HorizontalAlignment.Left;

        var root = new Grid
        {
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto,*"),
            RowSpacing = 12,
            VerticalAlignment = VerticalAlignment.Stretch
        };
        Grid.SetRow(header, 0);
        root.Children.Add(header);
        Grid.SetRow(tabStrip, 1);
        root.Children.Add(tabStrip);

        if (!string.IsNullOrWhiteSpace(modStatusBanner))
        {
            var bannerCard = Card(Copy(modStatusBanner, "caption"), "card-subtle");
            Grid.SetRow(bannerCard, 2);
            root.Children.Add(bannerCard);
        }

        if (isCustomTab)
        {
            var customBody = BuildCustomModsSection();
            Grid.SetRow(customBody, 3);
            root.Children.Add(customBody);
            return root;
        }

        var page = VStack(16);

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

        var upHeader = LabelWithPills("Upstate Liberty v1.1.2",
            Pill(upBadgeText, upBadgeClass),
            Pill("🔒 Locked · Layer 1 (Engine Base)", "pill-muted"));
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

        var upCardChildren = new List<Control>
        {
            upHeader,
            Copy("Map expansion with isolated native engine limits and separate saves. Works with PC Classic and Original Xbox variants. Quit the game before changing mods.", "caption"),
            archiveRow
        };
        if (!isPcvr && upStatus is { Installed: true, Enabled: false, Supported: false })
        {
            upCardChildren.Add(new Border
            {
                Classes = { "card-subtle" },
                Padding = new Thickness(12, 8),
                Child = Copy(
                    "Launch Liberty City VR once on your headset (into the title menu) so the APK registers its Upstate runtime capabilities, then click Refresh Headset and Enable. Upstate support is already built into every standard APK — no separate build option is needed.",
                    "caption")
            });
        }
        upCardChildren.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
        upCardChildren.Add(upActions);
        page.Children.Add(Card(VStack(12, [.. upCardChildren])));

        // 2. Tri-Pack III Card (PCVR)
        if (isPcvr)
        {
            var triInstalled = false;
            try
            {
                var paths = PreLaunchAssets.ResolvePcvrPaths(settings, modTarget, selectedBuildDir);
                triInstalled = PcvrTriPack.IsInstalled(paths.Data);
            }
            catch (Exception) { }

            var triHeader = LabelWithPills("Tri-Pack III",
                Pill(triInstalled ? "Installed" : "Not Installed", triInstalled ? "pill-green" : "pill-muted"),
                Pill("🔒 Locked · Layer 2 (Curated Visuals)", "pill-muted"));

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
                var configure = MakeButton("Configure Appearance →", () => NavigateToAppearance(AppearanceTab.TriPack, modTarget), "accent");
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

        var curatedScroll = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            Content = page
        };
        Grid.SetRow(curatedScroll, 3);
        root.Children.Add(curatedScroll);
        return root;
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
