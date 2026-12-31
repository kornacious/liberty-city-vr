using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

internal sealed class PortablePcvrSetup(ManagerSettings settings, SetupSelection selection, PrivateLog log)
{
    private const string Ownership = ".portable-pcvr";
    private const string ScratchOwner = ".setup-owned";
    private const string Capability = "portable-engine/1";
    private static readonly string[] Folders = ["app", "data", "user", "launcher"];
    private static readonly string[] OwnedRootFiles = ["LAUNCHER.bat", "LAUNCHER.sh"];
    internal static readonly string[] PersonalConfigs = ["re3.ini", "vr_settings.ini", "vr_body_ik.cfg",
        "vr_cutscene_camera_anchors.cfg", "vr_cutscene_mode.cfg", "desktop-preview.cfg",
        "radio_board.ini", "vr_input_profiles.ini",
        "vehicle_placements.template.ini", "vehicle_placements.personal.ini", "vehicle_placements.personal.ini.bak"];
    internal static readonly string[] PersonalUserRootFiles = ["lcvr_mp_config.ini", "lcvr_mp_favorites.ini"];
    private GameTarget Target => selection.Target;
    private string Root => Path.TrimEndingDirectorySeparator(Path.GetFullPath(selection.InstallRoot ?? settings.Workplace));
    private string Scratch => Path.Combine(Root, "tools");
    internal string? Bundle => PcvrWorkflow.SetupBundle(settings.Repository, Target);
    internal ManagerSettings ScratchSettings => settings with { Workplace = Scratch };

    internal static bool OwnsApp(string app, GameTarget target)
    {
        var marker = Paths.Child(app, Ownership);
        return File.Exists(marker) && File.ReadAllText(marker).Trim() == target.ToString();
    }

    internal static bool CanUpdate(string root, GameTarget target)
    {
        if (!Path.IsPathFullyQualified(root)) return false;
        return OwnsApp(Paths.Child(root, "app"), target) ||
            OwnsApp(Paths.Child(root, "tools/previous/app"), target);
    }

    internal void CheckDestination()
    {
        if (!Path.IsPathFullyQualified(selection.InstallRoot ?? settings.Workplace) ||
            Root == Path.GetPathRoot(Root) || File.Exists(Root))
            throw new IOException("Choose a dedicated PCVR install folder.");
        Paths.NoLinks(Root);
        foreach (var source in new[] { settings.Repository, selection.PcFolder, selection.XboxImage,
                     selection.UpstateArchive, selection.LegacyInstall, TriPackLocalArchive }.Where(p => !string.IsNullOrWhiteSpace(p)))
            if (Paths.Within(source!, Root) || Paths.Within(Root, source!))
                throw new IOException("Choose an install folder separate from the kit, originals and migration source.");
        if (!Directory.Exists(Root)) return;
        var owned = OwnsApp(Paths.Child(Root, "app"), Target);
        var scratchOwned = File.Exists(Paths.Child(Scratch, ScratchOwner)) &&
            File.ReadAllText(Paths.Child(Scratch, ScratchOwner)).Trim() == Target.ToString();
        var isExistingPortable = owned || scratchOwned && File.Exists(Path.Combine(Scratch, "publishing"));
        if (Directory.EnumerateFileSystemEntries(Root).Any(p =>
            !(Path.GetFileName(p) == "tools" && scratchOwned ||
              isExistingPortable && (
                  Folders.Contains(Path.GetFileName(p), StringComparer.Ordinal) && Directory.Exists(p) ||
                  OwnedRootFiles.Contains(Path.GetFileName(p), StringComparer.OrdinalIgnoreCase) && File.Exists(p)))))
            throw new IOException("Choose an empty folder or an existing portable installation for this target.");
        if (owned && !string.IsNullOrWhiteSpace(selection.LegacyInstall))
            throw new IOException("Copy an existing installation into an empty destination.");
    }

    private string? TriPackLocalArchive => selection.InstallTriPack && selection.TriPackArchive is { } path &&
        Path.IsPathFullyQualified(path) ? path : null;

