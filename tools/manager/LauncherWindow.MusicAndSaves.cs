using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    // ==================== MANAGE MUSIC PAGE ====================

    private Control BuildMusicPage()
    {
        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(VStack(4,
            Copy("Manage Music", "heading"),
            Copy("Browse, reorder, import, and remove custom radio tracks on your standalone headset.", "caption")));

        var refreshBtn = MakeAsyncButton("↻ Refresh", RefreshMusicLibraryAsync);
        var importBtn = MakeAsyncButton("+ Import Tracks", PickMusicImportFilesAsync);
        var applyBtn = MakeAsyncButton("Apply Changes", ApplyMusicChangesAsync, "accent");
        refreshBtn.IsEnabled = importBtn.IsEnabled = applyBtn.IsEnabled = !IsBusy;

        var topActions = HStack(8, refreshBtn, importBtn, applyBtn);
        topActions.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(topActions, 1);
        header.Children.Add(topActions);

        var page = VStack(16, header);
        if (!string.IsNullOrWhiteSpace(musicStatusBanner))
            page.Children.Add(Card(Copy(musicStatusBanner, "caption"), "card-subtle"));

        if (pendingMusicImports.Length > 0)
        {
            var clearImports = MakeButton("Clear", () => { pendingMusicImports = []; Render(); });
            clearImports.MinHeight = 28;
            clearImports.Padding = new Thickness(10, 3);
            var importRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 10 };
            importRow.Children.Add(Copy($"Queued for import ({pendingMusicImports.Length} item(s)): {string.Join(", ", pendingMusicImports.Select(Path.GetFileName))}", "caption"));
            Grid.SetColumn(clearImports, 1);
            importRow.Children.Add(clearImports);
            page.Children.Add(Card(importRow, "card-subtle"));
        }

        // Two-pane layout: Left Playlist | Right Track Info & Options
        var split = new Grid { ColumnDefinitions = new ColumnDefinitions("1.25*,0.85*"), ColumnSpacing = 16 };

        // Left pane
        var listToolbar = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        var pendingSummary = playlist.Dirty
            ? $"PLAYLIST ({playlist.Tracks.Count} tracks · {playlist.Deleted.Count} queued delete)"
            : $"PLAYLIST ({playlist.Tracks.Count} tracks)";
        listToolbar.Children.Add(Copy(pendingSummary, "section"));

        var upBtn = MakeButton("↑ Up", () => { if (playlist.MoveSelection(playlist.SelectionStart - 1)) Render(); });
        var downBtn = MakeButton("↓ Down", () => { if (playlist.MoveSelection(playlist.SelectionStart + 1)) Render(); });
        var delBtn = MakeButton("Remove", () =>
        {
            if (playlist.Selection.Count == 0) return;
            pendingMusicImports = [];
            playlist.DeleteSelection();
            selectedTrackName = playlist.Tracks.FirstOrDefault(t => playlist.Selection.Contains(t.Name))?.Name;
            Render();
        }, "danger");
        upBtn.MinHeight = downBtn.MinHeight = delBtn.MinHeight = 30;
        upBtn.Padding = downBtn.Padding = delBtn.Padding = new Thickness(10, 4);
        var moveBar = HStack(6, upBtn, downBtn, delBtn);
        Grid.SetColumn(moveBar, 1);
        listToolbar.Children.Add(moveBar);

        var trackRows = new StackPanel { Spacing = 4 };
        if (playlist.Tracks.Count == 0)
        {
            trackRows.Children.Add(Copy("No tracks loaded yet. Connect your standalone headset and click Refresh, or click + Import Tracks to queue new audio files.", "caption"));
        }
        else
        {
            for (var i = 0; i < playlist.Tracks.Count; i++)
            {
                var idx = i;
                var track = playlist.Tracks[i];
                var selected = playlist.Selection.Contains(track.Name);
                var rowGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("Auto,*,Auto"), ColumnSpacing = 10 };
                rowGrid.Children.Add(Copy($"{idx + 1,2}.", "dim"));
                var titleTb = new TextBlock { Text = track.Display, TextTrimming = Avalonia.Media.TextTrimming.CharacterEllipsis, VerticalAlignment = VerticalAlignment.Center };
                Grid.SetColumn(titleTb, 1);
                var dur = TimeSpan.FromMilliseconds(Math.Max(0, track.Duration));
                var durTb = Copy(dur.TotalMinutes >= 1 ? $"{(int)dur.TotalMinutes}:{dur.Seconds:D2}" : $"0:{dur.Seconds:D2}", "mono");
                durTb.Foreground = BrushRes("MutedBrush");
                Grid.SetColumn(durTb, 2);
                rowGrid.Children.Add(titleTb);
                rowGrid.Children.Add(durTb);

                var rowBtn = new Button
                {
                    HorizontalAlignment = HorizontalAlignment.Stretch,
                    HorizontalContentAlignment = HorizontalAlignment.Stretch,
                    Padding = new Thickness(10, 7),
                    MinHeight = 34,
                    Classes = { selected ? "tab-active" : "tab-idle" },
                    Content = rowGrid
                };
                rowBtn.Click += (_, _) =>
                {
                    playlist.Select(idx, extend: false);
                    selectedTrackName = track.Name;
                    Render();
                };
                trackRows.Children.Add(rowBtn);
            }
        }

        var trackScroll = new ScrollViewer
        {
            MaxHeight = 360,
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            Content = trackRows
        };
        var leftCard = Card(VStack(10, listToolbar, trackScroll));

        // Right pane: Track Details + Import Options
        var activeTrack = playlist.Tracks.FirstOrDefault(t => t.Name == selectedTrackName)
            ?? playlist.Tracks.FirstOrDefault(t => playlist.Selection.Contains(t.Name));

        var detailsPanel = VStack(8, Copy("TRACK DETAILS", "section"));
        if (activeTrack is not null)
        {
            detailsPanel.Children.Add(Copy(activeTrack.Display, "label"));
            detailsPanel.Children.Add(Card(Copy(activeTrack.Details, "mono"), "card-subtle"));
        }
        else
        {
            detailsPanel.Children.Add(Copy("Select a track from the playlist to inspect its format, codec, sample rate, bitrate, and duration.", "caption"));
        }

        var validateOnlyCb = new CheckBox
        {
            Content = "Validate files only (ffprobe check, no device upload)",
            IsChecked = musicValidateOnly
        };
        validateOnlyCb.IsCheckedChanged += (_, _) => musicValidateOnly = validateOnlyCb.IsChecked == true;

        var boardBtn = MakeAsyncButton(
            string.IsNullOrWhiteSpace(musicBoardExport) ? "Export Radio Board…" : "Board: " + Path.GetFileName(musicBoardExport),
            async () =>
            {
                var picked = await PickSaveFileAsync("Export radio board placement", "radio-board.txt", "txt",
                    [new FilePickerFileType("Text file") { Patterns = ["*.txt"] }]);
                if (picked is not null) { musicBoardExport = picked; Render(); }
            });
        boardBtn.HorizontalAlignment = HorizontalAlignment.Stretch;

        var optionsCard = Card(VStack(10,
            Copy("IMPORT OPTIONS", "section"),
            validateOnlyCb,
            boardBtn));

        var rightCol = VStack(12, Card(detailsPanel), optionsCard);
        Grid.SetColumn(leftCard, 0);
        Grid.SetColumn(rightCol, 1);
        split.Children.Add(leftCard);
        split.Children.Add(rightCol);

        page.Children.Add(split);
        return page;
    }

    private async Task RefreshMusicLibraryAsync()
    {
        await RunBackgroundWorkAsync("Refreshing Headset Music Library", async (log, runner, token) =>
        {
            var snapshot = await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).MusicLibrary(token);
            Avalonia.Threading.Dispatcher.UIThread.Post(() =>
            {
                playlist.Load(snapshot);
                selectedTrackName = playlist.Tracks.FirstOrDefault()?.Name;
                musicStatusBanner = $"Loaded {snapshot.Tracks.Count} track(s) from headset.";
            });
        });
    }

    private async Task PickMusicImportFilesAsync()
    {
        var picked = await StorageProvider.OpenFilePickerAsync(new FilePickerOpenOptions
        {
            Title = "Select audio files to import",
            AllowMultiple = true,
            FileTypeFilter = [new FilePickerFileType("Audio files") { Patterns = ["*.mp3", "*.m4a", "*.ogg", "*.opus", "*.flac", "*.wav"] }]
        });
        var paths = picked.Select(p => p.TryGetLocalPath()).Where(p => !string.IsNullOrWhiteSpace(p)).Cast<string>().ToArray();
        foreach (var item in picked) item.Dispose();
        if (paths.Length == 0) return;
        pendingMusicImports = paths;
        Render();
    }

    private async Task ApplyMusicChangesAsync()
    {
        var opts = new ActionOptions
        {
            MusicSources = pendingMusicImports,
            MusicSource = pendingMusicImports.Length == 1 ? pendingMusicImports[0] : "",
            ValidateMusicOnly = musicValidateOnly,
            BoardExport = musicBoardExport,
            MusicRevision = playlist.Dirty ? playlist.Revision : "",
            MusicOrder = playlist.Dirty ? playlist.Tracks.Select(t => t.Name).ToArray() : [],
            MusicDeleted = playlist.Dirty ? playlist.Deleted.ToArray() : []
        };

        await RunBackgroundWorkAsync("Applying Music Changes", async (log, runner, token) =>
        {
            var wf = new Workflows(settings, runner, log, ChooseHeadsetDialogAsync);
            await wf.Perform(ManagerAction.ManageMusic, opts, token);
            if (!musicValidateOnly)
            {
                try
                {
                    var updated = await wf.MusicLibrary(token);
                    Avalonia.Threading.Dispatcher.UIThread.Post(() =>
                    {
                        playlist.Load(updated);
                        pendingMusicImports = [];
                        musicStatusBanner = $"Music changes applied ({updated.Tracks.Count} tracks on headset).";
                    });
                }
                catch (Exception) { }
            }
            else
            {
                musicStatusBanner = "Music validation completed.";
            }
        });
    }

    // ==================== TRANSFER & SAVES PAGE ====================

    private string ActivePcSaveDirectory =>
        !string.IsNullOrWhiteSpace(customSaveFolder)
            ? customSaveFolder
            : SaveTransfer.ResolvePcvrSaveDirectory(settings, PcvrWorkflow.HostTarget, saveProfile);

    private Control BuildTransferSavesPage()
    {
        var saveDir = ActivePcSaveDirectory;
        var pcSlotInfos = SaveArchive.InspectDirectory(saveDir);

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(VStack(4,
            Copy("Transfer & Saves", "heading"),
            Copy("Export or import partial/full .zip save sets, or inspect and transfer saves between PCVR and a connected standalone headset.", "caption")));

        var classicBtn = MakeButton("Classic / Xbox", () => { saveProfile = SaveProfile.Classic; customSaveFolder = null; saveStatusBanner = null; Render(); }, saveProfile == SaveProfile.Classic ? "tab-active" : "tab-idle");
        var upstateBtn = MakeButton("Upstate Liberty", () => { saveProfile = SaveProfile.Upstate; customSaveFolder = null; saveStatusBanner = null; Render(); }, saveProfile == SaveProfile.Upstate ? "tab-active" : "tab-idle");
        var reconnectBtn = MakeAsyncButton(headsetSavesChecking ? "Checking Headset…" : "↻ Refresh / Reconnect Headset", () => RefreshHeadsetSavesAsync(silentIfUnavailable: false));
        reconnectBtn.IsEnabled = !IsBusy && !headsetSavesChecking;

        var profileBox = new Border
        {
            Background = BrushRes("InputAutoBrush"),
            BorderBrush = BrushRes("LineBrush"),
            BorderThickness = new Thickness(1),
            CornerRadius = new CornerRadius(8),
            Padding = new Thickness(3),
            VerticalAlignment = VerticalAlignment.Center,
            Child = HStack(4, classicBtn, upstateBtn)
        };
        var topRight = IsPcvrPortable
            ? HStack(10, profileBox)
            : HStack(10, profileBox, reconnectBtn);
        topRight.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(topRight, 1);
        header.Children.Add(topRight);

        // Resolved PC save folder card
        var folderGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto"), ColumnSpacing = 8 };
        var folderHeading = IsStandaloneOnly
            ? (string.IsNullOrWhiteSpace(customSaveFolder)
                ? "LOCAL PC TRANSFER / BACKUP FOLDER (DEFAULT)"
                : "LOCAL PC TRANSFER / BACKUP FOLDER")
            : string.IsNullOrWhiteSpace(customSaveFolder)
                ? $"ACTIVE PCVR SAVE FOLDER ({(saveProfile == SaveProfile.Upstate ? "UPSTATE LIBERTY" : "CLASSIC / XBOX")} — AUTO-RESOLVED)"
                : "CUSTOM PC SAVE FOLDER OVERRIDE";
        folderGrid.Children.Add(VStack(3, Copy(folderHeading, "section"), Copy(saveDir, "mono")));
        var customFolderBtn = MakeAsyncButton("Custom Folder…", async () =>
        {
            var picked = await PickFolderAsync("Select PC save folder", saveDir);
            if (picked is not null) { customSaveFolder = picked; Render(); }
        });
        Grid.SetColumn(customFolderBtn, 1);
        folderGrid.Children.Add(customFolderBtn);
        if (!string.IsNullOrWhiteSpace(customSaveFolder))
        {
            var resetFolderBtn = MakeButton("Reset Auto", () => { customSaveFolder = null; Render(); });
            Grid.SetColumn(resetFolderBtn, 2);
            folderGrid.Children.Add(resetFolderBtn);
        }

        // Slot Selection Controls (shared across PCVR & Headset views)
        var selAll = MakeButton("Select All", () => { for (var s = 1; s <= 9; s++) selectedSaveSlots.Add(s); Render(); });
        var clrAll = MakeButton("Clear", () => { selectedSaveSlots.Clear(); Render(); });
        selAll.MinHeight = clrAll.MinHeight = 28;
        selAll.Padding = clrAll.Padding = new Thickness(10, 3);

        // Left: PCVR / Local Backup Slots
        var pcHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        pcHeader.Children.Add(Copy($"{(IsStandaloneOnly ? "LOCAL PC FOLDER SLOTS" : "PCVR SAVE SLOTS")} ({selectedSaveSlots.Count} selected)", "section"));
        var pcSelBtns = HStack(6, selAll, clrAll);
        Grid.SetColumn(pcSelBtns, 1);
        pcHeader.Children.Add(pcSelBtns);
        var pcSlotGrid = BuildSaveSlotGrid(pcSlotInfos, interactive: true, expectedProfile: saveProfile, isHeadset: false);
        var pcCard = Card(VStack(10, pcHeader, pcSlotGrid));

        Control slotsSection;
        Control actionsSection;

        var exportSelBtn = MakeAsyncButton("Export Selected (.zip)", () => ExportSavesZipAsync(exportAll: false));
        var exportAllBtn = MakeAsyncButton("Export All (.zip)", () => ExportSavesZipAsync(exportAll: true));
        var importZipBtn = MakeAsyncButton("Import from .zip…", ImportSavesZipAsync, "accent");
        exportSelBtn.IsEnabled = exportAllBtn.IsEnabled = importZipBtn.IsEnabled = !IsBusy;

        var zipBtns = new WrapPanel { Orientation = Orientation.Horizontal };
        exportSelBtn.Margin = new Thickness(0, 0, 8, 6);
        exportAllBtn.Margin = new Thickness(0, 0, 8, 6);
        importZipBtn.Margin = new Thickness(0, 0, 8, 6);
        zipBtns.Children.Add(exportSelBtn);
        zipBtns.Children.Add(exportAllBtn);
        zipBtns.Children.Add(importZipBtn);

        var zipCard = Card(VStack(10,
            Copy(IsStandaloneOnly ? "ZIP BACKUP & RESTORE (LOCAL FOLDER)" : "ZIP BACKUP & RESTORE (PCVR)", "section"),
            Copy("Export selected slots or all occupied saves to a .zip archive. Importing warns only if target slots are occupied.", "caption"),
            zipBtns));

        if (IsPcvrPortable)
        {
            slotsSection = pcCard;
            actionsSection = zipCard;
        }
        else
        {
            var headsetHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
            var hsTitle = Copy("STANDALONE HEADSET SAVE SLOTS", "section");
            hsTitle.VerticalAlignment = VerticalAlignment.Center;
            headsetHeader.Children.Add(hsTitle);
            var headsetBadge = headsetSavesChecking
                ? Pill("Checking…", "pill-cyan")
                : headsetSavesConnected
                    ? Pill(headsetSavesStatus ?? "Connected", "pill-green")
                    : Pill(headsetSavesStatus ?? "Disconnected", "pill-muted");
            Grid.SetColumn(headsetBadge, 1);
            headsetHeader.Children.Add(headsetBadge);

            var headsetSlotsToRender = headsetSaveSlots ?? Enumerable.Range(1, 9)
                .Select(s => new SaveSlotInfo(s, SaveTransfer.FileName(s), SaveTransfer.SlotLabel(s), false, null, 0, false))
                .ToArray();
            var headsetSlotGrid = BuildSaveSlotGrid(headsetSlotsToRender, interactive: headsetSavesConnected, expectedProfile: null, isHeadset: true);
            var headsetContent = VStack(10, headsetHeader, headsetSlotGrid);
            if (!headsetSavesConnected)
            {
                headsetContent.Children.Add(Copy("No authorized standalone headset detected. Connect your headset over USB and click Refresh / Reconnect Headset to inspect headset saves and enable transfers.", "dim"));
            }
            var headsetSlotsCard = Card(headsetContent);
            headsetSlotsCard.Opacity = headsetSavesConnected ? 1.0 : 0.58;

            var dualGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 14 };
            Grid.SetColumn(pcCard, 0);
            Grid.SetColumn(headsetSlotsCard, 1);
            dualGrid.Children.Add(pcCard);
            dualGrid.Children.Add(headsetSlotsCard);
            slotsSection = dualGrid;

            var qToPc = new RadioButton { GroupName = "SaveDir", Content = "Headset → PC", IsChecked = saveDirection == SaveTransferDirection.QuestToPc, IsEnabled = headsetSavesConnected && !IsBusy };
            var pcToQ = new RadioButton { GroupName = "SaveDir", Content = "PC → Headset", IsChecked = saveDirection == SaveTransferDirection.PcToQuest, IsEnabled = headsetSavesConnected && !IsBusy };
            qToPc.IsCheckedChanged += (_, _) => { if (qToPc.IsChecked == true) saveDirection = SaveTransferDirection.QuestToPc; };
            pcToQ.IsCheckedChanged += (_, _) => { if (pcToQ.IsChecked == true) saveDirection = SaveTransferDirection.PcToQuest; };
            var transferBtn = MakeAsyncButton("Transfer Selected Slots", TransferSavesHeadsetAsync, headsetSavesConnected ? "accent" : null);
            transferBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
            transferBtn.IsEnabled = headsetSavesConnected && !IsBusy;

            var headsetTransferCard = Card(VStack(10,
                Copy("HEADSET ↔ PC TRANSFER", "section"),
                HStack(16, qToPc, pcToQ),
                transferBtn,
                Copy(headsetSavesConnected
                    ? "Close the game before transferring. Existing destination saves are backed up automatically."
                    : "Connect an authorized headset and click Refresh / Reconnect Headset to enable transfers.", "dim")));
            headsetTransferCard.Opacity = headsetSavesConnected ? 1.0 : 0.62;

            var actionsSplit = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 14 };
            Grid.SetColumn(zipCard, 0);
            Grid.SetColumn(headsetTransferCard, 1);
            actionsSplit.Children.Add(zipCard);
            actionsSplit.Children.Add(headsetTransferCard);
            actionsSection = actionsSplit;
        }

        var page = VStack(14, header);
        if (!string.IsNullOrWhiteSpace(saveStatusBanner))
            page.Children.Add(Card(Copy(saveStatusBanner, "caption"), "card-subtle"));
        page.Children.Add(Card(folderGrid));
        page.Children.Add(slotsSection);
        page.Children.Add(actionsSection);
        return page;
    }

    private Grid BuildSaveSlotGrid(SaveSlotInfo[] slotInfos, bool interactive, SaveProfile? expectedProfile, bool isHeadset)
    {
        var slotGrid = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,*,*"),
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto"),
            ColumnSpacing = 8,
            RowSpacing = 8
        };
        for (var i = 0; i < 9; i++)
        {
            var info = slotInfos[i];
            var selected = selectedSaveSlots.Contains(info.Slot);

            string statusText;
            Avalonia.Media.IBrush statusColor;
            string? tooltip = null;

            if (!info.Occupied)
            {
                statusText = isHeadset && !interactive ? "Unavailable" : "Empty";
                statusColor = BrushRes("DimBrush");
            }
            else if (info.IsValid)
            {
                var profileTag = info.DetectedProfile == SaveProfile.Upstate ? "Upstate" : "Classic";
                var profileMismatch = expectedProfile is { } exp && info.DetectedProfile is { } det && exp != det;
                if (profileMismatch)
                {
                    statusText = $"{profileTag} save (wrong profile)";
                    statusColor = BrushRes("AmberBrush");
                    tooltip = $"This file is a valid {profileTag} save inside the {expectedProfile} folder.";
                }
                else if (info.LastWriteUtc is { } dt)
                {
                    statusText = $"{profileTag} · {dt.ToLocalTime():MMM d, HH:mm}";
                    statusColor = BrushRes("GreenBrush");
                }
                else
                {
                    statusText = $"{profileTag} · {info.ByteSize / 1024.0:F0} KB";
                    statusColor = BrushRes("GreenBrush");
                }
            }
            else
            {
                statusText = "Invalid save";
                statusColor = BrushRes("FailedBrush");
                tooltip = info.ValidationError ?? "File does not match a valid GTA III or Upstate Liberty save.";
            }

            var inner = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
            inner.Children.Add(VStack(2,
                new TextBlock { Text = info.Label, FontWeight = Avalonia.Media.FontWeight.Bold, FontSize = 13 },
                new TextBlock { Text = statusText, FontSize = 11, Foreground = statusColor, TextTrimming = Avalonia.Media.TextTrimming.CharacterEllipsis }));
            var mark = new TextBlock
            {
                Text = selected ? "✓" : "○",
                FontWeight = Avalonia.Media.FontWeight.Bold,
                Foreground = selected && interactive ? BrushRes("CyanBrush") : BrushRes("DimBrush"),
                VerticalAlignment = VerticalAlignment.Center
            };
            Grid.SetColumn(mark, 1);
            inner.Children.Add(mark);

            var tile = new Button
            {
                HorizontalAlignment = HorizontalAlignment.Stretch,
                HorizontalContentAlignment = HorizontalAlignment.Stretch,
                Padding = new Thickness(10, 7),
                IsEnabled = interactive,
                Classes = { selected && interactive ? "tab-active" : "tab-idle" },
                Content = inner
            };
            if (!string.IsNullOrEmpty(tooltip))
                ToolTip.SetTip(tile, tooltip);
            tile.Click += (_, _) =>
            {
                if (!selectedSaveSlots.Add(info.Slot)) selectedSaveSlots.Remove(info.Slot);
                Render();
            };
            Grid.SetRow(tile, i / 3);
            Grid.SetColumn(tile, i % 3);
            slotGrid.Children.Add(tile);
        }
        return slotGrid;
    }

    private async Task RefreshHeadsetSavesAsync(bool silentIfUnavailable)
    {
        if (headsetSavesChecking) return;
        headsetSavesChecking = true;
        Render();

        try
        {
            var result = await Task.Run(async () =>
            {
                using var log = new PrivateLog();
                var runner = new CommandRunner(log);
                var adb = new Toolchain(settings, runner, log).FindAdb();
                if (adb is null) return (Connected: false, Status: "ADB unavailable", Slots: (SaveSlotInfo[]?)null);
                var device = await QuestDevice.Connect(runner, log, adb, ChooseHeadsetDialogAsync, CancellationToken.None, allowQuest2: true, allowPico4: true);
                if (device is null) return (Connected: false, Status: "Disconnected", Slots: (SaveSlotInfo[]?)null);
                var tempDir = Path.Combine(settings.Workplace, "save-transfer");
                var slots = await new QuestSaveSlots(device, tempDir, log).InspectSlotsAsync(CancellationToken.None);
                return (Connected: true, Status: $"personal {device.Model} device", Slots: (SaveSlotInfo[]?)slots);
            });

            Avalonia.Threading.Dispatcher.UIThread.Post(() =>
            {
                headsetSavesConnected = result.Connected;
                headsetSavesStatus = result.Status;
                headsetSaveSlots = result.Slots;
                headsetSavesChecking = false;
                if (!silentIfUnavailable && !result.Connected)
                    saveStatusBanner = $"Headset not detected ({result.Status}). Connect via USB with USB debugging authorized and click Refresh / Reconnect Headset.";
                else if (!silentIfUnavailable && result.Connected)
                    saveStatusBanner = $"Connected to {result.Status} and refreshed headset save slots.";
                Render();
            });
        }
        catch (Exception ex)
        {
            Avalonia.Threading.Dispatcher.UIThread.Post(() =>
            {
                headsetSavesConnected = false;
                headsetSavesStatus = "Disconnected";
                headsetSaveSlots = null;
                headsetSavesChecking = false;
                if (!silentIfUnavailable)
                    saveStatusBanner = "Could not query headset saves: " + ex.Message;
                Render();
            });
        }
    }

    private async Task ExportSavesZipAsync(bool exportAll)
    {
        var slots = exportAll ? null : selectedSaveSlots.Order().ToArray();
        if (!exportAll && (slots is null || slots.Length == 0))
        {
            saveStatusBanner = "Select at least one save slot before exporting.";
            Render();
            return;
        }

        var suggested = $"liberty-city-vr-saves-{saveProfile.ToString().ToLowerInvariant()}-{DateTime.Now:yyyyMMdd}.zip";
        var destZip = await PickSaveFileAsync("Export saves to ZIP", suggested, "zip",
            [new FilePickerFileType("ZIP archive") { Patterns = ["*.zip"] }]);
        if (destZip is null) return;

        try
        {
            var result = SaveArchive.ExportZip(ActivePcSaveDirectory, slots, destZip, saveProfile);
            saveStatusBanner = $"Exported {result.Slots.Length} save slot(s) to {result.Path}.";
        }
        catch (Exception ex)
        {
            saveStatusBanner = "ZIP export failed: " + ex.Message;
        }
        Render();
    }

    private async Task ImportSavesZipAsync()
    {
        var zipPath = await PickOpenFileAsync("Select save archive (.zip) to import", null,
            [new FilePickerFileType("ZIP archive") { Patterns = ["*.zip"] }]);
        if (zipPath is null) return;

        try
        {
            var destDir = ActivePcSaveDirectory;
            var inspection = SaveArchive.InspectZip(zipPath, destDir);

            // Confirm ONLY when one or more target slots are already occupied; proceed silently if none are occupied!
            if (inspection.OccupiedDestinationSlots.Length > 0)
            {
                var conflictNames = string.Join(", ", inspection.OccupiedDestinationSlots.Select(SaveTransfer.SlotLabel));
                var confirmed = await ShowYesNoDialogAsync(
                    "Replace Existing Saves?",
                    "Occupied save slots will be replaced",
                    $"Importing {Path.GetFileName(zipPath)} will overwrite: {conflictNames}.\n\nExisting saves will be backed up automatically under workplace/save-transfer/backups before replacement.",
                    "Replace Saves",
                    "Cancel",
                    amberAccent: true);
                if (!confirmed)
                {
                    saveStatusBanner = "ZIP import cancelled.";
                    Render();
                    return;
                }
            }

            using var log = new PrivateLog();
            var backupRoot = Path.Combine(settings.Workplace, "save-transfer");
            var result = SaveArchive.ImportZip(zipPath, destDir, backupRoot, log);
            var backupNote = result.BackedUpCount > 0 ? $" ({result.BackedUpCount} previous save(s) backed up)" : "";
            saveStatusBanner = $"Imported {result.Slots.Length} save slot(s) from {Path.GetFileName(zipPath)}{backupNote}.";
        }
        catch (Exception ex)
        {
            saveStatusBanner = "ZIP import failed: " + ex.Message;
        }
        Render();
    }

    private async Task TransferSavesHeadsetAsync()
    {
        var slots = selectedSaveSlots.Order().ToArray();
        if (slots.Length == 0)
        {
            saveStatusBanner = "Select at least one save slot first.";
            Render();
            return;
        }

        var pcDir = ActivePcSaveDirectory;
        if (saveDirection == SaveTransferDirection.QuestToPc)
        {
            var occupied = SaveArchive.OccupiedSlots(pcDir).ToHashSet();
            var conflicts = slots.Where(occupied.Contains).ToArray();
            if (conflicts.Length > 0)
            {
                var names = string.Join(", ", conflicts.Select(SaveTransfer.SlotLabel));
                var confirmed = await ShowYesNoDialogAsync(
                    "Replace Existing PC Saves?",
                    "Occupied PC save slots will be replaced",
                    $"Transferring from headset will overwrite: {names}.\n\nExisting PC saves will be backed up automatically before replacement.",
                    "Replace Saves",
                    "Cancel",
                    amberAccent: true);
                if (!confirmed) return;
            }
        }

        var opts = new ActionOptions
        {
            SaveDirection = saveDirection,
            SaveSlots = slots,
            PcSaveDirectory = pcDir
        };

        await RunBackgroundWorkAsync("Transferring Saves", async (log, runner, token) =>
        {
            await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync).Perform(ManagerAction.TransferSave, opts, token);
            saveStatusBanner = $"Transferred {slots.Length} save slot(s) ({(saveDirection == SaveTransferDirection.QuestToPc ? "Headset → PC" : "PC → Headset")}).";
        }, onSuccess: () => _ = RefreshHeadsetSavesAsync(silentIfUnavailable: true));
    }
}
