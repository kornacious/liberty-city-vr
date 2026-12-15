using Avalonia;
using Avalonia.Controls;
using Avalonia.Input;
using Avalonia.Layout;
using Avalonia.Media;
using Avalonia.Platform.Storage;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    // ==================== MANAGE MUSIC PAGE ====================

    private Control BuildMusicPage()
    {
        var isPcvr = musicTarget != GameTarget.Quest;
        var hostPcvr = PcvrWorkflow.HostTarget;
        var platformLabel = isPcvr ? "PCVR" : "headset";
        var pcvrMusicDir = LocalMusicLibrary.ResolvePcvrMusicDirectory(settings, hostPcvr);

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        header.Children.Add(VStack(4,
            Copy("Manage Music", "heading"),
            Copy(isPcvr
                ? "Browse, drag to reorder, import, and remove custom radio tracks for PCVR."
                : "Browse, drag to reorder, import, and remove custom radio tracks on your standalone headset.",
                "caption")));

        var refreshBtn = MakeAsyncButton("↻ Refresh", RefreshMusicLibraryAsync);
        var importBtn = MakeAsyncButton("+ Import Tracks", PickMusicImportFilesAsync);
        var applyBtn = MakeAsyncButton("Apply Changes", ApplyMusicChangesAsync, "accent");
        refreshBtn.IsEnabled = importBtn.IsEnabled = applyBtn.IsEnabled = !IsBusy;

        StackPanel topActions;
        if (IsFullMode || IsInstalled)
        {
            var pcvrTab = MakeButton("PCVR", () =>
            {
                if (musicTarget == hostPcvr) return;
                musicTarget = hostPcvr;
                musicStatusBanner = null;
                Render();
                if (!pcvrMusicLoaded && !IsBusy)
                    _ = RefreshPcvrMusicSilentAsync();
            }, isPcvr ? "tab-active" : "tab-idle");
            var questTab = MakeButton("Standalone Headset", () =>
            {
                if (musicTarget == GameTarget.Quest) return;
                musicTarget = GameTarget.Quest;
                musicStatusBanner = null;
                Render();
            }, !isPcvr ? "tab-active" : "tab-idle");
            pcvrTab.IsEnabled = questTab.IsEnabled = !IsBusy;
            topActions = HStack(8, MakeSegmentedBox(pcvrTab, questTab), refreshBtn, importBtn, applyBtn);
        }
        else
        {
            topActions = HStack(8, refreshBtn, importBtn, applyBtn);
        }
        topActions.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(topActions, 1);
        header.Children.Add(topActions);

        var page = new Grid
        {
            RowDefinitions = new RowDefinitions("Auto,Auto,Auto,*"),
            RowSpacing = 12,
            VerticalAlignment = VerticalAlignment.Stretch
        };
        Grid.SetRow(header, 0);
        page.Children.Add(header);

        if (!string.IsNullOrWhiteSpace(musicStatusBanner))
        {
            var statusCard = Card(Copy(musicStatusBanner, "caption"), "card-subtle");
            Grid.SetRow(statusCard, 1);
            page.Children.Add(statusCard);
        }

        if (pendingMusicImports.Length > 0)
        {
            var clearImports = MakeButton("Clear", () => { pendingMusicImports = []; Render(); });
            clearImports.MinHeight = 28;
            clearImports.Padding = new Thickness(10, 3);
            var importRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 10 };
            importRow.Children.Add(Copy($"Queued for import to {platformLabel} ({pendingMusicImports.Length} item(s)): {string.Join(", ", pendingMusicImports.Select(Path.GetFileName))}", "caption"));
            Grid.SetColumn(clearImports, 1);
            importRow.Children.Add(clearImports);
            var importCard = Card(importRow, "card-subtle");
            Grid.SetRow(importCard, 2);
            page.Children.Add(importCard);
        }

        // Two-pane layout stretching to fill remaining height: Left Playlist | Right Track Info, Options & Sync
        var split = new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("1.25*,0.85*"),
            ColumnSpacing = 16,
            VerticalAlignment = VerticalAlignment.Stretch
        };

        // Left pane
        var listToolbar = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        var pendingSummary = playlist.Dirty
            ? $"PLAYLIST ({playlist.Tracks.Count} tracks · {playlist.Deleted.Count} queued delete · unsaved)"
            : $"PLAYLIST ({playlist.Tracks.Count} tracks)";
        var toolbarTitle = VStack(2,
            Copy(pendingSummary, "section"),
            Copy(playlist.Tracks.Count > 1
                ? "Drag tracks with the mouse or use ↑/↓ to arrange order. Drop audio files here to queue imports."
                : "Drop audio files here or click + Import Tracks to queue custom radio music.", "dim"));
        listToolbar.Children.Add(toolbarTitle);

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
        upBtn.IsEnabled = downBtn.IsEnabled = delBtn.IsEnabled = !IsBusy && playlist.Tracks.Count > 0;
        var moveBar = HStack(6, upBtn, downBtn, delBtn);
        moveBar.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(moveBar, 1);
        listToolbar.Children.Add(moveBar);

        var trackRows = new StackPanel { Spacing = 4 };
        var trackScroll = new ScrollViewer
        {
            VerticalAlignment = VerticalAlignment.Stretch,
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = trackRows
        };

        if (playlist.Tracks.Count == 0)
        {
            trackRows.Children.Add(Copy(isPcvr
                ? "No custom PCVR tracks found yet. Click + Import Tracks (or drag & drop audio files here) and press Apply Changes, or drop files directly into the PCVR mp3 folder and click Refresh."
                : "No tracks loaded yet. Connect your standalone headset and click Refresh, or click + Import Tracks (or drag & drop audio files here) to queue new audio files.",
                "caption"));
        }
        else
        {
            var rowBorders = new List<Border>(playlist.Tracks.Count);
            var dragFromIndex = -1;
            var dragTargetIndex = -1;
            var isDraggingTrack = false;
            Point dragStartPoint = default;

            void ApplyRowVisuals()
            {
                for (var r = 0; r < rowBorders.Count; r++)
                {
                    var b = rowBorders[r];
                    var isSel = playlist.Selection.Contains(playlist.Tracks[r].Name);
                    var isSource = isDraggingTrack && r == dragFromIndex;
                    var isDropTarget = isDraggingTrack && r == dragTargetIndex && dragTargetIndex != dragFromIndex;

                    b.Opacity = isSource ? 0.45 : 1.0;
                    b.Background = isSel ? BrushRes("ActiveBgBrush") : BrushRes("SubtlePanelBrush");
                    if (isDropTarget)
                    {
                        b.BorderBrush = BrushRes("CyanBrush");
                        b.BorderThickness = dragTargetIndex < dragFromIndex
                            ? new Thickness(1, 3, 1, 1)
                            : new Thickness(1, 1, 1, 3);
                    }
                    else
                    {
                        b.BorderBrush = isSel ? BrushRes("CyanBrush") : BrushRes("LineBrush");
                        b.BorderThickness = new Thickness(1);
                    }
                }
            }

            for (var i = 0; i < playlist.Tracks.Count; i++)
            {
                var idx = i;
                var track = playlist.Tracks[i];
                var selected = playlist.Selection.Contains(track.Name);

                var rowGrid = new Grid
                {
                    ColumnDefinitions = new ColumnDefinitions("Auto,Auto,*,Auto"),
                    ColumnSpacing = 10
                };
                var gripTb = Copy("⋮⋮", "dim");
                gripTb.VerticalAlignment = VerticalAlignment.Center;
                gripTb.Cursor = new Cursor(StandardCursorType.SizeNorthSouth);

                var numTb = Copy($"{idx + 1,2}.", "dim");
                numTb.VerticalAlignment = VerticalAlignment.Center;
                Grid.SetColumn(numTb, 1);

                var titleTb = new TextBlock
                {
                    Text = track.Display,
                    TextTrimming = TextTrimming.CharacterEllipsis,
                    VerticalAlignment = VerticalAlignment.Center,
                    Foreground = selected ? BrushRes("CyanBrush") : BrushRes("CreamBrush"),
                    FontWeight = selected ? FontWeight.SemiBold : FontWeight.Normal
                };
                Grid.SetColumn(titleTb, 2);

                var dur = TimeSpan.FromMilliseconds(Math.Max(0, track.Duration));
                var durTb = Copy(track.Duration > 0
                    ? (dur.TotalMinutes >= 1 ? $"{(int)dur.TotalMinutes}:{dur.Seconds:D2}" : $"0:{dur.Seconds:D2}")
                    : "—", "mono");
                durTb.Foreground = BrushRes("MutedBrush");
                durTb.VerticalAlignment = VerticalAlignment.Center;
                Grid.SetColumn(durTb, 3);

                rowGrid.Children.Add(gripTb);
                rowGrid.Children.Add(numTb);
                rowGrid.Children.Add(titleTb);
                rowGrid.Children.Add(durTb);

                var rowBorder = new Border
                {
                    Background = selected ? BrushRes("ActiveBgBrush") : BrushRes("SubtlePanelBrush"),
                    BorderBrush = selected ? BrushRes("CyanBrush") : BrushRes("LineBrush"),
                    BorderThickness = new Thickness(1),
                    CornerRadius = new CornerRadius(7),
                    Padding = new Thickness(10, 7),
                    MinHeight = 36,
                    Cursor = new Cursor(StandardCursorType.Hand),
                    Child = rowGrid
                };

                rowBorder.PointerEntered += (_, _) =>
                {
                    if (!isDraggingTrack && !playlist.Selection.Contains(track.Name))
                        rowBorder.Background = BrushRes("ButtonBgBrush");
                };
                rowBorder.PointerExited += (_, _) =>
                {
                    if (!isDraggingTrack && !playlist.Selection.Contains(track.Name))
                        rowBorder.Background = BrushRes("SubtlePanelBrush");
                };
                rowBorder.PointerPressed += (_, e) =>
                {
                    if (IsBusy || !e.GetCurrentPoint(rowBorder).Properties.IsLeftButtonPressed) return;
                    dragFromIndex = idx;
                    dragTargetIndex = idx;
                    isDraggingTrack = false;
                    dragStartPoint = e.GetPosition(trackRows);
                    e.Pointer.Capture(rowBorder);
                    e.Handled = true;
                };
                rowBorder.PointerMoved += (_, e) =>
                {
                    if (dragFromIndex != idx) return;
                    var pos = e.GetPosition(trackRows);
                    if (!isDraggingTrack && Math.Abs(pos.Y - dragStartPoint.Y) >= 5)
                        isDraggingTrack = true;
                    if (!isDraggingTrack) return;

                    var scrollPos = e.GetPosition(trackScroll);
                    if (scrollPos.Y < 28 && trackScroll.Offset.Y > 0)
                        trackScroll.Offset = new Vector(trackScroll.Offset.X, Math.Max(0, trackScroll.Offset.Y - 12));
                    else if (scrollPos.Y > trackScroll.Bounds.Height - 28 && trackScroll.Offset.Y < trackScroll.Extent.Height - trackScroll.Viewport.Height)
                        trackScroll.Offset = new Vector(trackScroll.Offset.X, trackScroll.Offset.Y + 12);

                    var nextTarget = dragFromIndex;
                    for (var r = 0; r < rowBorders.Count; r++)
                    {
                        var bounds = rowBorders[r].Bounds;
                        if (pos.Y < bounds.Y + bounds.Height * 0.5)
                        {
                            nextTarget = r;
                            break;
                        }
                        nextTarget = r;
                    }
                    if (nextTarget != dragTargetIndex)
                    {
                        dragTargetIndex = nextTarget;
                        ApplyRowVisuals();
                    }
                    else
                    {
                        ApplyRowVisuals();
                    }
                    e.Handled = true;
                };
                rowBorder.PointerReleased += (_, e) =>
                {
                    if (dragFromIndex != idx) return;
                    e.Pointer.Capture(null);
                    var wasDragging = isDraggingTrack;
                    var from = dragFromIndex;
                    var to = dragTargetIndex;
                    dragFromIndex = -1;
                    dragTargetIndex = -1;
                    isDraggingTrack = false;

                    if (wasDragging)
                    {
                        if (to >= 0 && to < playlist.Tracks.Count && to != from)
                        {
                            var movedName = playlist.Tracks[from].Name;
                            if (playlist.Move(from, to))
                            {
                                playlist.Select(to, extend: false);
                                selectedTrackName = movedName;
                            }
                        }
                        Render();
                    }
                    else
                    {
                        var extend = e.KeyModifiers.HasFlag(KeyModifiers.Shift);
                        playlist.Select(idx, extend);
                        selectedTrackName = track.Name;
                        Render();
                    }
                    e.Handled = true;
                };
                rowBorder.PointerCaptureLost += (_, _) =>
                {
                    if (dragFromIndex != idx) return;
                    dragFromIndex = -1;
                    dragTargetIndex = -1;
                    isDraggingTrack = false;
                    ApplyRowVisuals();
                };

                rowBorders.Add(rowBorder);
                trackRows.Children.Add(rowBorder);
            }
        }

        var leftGrid = new Grid
        {
            RowDefinitions = new RowDefinitions("Auto,*"),
            RowSpacing = 10,
            VerticalAlignment = VerticalAlignment.Stretch
        };
        Grid.SetRow(listToolbar, 0);
        Grid.SetRow(trackScroll, 1);
        leftGrid.Children.Add(listToolbar);
        leftGrid.Children.Add(trackScroll);

        var leftCard = Card(leftGrid);
        leftCard.VerticalAlignment = VerticalAlignment.Stretch;
        DragDrop.SetAllowDrop(leftCard, true);
        leftCard.AddHandler(DragDrop.DragOverEvent, OnMusicFilesDragOver);
        leftCard.AddHandler(DragDrop.DropEvent, OnMusicFilesDrop);

        // Right pane: Track Details + Import & Options + Cross-Platform Sync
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
            Content = isPcvr
                ? "Validate files only (ffprobe check, no files copied)"
                : "Validate files only (ffprobe check, no device upload)",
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

        var optionsChildren = new List<Control>
        {
            Copy("IMPORT & OPTIONS", "section"),
            validateOnlyCb,
            boardBtn
        };
        if (isPcvr)
        {
            var openMusicDirBtn = MakeButton("Open PCVR Music Folder", () => OpenLocalFolder(pcvrMusicDir));
            openMusicDirBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
            optionsChildren.Add(openMusicDirBtn);
            optionsChildren.Add(Copy(pcvrMusicDir, "dim"));
        }
        var optionsCard = Card(VStack(10, [.. optionsChildren]));

        var rightCards = new List<Control> { Card(detailsPanel), optionsCard };

        if (IsFullMode || IsInstalled)
        {
            var syncToHeadsetBtn = MakeAsyncButton("PCVR → Headset", () => SyncMusicAsync(pcvrToHeadset: true));
            var syncToPcvrBtn = MakeAsyncButton("Headset → PCVR", () => SyncMusicAsync(pcvrToHeadset: false));
            syncToHeadsetBtn.IsEnabled = syncToPcvrBtn.IsEnabled = !IsBusy;
            syncToHeadsetBtn.HorizontalAlignment = HorizontalAlignment.Stretch;
            syncToPcvrBtn.HorizontalAlignment = HorizontalAlignment.Stretch;

            var syncBtns = new Grid { ColumnDefinitions = new ColumnDefinitions("*,*"), ColumnSpacing = 8 };
            Grid.SetColumn(syncToHeadsetBtn, 0);
            Grid.SetColumn(syncToPcvrBtn, 1);
            syncBtns.Children.Add(syncToHeadsetBtn);
            syncBtns.Children.Add(syncToPcvrBtn);

            var syncCard = Card(VStack(8,
                Copy("SYNC BETWEEN PLATFORMS", "section"),
                Copy("Copy missing tracks and align playlist order between PCVR and a connected standalone headset without deleting existing tracks.", "caption"),
                syncBtns));
            rightCards.Add(syncCard);
        }

        var rightScroll = new ScrollViewer
        {
            HorizontalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Disabled,
            VerticalScrollBarVisibility = Avalonia.Controls.Primitives.ScrollBarVisibility.Auto,
            Content = VStack(12, [.. rightCards])
        };

        Grid.SetColumn(leftCard, 0);
        Grid.SetColumn(rightScroll, 1);
        split.Children.Add(leftCard);
        split.Children.Add(rightScroll);

        Grid.SetRow(split, 3);
        page.Children.Add(split);
        return page;
    }

    private void OnMusicFilesDragOver(object? sender, DragEventArgs e)
    {
        if (IsBusy)
        {
            e.DragEffects = DragDropEffects.None;
            return;
        }
        var files = e.DataTransfer.TryGetFiles();
        var hasSupported = files is not null && files.Any(item =>
        {
            var local = item.TryGetLocalPath();
            return !string.IsNullOrWhiteSpace(local) && (Directory.Exists(local) || LocalMusicLibrary.IsSupportedAudioFile(local));
        });
        e.DragEffects = hasSupported ? DragDropEffects.Copy : DragDropEffects.None;
        e.Handled = true;
    }

    private void OnMusicFilesDrop(object? sender, DragEventArgs e)
    {
        if (IsBusy) return;
        var files = e.DataTransfer.TryGetFiles();
        if (files is null) return;
        var dropped = new List<string>();
        foreach (var item in files)
        {
            var local = item.TryGetLocalPath();
            if (string.IsNullOrWhiteSpace(local)) continue;
            if (Directory.Exists(local) || LocalMusicLibrary.IsSupportedAudioFile(local))
                dropped.Add(local);
        }
        if (dropped.Count == 0) return;

        var merged = pendingMusicImports
            .Concat(dropped)
            .Distinct(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal)
            .ToArray();
        pendingMusicImports = merged;
        musicStatusBanner = $"Queued {dropped.Count} dropped item(s). Click Apply Changes to import.";
        e.Handled = true;
        Render();
    }

    private async Task RefreshPcvrMusicSilentAsync()
    {
        var target = PcvrWorkflow.HostTarget;
        try
        {
            var snapshot = await Task.Run(async () =>
            {
                using var log = new PrivateLog();
                var runner = new CommandRunner(log);
                return await new LocalMusicLibrary(settings, runner, log, target).ReadAsync(CancellationToken.None);
            });
            await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() =>
            {
                var prevSelected = pcvrPlaylist.Tracks.FirstOrDefault(t => pcvrPlaylist.Selection.Contains(t.Name))?.Name;
                pcvrPlaylist.Load(snapshot);
                pcvrMusicLoaded = true;
                RestorePlaylistSelection(pcvrPlaylist, prevSelected, isHeadset: false);
                if (musicTarget != GameTarget.Quest && string.IsNullOrWhiteSpace(musicStatusBanner))
                    musicStatusBanner = $"Loaded {snapshot.Tracks.Count} track(s) from PCVR.";
                Render();
            });
        }
        catch (Exception)
        {
            pcvrMusicLoaded = true;
        }
    }

    private void RestorePlaylistSelection(OrderedMusic targetPlaylist, string? preferredName, bool isHeadset)
    {
        if (targetPlaylist.Tracks.Count == 0)
        {
            if ((musicTarget == GameTarget.Quest) == isHeadset) selectedTrackName = null;
            return;
        }
        var idx = !string.IsNullOrWhiteSpace(preferredName)
            ? targetPlaylist.Tracks.FindIndex(t => string.Equals(t.Name, preferredName, StringComparison.Ordinal))
            : -1;
        if (idx < 0) idx = 0;
        targetPlaylist.Select(idx, extend: false);
        if ((musicTarget == GameTarget.Quest) == isHeadset)
            selectedTrackName = targetPlaylist.Tracks[idx].Name;
    }

    private async Task RefreshMusicLibraryAsync()
    {
        var target = musicTarget;
        var isPcvr = target != GameTarget.Quest;
        var label = isPcvr ? "PCVR" : "Headset";
        await RunBackgroundWorkAsync($"Refreshing {label} Music Library", async (log, runner, token) =>
        {
            var wf = new Workflows(settings, runner, log, ChooseHeadsetDialogAsync);
            var snapshot = isPcvr
                ? await wf.PcvrMusicLibraryAsync(target, token)
                : await wf.MusicLibrary(token);
            await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() =>
            {
                var targetPlaylist = isPcvr ? pcvrPlaylist : headsetPlaylist;
                var prev = selectedTrackName;
                targetPlaylist.Load(snapshot);
                if (isPcvr) pcvrMusicLoaded = true;
                RestorePlaylistSelection(targetPlaylist, prev, isHeadset: !isPcvr);
                musicStatusBanner = $"Loaded {snapshot.Tracks.Count} track(s) from {(isPcvr ? "PCVR" : "headset")}.";
                Render();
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
        pendingMusicImports = pendingMusicImports
            .Concat(paths)
            .Distinct(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal)
            .ToArray();
        Render();
    }

    private async Task ApplyMusicChangesAsync()
    {
        var target = musicTarget;
        var isPcvr = target != GameTarget.Quest;
        var activePlaylist = isPcvr ? pcvrPlaylist : headsetPlaylist;
        var prevSelected = selectedTrackName;
        var opts = new ActionOptions
        {
            Target = target,
            MusicSources = pendingMusicImports,
            MusicSource = pendingMusicImports.Length == 1 ? pendingMusicImports[0] : "",
            ValidateMusicOnly = musicValidateOnly,
            BoardExport = musicBoardExport,
            MusicRevision = activePlaylist.Dirty ? activePlaylist.Revision : "",
            MusicOrder = activePlaylist.Dirty ? activePlaylist.Tracks.Select(t => t.Name).ToArray() : [],
            MusicDeleted = activePlaylist.Dirty ? activePlaylist.Deleted.ToArray() : []
        };

        await RunBackgroundWorkAsync($"Applying {(isPcvr ? "PCVR" : "Headset")} Music Changes", async (log, runner, token) =>
        {
            var wf = new Workflows(settings, runner, log, ChooseHeadsetDialogAsync);
            await wf.Perform(ManagerAction.ManageMusic, opts, token);
            if (!musicValidateOnly)
            {
                var updated = isPcvr
                    ? await wf.PcvrMusicLibraryAsync(target, token)
                    : await wf.MusicLibrary(token);
                await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() =>
                {
                    activePlaylist.Load(updated);
                    if (isPcvr) pcvrMusicLoaded = true;
                    RestorePlaylistSelection(activePlaylist, prevSelected, isHeadset: !isPcvr);
                    pendingMusicImports = [];
                    musicBoardExport = "";
                    musicStatusBanner = $"Music changes applied ({updated.Tracks.Count} track(s) in {(isPcvr ? "PCVR" : "headset")}).";
                    Render();
                });
            }
            else
            {
                await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() =>
                {
                    musicStatusBanner = "Music validation completed.";
                    Render();
                });
            }
        });
    }

    private async Task SyncMusicAsync(bool pcvrToHeadset)
    {
        var hostPcvr = PcvrWorkflow.HostTarget;
        var title = pcvrToHeadset ? "Syncing Music: PCVR → Headset" : "Syncing Music: Headset → PCVR";
        await RunBackgroundWorkAsync(title, async (log, runner, token) =>
        {
            var wf = new Workflows(settings, runner, log, ChooseHeadsetDialogAsync);
            var result = pcvrToHeadset
                ? await wf.SyncPcvrToHeadsetMusicAsync(hostPcvr, token)
                : await wf.SyncHeadsetToPcvrMusicAsync(hostPcvr, token);

            var pcvrUpdated = await wf.PcvrMusicLibraryAsync(hostPcvr, token);
            MusicLibrarySnapshot? headsetUpdated = null;
            try { headsetUpdated = await wf.MusicLibrary(token); } catch (Exception) { }

            await Avalonia.Threading.Dispatcher.UIThread.InvokeAsync(() =>
            {
                pcvrPlaylist.Load(pcvrUpdated);
                pcvrMusicLoaded = true;
                RestorePlaylistSelection(pcvrPlaylist, null, isHeadset: false);
                if (headsetUpdated is not null)
                {
                    headsetPlaylist.Load(headsetUpdated);
                    RestorePlaylistSelection(headsetPlaylist, null, isHeadset: true);
                }
                musicStatusBanner = result.Summary;
                Render();
            });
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

        var classicBtn = MakeButton("Classic / Xbox", () => { saveProfile = SaveProfile.Classic; customSaveFolder = null; saveStatusBanner = null; lastSaveSyncPreview = null; Render(); }, saveProfile == SaveProfile.Classic ? "tab-active" : "tab-idle");
        var upstateBtn = MakeButton("Upstate Liberty", () => { saveProfile = SaveProfile.Upstate; customSaveFolder = null; saveStatusBanner = null; lastSaveSyncPreview = null; Render(); }, saveProfile == SaveProfile.Upstate ? "tab-active" : "tab-idle");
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
        page.Children.Add(BuildFolderSaveSyncCard(saveDir));
        return page;
    }

    private Border BuildFolderSaveSyncCard(string localSaveDir)
    {
        var syncRoot = settings.SaveSyncDirectory;
        var hasSyncFolder = !string.IsNullOrWhiteSpace(syncRoot);
        var profileLeaf = saveProfile == SaveProfile.Upstate ? "upstate" : "classic";
        var profileLabel = saveProfile == SaveProfile.Upstate ? "Upstate Liberty" : "Classic / Xbox";

        var titleRow = LabelWithPills("FOLDER / LAN SAVE SYNC (MANUAL)",
            Pill($"{profileLabel} → {profileLeaf}/", "pill-cyan"),
            Pill(hasSyncFolder ? "Folder Configured" : "Not Configured", hasSyncFolder ? "pill-green" : "pill-muted"));

        var syncPathBox = new Border
        {
            Classes = { hasSyncFolder ? "path-box" : "path-box-auto" },
            Child = Copy(hasSyncFolder
                ? syncRoot
                : "Choose a synced folder (OneDrive, Dropbox, Syncthing, NAS, or \\\\server\\share\\lcvr-saves)",
                hasSyncFolder ? "mono" : "auto-path")
        };
        var pickSyncBtn = MakeAsyncButton("Choose Sync Folder…", async () =>
        {
            var picked = await PickFolderAsync("Select Folder or LAN Share for Save Sync", hasSyncFolder ? syncRoot : null);
            if (string.IsNullOrWhiteSpace(picked)) return;
            settings.SaveSyncDirectory = picked;
            draft.SaveSyncDirectory = picked;
            lastSaveSyncPreview = null;
            TryPersistSettings(settings);
            saveStatusBanner = $"Save Sync folder set to {picked}.";
            Render();
        });
        var openSyncBtn = MakeButton("Open", () => OpenLocalFolder(syncRoot));
        openSyncBtn.IsVisible = hasSyncFolder;
        var clearSyncBtn = MakeButton("Clear", () =>
        {
            settings.SaveSyncDirectory = "";
            draft.SaveSyncDirectory = "";
            lastSaveSyncPreview = null;
            TryPersistSettings(settings);
            Render();
        });
        clearSyncBtn.IsVisible = hasSyncFolder;

        var pathRow = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto,Auto,Auto"), ColumnSpacing = 8 };
        Grid.SetColumn(syncPathBox, 0);
        Grid.SetColumn(pickSyncBtn, 1);
        Grid.SetColumn(openSyncBtn, 2);
        Grid.SetColumn(clearSyncBtn, 3);
        pathRow.Children.Add(syncPathBox);
        pathRow.Children.Add(pickSyncBtn);
        pathRow.Children.Add(openSyncBtn);
        pathRow.Children.Add(clearSyncBtn);

        var newestRb = new RadioButton { GroupName = "SaveSyncPolicy", Content = "Newest Wins (Bidirectional)", IsChecked = saveSyncPolicy == SaveSyncPolicy.NewestWins, IsEnabled = hasSyncFolder && !IsBusy };
        var pushRb = new RadioButton { GroupName = "SaveSyncPolicy", Content = "Push Local → Sync Folder", IsChecked = saveSyncPolicy == SaveSyncPolicy.PushLocalToSync, IsEnabled = hasSyncFolder && !IsBusy };
        var pullRb = new RadioButton { GroupName = "SaveSyncPolicy", Content = "Pull Sync Folder → Local", IsChecked = saveSyncPolicy == SaveSyncPolicy.PullSyncToLocal, IsEnabled = hasSyncFolder && !IsBusy };
        newestRb.IsCheckedChanged += (_, _) => { if (newestRb.IsChecked == true) { saveSyncPolicy = SaveSyncPolicy.NewestWins; lastSaveSyncPreview = null; Render(); } };
        pushRb.IsCheckedChanged += (_, _) => { if (pushRb.IsChecked == true) { saveSyncPolicy = SaveSyncPolicy.PushLocalToSync; lastSaveSyncPreview = null; Render(); } };
        pullRb.IsCheckedChanged += (_, _) => { if (pullRb.IsChecked == true) { saveSyncPolicy = SaveSyncPolicy.PullSyncToLocal; lastSaveSyncPreview = null; Render(); } };

        var previewBtn = MakeAsyncButton("Preview Changes", () => RunFolderSaveSyncAsync(localSaveDir, dryRun: true));
        var syncBtn = MakeAsyncButton("Sync Now", () => RunFolderSaveSyncAsync(localSaveDir, dryRun: false), hasSyncFolder ? "accent" : null);
        previewBtn.IsEnabled = syncBtn.IsEnabled = hasSyncFolder && !IsBusy;

        var policyWrap = new WrapPanel { Orientation = Orientation.Horizontal };
        foreach (var rb in new Control[] { newestRb, pushRb, pullRb })
        {
            rb.Margin = new Thickness(0, 0, 18, 4);
            policyWrap.Children.Add(rb);
        }

        var content = VStack(10,
            titleRow,
            Copy("Manually synchronize validated GTA III saves with a local cloud-synced directory or LAN share. Classic/Xbox and Upstate Liberty profiles stay isolated in separate subdirectories, and overwritten slots are backed up automatically.", "caption"),
            pathRow,
            policyWrap,
            HStack(10, previewBtn, syncBtn));

        if (lastSaveSyncPreview is { } preview)
        {
            var changes = preview.Plans
                .Where(s => s.Action != SaveSyncSlotAction.Unchanged)
                .Select(s => $"Slot {s.Slot} ({s.FileName}): {s.Action} — {s.Reason}")
                .ToArray();
            var summaryLine = changes.Length == 0
                ? $"Preview ({preview.Profile}): All slots are already in sync ({preview.UnchangedCount} unchanged)."
                : $"Preview ({preview.Profile}): push={preview.PushedCount}, pull={preview.PulledCount}, unchanged={preview.UnchangedCount}, skipped={preview.SkippedCount}";
            var previewStack = VStack(4, Copy(summaryLine, "label"));
            foreach (var line in changes)
                previewStack.Children.Add(Copy(line, "mono"));
            content.Children.Add(Card(previewStack, "card-subtle"));
        }

        return Card(content);
    }

    private async Task RunFolderSaveSyncAsync(string localSaveDir, bool dryRun)
    {
        var syncRoot = settings.SaveSyncDirectory;
        if (string.IsNullOrWhiteSpace(syncRoot))
        {
            saveStatusBanner = "Choose a Sync Folder first.";
            Render();
            return;
        }

        var backupRoot = Path.Combine(settings.Workplace, "save-transfer");
        await RunBackgroundWorkAsync(dryRun ? "Previewing Folder / LAN Save Sync" : "Synchronizing Saves with Folder / LAN Share", (log, _, token) =>
        {
            token.ThrowIfCancellationRequested();
            if (!dryRun) PcvrMods.RequireStopped();
            var res = SaveSync.Synchronize(localSaveDir, syncRoot, saveProfile, saveSyncPolicy, backupRoot, dryRun: dryRun, log: log);
            if (dryRun)
            {
                lastSaveSyncPreview = res;
                saveStatusBanner = $"Save Sync Preview ({res.Profile}): {res.PushedCount} to push, {res.PulledCount} to pull, {res.UnchangedCount} unchanged, {res.SkippedCount} skipped.";
            }
            else
            {
                lastSaveSyncPreview = null;
                saveStatusBanner = $"Save Sync complete ({res.Profile}): pushed {res.PushedCount}, pulled {res.PulledCount}, unchanged {res.UnchangedCount}, skipped {res.SkippedCount}.";
            }
            return Task.CompletedTask;
        });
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