    internal void RequireTriPackSource()
    {
        if (!string.IsNullOrWhiteSpace(selection.PcFolder)) return;
        var source = FindLegacy()?.Data ?? Paths.Child(Root, "data");
        if (!Directory.Exists(Paths.Child(source, "variants/pc")))
            throw new IOException("Choose a GTA III PC copy or an existing PC Classic installation to install Tri-Pack III.");
        PcvrTriPack.RequireClassic(source);
    }

    internal (string Data, string User)? FindLegacy()
    {
        if (string.IsNullOrWhiteSpace(selection.LegacyInstall)) return null;
        var source = Path.GetFullPath(selection.LegacyInstall);
        Paths.NoLinks(source);
        var app = Directory.Exists(Paths.Child(source, "app")) ? Paths.Child(source, "app") : source;
        var binary = app;
        if (OwnsApp(app, Target)) ValidateApp(app, Target);
        else binary = PcvrWorkflow.ResolveInstallation(app, Target);
        var paths = PcvrBuilds.ReadPaths(binary);
        Paths.NoLinks(paths.User);
        PcvrWorkflow.ValidatePreparedData(paths.Data);
        if (new[] { binary, paths.Data, paths.User }.Any(p =>
            p == Path.GetPathRoot(p) || new[] { binary, paths.Data, paths.User }.Any(other =>
                !string.Equals(other, p, Paths.Comparison) && Paths.Within(p, other))) ||
            string.Equals(paths.Data, paths.User, Paths.Comparison) ||
            string.Equals(paths.User, binary, Paths.Comparison))
            throw new IOException("The existing installation has overlapping app, data or user paths.");
        if (!new[] { "pc", "xbox" }.Any(id => Directory.Exists(Paths.Child(paths.Data, "variants/" + id))))
            throw new IOException("The existing installation has no managed asset variants to copy.");
        foreach (var path in new[] { binary, paths.Data, paths.User })
            if (Paths.Within(Root, path) || Paths.Within(path, Root))
                throw new IOException("Choose a destination separate from the existing installation.");
        return paths;
    }

    internal static void ValidateApp(string app, GameTarget target)
    {
        PcvrWorkflow.ValidateBinaries(app, target, portable: true);
        if (!File.ReadAllLines(Paths.Child(app, PcvrMods.Capabilities)).Contains(Capability, StringComparer.Ordinal) ||
            !PcvrMods.Supports(app, target, CuratedMods.Upstate))
            throw new InvalidDataException("The PCVR package is missing its portable engine libraries. Extract the matching Setup kit.");
        var suffix = target == GameTarget.WindowsPcvr ? ".exe" : "";
        foreach (var name in new[] { "libertyvr-pcvr", "libertyvr-upstate", "libertyvr-flat-client-upstate", "libertyvr-render-debug", "libertyvr-render-debug-upstate", "liberty-vehicle-editor" })
            if (File.Exists(Paths.Child(app, name + suffix)))
                throw new InvalidDataException("The portable PCVR package contains a developer executable.");
    }

