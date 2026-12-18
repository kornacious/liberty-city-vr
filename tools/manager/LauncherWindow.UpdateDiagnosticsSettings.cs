using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;
using Avalonia.Platform.Storage;
using Avalonia.Threading;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    // ==================== UPDATE PAGE ====================

    private Control BuildUpdatePage()
    {
        if (IsInstalled || IsPcvrPortable || (IsStandaloneOnly && !HasGitRepository))
            return BuildPortableReleaseUpdatePage();

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(VStack(4,
            Copy("Update Repository & Launcher", "heading"),
            Copy($"Switch to any Launcher-compatible GitHub release tag ({ReleaseUpdateChecker.MinimumLauncherTag}+) or track Bleeding Edge (main HEAD). Once updated, the Launcher rebuilds and restarts automatically.", "caption")));
        var checkBtn = MakeAsyncButton(updateCheckRunning ? "Checking…" : "↻ Check Now", () => CheckUpdatesAsync(silent: false));
        checkBtn.VerticalAlignment = VerticalAlignment.Center;
        checkBtn.IsEnabled = !updateCheckRunning && !IsBusy;
        Grid.SetColumn(checkBtn, 1);
        header.Children.Add(checkBtn);

        // Channel & Auto-check card
        var tagsRadio = new RadioButton { GroupName = "UpdateChannel", Content = $"Tagged Releases ({ReleaseUpdateChecker.MinimumLauncherTag}+)", IsChecked = settings.UpdateChannel == UpdateChannel.TaggedReleases };
        var edgeRadio = new RadioButton { GroupName = "UpdateChannel", Content = "Bleeding Edge (main HEAD)", IsChecked = settings.UpdateChannel == UpdateChannel.BleedingEdge };
        tagsRadio.IsCheckedChanged += (_, _) =>
        {
            if (tagsRadio.IsChecked != true) return;
            settings.UpdateChannel = draft.UpdateChannel = UpdateChannel.TaggedReleases;
            selectBleedingEdge = false;
            TryPersistSettings(settings);
            Render();
        };
        edgeRadio.IsCheckedChanged += (_, _) =>
        {
            if (edgeRadio.IsChecked != true) return;
            settings.UpdateChannel = draft.UpdateChannel = UpdateChannel.BleedingEdge;
            selectBleedingEdge = true;
            TryPersistSettings(settings);
            Render();
        };

        var autoCheck = new CheckBox
        {
            Content = "Check for updates automatically on Launcher startup",
            IsChecked = settings.AutoCheckUpdates
        };
        autoCheck.IsCheckedChanged += (_, _) =>
        {
            settings.AutoCheckUpdates = draft.AutoCheckUpdates = autoCheck.IsChecked == true;
            TryPersistSettings(settings);
        };

        var channelGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        channelGrid.Children.Add(VStack(6, Copy("UPDATE CHANNEL", "section"), HStack(18, tagsRadio, edgeRadio)));
        autoCheck.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(autoCheck, 1);
        channelGrid.Children.Add(autoCheck);

        // Bleeding Edge Card
        var edgeInfo = updateOverview?.BleedingEdge;
        var edgeShort = edgeInfo is { RemoteCommit.Length: >= 7 } ? edgeInfo.RemoteCommit[..7] : "main HEAD";
        var edgeSub = edgeInfo is null
            ? "Tracks the latest commit on origin/main (click Check Now to inspect remote HEAD)."
            : edgeInfo.CommitsAhead is > 0
                ? $"origin/main @ {edgeShort} — {edgeInfo.CommitsAhead} new commit(s) available"
                : edgeInfo.IsUpdateAvailable
                    ? $"origin/main @ {edgeShort} — differs from current checkout"
                    : $"origin/main @ {edgeShort} — already up to date";

        var edgeInner = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        edgeInner.Children.Add(VStack(4,
            LabelWithPills("Bleeding Edge — origin/main (HEAD)",
                edgeInfo is { IsUpdateAvailable: true } ? Pill("Latest HEAD", "pill-cyan") : Pill("HEAD", "pill-muted")),
            Copy(edgeSub, "mono")));
        var edgeMarker = Copy(selectBleedingEdge ? "● Selected" : "Select", "caption");
        edgeMarker.Foreground = selectBleedingEdge ? BrushRes("CyanBrush") : BrushRes("DimBrush");
        edgeMarker.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(edgeMarker, 1);
        edgeInner.Children.Add(edgeMarker);

        var edgeBtn = new Button
        {
            HorizontalAlignment = HorizontalAlignment.Stretch,
            HorizontalContentAlignment = HorizontalAlignment.Stretch,
            Padding = new Thickness(16, 12),
            Classes = { selectBleedingEdge ? "tab-active" : "tab-idle" },
            Content = edgeInner
        };
        edgeBtn.Click += (_, _) => { selectBleedingEdge = true; Render(); };

        // Tagged Releases List (STRICTLY >= MinimumLauncherTag!)
        var tagsHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        tagsHeader.Children.Add(Copy($"GITHUB RELEASE TAGS ({ReleaseUpdateChecker.MinimumLauncherTag} AND NEWER)", "section"));
        var floorNote = Copy($"Pre-{ReleaseUpdateChecker.MinimumLauncherTag} tags are hidden to prevent rolling back the Launcher", "dim");
        Grid.SetColumn(floorNote, 1);
        tagsHeader.Children.Add(floorNote);

        var tagsList = new StackPanel { Spacing = 6 };
        var eligibleTags = updateOverview?.EligibleTags ?? [];
        if (updateOverview?.Error is { Length: > 0 } errMsg)
        {
            tagsList.Children.Add(Copy(errMsg, "caption"));
        }
        else if (eligibleTags.Count == 0)
        {
            tagsList.Children.Add(Copy(updateOverview is null
                ? $"Click Check Now to fetch eligible GitHub release tags ({ReleaseUpdateChecker.MinimumLauncherTag} and newer)."
                : $"No GitHub release tags ≥ {ReleaseUpdateChecker.MinimumLauncherTag} were found yet. You can still update using Bleeding Edge (main HEAD).", "caption"));
        }
        else
        {
            if (!selectBleedingEdge && string.IsNullOrWhiteSpace(selectedUpdateTag))
                selectedUpdateTag = eligibleTags[0].Tag;

            for (var i = 0; i < eligibleTags.Count; i++)
            {
                var tagInfo = eligibleTags[i];
                var isSelected = !selectBleedingEdge && string.Equals(selectedUpdateTag, tagInfo.Tag, StringComparison.OrdinalIgnoreCase);
                var isCurrent = updateOverview is not null &&
                                (string.Equals(updateOverview.CurrentRefLabel, tagInfo.Tag, StringComparison.OrdinalIgnoreCase) ||
                                 string.Equals(updateOverview.CurrentCommit, tagInfo.Commit, StringComparison.OrdinalIgnoreCase));

                var row = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
                var left = HStack(8, Copy(tagInfo.Tag, "mono"));
                if (i == 0) left.Children.Add(Pill("Latest", "pill-amber"));
                if (isCurrent) left.Children.Add(Pill("Current", "pill-green"));
                row.Children.Add(left);

                var shaShort = tagInfo.Commit.Length >= 7 ? tagInfo.Commit[..7] : tagInfo.Commit;
                var right = Copy(shaShort, "dim");
                right.VerticalAlignment = VerticalAlignment.Center;
                Grid.SetColumn(right, 1);
                row.Children.Add(right);

                var tagBtn = new Button
                {
                    HorizontalAlignment = HorizontalAlignment.Stretch,
                    HorizontalContentAlignment = HorizontalAlignment.Stretch,
                    Padding = new Thickness(12, 8),
                    Classes = { isSelected ? "tab-active" : "tab-idle" },
                    Content = row
                };
                tagBtn.Click += (_, _) => { selectBleedingEdge = false; selectedUpdateTag = tagInfo.Tag; Render(); };
                tagsList.Children.Add(tagBtn);
            }
        }

        // Bottom action bar: optional post-restart rebuild checkbox + Update & Restart button
        var rebuildCb = new CheckBox
        {
            Content = "Also rebuild active game target after Launcher restarts",
            IsChecked = rebuildGameAfterRestart
        };
        rebuildCb.IsCheckedChanged += (_, _) => rebuildGameAfterRestart = rebuildCb.IsChecked == true;

        var targetLabel = selectBleedingEdge ? "main (HEAD)" : (selectedUpdateTag ?? "selected tag");
        var applyUpdateBtn = MakeAsyncButton($"Update to {targetLabel} & Restart", PerformRepositoryUpdateAsync, "accent");
        applyUpdateBtn.IsEnabled = !IsBusy && (selectBleedingEdge || !string.IsNullOrWhiteSpace(selectedUpdateTag));

        var footerGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        rebuildCb.VerticalAlignment = VerticalAlignment.Center;
        footerGrid.Children.Add(rebuildCb);
        Grid.SetColumn(applyUpdateBtn, 1);
        footerGrid.Children.Add(applyUpdateBtn);

        return VStack(14,
            header,
            Card(channelGrid),
            edgeBtn,
            Card(VStack(10, tagsHeader, tagsList)),
            footerGrid);
    }

    private Control BuildPortableReleaseUpdatePage()
    {
        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        header.Children.Add(VStack(4,
            Copy(IsInstalled ? "Releases & Updates" : IsPcvrPortable ? "Update Portable PCVR" : "Check for New Releases", "heading"),
            Copy(IsInstalled
                ? $"Update the Launcher independently ({ReleaseUpdateChecker.MinimumLauncherReleaseTag}+) or install/switch Liberty City VR game releases ({ReleaseUpdateChecker.MinimumGameTag}+) — your GTA III data, mods, configs, and saves stay untouched."
                : IsPcvrPortable
                    ? $"Check GitHub Releases ({ReleaseUpdateChecker.MinimumGameTag}+) and apply lightweight app updates while preserving your GTA III game data, mods, configs, and saves."
                    : "Check GitHub Releases for newer Liberty City VR Setup kits.", "caption")));
        var checkBtn = MakeAsyncButton(updateCheckRunning ? "Checking…" : "↻ Check Now", () => CheckUpdatesAsync(silent: false));
        checkBtn.VerticalAlignment = VerticalAlignment.Center;
        checkBtn.IsEnabled = !updateCheckRunning && !IsBusy;
        Grid.SetColumn(checkBtn, 1);
        header.Children.Add(checkBtn);

        var autoCheck = new CheckBox
        {
            Content = "Check for GitHub updates automatically on Launcher startup",
            IsChecked = settings.AutoCheckUpdates
        };
        autoCheck.IsCheckedChanged += (_, _) =>
        {
            settings.AutoCheckUpdates = draft.AutoCheckUpdates = autoCheck.IsChecked == true;
            TryPersistSettings(settings);
        };

        var installedPcvrTag = vm.InstalledPcvrGameTag;
        var installedSourceTag = vm.InstalledStandaloneSourceTag;
        var statusPills = new List<Control>
        {
            Pill(IsInstalled ? "Universal Launcher" : IsPcvrPortable ? "Portable PCVR" : "Headset Companion", "pill-cyan")
        };
        if (IsInstalled)
        {
            statusPills.Add(Pill(installedPcvrTag is not null ? $"PCVR: {installedPcvrTag}" : "PCVR: Not installed",
                installedPcvrTag is not null ? "pill-green" : "pill-dim"));
            statusPills.Add(Pill(installedSourceTag is not null ? $"Standalone Source: {installedSourceTag}" : "Standalone: Not fetched",
                installedSourceTag is not null ? "pill-green" : "pill-dim"));
        }

        var hasCachedLauncher = IsInstalled && !string.IsNullOrWhiteSpace(profile.InstallRoot) &&
            PcvrPortableUpdater.TryFindCachedLauncherArchive(profile.InstallRoot, vm.CurrentLauncherTag, profile.DesktopTarget) is not null;

        var currentCard = Card(new Grid
        {
            ColumnDefinitions = new ColumnDefinitions("*,Auto"),
            ColumnSpacing = 12,
            Children =
            {
                VStack(3,
                    LabelWithPills(IsInstalled
                        ? $"Launcher Version: {vm.CurrentLauncherDisplayVersion}"
                        : $"Installed Version: {CurrentVersionTag}", [.. statusPills]),
                    Copy("Original game files (data/), mods, configs, and saves are never modified by Launcher or game binary updates.", "caption")),
                new Border { Child = autoCheck, VerticalAlignment = VerticalAlignment.Center, [Grid.ColumnProperty] = 1 }
            }
        });

        var sections = new List<Control> { header, currentCard };

        // Section 1 (Installed mode): Decoupled Launcher Updates (launcher-v1.0.0+)
        if (IsInstalled)
        {
            var launcherList = new StackPanel { Spacing = 8 };
            var eligibleLauncherReleases = launcherReleases
                .Where(lrel => ReleaseUpdateChecker.CanInstallLauncherVersion(lrel.Tag, vm.CurrentLauncherTag))
                .ToList();
            if (hasCachedLauncher && !eligibleLauncherReleases.Any(r => ReleaseUpdateChecker.IsLauncherSameVersion(r.Tag, vm.CurrentLauncherTag)))
            {
                eligibleLauncherReleases.Add(new LauncherReleaseOption(
                    Tag: vm.CurrentLauncherTag,
                    DisplayVersion: vm.CurrentLauncherDisplayVersion,
                    Title: $"Liberty City VR Setup & Launcher {vm.CurrentLauncherDisplayVersion}",
                    ReleaseUrl: ReleaseUpdateChecker.AllReleasesUrl,
                    ArchiveName: ReleaseInstallers.LauncherArchiveName(vm.CurrentLauncherTag, profile.DesktopTarget),
                    ArchiveUrl: null,
                    Sha256Url: null,
                    SetupUrl: null,
                    IsNewer: false));
            }

            if (eligibleLauncherReleases.Count == 0)
            {
                launcherList.Children.Add(Copy(updateCheckRunning
                    ? "Checking decoupled Launcher releases…"
                    : launcherReleases.Count == 0
                        ? $"Click Check Now to inspect available Launcher releases ({ReleaseUpdateChecker.MinimumLauncherReleaseTag}+). Works for both PCVR and Standalone-only installations."
                        : $"You are on {vm.CurrentLauncherDisplayVersion}. No newer Launcher releases or matching reinstall packages were found.", "caption"));
            }
            else
            {
                if (launcherReleases.Count == 0)
                {
                    launcherList.Children.Add(Copy(updateCheckRunning
                        ? "Checking decoupled Launcher releases…"
                        : "Click Check Now to check GitHub for newer Launcher releases.", "caption"));
                }
                foreach (var lrel in eligibleLauncherReleases)
                {
                    var isCurrentLauncher = ReleaseUpdateChecker.IsLauncherSameVersion(lrel.Tag, vm.CurrentLauncherTag);
                    var isCurrentCached = isCurrentLauncher && hasCachedLauncher;
                    var rowGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
                    var pills = new List<Control>();
                    if (lrel.IsNewer) pills.Add(Pill("Update Available", "pill-amber"));
                    if (isCurrentLauncher) pills.Add(Pill("Installed", "pill-green"));
                    if (isCurrentCached) pills.Add(Pill("Cached", "pill-cyan"));

                    var subtitle = lrel.ArchiveUrl is not null
                        ? (isCurrentCached
                            ? $"Launcher package: {lrel.ArchiveName} (uses local cache first, falls back to GitHub)"
                            : $"Launcher package: {lrel.ArchiveName}")
                        : isCurrentCached
                            ? "Local repair cache available in tools/cache/launcher/"
                            : "Open GitHub Release page to download Setup.";

                    rowGrid.Children.Add(VStack(3,
                        LabelWithPills(lrel.Title, [.. pills]),
                        Copy(subtitle, "dim")));

                    var actions = HStack(8);
                    actions.VerticalAlignment = VerticalAlignment.Center;
                    var canApply = (lrel.IsNewer && lrel.ArchiveUrl is not null && lrel.Sha256Url is not null) ||
                                   (isCurrentLauncher && (isCurrentCached || (lrel.ArchiveUrl is not null && lrel.Sha256Url is not null)));
                    if (canApply)
                    {
                        var captured = lrel;
                        var applyBtn = MakeAsyncButton(
                            lrel.IsNewer ? $"Update Launcher to {lrel.DisplayVersion}" : $"Reinstall / Repair {lrel.DisplayVersion}",
                            () => ApplyLauncherReleaseUpdateAsync(captured),
                            lrel.IsNewer ? "accent" : null);
                        applyBtn.IsEnabled = !IsBusy;
                        actions.Children.Add(applyBtn);
                    }
                    actions.Children.Add(MakeButton("Release Page ↗", () => OpenExternalUrl(lrel.ReleaseUrl)));
                    Grid.SetColumn(actions, 1);
                    rowGrid.Children.Add(actions);
                    launcherList.Children.Add(Card(rowGrid, "card-subtle"));
                }
            }
            sections.Add(Card(VStack(10,
                Copy($"LAUNCHER RELEASES ({ReleaseUpdateChecker.MinimumLauncherReleaseTag} AND NEWER)", "section"),
                launcherList)));
        }

        // Section 2: Game Releases (v0.9.14+)
        var list = new StackPanel { Spacing = 8 };
        if (!string.IsNullOrWhiteSpace(portableUpdateError))
        {
            list.Children.Add(Copy(portableUpdateError, "caption"));
        }
        else if (portableReleases.Count == 0)
        {
            list.Children.Add(Copy(updateCheckRunning
                ? "Fetching GitHub Releases…"
                : $"Click Check Now to inspect available Game Releases ({ReleaseUpdateChecker.MinimumGameTag} and newer).", "caption"));
        }
        else
        {
            foreach (var rel in portableReleases)
            {
                var isCurrentPcvr = IsInstalled
                    ? !string.IsNullOrWhiteSpace(installedPcvrTag) && string.Equals(rel.Tag, installedPcvrTag, StringComparison.OrdinalIgnoreCase)
                    : string.Equals(rel.Tag, CurrentVersionTag, StringComparison.OrdinalIgnoreCase);
                var isCurrentSource = IsInstalled &&
                    !string.IsNullOrWhiteSpace(installedSourceTag) &&
                    string.Equals(rel.Tag, installedSourceTag, StringComparison.OrdinalIgnoreCase);
                var rowGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
                var pills = new List<Control>();
                if (rel.IsNewer) pills.Add(Pill("Update Available", "pill-amber"));
                if (isCurrentPcvr) pills.Add(Pill(IsInstalled ? "PCVR Installed" : "Installed", "pill-green"));
                if (isCurrentSource) pills.Add(Pill("Standalone Source", "pill-cyan"));

                rowGrid.Children.Add(VStack(3,
                    LabelWithPills(rel.Title, [.. pills]),
                    Copy(rel.ArchiveUrl is not null
                        ? $"PCVR package: {rel.ArchiveName}"
                        : "Open GitHub Release page to download.", "dim")));

                var actions = HStack(8);
                actions.VerticalAlignment = VerticalAlignment.Center;
                var canUpdatePcvr = rel.ArchiveUrl is not null && rel.Sha256Url is not null && !isCurrentPcvr &&
                    (IsPcvrPortable || (IsInstalled && HasPcvrInstallation));
                if (canUpdatePcvr)
                {
                    var captured = rel;
                    var applyBtn = MakeAsyncButton(
                        IsInstalled
                            ? (rel.IsNewer ? $"Update PCVR to {rel.Tag}" : $"Switch PCVR to {rel.Tag}")
                            : (rel.IsNewer ? $"Update to {rel.Tag}" : $"Switch to {rel.Tag}"),
                        () => ApplyPortableReleaseUpdateAsync(captured),
                        rel.IsNewer ? "accent" : null);
                    applyBtn.IsEnabled = !IsBusy;
                    actions.Children.Add(applyBtn);
                }
                if (IsInstalled && profile.StandalonePaths is not null)
                {
                    var catalogMatch = releaseCatalog.FirstOrDefault(c => string.Equals(c.Tag, rel.Tag, StringComparison.OrdinalIgnoreCase));
                    if (catalogMatch is not null && !isCurrentSource)
                    {
                        var fetchSrcBtn = MakeAsyncButton("Fetch Standalone Source", () =>
                        {
                            selectedCatalogTag = catalogMatch.Tag;
                            return DownloadSelectedStandaloneSourceAsync();
                        });
                        fetchSrcBtn.IsEnabled = !IsBusy;
                        actions.Children.Add(fetchSrcBtn);
                    }
                }
                var openBtn = MakeButton("Release Page ↗", () => OpenExternalUrl(rel.ReleaseUrl));
                actions.Children.Add(openBtn);
                Grid.SetColumn(actions, 1);
                rowGrid.Children.Add(actions);

                list.Children.Add(Card(rowGrid, "card-subtle"));
            }
        }

        sections.Add(Card(VStack(10, Copy($"GAME RELEASES ({ReleaseUpdateChecker.MinimumGameTag} AND NEWER)", "section"), list)));

        var openAll = MakeButton("Open GitHub Releases Page ↗", () => OpenExternalUrl(ReleaseUpdateChecker.AllReleasesUrl));
        openAll.HorizontalAlignment = HorizontalAlignment.Left;
        sections.Add(openAll);

        return VStack(14, [.. sections]);
    }

    private async Task ApplyLauncherReleaseUpdateAsync(LauncherReleaseOption release)
    {
        var isReinstall = ReleaseUpdateChecker.IsLauncherSameVersion(release.Tag, vm.CurrentLauncherTag);
        var hasCached = isReinstall && !string.IsNullOrWhiteSpace(profile.InstallRoot) &&
            PcvrPortableUpdater.TryFindCachedLauncherArchive(profile.InstallRoot, release.Tag, profile.DesktopTarget) is not null;
        var reinstallBody = hasCached
            ? $"Verifies the locally cached {release.DisplayVersion} Launcher archive in tools/cache/launcher/ first (falling back to GitHub Releases if missing or invalid), replaces launcher/ and bundled helper tools, and restarts Liberty City VR Launcher. Your PCVR game, Standalone source, mods, configs, and saves remain untouched."
            : $"Re-downloads {release.ArchiveName} from GitHub Releases, verifies its SHA-256 checksum, replaces launcher/ and bundled helper tools, and restarts Liberty City VR Launcher. Your PCVR game, Standalone source, mods, configs, and saves remain untouched.";
        var confirm = await ShowYesNoDialogAsync(
            isReinstall ? "Reinstall Liberty City VR Launcher" : "Update Liberty City VR Launcher",
            isReinstall ? $"Reinstall / repair Launcher {release.DisplayVersion}?" : $"Update Launcher to {release.DisplayVersion}?",
            isReinstall
                ? reinstallBody
                : $"Downloads {release.ArchiveName}, verifies its SHA-256 checksum, updates launcher/ and bundled helper tools, and restarts Liberty City VR Launcher. Your PCVR game, Standalone source, mods, configs, and saves remain untouched.",
            isReinstall ? "Reinstall & Restart" : "Update & Restart",
            "Cancel");
        if (!confirm) return;

        PortableUpdateApplyResult? applyResult = null;
        var activityTitle = isReinstall
            ? $"Reinstalling Launcher {release.DisplayVersion}"
            : $"Updating Launcher to {release.DisplayVersion}";
        await RunBackgroundWorkAsync(activityTitle, async (log, runner, token) =>
        {
            applyResult = await PcvrPortableUpdater.DownloadAndApplyLauncherUpdateAsync(profile, release, runner, log, token);
        }, onSuccess: () =>
        {
            if (applyResult is { LauncherHandoffScheduled: true, HandoffStagedLauncherDir: { } staged } &&
                !string.IsNullOrWhiteSpace(profile.InstallRoot))
            {
                PcvrPortableUpdater.SpawnLauncherUpdateHandoff(profile.InstallRoot, staged, profile.DesktopTarget);
                Close();
            }
        });
    }

    private async Task ApplyPortableReleaseUpdateAsync(PortableReleaseOption release)
    {
        var body = IsInstalled
            ? $"Downloads {release.ArchiveName}, verifies its SHA-256 checksum, and updates pcvr/app and port overlay files in place. Your Launcher, GTA III data, mods, configs, and saves remain untouched."
            : $"Downloads {release.ArchiveName}, verifies its SHA-256 checksum, atomically replaces app/ and launcher/, and restarts Liberty City VR Launcher. Your GTA III data, mods, configs, and saves remain untouched.";
        var confirm = await ShowYesNoDialogAsync(
            IsInstalled ? "Update PCVR Game Binaries" : "Install Portable PCVR Update",
            $"Update Liberty City VR PCVR to {release.Tag}?",
            body,
            "Download & Install",
            "Cancel");
        if (!confirm) return;

        PortableUpdateApplyResult? applyResult = null;
        await RunBackgroundWorkAsync($"Updating PCVR to {release.Tag}", async (log, runner, token) =>
        {
            applyResult = await PcvrPortableUpdater.DownloadAndApplyUpdateAsync(profile, release, runner, log, token);
        }, onSuccess: () =>
        {
            if (applyResult is { LauncherHandoffScheduled: true, HandoffStagedLauncherDir: { } staged } &&
                !string.IsNullOrWhiteSpace(profile.InstallRoot))
            {
                PcvrPortableUpdater.SpawnLauncherUpdateHandoff(profile.InstallRoot, staged, profile.DesktopTarget);
                Close();
            }
            else
            {
                RefreshDiscoveredBuilds();
                _ = CheckUpdatesAsync(silent: true);
            }
        }, notifyCompletion: true);
    }

    private async Task CheckUpdatesAsync(bool silent)
    {
        if (updateCheckRunning) return;
        updateCheckRunning = true;
        portableUpdateError = null;
        if (!silent) Render();
        try
        {
            if (IsInstalled)
            {
                var installedGameTag = vm.InstalledPcvrGameTag ?? vm.InstalledStandaloneSourceTag ?? "";
                var catalogTask = Task.Run(() => ReleaseSourceManager.FetchReleaseCatalogAsync(installedGameTag, profile.DesktopTarget, CancellationToken.None));
                var launcherTask = Task.Run(() => PcvrPortableUpdater.FetchLauncherReleasesAsync(vm.CurrentLauncherTag, profile.DesktopTarget, CancellationToken.None));
                await Task.WhenAll(catalogTask, launcherTask);

                var catalog = catalogTask.Result;
                var lReleases = launcherTask.Result;
                var mapped = catalog.Select(c => new PortableReleaseOption(
                    Tag: c.Tag,
                    Title: c.Title,
                    ReleaseUrl: c.ReleaseUrl,
                    ArchiveName: c.PcvrArchiveName ?? ReleaseInstallers.ArchiveName(c.Tag, profile.DesktopTarget),
                    ArchiveUrl: c.PcvrArchiveUrl,
                    Sha256Url: c.PcvrSha256Url,
                    IsLightweightUpdateArchive: c.IsLightweightPcvrArchive,
                    IsNewer: c.IsNewer)).ToList();
                Dispatcher.UIThread.Post(() =>
                {
                    releaseCatalog = catalog;
                    portableReleases = mapped;
                    launcherReleases = lReleases;
                    if (string.IsNullOrWhiteSpace(selectedCatalogTag) && catalog.Count > 0)
                        selectedCatalogTag = catalog[0].Tag;
                    updateCheckRunning = false;
                    Render();
                });
                return;
            }

            if (IsPcvrPortable || (IsStandaloneOnly && !HasGitRepository))
            {
                var target = IsPcvrPortable ? profile.DesktopTarget : PcvrWorkflow.HostTarget;
                var list = await Task.Run(() => PcvrPortableUpdater.FetchReleasesAsync(CurrentVersionTag, target, CancellationToken.None));
                Dispatcher.UIThread.Post(() =>
                {
                    portableReleases = list;
                    updateCheckRunning = false;
                    Render();
                });
                return;
            }

            var overview = await Task.Run(async () =>
            {
                using var log = new PrivateLog();
                var runner = new CommandRunner(log);
                return await new RepoUpdater(settings, runner, log).FetchOverviewAsync(CancellationToken.None, queryRemote: true);
            });
            Dispatcher.UIThread.Post(() =>
            {
                updateOverview = overview;
                if (!selectBleedingEdge && string.IsNullOrWhiteSpace(selectedUpdateTag) && overview.EligibleTags.Count > 0)
                    selectedUpdateTag = overview.EligibleTags[0].Tag;
                updateCheckRunning = false;
                Render();
            });
        }
        catch (Exception ex)
        {
            Dispatcher.UIThread.Post(() =>
            {
                portableUpdateError = ex.Message;
                updateCheckRunning = false;
                if (!silent) Render();
            });
        }
    }

    private async Task PerformRepositoryUpdateAsync()
    {
        var selection = new UpdateSwitchSelection(selectBleedingEdge, selectBleedingEdge ? null : selectedUpdateTag, rebuildGameAfterRestart);
        var label = selection.IsBleedingEdge ? "Bleeding Edge (main HEAD)" : selection.Tag ?? "";

        var confirm = await ShowYesNoDialogAsync(
            "Update & Restart Launcher",
            $"Update repository to {label}?",
            "The Launcher will check out the selected version (preserving your settings, game data, and saves), rebuild the Launcher, and restart automatically.",
            "Update & Restart",
            "Cancel");
        if (!confirm) return;

        string? builtLauncherDir = null;
        string? updatedRepoPath = null;

        await RunBackgroundWorkAsync($"Updating to {label}", async (log, runner, token) =>
        {
            var updater = new RepoUpdater(settings, runner, log);
            updatedRepoPath = await updater.UpdateRepositoryAsync(selection, token);
            builtLauncherDir = await updater.BuildUpdatedLauncherAsync(updatedRepoPath, token);
            log.Write("Updated Launcher built. Restarting…");
        }, onSuccess: () =>
        {
            if (updatedRepoPath is not null)
            {
                settings.Repository = updatedRepoPath;
                settings.PendingPostUpdateBuild = rebuildGameAfterRestart;
                TryPersistSettings(settings);
            }
            if (builtLauncherDir is not null)
            {
                RepoUpdater.LaunchRestartHandoff(builtLauncherDir, rebuildGameAfterRestart ? "--post-update-build" : null);
                Close();
            }
        });
    }

    // ==================== DIAGNOSTICS PAGE ====================

    private Control BuildDiagnosticsPage()
    {
        var header = VStack(4,
            Copy("PCVR Diagnostics", "heading"),
            Copy("Inspect your active OpenXR runtime, Vulkan GPU, and headset session probes without changing runtime configuration.", "caption"));

        var runBtn = MakeAsyncButton("Run PCVR Diagnostics", async () =>
        {
            await RunBackgroundWorkAsync("Running PCVR Diagnostics", async (log, runner, token) =>
            {
                await new Workflows(settings, runner, log, ChooseHeadsetDialogAsync)
                    .Perform(ManagerAction.DiagnosePcvr, new ActionOptions { Target = PcvrWorkflow.HostTarget }, token);
                diagnosticsSummary = "PCVR diagnostic probes completed cleanly (see Activity Log for full report).";
            });
        }, "accent");
        runBtn.IsEnabled = !IsBusy;

        var exportBtn = MakeButton("Export Redacted Diagnostics Bundle (.zip)", () =>
        {
            try
            {
                var path = DiagnosticsBundle.DefaultOutputPath();
                var exported = DiagnosticsBundle.Export(settings, path, logsDirectory, store.DirectoryPath);
                diagnosticsSummary = $"Exported redacted diagnostics bundle ({exported.EntryCount} files) to {exported.OutputPath}";
            }
            catch (Exception ex)
            {
                diagnosticsSummary = "Diagnostics export failed: " + ex.Message;
            }
            Render();
        });

        var page = VStack(16,
            header,
            Card(VStack(12,
                Copy("RUNTIME & SESSION PROBES", "section"),
                Copy("Requires a PCVR installation. No game assets or ADB access are used. Each Vulkan/OpenXR probe times out after 60 seconds.", "caption"),
                HStack(10, runBtn, exportBtn))));

        if (!string.IsNullOrWhiteSpace(diagnosticsSummary))
            page.Children.Add(Card(Copy(diagnosticsSummary, "caption"), "card-subtle"));

        return page;
    }

    // ==================== SETTINGS PAGE (PINNED GAME ASSETS + 3 COMPACT TABS) ====================

    private Control BuildSettingsPage()
    {
        var hasAssetErr = !string.IsNullOrEmpty(pcAssetError) || !string.IsNullOrEmpty(xboxAssetError);

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        header.Children.Add(VStack(4,
            Copy("Settings & Tool Locations", "heading"),
            Copy("Game Assets remain pinned at the top. Switch tool tabs below to inspect or override grayed-out auto-managed paths.", "caption")));

        var saveButtons = HStack(8);
        if (redirectedFromBuild && !hasAssetErr)
        {
            var contBtn = MakeAsyncButton("Save & Continue Build", async () =>
            {
                if (!SaveSettingsFromDraft()) return;
                redirectedFromBuild = false;
                await StartBuildFromCurrentOptionsAsync(fromLauncherHome: false);
            }, "amber");
            saveButtons.Children.Add(contBtn);
        }
        var saveBtn = MakeButton("Save Settings", () =>
        {
            if (SaveSettingsFromDraft())
            {
                vm.Activity.ShowNotice("Settings", "Saved to " + store.FilePath, isError: false);
                Render();
            }
        }, "accent");
        saveButtons.Children.Add(saveBtn);
        saveButtons.VerticalAlignment = VerticalAlignment.Center;
        Grid.SetColumn(saveButtons, 1);
        header.Children.Add(saveButtons);

        var page = VStack(14, header);

        if (hasAssetErr)
        {
            page.Children.Add(Card(
                Copy("Build requires valid Game Assets: provide a valid path for each red-highlighted entry below.", "error"),
                "card-error"));
        }

        // 1. ALWAYS VISIBLE TOP CARD: GAME ASSETS
        var assetsHeader = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto") };
        assetsHeader.Children.Add(Copy("GAME ASSETS", "section-amber"));
        var assetsSub = Copy("Always visible · used by PCVR & Standalone builds", "dim");
        Grid.SetColumn(assetsSub, 1);
        assetsHeader.Children.Add(assetsSub);

        var pcRow = MakeAssetRow(
            "GTA III PC Installation",
            draft.GameDirectory,
            "Select your GTA III PC folder (contains data, models, Audio)",
            pcAssetError,
            isFile: false,
            filters: null,
            onPicked: path =>
            {
                draft.GameDirectory = path;
                settings.GameDirectory = path;
                pcAssetError = GameAssetValidator.ValidatePcFolder(path);
                TryPersistSettings(draft);
                Render();
            },
            onClear: () =>
            {
                draft.GameDirectory = "";
                settings.GameDirectory = "";
                if (VariantInstaller.WantsPc(buildOptions))
                    pcAssetError = GameAssetValidator.ValidatePcFolder("");
                Render();
            });

        var xboxRow = MakeAssetRow(
            "Original Xbox US 1.0 ISO",
            draft.XboxIsoPath,
            "Select your GTA III US 1.0 .iso or .xiso.iso disc image",
            xboxAssetError,
            isFile: true,
            filters: [new FilePickerFileType("Xbox disc image") { Patterns = ["*.iso", "*.ISO"] }],
            onPicked: path =>
            {
                draft.XboxIsoPath = path;
                settings.XboxIsoPath = path;
                buildOptions.XboxIsoPath = path;
                xboxAssetError = GameAssetValidator.ValidateXboxIso(path);
                TryPersistSettings(draft);
                Render();
            },
            onClear: () =>
            {
                draft.XboxIsoPath = "";
                settings.XboxIsoPath = "";
                buildOptions.XboxIsoPath = "";
                if (buildOptions.InstallXboxVariant)
                    xboxAssetError = GameAssetValidator.ValidateXboxIso("");
                Render();
            });

        var assetsCard = Card(VStack(10, assetsHeader, pcRow, xboxRow), hasAssetErr ? "card-error" : "card");
        page.Children.Add(assetsCard);

        if (IsPcvrPortable)
        {
            // Portable PCVR Lite Settings: clean player options + quick folder links (no builder tabs, no repo/workplace!)
            var portableCard = VStack(10,
                Copy("PORTABLE PCVR GENERAL & HELPERS", "section"),
                MakeToolPathRow("FFmpeg Executable", draft.Ffmpeg == "ffmpeg" ? "" : draft.Ffmpeg, ToolPathResolver.Ffmpeg(draft), true, v => draft.Ffmpeg = string.IsNullOrEmpty(v) ? "ffmpeg" : v),
                MakeToolPathRow("7-Zip Executable", draft.SevenZip, ToolPathResolver.SevenZip(draft), true, v => draft.SevenZip = v));

            var allowDownloads = new CheckBox { Content = "Allow verified downloads (FFmpeg, Upstate Liberty, Tri-Pack III)", IsChecked = draft.AllowToolDownloads };
            allowDownloads.IsCheckedChanged += (_, _) => draft.AllowToolDownloads = allowDownloads.IsChecked == true;
            var autoUpdate = new CheckBox { Content = "Check for GitHub updates on Launcher startup", IsChecked = draft.AutoCheckUpdates };
            autoUpdate.IsCheckedChanged += (_, _) => draft.AutoCheckUpdates = autoUpdate.IsChecked == true;
            portableCard.Children.Add(HStack(20, allowDownloads, autoUpdate));
            portableCard.Children.Add(MakeBuildFeedbackCheckBoxes());

            if (profile.PortablePcvrPaths is { } pp && !string.IsNullOrWhiteSpace(profile.InstallRoot))
            {
                var openButtons = HStack(8,
                    MakeButton("Open Install Folder", () => OpenLocalFolder(profile.InstallRoot)),
                    MakeButton("Open Saves Folder", () => OpenLocalFolder(Paths.Child(pp.User, "userfiles"))),
                    MakeButton("Open Configs Folder", () => OpenLocalFolder(Paths.Child(pp.User, "configs"))),
                    MakeButton("Open Logs Folder", () => OpenLocalFolder(logsDirectory)));
                portableCard.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
                portableCard.Children.Add(openButtons);
            }
            portableCard.Children.Add(Copy("Portable settings file: " + store.FilePath, "dim"));
            page.Children.Add(Card(portableCard));
            return page;
        }

        // 2. TABBED BUILDER & COMMON TOOLS DIRECTLY BELOW GAME ASSETS
        if ((IsStandaloneOnly || IsInstalled) && settingsTab == SettingsToolTab.Pcvr)
            settingsTab = SettingsToolTab.Android;

        var tabBar = (IsStandaloneOnly || IsInstalled)
            ? HStack(8,
                MakeButton("Android / Standalone Tools", () => { settingsTab = SettingsToolTab.Android; Render(); }, settingsTab == SettingsToolTab.Android ? "tab-active" : "tab-idle"),
                MakeButton("Common Tools & General", () => { settingsTab = SettingsToolTab.Common; Render(); }, settingsTab == SettingsToolTab.Common ? "tab-active" : "tab-idle"))
            : HStack(8,
                MakeButton("Android / Standalone Builder Tools", () => { settingsTab = SettingsToolTab.Android; Render(); }, settingsTab == SettingsToolTab.Android ? "tab-active" : "tab-idle"),
                MakeButton("PCVR Builder Tools", () => { settingsTab = SettingsToolTab.Pcvr; Render(); }, settingsTab == SettingsToolTab.Pcvr ? "tab-active" : "tab-idle"),
                MakeButton("Common Tools & General", () => { settingsTab = SettingsToolTab.Common; Render(); }, settingsTab == SettingsToolTab.Common ? "tab-active" : "tab-idle"));
        page.Children.Add(tabBar);

        var desktopTarget = PcvrWorkflow.HostTarget;
        var tabContent = VStack(8);

        if (settingsTab == SettingsToolTab.Android)
        {
            tabContent.Children.Add(Copy("ANDROID / STANDALONE BUILDER TOOLS", "section"));
            tabContent.Children.Add(MakeToolPathRow("Android SDK", draft.AndroidSdk, ToolPathResolver.AndroidSdk(draft), false, v => draft.AndroidSdk = v));
            tabContent.Children.Add(MakeToolPathRow("JDK 21 Home", draft.JavaHome, ToolPathResolver.JavaHome(draft), false, v => draft.JavaHome = v));
            tabContent.Children.Add(MakeToolPathRow("ADB Executable", draft.Adb, ToolPathResolver.Adb(draft), true, v => draft.Adb = v));
            tabContent.Children.Add(MakeToolPathRow("Arm ASTC Encoder", draft.AstcEncoder, ToolPathResolver.AstcEncoder(draft), true, v => draft.AstcEncoder = v));
        }
        else if (settingsTab == SettingsToolTab.Pcvr)
        {
            var isLinux = desktopTarget == GameTarget.LinuxPcvr;
            tabContent.Children.Add(Copy("PCVR BUILDER TOOLS", "section"));
            tabContent.Children.Add(MakeToolPathRow("Vulkan SDK Directory", draft.VulkanSdk, ToolPathResolver.VulkanSdk(draft), false, v => draft.VulkanSdk = v));
            tabContent.Children.Add(MakeToolPathRow("PCVR glslc Compiler", draft.PcvrShaderCompiler, ToolPathResolver.Glslc(draft), true, v => draft.PcvrShaderCompiler = v));
            tabContent.Children.Add(MakeToolPathRow("OpenXR-SDK 1.1.58 Sources",
                isLinux ? draft.LinuxPcvrOpenXrSource : draft.PcvrOpenXrSource,
                ToolPathResolver.OpenXrSource(draft, desktopTarget), false,
                v => { if (isLinux) draft.LinuxPcvrOpenXrSource = v; else draft.PcvrOpenXrSource = v; }));

            // Collapsed Advanced PCVR path overrides expander (app, data, saves, SDL3/FFmpeg prefix)
            var advPanel = VStack(8,
                MakeToolPathRow("PCVR App Directory", isLinux ? draft.LinuxPcvrInstallDirectory : draft.PcvrInstallDirectory, ToolPathResolver.PcvrInstallDirectory(draft, desktopTarget), false,
                    v => { if (isLinux) draft.LinuxPcvrInstallDirectory = v; else draft.PcvrInstallDirectory = v; }),
                MakeToolPathRow("PCVR Data Directory", isLinux ? draft.LinuxPcvrDataDirectory : draft.PcvrDataDirectory, ToolPathResolver.PcvrDataDirectory(draft, desktopTarget), false,
                    v => { if (isLinux) draft.LinuxPcvrDataDirectory = v; else draft.PcvrDataDirectory = v; }),
                MakeToolPathRow("PCVR Saves / User Dir", isLinux ? draft.LinuxPcvrUserDirectory : draft.PcvrUserDirectory, ToolPathResolver.PcvrUserDirectory(draft, desktopTarget), false,
                    v => { if (isLinux) draft.LinuxPcvrUserDirectory = v; else draft.PcvrUserDirectory = v; }),
                MakeToolPathRow("Desktop SDL3/FFmpeg Prefix", isLinux ? draft.LinuxPcvrDependencyPrefix : draft.PcvrDependencyPrefix, ToolPathResolver.DesktopDependencyPrefix(draft, desktopTarget), false,
                    v => { if (isLinux) draft.LinuxPcvrDependencyPrefix = v; else draft.PcvrDependencyPrefix = v; }));

            var expander = new Expander
            {
                Header = "Advanced PCVR path overrides (app, data, saves, SDL3/FFmpeg prefix)",
                IsExpanded = advancedPcvrOverridesOpen,
                HorizontalAlignment = HorizontalAlignment.Stretch,
                Content = advPanel
            };
            expander.PropertyChanged += (_, args) =>
            {
                if (args.Property == Expander.IsExpandedProperty)
                    advancedPcvrOverridesOpen = expander.IsExpanded;
            };
            tabContent.Children.Add(expander);
        }
        else
        {
            tabContent.Children.Add(Copy("COMMON TOOLS & GENERAL", "section"));
            if (IsInstalled)
            {
                var pcvrDefault = vm.DefaultInstalledPcvrRoot;
                var standaloneDefault = vm.DefaultInstalledStandaloneRoot;
                tabContent.Children.Add(MakeToolPathRow("PCVR Files Folder", vm.DraftPcvrRoot,
                    new ResolvedToolPath(pcvrDefault, string.IsNullOrWhiteSpace(vm.DraftPcvrRoot) ? ToolPathSource.AutoManaged : ToolPathSource.Custom, Directory.Exists(string.IsNullOrWhiteSpace(vm.DraftPcvrRoot) ? pcvrDefault : vm.DraftPcvrRoot), "Default"),
                    false, v => vm.DraftPcvrRoot = v));
                tabContent.Children.Add(MakeToolPathRow("Standalone Files Folder", vm.DraftStandaloneRoot,
                    new ResolvedToolPath(standaloneDefault, string.IsNullOrWhiteSpace(vm.DraftStandaloneRoot) ? ToolPathSource.AutoManaged : ToolPathSource.Custom, Directory.Exists(string.IsNullOrWhiteSpace(vm.DraftStandaloneRoot) ? standaloneDefault : vm.DraftStandaloneRoot), "Default"),
                    false, v => vm.DraftStandaloneRoot = v));
                tabContent.Children.Add(Copy("Separate folders for PCVR (app, data, user) and Standalone headset (source, build, apks). Changing a folder points the Launcher to the new location without moving existing files.", "dim"));
            }
            else
            {
                tabContent.Children.Add(MakeToolPathRow("Source Repository", draft.Repository,
                    new ResolvedToolPath(draft.Repository, ToolPathSource.Custom, Directory.Exists(draft.Repository), "Repository"),
                    false, v => draft.Repository = v, clearable: false));
                tabContent.Children.Add(MakeToolPathRow("Workplace Folder", draft.Workplace,
                    new ResolvedToolPath(draft.Workplace, ToolPathSource.Custom, Directory.Exists(draft.Workplace), "Workplace"),
                    false, v => draft.Workplace = v, clearable: false));
            }
            tabContent.Children.Add(MakeToolPathRow("Save Sync Folder (LAN / Cloud)", draft.SaveSyncDirectory,
                new ResolvedToolPath(draft.SaveSyncDirectory, string.IsNullOrWhiteSpace(draft.SaveSyncDirectory) ? ToolPathSource.Unavailable : ToolPathSource.Custom, !string.IsNullOrWhiteSpace(draft.SaveSyncDirectory) && Directory.Exists(draft.SaveSyncDirectory), "Optional folder or UNC share"),
                false, v => draft.SaveSyncDirectory = v));
            tabContent.Children.Add(MakeToolPathRow("CMake Executable", draft.CMake, ToolPathResolver.CMake(draft), true, v => draft.CMake = v));
            tabContent.Children.Add(MakeToolPathRow("FFmpeg Executable", draft.Ffmpeg == "ffmpeg" ? "" : draft.Ffmpeg, ToolPathResolver.Ffmpeg(draft), true, v => draft.Ffmpeg = string.IsNullOrEmpty(v) ? "ffmpeg" : v));
            tabContent.Children.Add(MakeToolPathRow("ffprobe Executable", draft.Ffprobe == "ffprobe" ? "" : draft.Ffprobe, ToolPathResolver.Ffprobe(draft), true, v => draft.Ffprobe = string.IsNullOrEmpty(v) ? "ffprobe" : v));
            tabContent.Children.Add(MakeToolPathRow("7-Zip Executable", draft.SevenZip, ToolPathResolver.SevenZip(draft), true, v => draft.SevenZip = v));

            var allowDownloads = new CheckBox { Content = "Allow verified tool and release downloads", IsChecked = draft.AllowToolDownloads };
            allowDownloads.IsCheckedChanged += (_, _) => draft.AllowToolDownloads = allowDownloads.IsChecked == true;
            var autoUpdate = new CheckBox { Content = "Check for GitHub updates on Launcher startup", IsChecked = draft.AutoCheckUpdates };
            autoUpdate.IsCheckedChanged += (_, _) => draft.AutoCheckUpdates = autoUpdate.IsChecked == true;
            tabContent.Children.Add(HStack(20, allowDownloads, autoUpdate));
            tabContent.Children.Add(MakeBuildFeedbackCheckBoxes());

            if (IsInstalled && !string.IsNullOrWhiteSpace(profile.InstallRoot))
            {
                var quickFolders = HStack(8,
                    MakeButton("Open Install Folder", () => OpenLocalFolder(profile.InstallRoot)),
                    MakeButton("Open Logs Folder", () => OpenLocalFolder(logsDirectory)));
                if (profile.EffectivePcvrRoot is { } pcvrRoot)
                    quickFolders.Children.Add(MakeButton("Open PCVR Folder", () => OpenLocalFolder(pcvrRoot)));
                if (profile.PortablePcvrPaths is { } ip)
                {
                    quickFolders.Children.Add(MakeButton("Open PCVR Saves", () => OpenLocalFolder(Paths.Child(ip.User, "userfiles"))));
                    quickFolders.Children.Add(MakeButton("Open PCVR Configs", () => OpenLocalFolder(Paths.Child(ip.User, "configs"))));
                }
                if (profile.StandalonePaths is { } sp)
                    quickFolders.Children.Add(MakeButton("Open Standalone Folder", () => OpenLocalFolder(sp.Root)));
                tabContent.Children.Add(new Border { Background = BrushRes("LineBrush"), Height = 1, Opacity = 0.5 });
                tabContent.Children.Add(quickFolders);
            }
            tabContent.Children.Add(Copy("Settings file: " + store.FilePath, "dim"));
        }

        page.Children.Add(Card(tabContent));
        return page;
    }

    private Control MakeAssetRow(string label, string currentValue, string emptyHint, string? errorText, bool isFile,
        IReadOnlyList<FilePickerFileType>? filters, Action<string> onPicked, Action onClear)
    {
        var hasError = !string.IsNullOrEmpty(errorText);
        var hasValue = !string.IsNullOrWhiteSpace(currentValue);

        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("210,*,Auto,Auto"), ColumnSpacing = 10 };
        var lbl = new TextBlock
        {
            Text = label,
            FontWeight = Avalonia.Media.FontWeight.SemiBold,
            VerticalAlignment = VerticalAlignment.Center,
            Foreground = hasError ? BrushRes("FailedBrush") : BrushRes("CreamBrush")
        };

        var boxGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        var text = new TextBlock
        {
            Text = hasValue ? currentValue : emptyHint,
            TextTrimming = Avalonia.Media.TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center
        };
        if (!hasValue) text.Classes.Add("auto-path");
        else if (hasError) text.Foreground = BrushRes("FailedBrush");
        boxGrid.Children.Add(text);

        var badge = hasError
            ? Pill(hasValue ? "Invalid" : "Required", "pill-red")
            : hasValue ? Pill("Configured", "pill-green") : Pill("Optional", "pill-muted");
        Grid.SetColumn(badge, 1);
        boxGrid.Children.Add(badge);

        var pathBox = new Border
        {
            Classes = { hasError ? "path-box-error" : hasValue ? "path-box" : "path-box-auto" },
            Child = boxGrid
        };

        var browse = MakeAsyncButton("Browse", async () =>
        {
            var picked = isFile
                ? await PickOpenFileAsync($"Select {label}", currentValue, filters)
                : await PickFolderAsync($"Select {label}", currentValue);
            if (picked is not null) onPicked(picked);
        }, hasError ? "accent" : null);
        browse.MinHeight = 32;
        browse.Padding = new Thickness(12, 5);

        Grid.SetColumn(lbl, 0);
        Grid.SetColumn(pathBox, 1);
        Grid.SetColumn(browse, 2);
        row.Children.Add(lbl);
        row.Children.Add(pathBox);
        row.Children.Add(browse);

        if (hasValue)
        {
            var clear = MakeButton("Clear", onClear);
            clear.MinHeight = 32;
            clear.Padding = new Thickness(10, 5);
            Grid.SetColumn(clear, 3);
            row.Children.Add(clear);
        }

        if (!hasError) return row;
        return new Border
        {
            Classes = { "card-error" },
            Padding = new Thickness(10, 8),
            Child = VStack(6, row, Copy("⚠  " + errorText!, "error"))
        };
    }

    private Control MakeToolPathRow(string label, string configuredValue, ResolvedToolPath resolved, bool isFile, Action<string> setValue, bool clearable = true)
    {
        var isCustom = !string.IsNullOrWhiteSpace(configuredValue);
        var row = new Grid { ColumnDefinitions = new ColumnDefinitions("210,*,Auto,Auto"), ColumnSpacing = 10 };

        var lbl = new TextBlock { Text = label, FontWeight = Avalonia.Media.FontWeight.Medium, VerticalAlignment = VerticalAlignment.Center };
        var boxGrid = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 8 };
        var display = new TextBlock
        {
            Text = isCustom ? configuredValue : resolved.DisplayPath,
            TextTrimming = Avalonia.Media.TextTrimming.CharacterEllipsis,
            VerticalAlignment = VerticalAlignment.Center
        };
        if (!isCustom) display.Classes.Add("auto-path");
        boxGrid.Children.Add(display);

        var pillClass = resolved.Source switch
        {
            ToolPathSource.Custom => "pill-cyan",
            ToolPathSource.Detected => "pill-green",
            ToolPathSource.AutoManaged => "pill-muted",
            _ => "pill-muted"
        };
        var badge = Pill(resolved.Badge, pillClass);
        Grid.SetColumn(badge, 1);
        boxGrid.Children.Add(badge);

        var pathBox = new Border
        {
            Classes = { isCustom ? "path-box" : "path-box-auto" },
            Child = boxGrid
        };

        var browse = MakeAsyncButton("Browse", async () =>
        {
            var picked = isFile
                ? await PickOpenFileAsync($"Select {label}", configuredValue)
                : await PickFolderAsync($"Select {label}", configuredValue);
            if (picked is not null) { setValue(picked); Render(); }
        });
        browse.MinHeight = 32;
        browse.Padding = new Thickness(12, 5);

        Grid.SetColumn(lbl, 0);
        Grid.SetColumn(pathBox, 1);
        Grid.SetColumn(browse, 2);
        row.Children.Add(lbl);
        row.Children.Add(pathBox);
        row.Children.Add(browse);

        if (clearable && isCustom)
        {
            var reset = MakeButton("↺", () => { setValue(""); Render(); });
            reset.MinHeight = 32;
            reset.Padding = new Thickness(9, 5);
            ToolTip.SetTip(reset, "Reset to auto-managed path");
            Grid.SetColumn(reset, 3);
            row.Children.Add(reset);
        }

        return row;
    }

    private Control MakeBuildFeedbackCheckBoxes()
    {
        var notifyComplete = new CheckBox
        {
            Content = "Show system notification when build/install completes",
            IsChecked = draft.NotifyOnBuildComplete
        };
        notifyComplete.IsCheckedChanged += (_, _) =>
        {
            var enabled = notifyComplete.IsChecked == true;
            draft.NotifyOnBuildComplete = enabled;
            settings.NotifyOnBuildComplete = enabled;
            TryPersistSettings(settings);
        };

        var soundComplete = new CheckBox
        {
            Content = "Play sound cue when build/install completes",
            IsChecked = draft.PlaySoundOnBuildComplete
        };
        soundComplete.IsCheckedChanged += (_, _) =>
        {
            var enabled = soundComplete.IsChecked == true;
            draft.PlaySoundOnBuildComplete = enabled;
            settings.PlaySoundOnBuildComplete = enabled;
            TryPersistSettings(settings);
        };

        return HStack(20, notifyComplete, soundComplete);
    }

    private bool SaveSettingsFromDraft() => vm.SaveSettingsFromDraft();
}
