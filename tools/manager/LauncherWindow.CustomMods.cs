using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Platform.Storage;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    private const string ModReorderPrefix = "lcvr-mod-reorder:";

    private string? TryResolvePcvrModsRoot()
    {
        try
        {
            return ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
        }
        catch (Exception)
        {
            return null;
        }
    }

    private void RefreshPcvrCustomModsFromDisk()
    {
        var modsRoot = TryResolvePcvrModsRoot();
        pcvrCustomMods = modsRoot is not null && Directory.Exists(modsRoot)
            ? ModPackageManager.InspectInstalledMods(modsRoot)
            : [];
        var validIds = pcvrCustomMods.Select(m => m.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        selectedPcvrModIds.RemoveWhere(id => !validIds.Contains(id));
    }

    private Control BuildCustomModsSection()
    {
        var showPcvr = !IsStandaloneOnly;
        var showHeadset = !IsPcvrPortable;
        var showDual = showPcvr && showHeadset;

        if (showPcvr)
            RefreshPcvrCustomModsFromDisk();

        // Compact immutable-layer bar so the user sees the locked foundation without wasting vertical space.
        var lockedBar = Card(
            new WrapPanel
            {
                Orientation = Orientation.Horizontal,
                Children =
                {
                    AddMargin(Pill("🔒 Locked Layer 1: Upstate Liberty", "pill-muted"), new Thickness(0, 0, 8, 2)),
                    AddMargin(Pill("🔒 Locked Layer 2: Tri-Pack III (PCVR)", "pill-muted"), new Thickness(0, 0, 8, 2)),
                    AddMargin(Pill("Custom Mods: Top = Highest Priority", "pill-cyan"), new Thickness(0, 0, 8, 2)),
                    new TextBlock
                    {
                        Text = "Drag rows by ⋮⋮ or use ↑ / ↓ to reorder mods/load_order.txt.",
                        Classes = { "caption" },
                        VerticalAlignment = VerticalAlignment.Center
                    }
                }
            },
            "card-subtle");

        Control panesControl;
        if (showDual)
        {
            var dual = new Grid
            {
                ColumnDefinitions = new ColumnDefinitions("*,*"),
                ColumnSpacing = 14,
                VerticalAlignment = VerticalAlignment.Stretch
            };
            var pcvrPane = BuildCustomModPane(isHeadset: false);
            var headsetPane = BuildCustomModPane(isHeadset: true);
            Grid.SetColumn(pcvrPane, 0);
            Grid.SetColumn(headsetPane, 1);
            dual.Children.Add(pcvrPane);
            dual.Children.Add(headsetPane);
            panesControl = dual;
        }
        else if (showPcvr)
        {
            panesControl = BuildCustomModPane(isHeadset: false);
        }
        else
        {
            panesControl = BuildCustomModPane(isHeadset: true);
        }

        var layout = new Grid
        {
            RowDefinitions = showDual ? new RowDefinitions("Auto,*,Auto") : new RowDefinitions("Auto,*"),
            RowSpacing = 12,
            VerticalAlignment = VerticalAlignment.Stretch
        };
        Grid.SetRow(lockedBar, 0);
        layout.Children.Add(lockedBar);
        Grid.SetRow(panesControl, 1);
        layout.Children.Add(panesControl);

        if (showDual)
        {
            var transferBar = BuildCustomModTransferBar();
            Grid.SetRow(transferBar, 2);
            layout.Children.Add(transferBar);
        }

        return layout;
    }

    private static T AddMargin<T>(T control, Thickness margin) where T : Control
    {
        control.Margin = margin;
        return control;
    }

    private Border BuildCustomModPane(bool isHeadset)
    {
        var paneKey = isHeadset ? "headset" : "pcvr";
        var mods = isHeadset ? headsetCustomMods : pcvrCustomMods;
        var selected = isHeadset ? selectedHeadsetModIds : selectedPcvrModIds;
        var pcvrModsRoot = isHeadset ? null : TryResolvePcvrModsRoot();
        var paneReady = isHeadset ? headsetModsConnected : pcvrModsRoot is not null;

        var titleGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        var titleText = isHeadset ? "STANDALONE HEADSET MODS" : "PCVR CUSTOM MODS";
        var countPill = Pill($"{mods.Count} mod{(mods.Count == 1 ? "" : "s")}", mods.Count > 0 ? "pill-cyan" : "pill-muted");
        var leftTitle = HStack(8, Copy(titleText, "section"), countPill);
        leftTitle.VerticalAlignment = VerticalAlignment.Center;
        titleGrid.Children.Add(leftTitle);

        if (isHeadset)
        {
            var hsPill = headsetModsChecking
                ? Pill("Checking…", "pill-cyan")
                : headsetModsConnected
                    ? Pill(headsetModsStatus ?? "Connected", "pill-green")
                    : Pill(headsetModsStatus ?? "Disconnected", "pill-muted");
            Grid.SetColumn(hsPill, 1);
            titleGrid.Children.Add(hsPill);
        }
        else if (pcvrModsRoot is not null)
        {
            var openBtn = MakeButton("Open mods/", () => OpenLocalFolder(pcvrModsRoot));
            openBtn.MinHeight = 26;
            openBtn.Padding = new Thickness(9, 2);
            Grid.SetColumn(openBtn, 1);
            titleGrid.Children.Add(openBtn);
        }

        // Toolbar: Add Archive, Add Folder, Select All, Clear
        var addArchiveBtn = MakeAsyncButton("Add Archive…", () => PickAndImportModArchiveAsync(isHeadset), "accent");
        var addFolderBtn = MakeAsyncButton("Add Folder…", () => PickAndImportModFolderAsync(isHeadset));
        var selAllBtn = MakeButton("Select All", () =>
        {
            selected.Clear();
            foreach (var m in mods) selected.Add(m.Id);
            Render();
        });
        var clrBtn = MakeButton("Clear", () => { selected.Clear(); Render(); });

        addArchiveBtn.MinHeight = addFolderBtn.MinHeight = selAllBtn.MinHeight = clrBtn.MinHeight = 28;
        addArchiveBtn.Padding = addFolderBtn.Padding = selAllBtn.Padding = clrBtn.Padding = new Thickness(10, 3);
        addArchiveBtn.IsEnabled = !IsBusy && paneReady;
        addFolderBtn.IsEnabled = !IsBusy && paneReady;
        selAllBtn.IsEnabled = !IsBusy && paneReady && mods.Count > 0;
        clrBtn.IsEnabled = !IsBusy && selected.Count > 0;

        var toolbar = new WrapPanel { Orientation = Orientation.Horizontal };
        foreach (var b in new[] { addArchiveBtn, addFolderBtn, selAllBtn, clrBtn })
        {
            b.Margin = new Thickness(0, 0, 6, 4);
            toolbar.Children.Add(b);
        }

        var rowsPanel = VStack(6);
        if (!paneReady)
        {
            rowsPanel.Children.Add(Copy(
                isHeadset
                    ? "Connect an authorized Quest 3, Quest 2, or Pico 4 / 4 Pro over USB and click ↻ Refresh Headset to inspect, reorder, install, or sync standalone mods."
                    : "PCVR data folder is not prepared yet. Prepare PCVR data in Build & Install first.",
                "dim"));
        }
        else if (mods.Count == 0)
        {
            rowsPanel.Children.Add(Copy(
                "No custom mods installed yet. Drop a .zip, .7z, .rar archive or mod folder here, or click Add Archive… above.",
                "dim"));
        }
        else
        {
            for (int i = 0; i < mods.Count; i++)
            {
                rowsPanel.Children.Add(BuildCustomModRow(mods[i], i, mods.Count, isHeadset, paneKey, selected));
            }
        }

        var listScroll = new ScrollViewer
        {
            VerticalAlignment = VerticalAlignment.Stretch,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            Content = rowsPanel
        };

        var dropHint = Copy(
            paneReady
                ? "Drop .zip / .7z / .rar mod archives or folders onto this panel to import."
                : "",
            "dim");
        dropHint.IsVisible = paneReady;

        var paneGrid = new Grid
        {
            RowDefinitions = new RowDefinitions("Auto,Auto,*,Auto"),
            RowSpacing = 10,
            VerticalAlignment = VerticalAlignment.Stretch
        };
        Grid.SetRow(titleGrid, 0);
        paneGrid.Children.Add(titleGrid);
        Grid.SetRow(toolbar, 1);
        paneGrid.Children.Add(toolbar);
        Grid.SetRow(listScroll, 2);
        paneGrid.Children.Add(listScroll);
        Grid.SetRow(dropHint, 3);
        paneGrid.Children.Add(dropHint);

        var paneCard = Card(paneGrid);
        paneCard.VerticalAlignment = VerticalAlignment.Stretch;
        if (isHeadset && !headsetModsConnected)
            paneCard.Opacity = 0.65;

        if (paneReady)
        {
            DragDrop.SetAllowDrop(paneCard, true);
            paneCard.AddHandler(DragDrop.DragOverEvent, (sender, e) => OnModPaneDragOver(sender, e, paneKey));
            paneCard.AddHandler(DragDrop.DropEvent, (sender, e) => OnModPaneDrop(sender, e, isHeadset, paneKey));
        }

        return paneCard;
    }

    private Border BuildCustomModRow(
        InstalledModInfo mod,
        int index,
        int totalCount,
        bool isHeadset,
        string paneKey,
        HashSet<string> selected)
    {
        var rowGrid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("Auto,Auto,*,Auto"),
            ColumnSpacing = 8
        };

        // Col 0: Multi-select checkbox
        var selectCb = new CheckBox
        {
            IsChecked = selected.Contains(mod.Id),
            IsEnabled = !IsBusy,
            VerticalAlignment = VerticalAlignment.Center
        };
        selectCb.IsCheckedChanged += (_, _) =>
        {
            if (selectCb.IsChecked == true) selected.Add(mod.Id);
            else selected.Remove(mod.Id);
            Render();
        };
        Grid.SetColumn(selectCb, 0);
        rowGrid.Children.Add(selectCb);

        // Col 1: Drag handle + priority rank
        var dragHandle = new Border
        {
            Padding = new Thickness(4, 2),
            CornerRadius = new CornerRadius(4),
            VerticalAlignment = VerticalAlignment.Center,
            Cursor = new Cursor(StandardCursorType.Hand),
            Child = Copy($"⋮⋮ #{index + 1}", "mono")
        };
        ToolTip.SetTip(dragHandle, "Drag onto another mod row to change load order priority (top wins).");
        dragHandle.PointerPressed += async (_, e) =>
        {
            if (IsBusy || totalCount < 2) return;
            if (!e.GetCurrentPoint(dragHandle).Properties.IsLeftButtonPressed) return;
            var transfer = new DataTransfer();
            transfer.Add(DataTransferItem.CreateText($"{ModReorderPrefix}{paneKey}:{mod.Id}"));
            await DragDrop.DoDragDropAsync(e, transfer, DragDropEffects.Move);
        };
        Grid.SetColumn(dragHandle, 1);
        rowGrid.Children.Add(dragHandle);

        // Col 2: Mod info & asset pills
        var pills = new WrapPanel { Orientation = Orientation.Horizontal };
        void AddTag(string text, string cls, string? tip = null)
        {
            var p = Pill(text, cls);
            p.Margin = new Thickness(0, 2, 5, 0);
            if (!string.IsNullOrEmpty(tip)) ToolTip.SetTip(p, tip);
            pills.Children.Add(p);
        }

        AddTag(mod.Enabled ? "Enabled" : "Disabled", mod.Enabled ? "pill-green" : "pill-muted");
        if (mod.Platform == ModPlatformSupport.PcvrOnly)
            AddTag("PCVR Only", "pill-amber", "Contains PCVR-only assets (e.g. .dds BC7 textures) and will be skipped when transferring to Quest/Pico.");
        else if (mod.Platform == ModPlatformSupport.StandaloneOnly)
            AddTag("Standalone Only", "pill-amber", "Marked standalone-only in mod.json.");
        if (mod.ImageCount > 0) AddTag($"IMG ×{mod.ImageCount}", "pill-cyan");
        if (mod.IdeCount + mod.IplCount > 0) AddTag($"Map ×{mod.IdeCount + mod.IplCount}", "pill-cyan");
        if (mod.CleoCount > 0) AddTag($"CLEO ×{mod.CleoCount}", "pill-cyan");
        if (mod.LuaCount > 0) AddTag($"Lua ×{mod.LuaCount}", "pill-cyan");
        if (mod.FxtCount > 0) AddTag($"FXT ×{mod.FxtCount}", "pill-muted");
        if (mod.AutoGenerated) AddTag("Auto-wrapped", "pill-muted", "mod.json was generated automatically during import.");
        if (mod.Conflicts.Count > 0)
            AddTag($"⚠ {mod.Conflicts.Count} conflict{(mod.Conflicts.Count == 1 ? "" : "s")}", "pill-amber",
                "Overlapping files (higher mod in list wins):\n" + string.Join("\n", mod.Conflicts));

        var infoStack = VStack(2,
            Copy($"{mod.Name}  ({mod.Id} · v{mod.Version} · {FormatBytesCompact(mod.TotalBytes)})", "label"),
            pills);
        infoStack.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(infoStack, 2);
        rowGrid.Children.Add(infoStack);

        // Col 3: Reorder ↑/↓, Toggle Enable, Remove
        var upBtn = MakeAsyncButton("↑", () => MoveCustomModAsync(isHeadset, mod.Id, index - 1));
        var dnBtn = MakeAsyncButton("↓", () => MoveCustomModAsync(isHeadset, mod.Id, index + 1));
        var toggleBtn = MakeAsyncButton(mod.Enabled ? "Disable" : "Enable", () => ToggleCustomModEnabledAsync(isHeadset, mod.Id, !mod.Enabled));
        var delBtn = MakeAsyncButton("✕", () => RemoveCustomModAsync(isHeadset, mod), "danger");

        upBtn.MinHeight = dnBtn.MinHeight = toggleBtn.MinHeight = delBtn.MinHeight = 26;
        upBtn.Padding = dnBtn.Padding = new Thickness(7, 2);
        toggleBtn.Padding = new Thickness(8, 2);
        delBtn.Padding = new Thickness(7, 2);

        upBtn.IsEnabled = !IsBusy && index > 0;
        dnBtn.IsEnabled = !IsBusy && index < totalCount - 1;
        toggleBtn.IsEnabled = !IsBusy;
        delBtn.IsEnabled = !IsBusy;
        ToolTip.SetTip(upBtn, "Move up (higher override priority)");
        ToolTip.SetTip(dnBtn, "Move down (lower override priority)");
        ToolTip.SetTip(delBtn, $"Remove '{mod.Name}'");

        var actions = HStack(4, upBtn, dnBtn, toggleBtn, delBtn);
        actions.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(actions, 3);
        rowGrid.Children.Add(actions);

        var rowCard = new Border
        {
            Classes = { "card" },
            Padding = new Thickness(10, 8),
            Opacity = mod.Enabled ? 1.0 : 0.68,
            Child = rowGrid
        };

        // Allow dropping another row from the same pane onto this row to reorder.
        DragDrop.SetAllowDrop(rowCard, true);
        rowCard.AddHandler(DragDrop.DragOverEvent, (_, e) =>
        {
            if (IsBusy) { e.DragEffects = DragDropEffects.None; return; }
            var text = e.DataTransfer.TryGetText();
            if (text is not null && text.StartsWith($"{ModReorderPrefix}{paneKey}:", StringComparison.Ordinal))
            {
                e.DragEffects = DragDropEffects.Move;
                e.Handled = true;
            }
        });
        rowCard.AddHandler(DragDrop.DropEvent, async (_, e) =>
        {
            if (IsBusy) return;
            var text = e.DataTransfer.TryGetText();
            var prefix = $"{ModReorderPrefix}{paneKey}:";
            if (text is null || !text.StartsWith(prefix, StringComparison.Ordinal)) return;
            var sourceId = text[prefix.Length..];
            if (sourceId.Equals(mod.Id, StringComparison.OrdinalIgnoreCase)) return;
            e.Handled = true;
            await MoveCustomModAsync(isHeadset, sourceId, index);
        });

        return rowCard;
    }

    private Border BuildCustomModTransferBar()
    {
        var pcvrSelCount = selectedPcvrModIds.Count;
        var hsSelCount = selectedHeadsetModIds.Count;
        var pcvrReady = TryResolvePcvrModsRoot() is not null;

        var toHeadsetBtn = MakeAsyncButton(
            $"Transfer Selected → Standalone Headset ({pcvrSelCount})",
            TransferSelectedPcvrToHeadsetAsync,
            headsetModsConnected && pcvrSelCount > 0 ? "accent" : null);
        toHeadsetBtn.IsEnabled = !IsBusy && pcvrReady && headsetModsConnected && pcvrSelCount > 0;

        var toPcvrBtn = MakeAsyncButton(
            $"Transfer Selected → PCVR ({hsSelCount})",
            TransferSelectedHeadsetToPcvrAsync,
            headsetModsConnected && hsSelCount > 0 ? "accent" : null);
        toPcvrBtn.IsEnabled = !IsBusy && pcvrReady && headsetModsConnected && hsSelCount > 0;

        var barGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 12 };
        toHeadsetBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
        toPcvrBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
        Grid.SetColumn(toHeadsetBtn, 0);
        Grid.SetColumn(toPcvrBtn, 1);
        barGrid.Children.Add(toHeadsetBtn);
        barGrid.Children.Add(toPcvrBtn);

        return Card(VStack(6,
            Copy("PCVR ↔ STANDALONE MOD SYNC (MULTI-SELECT)", "section"),
            barGrid,
            Copy(headsetModsConnected
                ? "Select one or more mods on either side and transfer cleanly with SHA-256 diffing. PCVR-only mods (e.g. .dds) are automatically skipped when syncing to a headset."
                : "Connect an authorized standalone headset and click ↻ Refresh Headset above to enable PCVR ↔ Standalone mod transfers.", "dim")),
            "card-subtle");
    }

    private void OnModPaneDragOver(object? sender, DragEventArgs e, string paneKey)
    {
        if (IsBusy)
        {
            e.DragEffects = DragDropEffects.None;
            return;
        }
        var text = e.DataTransfer.TryGetText();
        if (text is not null && text.StartsWith($"{ModReorderPrefix}{paneKey}:", StringComparison.Ordinal))
        {
            e.DragEffects = DragDropEffects.Move;
            e.Handled = true;
            return;
        }
        var files = e.DataTransfer.TryGetFiles();
        var hasSupported = files is not null && files.Any(item =>
        {
            var local = item.TryGetLocalPath();
            return !string.IsNullOrWhiteSpace(local) && (Directory.Exists(local) || ArchiveExtractor.IsSupportedArchive(local));
        });
        e.DragEffects = hasSupported ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private async void OnModPaneDrop(object? sender, DragEventArgs e, bool isHeadset, string paneKey)
    {
        if (IsBusy) return;
        var text = e.DataTransfer.TryGetText();
        if (text is not null && text.StartsWith($"{ModReorderPrefix}{paneKey}:", StringComparison.Ordinal))
            return;

        var files = e.DataTransfer.TryGetFiles();
        if (files is null) return;
        var sources = files
            .Select(f => f.TryGetLocalPath())
            .Where(p => !string.IsNullOrWhiteSpace(p) && (Directory.Exists(p!) || ArchiveExtractor.IsSupportedArchive(p!)))
            .Cast<string>()
            .Distinct(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal)
            .ToArray();
        if (sources.Length == 0) return;

        e.Handled = true;
        await ImportModSourcesAsync(sources, isHeadset);
    }

    private async Task PickAndImportModArchiveAsync(bool isHeadset)
    {
        var picked = await PickOpenFileAsync(
            isHeadset ? "Select Mod Archive for Standalone Headset (.zip, .7z, .rar)" : "Select Mod Archive for PCVR (.zip, .7z, .rar)",
            null,
            [new FilePickerFileType("Mod archive") { Patterns = ["*.zip", "*.7z", "*.rar"] }]);
        if (string.IsNullOrWhiteSpace(picked)) return;
        await ImportModSourcesAsync([picked], isHeadset);
    }

    private async Task PickAndImportModFolderAsync(bool isHeadset)
    {
        var picked = await PickFolderAsync(
            isHeadset ? "Select Mod Folder to Install on Standalone Headset" : "Select Mod Folder to Install in PCVR",
            null);
        if (string.IsNullOrWhiteSpace(picked)) return;
        await ImportModSourcesAsync([picked], isHeadset);
    }

    private async Task ImportModSourcesAsync(IReadOnlyList<string> sources, bool isHeadset)
    {
        var importedNames = new List<string>();
        await RunBackgroundWorkAsync(isHeadset ? "Installing Custom Mod(s) to Headset" : "Installing Custom Mod(s) to PCVR", async (log, runner, token) =>
        {
            if (!isHeadset)
            {
                PcvrMods.RequireStopped();
                var modsRoot = ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
                foreach (var src in sources)
                {
                    var info = await ModPackageManager.InstallFromSourceAsync(src, modsRoot, settings, runner, log, token, overwrite: true);
                    importedNames.Add(info.Name + (info.AutoGenerated ? " (auto-wrapped)" : ""));
                }
                RefreshPcvrCustomModsFromDisk();
            }
            else
            {
                var device = await ConnectHeadsetForModsAsync(runner, log, token)
                    ?? throw new IOException("No authorized standalone headset connected.");
                foreach (var src in sources)
                {
                    var res = await ModTransfer.InstallArchiveToHeadsetAsync(src, device, settings, runner, log, token, overwrite: true);
                    foreach (var item in res.Items.Where(i => i.Transferred))
                        importedNames.Add(item.Name);
                }
                var snap = await ModTransfer.InspectHeadsetModsAsync(device, token);
                ApplyHeadsetModsSnapshot(snap);
            }
            modStatusBanner = $"Installed {importedNames.Count} custom mod(s): {string.Join(", ", importedNames)}.";
        });
    }

    private async Task RefreshHeadsetCustomModsAsync()
    {
        headsetModsChecking = true;
        Render();
        try
        {
            await RunBackgroundWorkAsync("Inspecting Standalone Headset Mods", async (log, runner, token) =>
            {
                var device = await ConnectHeadsetForModsAsync(runner, log, token);
                if (device is null)
                {
                    headsetModsConnected = false;
                    headsetModsStatus = "Disconnected";
                    headsetCustomMods = [];
                    selectedHeadsetModIds.Clear();
                    modStatusBanner = "No authorized standalone headset detected.";
                    return;
                }
                var snap = await ModTransfer.InspectHeadsetModsAsync(device, token);
                ApplyHeadsetModsSnapshot(snap);
                modStatusBanner = $"Found {snap.Mods.Count} custom mod(s) on personal {snap.DeviceModel} device.";
            });
        }
        finally
        {
            headsetModsChecking = false;
            Render();
        }
    }

    private async Task MoveCustomModAsync(bool isHeadset, string modId, int targetIndex)
    {
        var current = (isHeadset ? headsetCustomMods : pcvrCustomMods).Select(m => m.Id).ToList();
        var oldIndex = current.FindIndex(id => id.Equals(modId, StringComparison.OrdinalIgnoreCase));
        if (oldIndex < 0 || targetIndex < 0 || targetIndex >= current.Count || oldIndex == targetIndex)
            return;

        var moved = current[oldIndex];
        current.RemoveAt(oldIndex);
        current.Insert(targetIndex, moved);

        if (!isHeadset)
        {
            try
            {
                PcvrMods.RequireStopped();
                var modsRoot = ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
                ModPackageManager.SaveLoadOrder(modsRoot, current);
                RefreshPcvrCustomModsFromDisk();
                modStatusBanner = $"Updated PCVR load order ('{moved}' → #{targetIndex + 1}).";
            }
            catch (Exception ex)
            {
                modStatusBanner = ex.Message;
            }
            Render();
            return;
        }

        await RunBackgroundWorkAsync("Updating Headset Mod Load Order", async (log, runner, token) =>
        {
            var device = await ConnectHeadsetForModsAsync(runner, log, token)
                ?? throw new IOException("No authorized standalone headset connected.");
            await ModTransfer.SaveHeadsetLoadOrderAsync(device, current, token);
            var snap = await ModTransfer.InspectHeadsetModsAsync(device, token);
            ApplyHeadsetModsSnapshot(snap);
            modStatusBanner = $"Updated headset load order ('{moved}' → #{targetIndex + 1}).";
        });
    }

    private async Task ToggleCustomModEnabledAsync(bool isHeadset, string modId, bool enabled)
    {
        if (!isHeadset)
        {
            try
            {
                PcvrMods.RequireStopped();
                var modsRoot = ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
                ModPackageManager.SetModEnabled(modsRoot, modId, enabled);
                RefreshPcvrCustomModsFromDisk();
                modStatusBanner = $"PCVR mod '{modId}' {(enabled ? "enabled" : "disabled")}.";
            }
            catch (Exception ex)
            {
                modStatusBanner = ex.Message;
            }
            Render();
            return;
        }

        await RunBackgroundWorkAsync($"{(enabled ? "Enabling" : "Disabling")} Headset Mod", async (log, runner, token) =>
        {
            var device = await ConnectHeadsetForModsAsync(runner, log, token)
                ?? throw new IOException("No authorized standalone headset connected.");
            await ModTransfer.SetHeadsetModEnabledAsync(device, modId, enabled, token);
            var snap = await ModTransfer.InspectHeadsetModsAsync(device, token);
            ApplyHeadsetModsSnapshot(snap);
            modStatusBanner = $"Headset mod '{modId}' {(enabled ? "enabled" : "disabled")}.";
        });
    }

    private async Task RemoveCustomModAsync(bool isHeadset, InstalledModInfo mod)
    {
        var confirm = await ShowYesNoDialogAsync(
            "Remove Custom Mod",
            $"Remove '{mod.Name}' ({mod.Id})?",
            isHeadset
                ? "This deletes only this custom mod from your standalone headset. Base game data, Upstate Liberty, and saves are untouched."
                : "This deletes only this custom mod from your PCVR mods folder. Base game data, Upstate Liberty, Tri-Pack III, and saves are untouched.",
            "Remove Mod",
            "Cancel",
            amberAccent: true);
        if (!confirm) return;

        if (!isHeadset)
        {
            try
            {
                PcvrMods.RequireStopped();
                var modsRoot = ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
                ModPackageManager.RemoveMod(modsRoot, mod.Id);
                selectedPcvrModIds.Remove(mod.Id);
                RefreshPcvrCustomModsFromDisk();
                modStatusBanner = $"Removed PCVR custom mod '{mod.Name}'.";
            }
            catch (Exception ex)
            {
                modStatusBanner = ex.Message;
            }
            Render();
            return;
        }

        await RunBackgroundWorkAsync($"Removing Headset Mod ({mod.Id})", async (log, runner, token) =>
        {
            var device = await ConnectHeadsetForModsAsync(runner, log, token)
                ?? throw new IOException("No authorized standalone headset connected.");
            await ModTransfer.RemoveHeadsetModAsync(device, mod.Id, token);
            selectedHeadsetModIds.Remove(mod.Id);
            var snap = await ModTransfer.InspectHeadsetModsAsync(device, token);
            ApplyHeadsetModsSnapshot(snap);
            modStatusBanner = $"Removed standalone headset mod '{mod.Name}'.";
        });
    }

    private async Task TransferSelectedPcvrToHeadsetAsync()
    {
        var ids = pcvrCustomMods.Where(m => selectedPcvrModIds.Contains(m.Id)).Select(m => m.Id).ToArray();
        if (ids.Length == 0) return;

        var existingOnHeadset = headsetCustomMods.Select(m => m.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var overlapping = ids.Where(id => existingOnHeadset.Contains(id)).ToArray();
        if (overlapping.Length > 0)
        {
            var confirm = await ShowYesNoDialogAsync(
                "Update Existing Headset Mod(s)",
                $"Sync {ids.Length} mod(s) to Standalone Headset?",
                $"{overlapping.Length} selected mod(s) already exist on the headset ({string.Join(", ", overlapping)}) and will be updated cleanly using SHA-256 diffing.",
                "Transfer Now",
                "Cancel");
            if (!confirm) return;
        }

        await RunBackgroundWorkAsync("Transferring Custom Mods: PCVR → Standalone Headset", async (log, runner, token) =>
        {
            var modsRoot = ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
            var device = await ConnectHeadsetForModsAsync(runner, log, token)
                ?? throw new IOException("No authorized standalone headset connected.");
            var res = await ModTransfer.TransferPcvrToHeadsetAsync(modsRoot, device, ids, log, token);
            var snap = await ModTransfer.InspectHeadsetModsAsync(device, token);
            ApplyHeadsetModsSnapshot(snap);
            modStatusBanner = res.Summary;
        });
    }

    private async Task TransferSelectedHeadsetToPcvrAsync()
    {
        var ids = headsetCustomMods.Where(m => selectedHeadsetModIds.Contains(m.Id)).Select(m => m.Id).ToArray();
        if (ids.Length == 0) return;

        var existingOnPcvr = pcvrCustomMods.Select(m => m.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var overlapping = ids.Where(id => existingOnPcvr.Contains(id)).ToArray();
        if (overlapping.Length > 0)
        {
            var confirm = await ShowYesNoDialogAsync(
                "Update Existing PCVR Mod(s)",
                $"Sync {ids.Length} mod(s) to PCVR?",
                $"{overlapping.Length} selected mod(s) already exist in PCVR ({string.Join(", ", overlapping)}) and will be updated cleanly using SHA-256 diffing.",
                "Transfer Now",
                "Cancel");
            if (!confirm) return;
        }

        await RunBackgroundWorkAsync("Transferring Custom Mods: Standalone Headset → PCVR", async (log, runner, token) =>
        {
            PcvrMods.RequireStopped();
            var modsRoot = ModPackageManager.ResolvePcvrModsRoot(settings, PcvrWorkflow.HostTarget);
            var device = await ConnectHeadsetForModsAsync(runner, log, token)
                ?? throw new IOException("No authorized standalone headset connected.");
            var res = await ModTransfer.TransferHeadsetToPcvrAsync(device, modsRoot, ids, log, token);
            RefreshPcvrCustomModsFromDisk();
            modStatusBanner = res.Summary;
        });
    }

    private async Task<QuestDevice?> ConnectHeadsetForModsAsync(CommandRunner runner, PrivateLog log, CancellationToken token)
    {
        var adb = new Toolchain(settings, runner, log).FindAdb();
        if (adb is null) return null;
        return await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, token, allowQuest2: true, allowPico4: true);
    }

    private void ApplyHeadsetModsSnapshot(HeadsetModsSnapshot snapshot)
    {
        headsetModsConnected = true;
        headsetModsStatus = $"Connected ({snapshot.DeviceModel})";
        headsetCustomMods = snapshot.Mods;
        var validIds = snapshot.Mods.Select(m => m.Id).ToHashSet(StringComparer.OrdinalIgnoreCase);
        selectedHeadsetModIds.RemoveWhere(id => !validIds.Contains(id));
    }

    private static string FormatBytesCompact(long bytes) => bytes switch
    {
        >= 1024L * 1024L * 1024L => $"{bytes / (1024.0 * 1024.0 * 1024.0):F2} GiB",
        >= 1024L * 1024L => $"{bytes / (1024.0 * 1024.0):F1} MiB",
        >= 1024L => $"{bytes / 1024.0:F1} KiB",
        _ => $"{bytes} B"
    };
}