    internal Task Install(ActionOptions options, InstallRun run, CancellationToken token) => Task.Run(() =>
    {
        // Mutex ownership is thread-affine. Keep this worker on the same thread until installation ends.
        var key = OperatingSystem.IsWindows() ? Root.ToUpperInvariant() : Root;
        using var mutex = new Mutex(false, "LibertyVRSetup-" + Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(key))));
        try
        {
            if (!mutex.WaitOne(0)) throw new IOException("Setup is already installing to this folder.");
        }
        catch (AbandonedMutexException) { }
        try { InstallLocked(options, run, token).GetAwaiter().GetResult(); }
        finally { mutex.ReleaseMutex(); }
    }, token);

    private void Recover()
    {
        if (!Directory.Exists(Scratch)) return;
        if (File.Exists(Paths.Child(Scratch, "publishing")) && !File.Exists(Paths.Child(Scratch, "committed")))
        {
            foreach (var folder in Folders.Reverse())
            {
                var live = Paths.Child(Root, folder);
                var staged = Paths.Child(Scratch, "incoming/" + folder);
                var saved = Paths.Child(Scratch, "previous/" + folder);
                if (!File.Exists(Paths.Child(Scratch, "moving-" + folder))) continue;
                if (!Directory.Exists(staged) && Directory.Exists(live)) Directory.Move(live, staged);
                if (Directory.Exists(saved)) Directory.Move(saved, live);
            }
        }
        RemoveTree(Scratch);
    }

    private static void RemoveTree(string path)
    {
        if (!Directory.Exists(path)) return;
        Paths.NoLinks(path);
        // Directory.Delete does not traverse directory links. Permit internal Linux library links.
        Directory.Delete(path, recursive: true);
    }

    private async Task InstallLocked(ActionOptions options, InstallRun run, CancellationToken token)
    {
        CheckDestination();
        PcvrMods.RequireStopped();
        Recover();
        CheckDestination();
        var legacy = FindLegacy();
        Directory.CreateDirectory(Scratch);
        File.WriteAllText(Paths.Child(Scratch, ScratchOwner), Target.ToString());
        var runner = new CommandRunner(log);
        var local = ScratchSettings;
        var app = Paths.Child(Scratch, "incoming/app");
        var liveData = Paths.Child(Root, "data");
        var liveUser = Paths.Child(Root, "user");
        var inPlaceUpdate = legacy is null && Directory.Exists(liveData) && Directory.Exists(liveUser);
        var data = inPlaceUpdate ? liveData : Paths.Child(Scratch, "incoming/data");
        var user = inPlaceUpdate ? liveUser : Paths.Child(Scratch, "incoming/user");
        Directory.CreateDirectory(data);
        Directory.CreateDirectory(user);
        try
        {
            run.Report(InstallStage.CheckingSetup, detail: legacy is not null
                ? "Copying existing data, saves, and settings…"
                : "Preparing folders and preserving personal settings…");
            var configs = Paths.Child(user, "configs");
            Directory.CreateDirectory(configs);
            Directory.CreateDirectory(Paths.Child(user, "userfiles"));
            Directory.CreateDirectory(Paths.Child(user, "logs"));
            var variants = Paths.Child(data, "variants");
            Directory.CreateDirectory(variants);
            if (legacy is { } old)
            {
                CopyLegacyData(old.Data, data, token);
                var saves = Paths.Child(old.User, "userfiles");
                if (Directory.Exists(saves)) Paths.CopyTree(saves, Paths.Child(user, "userfiles"), token);
                foreach (var name in PersonalConfigs)
                {
                    var configured = Paths.Child(old.User, "configs/" + name);
                    var previous = Paths.Child(old.User, name);
                    if (File.Exists(configured)) IniMerge.MigratePersonalFile(configured, Paths.Child(configs, name), mergeIfBothExist: name == "vr_settings.ini");
                    else if (File.Exists(previous)) IniMerge.MigratePersonalFile(previous, Paths.Child(configs, name), mergeIfBothExist: name == "vr_settings.ini");
                }
                foreach (var name in PersonalUserRootFiles)
                {
                    var srcFile = Paths.Child(old.User, name);
                    var dstFile = Paths.Child(user, name);
                    if (File.Exists(srcFile) && !File.Exists(dstFile))
                        File.Copy(srcFile, dstFile, overwrite: false);
                }
            }
            foreach (var name in PersonalConfigs)
            {
                var source = Paths.Child(legacy?.Data ?? data, name);
                var destination = Paths.Child(configs, name);
                if (File.Exists(source))
                    IniMerge.MigratePersonalFile(source, destination, mergeIfBothExist: name == "vr_settings.ini");
                File.Delete(Paths.Child(data, name));
            }
            File.Delete(Paths.Child(data, "vehicle_placements.live.ini"));
            File.Delete(Paths.Child(data, "vehicle_placements.reload"));
            var bundle = Bundle;
            string? portFiles = null;
            if (bundle is null)
            {
                run.Report(InstallStage.BuildingGame, detail: Target == GameTarget.WindowsPcvr
                    ? "Compiling Windows PCVR…"
                    : "Compiling Linux PCVR…");
                portFiles = await new PcvrWorkflow(local, runner, log, Target).BuildPortablePackage(app, token, runChecks: false);
                run.Built = true;
            }
            else
            {
                run.Report(InstallStage.CheckingSetup, detail: "Staging prebuilt PCVR package…");
                PcvrBuilds.CopyPackage(Paths.Child(bundle, "app"), app, token);
                if (VariantInstaller.WantsAny(options))
                {
                    var requestedIds = new[] { "pc", "xbox" }.Where(id => id == "pc" ? VariantInstaller.WantsPc(options) : options.InstallXboxVariant).ToArray();
                    var needsPortAssets = requestedIds.Any(id =>
                        AssetVerification.InspectLocalVariant(Paths.Child(variants, id), id, local.Repository, null,
                            options.ConvertRadioStations, wantAstc: false, selection.ForceReinstallAssets, verifyChecksums: false).State
                        is VariantInstallState.Missing or VariantInstallState.FullReinstallNeeded);
                    if (needsPortAssets)
                        portFiles = await PortablePortAssets.Prepare(bundle, local, log, token);
                }
            }
            var converter = options.InstallXboxVariant ? SetupKitTools.XboxConverter(local.Repository) : null;
            var preparedVariantIds = new HashSet<string>(StringComparer.Ordinal);
            if (VariantInstaller.WantsAny(options))
            {
                var requestedIds = new[] { "pc", "xbox" }.Where(id => id == "pc" ? VariantInstaller.WantsPc(options) : options.InstallXboxVariant).ToArray();
                foreach (var id in requestedIds)
                {
                    token.ThrowIfCancellationRequested();
                    var stage = id == "pc" ? InstallStage.PreparingPcFiles : InstallStage.PreparingXboxFiles;
                    var name = id == "pc" ? "PC" : "Original Xbox";
                    run.Report(stage, detail: $"Verifying {name} game files…");
                    var destination = Paths.Child(variants, id);
                    var inspection = AssetVerification.InspectLocalVariant(destination, id, local.Repository, portFiles,
                        options.ConvertRadioStations, wantAstc: false, selection.ForceReinstallAssets);
                    log.Write($"Variant {id}: {inspection.Reason}");
                    if (inspection.State == VariantInstallState.UpToDate)
                    {
                        run.Report(stage, detail: $"{name} game files verified (keeping existing files).");
                        continue;
                    }
                    if (inspection.State is VariantInstallState.PortRefreshOnly or VariantInstallState.Repairable or VariantInstallState.StageRebuildNeeded)
                    {
                        run.Report(stage, detail: inspection.State == VariantInstallState.PortRefreshOnly
                            ? $"Refreshing {name} port assets…"
                            : $"Repairing {name} game files…");
                        if (inspection.MissingOrCorruptAudioFiles.Count > 0)
                            local = await new FfmpegTools(local, runner, log).Resolve(token);
                        await AssetVerification.RepairOrRefreshLocalVariant(destination, inspection, local, options,
                            local.Repository, portFiles, runner, log, token);
                        continue;
                    }
                    run.Report(stage, detail: id == "xbox"
                        ? "Converting Original Xbox models and audio…"
                        : "Preparing PC game files…");
                    if (id == "xbox")
                        local = await new FfmpegTools(local, runner, log).Resolve(token);
                    if (portFiles is null && bundle is not null)
                        portFiles = await PortablePortAssets.Prepare(bundle, local, log, token);
                    var singleOptions = options with
                    {
                        Target = options.Target == GameTarget.Quest ? PcvrWorkflow.HostTarget : options.Target,
                        InstallPcVariant = id == "pc",
                        CopyGameData = false,
                        PcvrPrepareData = false,
                        InstallXboxVariant = id == "xbox"
                    };
                    var prepared = await VariantInstaller.Prepare(local, singleOptions, portFiles ?? Path.Combine(local.Repository, "overlay/gamefiles"),
                        runner, log, token, xboxConverter: converter, portable: true, deferBc7: options.CacheBc7Textures);
                    run.Report(stage, detail: $"Validating and installing {name} game files…");
                    var source = prepared[id];
                    VariantInstaller.Validate(source, id);
                    if (Directory.Exists(destination)) VariantInstaller.Validate(destination, id);
                    var backup = Paths.Child(variants, ".backup-" + id + "-" + Guid.NewGuid().ToString("N"));
                    var existed = Directory.Exists(destination);
                    if (existed) Directory.Move(destination, backup);
                    try
                    {
                        Directory.Move(source, destination);
                        if (existed) RemoveTree(backup);
                    }
                    catch
                    {
                        if (existed && !Directory.Exists(destination) && Directory.Exists(backup))
                            Directory.Move(backup, destination);
                        throw;
                    }
                    preparedVariantIds.Add(id);
                }
            }
            else
            {
                run.Report(InstallStage.InstallingGameFiles, detail: "Refreshing port assets and verifying existing game files…");
            }
            File.WriteAllText(Paths.Child(variants, "MANAGED.txt"), "Liberty City VR complete variants v1\n");
            File.WriteAllText(Paths.Child(data, ".libertyvr-pcvr-data"), "Liberty City VR local Windows data v1\n");
            Workflows.RefreshWindowsPortFiles(local.Repository, data, token);
            PcvrWorkflow.ValidatePreparedData(data);
            var installed = new[] { "pc", "xbox" }.Where(id => Directory.Exists(Paths.Child(variants, id))).ToArray();
            if (installed.Length == 0) throw new IOException("Setup needs at least one complete PC or Xbox asset variant.");
            foreach (var id in installed) VariantInstaller.Validate(Paths.Child(variants, id), id);

            run.Report(InstallStage.InstallingApplication, detail: "Validating Liberty City VR application…");
            foreach (var notice in new[] { "LICENSE", "NOTICE.md" })
                File.Copy(Paths.Child(settings.Repository, notice), Paths.Child(app, notice), overwrite: true);
            PcvrBuilds.WritePaths(app, Paths.Child(Root, "app"), liveData, liveUser);
            File.WriteAllText(Paths.Child(app, Ownership), Target.ToString());
            File.WriteAllText(Paths.Child(app, PcvrBuilds.Identity), DateTime.UtcNow.ToString("yyyyMMdd-HHmmss"));
            ValidateApp(app, Target);
            if (selection.InstallTriPack)
            {
                run.Report(InstallStage.InstallingTriPack, detail: "Verifying and installing Tri-Pack III…");
                await new PcvrTriPack(local, runner, log).Install(new(app, data, user, Target),
                    selection.TriPackArchive, validateOnly: false, token, selection.ForceReinstallAssets);
            }
            if (selection.InstallUpstate)
            {
                run.Report(InstallStage.InstallingUpstate, detail: "Verifying and installing Upstate Liberty…");
                var mods = new CuratedMods(local, runner, log);
                var status = await PcvrMods.InstallOrRepair(new(app, data, user, Target), CuratedMods.Upstate,
                    () => mods.Prepare(CuratedMods.Upstate, selection.UpstateArchive ?? "", token),
                    selection.ForceReinstallAssets, log, token);
                if (!status.Enabled) throw new IOException("Could not enable Upstate Liberty.");
            }
            if (options.CacheBc7Textures)
            {
                foreach (var id in installed)
                {
                    var modAffectsVariant = selection.InstallUpstate || (selection.InstallTriPack && id == "pc");
                    if (preparedVariantIds.Contains(id) || modAffectsVariant)
                        await VariantInstaller.BuildBc7ForInstalledVariantAsync(data, id, log, token, throwIfEmpty: false);
                }
            }
            var modPath = Paths.Child(data, "mods/" + CuratedMods.Upstate.Id);
            if (Directory.Exists(modPath)) CuratedMods.ValidatePackage(modPath, CuratedMods.Upstate);
            token.ThrowIfCancellationRequested();
            PcvrMods.RequireStopped();

            run.Report(InstallStage.Finalizing, detail: "Installing portable Liberty City VR Launcher…");
            var stagedLauncher = Paths.Child(Scratch, "incoming/launcher");
            var launcherProfile = new LauncherProfile
            {
                Mode = nameof(LauncherMode.PcvrPortable),
                InstallRoot = "..",
                Target = Target.ToString(),
                InstalledTag = ReleaseInstallers.DefaultReleaseTag(settings.Repository),
                ToolsDirectory = "tools",
                PortFilesDirectory = "port-files"
            };
            LauncherProfiles.Deploy(settings.Repository, Target, stagedLauncher, launcherProfile, token, includePortFiles: true);

            run.Report(InstallStage.Finalizing, detail: "Publishing installation and cleaning up temporary files…");
            Publish(inPlaceUpdate ? ["app", "launcher"] : Folders);
            LauncherProfiles.WriteParentLauncherScript(Root, "launcher", Target, "LAUNCHER");
            PersistPortableLauncherSettings(Root, Target, selection);
        }
        catch
        {
            Recover();
            throw;
        }
        run.Installed = true;
        run.OutputPath = Root;
        try { Recover(); }
        catch (IOException error) { log.Write("Could not remove Setup tools. The next Setup run will retry. " + error.Message); }
        catch (UnauthorizedAccessException error) { log.Write("Could not remove Setup tools. The next Setup run will retry. " + error.Message); }
        log.Write("PCVR installed: " + Root);
    }

    private void Publish(string[] folders)
    {
        Directory.CreateDirectory(Paths.Child(Scratch, "previous"));
        File.WriteAllText(Paths.Child(Scratch, "publishing"), "");
        foreach (var folder in folders)
        {
            var live = Paths.Child(Root, folder);
            File.WriteAllText(Paths.Child(Scratch, "moving-" + folder), "");
            if (Directory.Exists(live)) Directory.Move(live, Paths.Child(Scratch, "previous/" + folder));
        }
        // Publish the executable only after its sibling data and user directories are ready.
        foreach (var folder in folders.Reverse())
            Directory.Move(Paths.Child(Scratch, "incoming/" + folder), Paths.Child(Root, folder));
        File.WriteAllText(Paths.Child(Scratch, "committed"), "");
    }

    internal static void PersistPortableLauncherSettings(string installRoot, GameTarget target, SetupSelection selection)
    {
        var settingsDir = Paths.Child(installRoot, "user/configs/launcher");
        var store = new SettingsStore(settingsDir);
        ManagerSettings isolated;
        try { isolated = store.Load(); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or System.Text.Json.JsonException)
        {
            isolated = new ManagerSettings();
        }

        if (!string.IsNullOrWhiteSpace(selection.PcFolder))
            isolated.GameDirectory = Path.GetFullPath(selection.PcFolder.Trim());
        if (!string.IsNullOrWhiteSpace(selection.XboxImage))
            isolated.XboxIsoPath = Path.GetFullPath(selection.XboxImage.Trim());

        isolated.Workplace = Paths.Child(installRoot, "tools");
        var portFiles = Paths.Child(installRoot, "launcher/port-files");
        isolated.Repository = Directory.Exists(portFiles) ? portFiles : "";
        isolated.LauncherTarget = target;
        if (target == GameTarget.LinuxPcvr)
        {
            isolated.LinuxPcvrInstallDirectory = Paths.Child(installRoot, "app");
            isolated.LinuxPcvrDataDirectory = Paths.Child(installRoot, "data");
            isolated.LinuxPcvrUserDirectory = Paths.Child(installRoot, "user");
        }
        else
        {
            isolated.PcvrInstallDirectory = Paths.Child(installRoot, "app");
            isolated.PcvrDataDirectory = Paths.Child(installRoot, "data");
            isolated.PcvrUserDirectory = Paths.Child(installRoot, "user");
        }

        store.Save(isolated, requireRepository: false);
    }

    /// <summary>
    /// Installs or repairs a missing PC Classic or Original Xbox variant directly into an existing
    /// portable PCVR installation using bundled helper tools (no compiler or full Setup kit required).
    /// </summary>
    public static async Task InstallVariantIntoPortableAsync(
        ResolvedLauncherProfile profile,
        ManagerSettings settings,
        string variantId,
        string sourcePath,
        bool allowUnverifiedXboxIso,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        if ((!profile.IsPcvrPortable && !profile.IsInstalled) ||
            string.IsNullOrWhiteSpace(profile.InstallRoot) ||
            profile.PortablePcvrPaths is not { } pcvrPaths)
            throw new InvalidOperationException("Portable variant installation requires an Installed or Portable PCVR layout.");
        var id = variantId.Trim().ToLowerInvariant();
        if (id is not ("pc" or "xbox"))
            throw new InvalidDataException("Unknown variant: " + variantId);
        if (string.IsNullOrWhiteSpace(sourcePath))
            throw new IOException(id == "pc" ? "Choose your GTA III PC folder first." : "Choose your Original Xbox GTA III US ISO first.");

        PcvrMods.RequireStopped();
        var root = profile.InstallRoot;
        var data = pcvrPaths.Data;
        var variants = Paths.Child(data, "variants");
        Directory.CreateDirectory(variants);

        var scratch = Paths.Child(root, "tools/.variant-install-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(scratch);
        try
        {
            var effectiveRepo = !string.IsNullOrWhiteSpace(profile.PortFilesDirectory) &&
                                Directory.Exists(Paths.Child(profile.PortFilesDirectory, "overlay/gamefiles"))
                ? profile.PortFilesDirectory
                : settings.Repository;

            var local = settings with
            {
                Repository = effectiveRepo,
                Workplace = profile.Workplace ?? Paths.Child(root, "tools"),
                GameDirectory = id == "pc" ? sourcePath : settings.GameDirectory,
                XboxIsoPath = id == "xbox" ? sourcePath : settings.XboxIsoPath
            };

            string? portFiles = null;
            if (!string.IsNullOrWhiteSpace(profile.PortFilesDirectory) &&
                File.Exists(Paths.Child(profile.PortFilesDirectory, PortablePortAssets.Manifest)))
            {
                portFiles = await PortablePortAssets.Prepare(profile.PortFilesDirectory, local, log, token);
            }

            string? converter = null;
            if (id == "xbox")
            {
                converter = profile.FindBundledXboxConverter() ?? SetupKitTools.XboxConverter(settings.Repository);
                local = await new FfmpegTools(local, runner, log).Resolve(token);
            }

            var options = new ActionOptions
            {
                Target = profile.DesktopTarget,
                InstallPcVariant = id == "pc",
                InstallXboxVariant = id == "xbox",
                XboxIsoPath = id == "xbox" ? sourcePath : "",
                AllowUnverifiedXboxIso = allowUnverifiedXboxIso,
                ConvertRadioStations = false
            };

            var prepared = await VariantInstaller.Prepare(
                local,
                options,
                portFiles ?? Paths.Child(effectiveRepo, "overlay/gamefiles"),
                runner,
                log,
                token,
                xboxConverter: converter,
                portable: true,
                customStagingParent: scratch);

            var preparedVariant = prepared[id];
            VariantInstaller.Validate(preparedVariant, id);

            var destination = Paths.Child(variants, id);
            var backup = Paths.Child(variants, ".backup-" + id + "-" + Guid.NewGuid().ToString("N"));
            var existed = Directory.Exists(destination);
            if (existed) Directory.Move(destination, backup);
            try
            {
                Directory.Move(preparedVariant, destination);
                if (existed) RemoveTree(backup);
            }
            catch
            {
                if (existed && !Directory.Exists(destination) && Directory.Exists(backup))
                    Directory.Move(backup, destination);
                throw;
            }

            File.WriteAllText(Paths.Child(variants, "MANAGED.txt"), "Liberty City VR complete variants v1\n");
            File.WriteAllText(Paths.Child(data, ".libertyvr-pcvr-data"), "Liberty City VR local Windows data v1\n");
            if (Directory.Exists(Paths.Child(effectiveRepo, "overlay/gamefiles")))
                Workflows.RefreshWindowsPortFiles(effectiveRepo, data, token);
            log.Write($"Installed complete {(id == "pc" ? "PC Classic" : "Original Xbox")} variant into portable PCVR installation.");
        }
        finally
        {
            if (Directory.Exists(scratch))
            {
                try { RemoveTree(scratch); } catch (IOException) { }
            }
        }
    }

    internal static void CopyLegacyData(string source, string data, CancellationToken token)
    {
        foreach (var id in new[] { "pc", "xbox" })
        {
            var variant = Paths.Child(source, "variants/" + id);
            if (!Directory.Exists(variant)) continue;
            VariantInstaller.Validate(variant, id);
            Paths.CopyTree(variant, Paths.Child(data, "variants/" + id), token);
        }
        foreach (var mapFile in new[] { "models/menu_map_pcvr.txd", "models/menu_map_upstate_pcvr.txd" })
        {
            var srcMap = Paths.Child(source, mapFile);
            if (!File.Exists(srcMap)) continue;
            var dstMap = Paths.Child(data, mapFile);
            Directory.CreateDirectory(Path.GetDirectoryName(dstMap)!);
            File.Copy(srcMap, dstMap, overwrite: true);
        }
        var triPack = "mods/" + PcvrTriPack.Id;
        if (PcvrTriPack.IsInstalled(source))
            Paths.CopyTree(Paths.Child(source, triPack), Paths.Child(data, triPack), token);

        var relative = "mods/" + CuratedMods.Upstate.Id;
        var mod = Paths.Child(source, relative);
        if (!Directory.Exists(mod)) return;
        CuratedMods.ValidatePackage(mod, CuratedMods.Upstate);
        Paths.CopyTree(mod, Paths.Child(data, relative), token);
        var marker = Paths.Child(source, relative + ".enabled");
        if (File.Exists(marker))
        {
            var expected = CuratedMods.Upstate;
            if (File.ReadAllText(marker).Trim() != $"{expected.Id}:{expected.Version}:{expected.Sha256}")
                throw new InvalidDataException("Invalid legacy Upstate activation marker.");
            File.Copy(marker, Paths.Child(data, relative + ".enabled"));
        }
    }
}

