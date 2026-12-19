using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Media;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    private Control BuildAppearancePage()
    {
        var isPcvr = appearanceTarget != GameTarget.Quest;
        var hostPcvr = PcvrWorkflow.HostTarget;
        var pcvrAssets = isPcvr ? (cachedPcvrAssets ?? TryInspectPcvrAssets()) : null;

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        header.Children.Add(VStack(4,
            Copy("Appearance & Pre-Launch Assets", "heading"),
            Copy(isPcvr
                ? "Validate installed PC / Original Xbox variants, switch between Stock and Upstate Liberty, and configure Tri-Pack III options before launching."
                : "Refresh your connected standalone headset to validate installed PC / Original Xbox variants, ASTC texture cache, and Upstate Liberty mode.",
                "caption")));

        Control refreshBtn = isPcvr
            ? MakeButton("↻ Refresh", () =>
            {
                RefreshDiscoveredBuilds();
                appearanceStatusBanner = "Refreshed PCVR asset and appearance settings from disk.";
                Render();
            })
            : MakeAsyncButton("↻ Refresh Headset", RefreshStandaloneHeadsetAsync, "accent");
        refreshBtn.IsEnabled = !IsBusy;

        StackPanel headerRight;
        if (IsFullMode || IsInstalled)
        {
            var pcvrBtn = MakeButton("Current PCVR Install", () =>
            {
                appearanceTarget = hostPcvr;
                appearanceStatusBanner = null;
                RefreshPcvrAssetState();
                Render();
            }, isPcvr ? "tab-active" : "tab-idle");
            var questBtn = MakeButton("Standalone Headset", () =>
            {
                appearanceTarget = GameTarget.Quest;
                appearanceTab = AppearanceTab.BaseAndMode;
                appearanceStatusBanner = null;
                Render();
            }, !isPcvr ? "tab-active" : "tab-idle");
            headerRight = HStack(8, MakeSegmentedBox(pcvrBtn, questBtn), refreshBtn);
        }
        else
        {
            headerRight = HStack(8, refreshBtn);
        }
        headerRight.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(headerRight, 1);
        header.Children.Add(headerRight);

        var page = VStack(16, header);

        // Secondary tab strip — ONLY in Current PCVR Install (Tab 1: Base Assets & Mode, Tab 2: Tri-Pack III Appearance)
        if (isPcvr)
        {
            var tri = pcvrAssets?.TriPack;
            var triTabLabel = tri is { Installed: true }
                ? $"Tri-Pack III ({tri.ActivePackCount}/{tri.AvailablePackCount})"
                : "Tri-Pack III";

            var baseTabBtn = MakeButton("Base Assets & Mode", () =>
            {
                if (appearanceTab == AppearanceTab.BaseAndMode) return;
                appearanceTab = AppearanceTab.BaseAndMode;
                Render();
            }, appearanceTab == AppearanceTab.BaseAndMode ? "tab-active" : "tab-idle");
            baseTabBtn.MinWidth = 176;

            var triTabBtn = MakeButton(triTabLabel, () =>
            {
                if (appearanceTab == AppearanceTab.TriPack) return;
                appearanceTab = AppearanceTab.TriPack;
                Render();
            }, appearanceTab == AppearanceTab.TriPack ? "tab-active" : "tab-idle");
            triTabBtn.MinWidth = 160;

            var tabStrip = MakeSegmentedBox(baseTabBtn, triTabBtn);
            tabStrip.HorizontalAlignment = HorizontalAlignment.Left;
            page.Children.Add(tabStrip);
        }

        if (!string.IsNullOrWhiteSpace(appearanceStatusBanner))
            page.Children.Add(Card(Copy(appearanceStatusBanner, "caption"), "card-subtle"));

        if (!isPcvr && standaloneHeadsetState is null)
        {
            var connectBanner = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
            connectBanner.Children.Add(VStack(4,
                Copy("Headset not inspected yet", "label"),
                Copy(standaloneHeadsetSummary is not null
                    ? $"Last check: {standaloneHeadsetSummary}. Connect an authorized standalone headset over USB and press Refresh Headset to inspect APK version, base variants, and Upstate Liberty."
                    : "Headset checks run only on demand. Connect an authorized Quest 3, Quest 2, or Pico 4 / 4 Pro over USB and press Refresh Headset.",
                    "caption")));
            var checkNow = MakeAsyncButton("↻ Refresh Headset", RefreshStandaloneHeadsetAsync, "accent");
            checkNow.VerticalAlignment = VerticalAlignment.Center;
            checkNow.IsEnabled = !IsBusy;
            Grid.SetColumn(checkNow, 1);
            connectBanner.Children.Add(checkNow);
            page.Children.Add(Card(connectBanner, "card-subtle"));
        }

        if (isPcvr && appearanceTab == AppearanceTab.TriPack)
        {
            page.Children.Add(BuildTriPackAppearanceCard(pcvrAssets));
        }
        else
        {
            // 1. Base Game Assets Card (PC Classic vs Original Xbox)
            page.Children.Add(BuildBaseAssetsCard(isPcvr, pcvrAssets));

            // 2. Game Mode Card (Stock non-Upstate vs Upstate Liberty)
            page.Children.Add(BuildUpstateModeCard(isPcvr, pcvrAssets));
        }

        return page;
    }

    private Border BuildBaseAssetsCard(bool isPcvr, PcvrAssetState? pcvrAssets)
    {
        var variants = isPcvr ? pcvrAssets?.Variants : standaloneHeadsetState?.Variants;
        var pcInstalled = variants?.PcInstalled == true;
        var xboxInstalled = variants?.XboxInstalled == true;
        var activeVariant = variants?.ActiveVariant;

        var titleRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        var badges = LabelWithPills("Base Game Assets",
            Pill(
                variants is null
                    ? (isPcvr ? "Data Not Prepared" : "Not Checked")
                    : $"Active: {variants.ActiveDisplayName}",
                activeVariant is not null ? "pill-cyan" : "pill-muted"));
        titleRow.Children.Add(badges);

        var canInlineInstall = isPcvr && (IsPcvrPortable || (IsInstalled && HasPcvrInstallation));

        if (IsFullMode || IsInstalled || (IsStandaloneOnly && HasSourceKit))
        {
            var buildLink = MakeButton(
                IsStandaloneOnly ? "Install Variants in Build & Deploy →" : IsInstalled ? "Manage in Install & Build →" : "Install Variants in Build & Install →",
                () => NavigateTo(LauncherViewMode.Configuration, ConfigSection.BuildAndInstall));
            buildLink.IsEnabled = !IsBusy;
            Grid.SetColumn(buildLink, 1);
            titleRow.Children.Add(buildLink);
        }

        // Two side-by-side variant status & selector tiles
        var tilesGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 12 };

        var pcTile = BuildVariantOptionTile(
            title: "PC Classic",
            description: variants is null
                ? (isPcvr ? "Prepare PCVR data in Install & Build." : "Press Refresh Headset to check.")
                : pcInstalled
                    ? (variants.PcLegacy ? "Legacy PC installation detected." : "Complete PC Classic variant validated.")
                    : (canInlineInstall
                        ? "Not installed yet. Install directly from your local GTA III PC folder."
                        : "Not installed. Install from your PC GTA III folder in Build & Install."),
            installed: pcInstalled,
            active: activeVariant == "pc",
            canSelect: !IsBusy && (pcInstalled ? activeVariant != "pc" : canInlineInstall),
            actionTextOverride: !pcInstalled && canInlineInstall ? "Install PC Classic…" : null,
            onSelect: () => !pcInstalled && canInlineInstall
                ? InstallPortableVariantAsync("pc")
                : (isPcvr ? SwitchPcvrVariantAsync("pc") : SwitchHeadsetVariantAsync("pc")));

        var xboxTile = BuildVariantOptionTile(
            title: "Original Xbox",
            description: variants is null
                ? (isPcvr ? "Prepare PCVR data in Install & Build." : "Press Refresh Headset to check.")
                : xboxInstalled
                    ? "Complete Original Xbox variant validated (models, textures, and audio)."
                    : (canInlineInstall
                        ? "Not installed yet. Install directly from your local Original Xbox GTA III US ISO."
                        : "Not installed. Install from your Original Xbox GTA III US ISO in Build & Install."),
            installed: xboxInstalled,
            active: activeVariant == "xbox",
            canSelect: !IsBusy && (xboxInstalled ? activeVariant != "xbox" : canInlineInstall),
            actionTextOverride: !xboxInstalled && canInlineInstall ? "Install Original Xbox…" : null,
            onSelect: () => !xboxInstalled && canInlineInstall
                ? InstallPortableVariantAsync("xbox")
                : (isPcvr ? SwitchPcvrVariantAsync("xbox") : SwitchHeadsetVariantAsync("xbox")));

        Grid.SetColumn(pcTile, 0);
        Grid.SetColumn(xboxTile, 1);
        tilesGrid.Children.Add(pcTile);
        tilesGrid.Children.Add(xboxTile);

        var content = VStack(12,
            titleRow,
            Copy("Choose which installed base asset set the engine loads on startup. Switching updates [VR] ModelSet in vr_settings.ini while preserving all other settings.", "caption"),
            tilesGrid);

        // PCVR BC7 Texture Format row (mirrors Standalone ASTC Texture Format row below)
        if (isPcvr && pcvrAssets is { DataPrepared: true } pa && activeVariant is not null)
        {
            var bc7Avail = pa.Bc7AvailableForActive;
            var bc7On = bc7Avail && pa.Bc7Requested;
            var texRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
            texRow.Children.Add(VStack(2,
                LabelWithPills("Texture Format (PCVR)",
                    Pill(bc7On ? "BC7 Cache" : "Original", bc7On ? "pill-green" : "pill-muted")),
                Copy(bc7Avail
                    ? $"BC7 texture cache (Mode 6 RGBA + alpha-weighted mips) is available for {variants!.ActiveDisplayName} and installed mods (Upstate Liberty, Tri-Pack III, custom mods). Click Rebuild BC7 after adding or updating texture mods."
                    : $"No BC7 texture cache built for {variants!.ActiveDisplayName} yet. Click Build BC7 Cache to encode base variant and installed mod textures locally in seconds (no external tool required).", "caption")));

            var origBtn = MakeButton("Original", () => { if (bc7On) SwitchPcvrBc7(false); }, !bc7On ? "tab-active" : "tab-idle");
            origBtn.MinWidth = 88;
            origBtn.IsEnabled = !IsBusy;
            var bc7Btn = MakeButton("BC7 Cache", () => { if (!bc7On) SwitchPcvrBc7(true); }, bc7On ? "tab-active" : "tab-idle");
            bc7Btn.MinWidth = 104;
            bc7Btn.IsEnabled = !IsBusy && bc7Avail;
            var buildBc7Btn = MakeAsyncButton(bc7Avail ? "Rebuild BC7" : "Build BC7 Cache", () => BuildPcvrBc7CacheAsync(activeVariant), bc7Avail ? null : "accent");
            buildBc7Btn.IsEnabled = !IsBusy;

            var controls = HStack(8, MakeSegmentedBox(origBtn, bc7Btn), buildBc7Btn);
            controls.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(controls, 1);
            texRow.Children.Add(controls);

            content.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
            content.Children.Add(texRow);

            // Optional PCVR HD Pause Map row (menu_map_pcvr.txd / menu_map_upstate_pcvr.txd)
            var hdMaps = pa.HdMenuMaps ?? HdMenuMapGenerator.InspectPcvr(pa.Paths.Data);
            var hdPillText = hdMaps.AllApplicableInstalled ? "HD Maps Ready"
                : hdMaps.StockInstalled ? "Stock Only"
                : "Default Map";
            var hdPillClass = hdMaps.AllApplicableInstalled ? "pill-green" : "pill-muted";
            var hdCopy = hdMaps.AllApplicableInstalled
                ? (hdMaps.UpstateInstalled
                    ? "Optional 2048×2048/tile AI-upscaled pause & LovePad maps are installed for both Stock Liberty City and Upstate Liberty."
                    : "Optional 2048×2048/tile AI-upscaled pause & LovePad map (menu_map_pcvr.txd) is installed.")
                : hdMaps.StockInstalled && hdMaps.UpstateDataAvailable
                    ? "Stock HD map is installed, but menu_map_upstate_pcvr.txd is missing for Upstate Liberty. Click Regenerate HD Maps to build both (requires Python with pillow/numpy and realesrgan-ncnn-vulkan)."
                    : "Optional 2048×2048/tile AI-upscaled pause & LovePad maps are not generated yet (the game falls back to stock menu.txd). Requires Python (pillow + numpy) and realesrgan-ncnn-vulkan on PATH.";
            var hdRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
            hdRow.Children.Add(VStack(2,
                LabelWithPills("HD Pause Map (PCVR)", Pill(hdPillText, hdPillClass)),
                Copy(hdCopy, "caption")));
            var hdBtn = MakeAsyncButton(
                hdMaps.AnyInstalled ? "Regenerate HD Maps" : "Generate HD Maps",
                GeneratePcvrHdMenuMapsAsync);
            hdBtn.IsEnabled = !IsBusy;
            hdBtn.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(hdBtn, 1);
            hdRow.Children.Add(hdBtn);

            content.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
            content.Children.Add(hdRow);
        }

        // Standalone headset ASTC Texture Format row (mirrors PCVR BC7 Texture Format row above)
        if (!isPcvr && standaloneHeadsetState is { } hs && activeVariant is not null)
        {
            var astcAvail = hs.AstcAvailableForActive;
            var astcOn = astcAvail && hs.AstcRequested;
            var texRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
            texRow.Children.Add(VStack(2,
                LabelWithPills("Texture Format (Standalone)",
                    Pill(astcOn ? "ASTC Cache" : "Original", astcOn ? "pill-green" : "pill-muted")),
                Copy(astcAvail
                    ? $"Tiered ASTC texture cache (4×4 UI / 6×6 world / 8×8 LOD) is available for {variants!.ActiveDisplayName} and installed mods (Upstate Liberty, HD maps, custom mods). Click Rebuild ASTC after adding or updating texture mods."
                    : $"No ASTC texture cache detected for {variants!.ActiveDisplayName} yet. Click Build ASTC Cache to encode textures locally (Arm astcenc) and push to the headset.", "caption")));

            var origBtn = MakeAsyncButton("Original", () => !astcOn ? Task.CompletedTask : SwitchHeadsetAstcAsync(false), !astcOn ? "tab-active" : "tab-idle");
            origBtn.MinWidth = 88;
            origBtn.IsEnabled = !IsBusy;
            var astcBtn = MakeAsyncButton("ASTC Cache", () => astcOn ? Task.CompletedTask : SwitchHeadsetAstcAsync(true), astcOn ? "tab-active" : "tab-idle");
            astcBtn.MinWidth = 104;
            astcBtn.IsEnabled = !IsBusy && astcAvail;
            var buildAstcBtn = MakeAsyncButton(astcAvail ? "Rebuild ASTC" : "Build ASTC Cache", () => BuildHeadsetAstcCacheAsync(activeVariant), astcAvail ? null : "accent");
            buildAstcBtn.IsEnabled = !IsBusy;

            var controls = HStack(8, MakeSegmentedBox(origBtn, astcBtn), buildAstcBtn);
            controls.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(controls, 1);
            texRow.Children.Add(controls);

            content.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
            content.Children.Add(texRow);

            // Optional Standalone HD Pause Map row (1024x1024/tile: menu_map_quest.txd / menu_map_upstate_quest.txd)
            var hdMaps = hs.HdMenuMaps ?? new HdMenuMapStatus(false, false, hs.Upstate.Installed);
            var hdPillText = hdMaps.AllApplicableInstalled ? "HD Maps Ready"
                : hdMaps.StockInstalled ? "Stock Only"
                : "Default Map";
            var hdPillClass = hdMaps.AllApplicableInstalled ? "pill-green" : "pill-muted";
            var hdCopy = hdMaps.AllApplicableInstalled
                ? (hdMaps.UpstateInstalled
                    ? "Optional 1024×1024/tile AI-upscaled pause & LovePad maps are installed on the headset for both Stock Liberty City and Upstate Liberty."
                    : "Optional 1024×1024/tile AI-upscaled pause & LovePad map (menu_map_quest.txd) is installed on the headset.")
                : hdMaps.StockInstalled && hdMaps.UpstateDataAvailable
                    ? "Stock HD map is installed on the headset, but menu_map_upstate_quest.txd is missing for Upstate Liberty. Click Regenerate HD Maps to build and push both (1024×1024/tile)."
                    : "Optional 1024×1024/tile AI-upscaled pause & LovePad maps are not generated on the headset yet (the game falls back to stock menu.txd). Requires Python (pillow + numpy) and realesrgan-ncnn-vulkan on PATH.";
            var hdRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
            hdRow.Children.Add(VStack(2,
                LabelWithPills("HD Pause Map (Standalone)", Pill(hdPillText, hdPillClass)),
                Copy(hdCopy, "caption")));
            var hdBtn = MakeAsyncButton(
                hdMaps.AnyInstalled ? "Regenerate HD Maps" : "Generate HD Maps",
                () => GenerateHeadsetHdMenuMapsAsync(activeVariant));
            hdBtn.IsEnabled = !IsBusy;
            hdBtn.VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(hdBtn, 1);
            hdRow.Children.Add(hdBtn);

            content.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
            content.Children.Add(hdRow);
        }

        if (variants is not null)
        {
            content.Children.Add(Copy($"Config file: {variants.SettingsPath}", "dim"));
        }

        return Card(content);
    }

    private Border BuildVariantOptionTile(string title, string description, bool installed, bool active, bool canSelect, Func<Task> onSelect, string? actionTextOverride = null)
    {
        var titleBlock = new TextBlock
        {
            Text = title,
            FontSize = 13.5,
            LineHeight = 18,
            FontWeight = Avalonia.Media.FontWeight.Bold,
            Foreground = BrushRes("CreamBrush"),
            VerticalAlignment = VerticalAlignment.Center
        };
        var header = HStack(8,
            titleBlock,
            Pill(active ? "Active" : installed ? "Installed" : "Not Installed",
                active ? "pill-green" : installed ? "pill-cyan" : "pill-muted"));
        header.VerticalAlignment = VerticalAlignment.Center;

        var buttonText = actionTextOverride ?? (active ? "Currently Selected" : installed ? $"Use {title}" : "Not Installed");
        var actionBtn = MakeAsyncButton(
            buttonText,
            onSelect,
            active ? null : (installed || actionTextOverride is not null) ? "accent" : null);
        actionBtn.HorizontalAlignment = HorizontalAlignment.Left;
        actionBtn.IsEnabled = canSelect;

        var border = new Border
        {
            Classes = { "card-subtle" },
            Padding = new Thickness(14),
            BorderBrush = active ? BrushRes("CyanBrush") : BrushRes("LineBrush"),
            BorderThickness = new Thickness(active ? 1.5 : 1),
            Child = VStack(8, header, Copy(description, "caption"), actionBtn)
        };
        return border;
    }

    private Border BuildUpstateModeCard(bool isPcvr, PcvrAssetState? pcvrAssets)
    {
        var upStatus = isPcvr ? pcvrAssets?.Upstate : standaloneHeadsetState?.Upstate;
        var installed = upStatus?.Installed == true;
        var enabled = upStatus is { Installed: true, Enabled: true };
        var supported = upStatus?.Supported == true;

        var (pillText, pillClass) = upStatus switch
        {
            null when !isPcvr => ("Not Checked", "pill-muted"),
            null => ("PCVR Data Not Prepared", "pill-muted"),
            { Installed: true, Enabled: true } => ("Upstate Liberty Active", "pill-green"),
            { Installed: true, Supported: true } => ("Stock (Non-Upstate) Active", "pill-cyan"),
            { Installed: true, Supported: false } => ("Stock Active (Engine Update Needed)", "pill-amber"),
            _ => ("Stock Active (Upstate Not Installed)", "pill-muted")
        };

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        header.Children.Add(LabelWithPills("Upstate Liberty Mode", Pill(pillText, pillClass)));

        var stockBtn = MakeAsyncButton("Stock (Non-Upstate)",
            () => !enabled ? Task.CompletedTask : (isPcvr ? SwitchPcvrUpstateAsync(false) : SwitchHeadsetUpstateAsync(false)),
            upStatus is not null && !enabled ? "tab-active" : "tab-idle");
        stockBtn.MinWidth = 148;
        stockBtn.IsEnabled = !IsBusy && upStatus is not null;

        var upBtn = MakeAsyncButton("Upstate Liberty v1.1.2",
            () => enabled ? Task.CompletedTask : (isPcvr ? SwitchPcvrUpstateAsync(true) : SwitchHeadsetUpstateAsync(true)),
            enabled ? "tab-active" : "tab-idle");
        upBtn.MinWidth = 160;
        upBtn.IsEnabled = !IsBusy && installed && supported;

        var rightControls = HStack(8,
            MakeSegmentedBox(stockBtn, upBtn),
            MakeButton("Manage Mods →", () =>
            {
                modTarget = isPcvr ? PcvrWorkflow.HostTarget : GameTarget.Quest;
                NavigateTo(LauncherViewMode.Configuration, ConfigSection.Mods);
            }));
        rightControls.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(rightControls, 1);
        header.Children.Add(rightControls);

        var note = !installed
            ? "Upstate Liberty is not installed on this target yet. Install it from the Mods page to switch between Stock Liberty City and Upstate Liberty."
            : !supported
                ? (isPcvr
                    ? "Upstate Liberty files are installed, but the active PCVR build does not advertise Upstate runtime support yet. Update or rebuild PCVR first."
                    : "Upstate Liberty files are installed, but the headset has not registered runtime support yet. Launch Liberty City VR once on the headset (into the menu), then refresh. Every standard APK already includes Upstate support.")
                : enabled
                    ? "Upstate Liberty v1.1.2 will launch with isolated Upstate save slots. Click Stock (Non-Upstate) above to return to classic Liberty City before launching."
                    : "Stock (Non-Upstate) Liberty City is active. Click Upstate Liberty v1.1.2 above to enable the map expansion before launching.";

        return Card(VStack(10, header, Copy(note, "caption")));
    }

    private Border BuildTriPackAppearanceCard(PcvrAssetState? pcvrAssets)
    {
        var hostPcvr = PcvrWorkflow.HostTarget;
        var tri = pcvrAssets?.TriPack;
        if (pcvrAssets is null || tri is null || !tri.Installed)
        {
            var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
            header.Children.Add(LabelWithPills("Tri-Pack III Appearance", Pill("Not Installed", "pill-muted")));
            var installBtn = MakeButton("Install Tri-Pack III in Mods →", () =>
            {
                modTarget = hostPcvr;
                NavigateTo(LauncherViewMode.Configuration, ConfigSection.Mods);
            }, "accent");
            installBtn.IsEnabled = !IsBusy;
            Grid.SetColumn(installBtn, 1);
            header.Children.Add(installBtn);

            return Card(VStack(10,
                header,
                Copy("Install Tri-Pack III from the Mods page to unlock pre-launch configuration for HD Vehicles & Wheels, Police Car variant, Patriot & Cuban Hermes liveries, Vehicle Data, HD HUD & Radar, HD Weapons, HD Fonts, HD Particles, and HD Claude.", "caption")));
        }

        var topRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        topRow.Children.Add(LabelWithPills("Tri-Pack III Appearance",
            Pill($"{tri.ActivePackCount} / {tri.AvailablePackCount} HD Packs On", tri.ActivePackCount > 0 ? "pill-green" : "pill-muted"),
            Pill($"Package v{tri.Batch}", "pill-cyan")));

        var enableAllBtn = MakeButton("Enable All HD", () => ApplyTriPackChange(tri with
        {
            Vehicles = tri.VehiclesAvailable,
            HudRadar = tri.HudAvailable,
            Weapons = tri.WeaponsAvailable,
            Fonts = tri.FontsAvailable,
            Particles = tri.ParticlesAvailable,
            Claude = tri.ClaudeAvailable
        }));
        enableAllBtn.IsEnabled = !IsBusy;

        var disableAllBtn = MakeButton("Disable All", () => ApplyTriPackChange(tri with
        {
            Vehicles = false,
            HudRadar = false,
            Weapons = false,
            Fonts = false,
            Particles = false,
            Claude = false
        }));
        disableAllBtn.IsEnabled = !IsBusy;

        var quickButtons = HStack(8, enableAllBtn, disableAllBtn);
        quickButtons.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(quickButtons, 1);
        topRow.Children.Add(quickButtons);

        var content = VStack(12,
            topRow,
            Copy("Configure every Tri-Pack III option normally found in the in-game Appearance → Tri-Pack III menu. Changes are saved immediately to vr_settings.ini for your next launch.", "caption"));

        if (pcvrAssets.Variants.ActiveVariant != "pc")
        {
            var xboxNotice = new Border
            {
                Background = new SolidColorBrush(Color.Parse("#2B2314")),
                BorderBrush = BrushRes("AmberBrush"),
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(8),
                Padding = new Thickness(12, 8),
                Child = Copy("Original Xbox is currently selected as your Base Assets source. Tri-Pack III only loads when PC Classic is active — your choices below are still saved for PC Classic.", "caption")
            };
            content.Children.Add(xboxNotice);
        }

        if (!tri.EngineSupported)
        {
            var engineNotice = new Border
            {
                Background = new SolidColorBrush(Color.Parse("#2B2314")),
                BorderBrush = BrushRes("AmberBrush"),
                BorderThickness = new Thickness(1),
                CornerRadius = new CornerRadius(8),
                Padding = new Thickness(12, 8),
                Child = Copy("Your active PCVR build does not advertise Tri-Pack III runtime support yet. Rebuild or update PCVR under Build & Install to activate these packs in-game.", "caption")
            };
            content.Children.Add(engineNotice);
        }

        // Two-column layout: Left = 6 HD asset toggles; Right = 4 Vehicle Variant & Livery selectors
        var grid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 18 };

        var packsPanel = VStack(8,
            Copy("HD ASSET PACKS", "section"),
            BuildTriPackToggle(
                "HD Vehicles & Wheels",
                "Replaces GTA III car models and wheel meshes (required for Police Car, liveries, and Vehicle Data).",
                tri.Vehicles,
                tri.VehiclesAvailable,
                v => ApplyTriPackChange(tri with { Vehicles = v })),
            BuildTriPackToggle(
                "HD HUD & Radar",
                "High-resolution HUD icons, weapon icons, and radar map tiles.",
                tri.HudRadar,
                tri.HudAvailable,
                v => ApplyTriPackChange(tri with { HudRadar = v })),
            BuildTriPackToggle(
                "HD Weapons",
                "High-resolution first-person and world weapon models and textures.",
                tri.Weapons,
                tri.WeaponsAvailable,
                v => ApplyTriPackChange(tri with { Weapons = v })),
            BuildTriPackToggle(
                "HD Fonts",
                "Sharp HD menu, subtitle, and HUD font textures.",
                tri.Fonts,
                tri.FontsAvailable,
                v => ApplyTriPackChange(tri with { Fonts = v })),
            BuildTriPackToggle(
                "HD Particles",
                "Upgraded smoke, flames, blood, sparks, and explosion textures.",
                tri.Particles,
                tri.ParticlesAvailable,
                v => ApplyTriPackChange(tri with { Particles = v })),
            BuildTriPackToggle(
                "HD Claude",
                "Upgraded player character model and textures.",
                tri.Claude,
                tri.ClaudeAvailable,
                v => ApplyTriPackChange(tri with { Claude = v })));

        var vehicleOptsEnabled = tri.VehiclesAvailable && tri.Vehicles;
        var vehiclePanel = VStack(10,
            Copy("VEHICLE VARIANTS & LIVERIES", "section"),
            Copy(vehicleOptsEnabled
                ? "These options customize the Tri-Pack III HD vehicle pack."
                : "Enable HD Vehicles & Wheels on the left to activate Police Car, liveries, and Vehicle Data options.", "caption"),
            BuildTriPackChoice(
                "Police Car",
                "Choose between the release LCPD cruiser or the beta blue-and-white police cruiser.",
                TriPackConfig.PoliceChoices,
                tri.PoliceBeta ? 1 : 0,
                tri.PoliceAvailable && vehicleOptsEnabled,
                idx => ApplyTriPackChange(tri with { PoliceBeta = idx == 1 })),
            BuildTriPackChoice(
                "Patriot Livery",
                "Select the paint scheme used for the Tri-Pack III Patriot.",
                TriPackConfig.PatriotLiveryChoices,
                tri.PatriotLivery,
                tri.VehicleOptionsAvailable && vehicleOptsEnabled,
                idx => ApplyTriPackChange(tri with { PatriotLivery = idx })),
            BuildTriPackChoice(
                "Cuban Hermes Livery",
                "Select GTA III or Vice City flame livery styling for the Cuban Hermes.",
                TriPackConfig.CubanLiveryChoices,
                tri.CubanLivery,
                tri.VehicleOptionsAvailable && vehicleOptsEnabled,
                idx => ApplyTriPackChange(tri with { CubanLivery = idx })),
            BuildTriPackChoice(
                "Vehicle Data",
                "Classic preserves original handling/colors/collisions; Tri-Pack uses tuned Tri-Pack vehicle data.",
                TriPackConfig.VehicleDataChoices,
                tri.VehicleData,
                tri.VehicleOptionsAvailable && vehicleOptsEnabled,
                idx => ApplyTriPackChange(tri with { VehicleData = idx })));

        Grid.SetColumn(packsPanel, 0);
        Grid.SetColumn(vehiclePanel, 1);
        grid.Children.Add(packsPanel);
        grid.Children.Add(vehiclePanel);

        content.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
        content.Children.Add(grid);
        return Card(content);
    }

    private Border BuildTriPackToggle(string title, string description, bool isChecked, bool available, Action<bool> onChanged)
    {
        var cb = new CheckBox
        {
            IsChecked = isChecked,
            IsEnabled = !IsBusy && available,
            VerticalAlignment = VerticalAlignment.Center,
            Content = VStack(1,
                new TextBlock { Text = title, FontSize = 13, LineHeight = 17, FontWeight = Avalonia.Media.FontWeight.SemiBold, Foreground = BrushRes(available ? "CreamBrush" : "DimBrush") },
                new TextBlock { Text = available ? description : "Not included in this installed Tri-Pack package version.", FontSize = 11.5, LineHeight = 15, Foreground = BrushRes("MutedBrush"), TextWrapping = TextWrapping.Wrap })
        };
        cb.IsCheckedChanged += (_, _) => onChanged(cb.IsChecked == true);
        return new Border
        {
            Classes = { "card-subtle" },
            Padding = new Thickness(12, 8),
            Child = cb
        };
    }

    private Border BuildTriPackChoice(string title, string description, string[] choices, int selectedIndex, bool enabled, Action<int> onChanged)
    {
        var combo = new ComboBox
        {
            MinWidth = 144,
            VerticalAlignment = VerticalAlignment.Center,
            IsEnabled = !IsBusy && enabled
        };
        foreach (var choice in choices) combo.Items.Add(choice);
        combo.SelectedIndex = Math.Clamp(selectedIndex, 0, choices.Length - 1);
        combo.SelectionChanged += (_, _) =>
        {
            if (combo.SelectedIndex >= 0 && combo.SelectedIndex != selectedIndex)
                onChanged(combo.SelectedIndex);
        };

        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        var left = VStack(2,
            new TextBlock { Text = title, FontSize = 13, LineHeight = 17, FontWeight = Avalonia.Media.FontWeight.SemiBold, Foreground = BrushRes(enabled ? "CreamBrush" : "DimBrush") },
            new TextBlock { Text = description, FontSize = 11.5, LineHeight = 15, Foreground = BrushRes("MutedBrush"), TextWrapping = TextWrapping.Wrap });
        Grid.SetColumn(left, 0);
        Grid.SetColumn(combo, 1);
        row.Children.Add(left);
        row.Children.Add(combo);

        return new Border
        {
            Classes = { "card-subtle" },
            Padding = new Thickness(12, 10),
            Child = row
        };
    }

    private async Task InstallPortableVariantAsync(string variantId)
    {
        var isPc = variantId == "pc";
        var source = isPc ? settings.GameDirectory : settings.XboxIsoPath;
        if (isPc)
        {
            if (string.IsNullOrWhiteSpace(source) || GameAssetValidator.ValidatePcFolder(source) is not null)
            {
                source = await PickFolderAsync("Select GTA III PC installation folder (contains data, models, Audio)", source);
                if (string.IsNullOrWhiteSpace(source)) return;
                settings.GameDirectory = draft.GameDirectory = source;
                TryPersistSettings(settings);
            }
        }
        else
        {
            if (string.IsNullOrWhiteSpace(source) || GameAssetValidator.ValidateXboxIso(source) is not null)
            {
                source = await PickOpenFileAsync("Select Original Xbox GTA III US 1.0 ISO", source,
                    [new Avalonia.Platform.Storage.FilePickerFileType("Xbox disc image") { Patterns = ["*.iso", "*.ISO"] }]);
                if (string.IsNullOrWhiteSpace(source)) return;
                settings.XboxIsoPath = draft.XboxIsoPath = source;
                TryPersistSettings(settings);
            }
        }

        var label = isPc ? "PC Classic" : "Original Xbox";
        await RunBackgroundWorkAsync($"Installing {label} Variant", async (log, runner, token) =>
        {
            await PortablePcvrSetup.InstallVariantIntoPortableAsync(
                profile,
                settings,
                variantId,
                source,
                allowUnverifiedXboxIso: false,
                runner,
                log,
                token);
            appearanceStatusBanner = $"{label} variant installed and validated. You can now switch to it anytime.";
        }, notifyCompletion: true);
    }

    private void SwitchPcvrBc7(bool enable)
    {
        try
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            PreLaunchAssets.SetPcvrBc7(paths, enable);
            RefreshPcvrAssetState();
            appearanceStatusBanner = enable
                ? "PCVR Texture Format set to BC7 Cache (takes effect on next launch)."
                : "PCVR Texture Format set to Original (BC7 cache preserved on disk).";
            Render();
        }
        catch (Exception ex)
        {
            appearanceStatusBanner = "Could not update PCVR texture format: " + ex.Message;
            ShowQuickNotice("Texture Format (PCVR)", appearanceStatusBanner, isError: true);
            Render();
        }
    }

    private async Task BuildPcvrBc7CacheAsync(string variantId)
    {
        var label = variantId == "xbox" ? "Original Xbox" : "PC Classic";
        await RunBackgroundWorkAsync($"Building PCVR BC7 Texture Cache ({label})", async (log, _, token) =>
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            var count = await VariantInstaller.BuildBc7ForInstalledVariantAsync(paths.Data, variantId, log, token);
            PreLaunchAssets.SetPcvrBc7(paths, true);
            RefreshPcvrAssetState();
            appearanceStatusBanner = $"Built PCVR BC7 cache for {label} ({count:N0} unique textures) and enabled BC7 Cache.";
        });
    }

    private async Task GeneratePcvrHdMenuMapsAsync()
    {
        await RunBackgroundWorkAsync("Generating PCVR HD Pause Maps", async (log, _, token) =>
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            var runner = new CommandRunner(log);
            var result = await HdMenuMapGenerator.GenerateForPcvrAsync(
                settings, PcvrWorkflow.HostTarget, runner, log, token, customDataRoot: paths.Data);
            RefreshPcvrAssetState();
            var bc7Note = result.RebuiltBc7Variants is { Count: > 0 }
                ? $" and refreshed BC7 cache ({string.Join(", ", result.RebuiltBc7Variants)})"
                : "";
            appearanceStatusBanner = $"Generated {result.GeneratedFiles.Count} PCVR HD pause map file(s) in {Path.Combine(paths.Data, "models")}{bc7Note}.";
        });
    }

    private async Task BuildHeadsetAstcCacheAsync(string variantId)
    {
        var label = variantId == "xbox" ? "Original Xbox" : "PC Classic";
        await RunBackgroundWorkAsync($"Building Standalone ASTC Texture Cache ({label})", async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb()
                ?? throw new IOException("ADB is unavailable.");
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true)
                ?? throw new IOException("Connect an authorized standalone headset first.");
            var count = await VariantInstaller.BuildAndDeployAstcForHeadsetVariantAsync(
                settings, device, variantId, runner, log, token);
            standaloneHeadsetState = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            appearanceStatusBanner = $"Built and deployed standalone ASTC cache for {label} ({count:N0} unique textures) on personal {device.Model} device.";
        });
    }

    private async Task GenerateHeadsetHdMenuMapsAsync(string variantId)
    {
        await RunBackgroundWorkAsync("Generating Standalone HD Pause Maps (1024×1024)", async (log, runner, token) =>
        {
            var adb = new Toolchain(settings, runner, log).FindAdb()
                ?? throw new IOException("ADB is unavailable.");
            var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true)
                ?? throw new IOException("Connect an authorized standalone headset first.");
            var result = await HdMenuMapGenerator.GenerateForQuestAsync(
                settings, device, variantId, runner, log, token);
            standaloneHeadsetState = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            var astcNote = result.RebuiltBc7Variants is { Count: > 0 }
                ? $" and refreshed ASTC cache ({string.Join(", ", result.RebuiltBc7Variants)})"
                : "";
            appearanceStatusBanner = $"Generated and installed {result.GeneratedFiles.Count} standalone HD pause map file(s) (1024×1024) on personal {device.Model} device{astcNote}.";
        });
    }

    private void ApplyTriPackChange(TriPackConfig updated)
    {
        try
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            PreLaunchAssets.SavePcvrTriPack(paths, updated);
            RefreshPcvrAssetState();
            appearanceStatusBanner = "Saved Tri-Pack III appearance settings to vr_settings.ini.";
            Render();
        }
        catch (Exception ex)
        {
            appearanceStatusBanner = "Could not save Tri-Pack III settings: " + ex.Message;
            ShowQuickNotice("Tri-Pack III Settings", appearanceStatusBanner, isError: true);
            Render();
        }
    }
}