internal static class PortablePortAssets
{
    internal const string Manifest = "port-assets.json";
    private const string Upstream = "https://raw.githubusercontent.com/mrxenginner/re3/";

    internal static Dictionary<string, string> Read(string bundle, ManagerSettings settings)
    {
        var hashes = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(Paths.Child(bundle, Manifest)))
            ?? throw new InvalidDataException("Missing portable port asset manifest.");
        var required = Workflows.PortAssets(true).Where(p => !File.Exists(Paths.Child(settings.Repository, "overlay/gamefiles/" + p))).ToHashSet(StringComparer.Ordinal);
        if (!required.SetEquals(hashes.Keys) || hashes.Values.Any(value => value is null || value.Length != 64 || !value.All(char.IsAsciiHexDigit)))
            throw new InvalidDataException("Invalid portable port asset manifest.");
        return hashes;
    }

    internal static async Task<string> Prepare(string bundle, ManagerSettings settings, PrivateLog log, CancellationToken token)
    {
        var hashes = Read(bundle, settings);
        var output = Paths.Child(settings.Workplace, "port-assets");
        if (hashes.Count > 0 && !settings.AllowToolDownloads)
            throw new IOException("Allow verified downloads in Setup help to retrieve port assets.");
        foreach (var (file, hash) in hashes)
        {
            var path = Paths.Child(output, file);
            Directory.CreateDirectory(Path.GetDirectoryName(path)!);
            await Toolchain.DownloadFile(Upstream + Toolchain.Re3Commit + "/gamefiles/" + file, path, log, token);
            if (!Digests.Sha256(path).Equals(hash, StringComparison.OrdinalIgnoreCase))
                throw new InvalidDataException("Port asset failed verification: " + file);
        }
        return output;
    }

    internal static void Write(string repository, string portFiles, string output)
    {
        var hashes = Workflows.PortAssets(true).Where(p => !File.Exists(Paths.Child(repository, "overlay/gamefiles/" + p)))
            .ToDictionary(p => p, p => Digests.Sha256(Paths.Child(portFiles, p)), StringComparer.Ordinal);
        File.WriteAllText(output, JsonSerializer.Serialize(hashes));
    }
}
