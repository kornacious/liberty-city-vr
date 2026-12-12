using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed class Workflows(ManagerSettings settings, CommandRunner runner, PrivateLog log,
    Func<IReadOnlyList<string>, Task<int?>>? chooseDevice = null)
{
    private readonly Toolchain tools = new(settings, runner, log);
    public string? LastApk { get; private set; }
    private QuestDevice? connected;
    public async Task Perform(ManagerAction action, ActionOptions options, CancellationToken token)
    {
        settings.Validate();
        Paths.NoLinks(settings.Workplace);
        Directory.CreateDirectory(settings.Workplace);
        switch (action)
        {
            case ManagerAction.BuildAndInstall:
                if (!Enum.IsDefined(options.Target)) throw new InvalidDataException("Select a valid game target.");
                if (options.Target is GameTarget.WindowsPcvr or GameTarget.LinuxPcvr) await new PcvrWorkflow(settings, runner, log, options.Target).Build(options, token);
                else await Build(options, false, token);
                break;
            case ManagerAction.LaunchPcvr: await new PcvrWorkflow(settings, runner, log, options.Target==GameTarget.Quest?PcvrWorkflow.HostTarget:options.Target).Launch(options, token); break;
            case ManagerAction.DiagnosePcvr: await new PcvrWorkflow(settings, runner, log, options.Target==GameTarget.Quest?PcvrWorkflow.HostTarget:options.Target).Diagnose(token); break;
            case ManagerAction.LaunchRenderDebug: await new PcvrWorkflow(settings, runner, log, options.Target==GameTarget.Quest?PcvrWorkflow.HostTarget:options.Target).LaunchRenderDebug(options, token); break;
            case ManagerAction.CreateInstallers: await new ReleaseInstallers(settings, runner, log).Create(options, token); break;
            case ManagerAction.BuildVehicleEditor: await Editor(options, token); break;
            case ManagerAction.ManageMusic:
                if (!options.ValidateMusicOnly && options.MusicRevision.Length > 0)
                    await new MusicLibraryClient(await Connect(token) ?? throw new IOException("Connect an authorized standalone headset."), settings, log).Apply(options.MusicRevision, options.MusicOrder, options.MusicDeleted, token);
                if (options.MusicSources.Length > 0 || !string.IsNullOrWhiteSpace(options.MusicSource) || !string.IsNullOrWhiteSpace(options.BoardExport))
                    await new MusicImporter(settings, runner, log, Connect).Import(options, token);
                else if (options.MusicRevision.Length == 0) log.Write("No imports or playlist changes selected. Use Refresh to load the headset library.");
                break;
            case ManagerAction.InstallModernModels:
                throw new InvalidDataException("Original Xbox installation is now part of BuildAndInstall. Set InstallXboxVariant and XboxIsoPath in the request.");
            case ManagerAction.RepairGameFiles: await Repair(options, token); break;
            case ManagerAction.ManageMods:
                if (!Enum.IsDefined(options.Target)) throw new InvalidDataException("Select a valid game target.");
                if (!Enum.IsDefined(options.ModOperation)) throw new InvalidDataException("Select a valid mod operation.");
                if (options.ModId == PcvrTriPack.Id)
                {
                    PcvrTriPack.RequireTarget(options.Target);
                    var paths = PcvrMods.Layout(settings, options.Target);
                    if (options.ModOperation == ModOperation.Status)
                        log.Write(PcvrTriPack.IsInstalled(paths.Data) ? "Tri-Pack III is installed. Manage each setting in Assets → Tri-Pack III." :
                            "The current Tri-Pack III package is not installed.");
                    else if (options.ModOperation is ModOperation.Install or ModOperation.Validate)
                        await new PcvrTriPack(settings, runner, log).Install(paths, options.TriPackArchive ?? options.ModArchive,
                            options.ModOperation == ModOperation.Validate, token, options.ForceReinstallAssets);
                    else throw new InvalidDataException("Use Assets → Tri-Pack III in the game to switch individual Tri-Pack III settings.");
                    break;
                }
                var mods = new CuratedMods(settings, runner, log);
                var mod = CuratedMods.Find(options.ModId);
                if (options.ModOperation == ModOperation.Validate)
                {
                    var validated = await mods.Prepare(mod, options.ModArchive, token);
                    log.Write("Package verified and prepared locally. No device access. " + validated);
                    break;
                }
                if (options.Target is GameTarget.WindowsPcvr or GameTarget.LinuxPcvr)
                {
                    var modPaths = PcvrMods.Layout(settings, options.Target);
                    var status = options.ModOperation switch
                    {
                        ModOperation.Install => await PcvrMods.InstallOrRepair(modPaths, mod,
                            () => mods.Prepare(mod, options.ModArchive, token), options.ForceReinstallAssets, log, token),
                        ModOperation.Status => PcvrMods.Status(modPaths, mod),
                        _ => PcvrMods.Change(modPaths, mod, options.ModOperation, token)
                    };
                    log.Write(mod.Name + " v" + mod.Version + " (PCVR): " + status);
                    log.Write("Launch PCVR selects the enabled engine. Quit PCVR before changes. Base data and all saves are preserved.");
                    break;
                }
                var modDevice = await Connect(token) ?? throw new IOException("Connect an authorized standalone headset to manage installed mods.");
                var modStatus = options.ModOperation switch
                {
                    ModOperation.Install => await mods.InstallOrRepairQuest(modDevice, mod,
                        () => mods.Prepare(mod, options.ModArchive, token), options.ForceReinstallAssets,
                        verifiedApkSupport: false, token),
                    ModOperation.Status => await mods.Status(modDevice, mod, token),
                    _ => await mods.Change(modDevice, mod, options.ModOperation, token)
                };
                log.Write(mod.Name + " v" + mod.Version + ": " + modStatus);
                break;
            case ManagerAction.Update:
                if (options.Target != GameTarget.Quest) throw new InvalidDataException("The updater targets Quest. Rebuild Windows PCVR under Build and install; no repository changes were made.");
                await Update(options, token); break;
            case ManagerAction.TransferSave:
                await new SaveTransfer(settings, log, async (temporary, cancellation) =>
                {
                    var device = await Connect(cancellation) ?? throw new IOException("Save transfer requires an authorized, responsive standalone headset.");
                    return new QuestSaveSlots(device, temporary, log);
                }).Perform(options, token);
                break;
            default: throw new ArgumentOutOfRangeException(nameof(action));
        }
    }

    private async Task<QuestDevice?> Connect(CancellationToken token) =>
        connected ??= await DiscoverQuestDevice(token, allowQuest2: true, allowPico4: true);

    private async Task<QuestDevice?> DiscoverQuestDevice(CancellationToken token, bool allowQuest2 = false, bool allowPico4 = false)
    {
        var adb = tools.FindAdb();
        if (adb is null) { log.Write("ADB is unavailable. Device deployment skipped."); return null; }
        return await QuestDevice.Connect(runner, log, adb, chooseDevice, token, allowQuest2, allowPico4);
    }
    public async Task<MusicLibrarySnapshot> MusicLibrary(CancellationToken token) => await new MusicLibraryClient(await Connect(token) ?? throw new IOException("Connect an authorized standalone headset and press Refresh."), settings, log).Read(token);

    public Task Build(ActionOptions options, bool updateOnly, CancellationToken token) =>
        Build(options, updateOnly, token, null);

    internal async Task Build(ActionOptions options, bool updateOnly, CancellationToken token, InstallRun? install,
        string? xboxConverter = null, string? preparedUpstate = null, bool installUpstate = false, string? upstateArchive = null)
    {
        if (options.Target != GameTarget.Quest) throw new InvalidDataException("The updater builds Quest only. Select Windows PCVR under Build and install for desktop updates.");
        if (updateOnly && File.Exists(Path.Combine(settings.Repository, "tools/update-required-assets.txt")))
            throw new IOException("This version needs updated bundled assets. Use Build and install instead of Update.");
        // Validate requested retail inputs before changing anything on a device.
        if (!options.BuildOnly && !updateOnly) VariantInstaller.ValidateSource(settings, options);

        // Pre-flight APK downgrade check before spending time building if a headset is already connected.
        QuestDevice? earlyDevice = null;
        var (sourceVersionCode, sourceVersionName) = TryReadSourceKitVersion(settings.Repository);
        if (!options.BuildOnly)
        {
            earlyDevice = await DiscoverQuestDevice(token, allowQuest2: true, allowPico4: true);
            if (earlyDevice is not null)
            {
                connected = earlyDevice;
                var installedApk = await earlyDevice.GetInstalledApkVersionAsync(token);
                if (installedApk is not null && sourceVersionCode > 0)
                    EnsureNoDowngrade(sourceVersionCode, sourceVersionName, installedApk, earlyDevice.Model);
            }
        }

        await tools.EnsureJava(token);
        await tools.EnsureSdk(options.AcceptSdkLicenses, token);
        var git = await tools.Git(token);
        var source = await tools.Re3(token);
        var assembled = Path.Combine(settings.Workplace, "liberty-city-vr-build");
        if (Directory.Exists(assembled) || File.Exists(assembled)) assembled += "-" + DateTime.Now.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N")[..6];
        install?.Report(InstallStage.CheckingSetup, detail: "Assembling private Quest source…");
        log.Write("Assembling private Quest source. Previous build directories are preserved.");
        await Assemble(settings.Repository, source, assembled, git, runner, log, token);
        var portFiles = Path.Combine(assembled, "gamefiles");

        var remoteInspections = new Dictionary<string, VariantInspection>(StringComparer.Ordinal);
        var variants = new Dictionary<string, string>(StringComparer.Ordinal);
        if (!options.BuildOnly && !updateOnly && VariantInstaller.WantsAny(options))
        {
            if (earlyDevice is null && !options.ForceReinstallAssets)
            {
                earlyDevice = await DiscoverQuestDevice(token, allowQuest2: true, allowPico4: true);
                if (earlyDevice is not null) connected = earlyDevice;
            }
            string? astcEncoder = null;
            var resolvedAstc = false;
            foreach (var id in new[] { "pc", "xbox" }.Where(id => id == "pc" ? VariantInstaller.WantsPc(options) : options.InstallXboxVariant))
            {
                var stage = id == "pc" ? InstallStage.PreparingPcFiles : InstallStage.PreparingXboxFiles;
                var name = id == "pc" ? "PC" : "Original Xbox";
                if (earlyDevice is not null)
                {
                    install?.Report(stage, detail: $"Verifying {name} files on headset…");
                    var inspection = await AssetVerification.InspectQuestVariant(earlyDevice, id, settings.Repository,
                        portFiles, options.ConvertRadioStations, options.CacheAstcTextures, options.ForceReinstallAssets, token);
                    remoteInspections[id] = inspection;
                    log.Write($"Headset variant {id}: {inspection.Reason}");
                    if (inspection.State is VariantInstallState.UpToDate or VariantInstallState.PortRefreshOnly)
                    {
                        install?.Report(stage, detail: $"{name} files verified on headset (skipping local rebuild).");
                        continue;
                    }
                }
                if (options.CacheAstcTextures && !resolvedAstc)
                {
                    astcEncoder = await tools.AstcEncoder(token);
                    resolvedAstc = true;
                }
                install?.Report(stage, detail: id == "xbox"
                    ? "Converting Original Xbox models and audio…"
                    : options.ConvertRadioStations
                        ? "Preparing PC game files and radio stations…"
                        : "Preparing PC game files…");
                var singleOptions = options with
                {
                    InstallPcVariant = id == "pc",
                    CopyGameData = false,
                    PcvrPrepareData = false,
                    InstallXboxVariant = id == "xbox"
                };
                var prepared = await VariantInstaller.Prepare(settings, singleOptions, portFiles, runner, log, token, astcEncoder, xboxConverter);
                variants[id] = prepared[id];
            }
        }

        var gradle = await tools.Gradle(token);
        var variant = options.Release ? "release" : "debug";
        install?.Report(InstallStage.BuildingGame, detail: options.EnableStandaloneUpdateCheck
            ? "Compiling and packaging standalone APK (with update check)…"
            : "Compiling and packaging standalone APK…");
        await runner.Run(tools.Java, ["-Xmx64m", "-Xms64m", "-Dorg.gradle.appname=gradle", "-classpath",
            Path.Combine(gradle, "lib/gradle-gradle-cli-main-8.13.jar"), "org.gradle.launcher.GradleMain",
            ":app:assemble" + (options.Release ? "Release" : "Debug"),
            "-PlibertyvrUpdateCheck=" + (options.EnableStandaloneUpdateCheck ? "true" : "false"),
            "--no-daemon"], Path.Combine(assembled, "android"), token: token);
        var apk = Path.Combine(assembled, $"android/app/build/outputs/apk/{variant}/app-{variant}.apk");
        if (!File.Exists(apk)) throw new IOException("Build did not produce the expected signed APK. Configure release signing for release builds.");
        if (preparedUpstate is not null || installUpstate) RequireUpstateApk(apk);
        LastApk = apk;
        if (install is not null) install.Built = true;
        log.Write("APK: " + apk);
        log.Write("APK SHA256: " + Digests.Sha256(apk));
        if (options.BuildOnly) { log.Write("Build complete. Installation disabled by Build only."); return; }
        install?.Report(InstallStage.ConnectingHeadset, detail: "Waiting for an authorized Quest or Pico headset…");
        var device = earlyDevice ?? await DiscoverQuestDevice(token, allowQuest2: true, allowPico4: true);
        if (device is null) return;
        if (sourceVersionCode > 0)
        {
            var installedOnDevice = await device.GetInstalledApkVersionAsync(token);
            if (installedOnDevice is not null)
                EnsureNoDowngrade(sourceVersionCode, sourceVersionName, installedOnDevice, device.Model);
        }
        install?.Report(InstallStage.InstallingApplication, detail: "Installing standalone APK and bootstrapping app storage…");
        var installResult = await device.Run(["install", "-r", apk], token, check: false);
        if (installResult.ExitCode != 0)
            throw new IOException(FormatAdbInstallError(installResult.Output));
        log.Write($"APK updated on personal {device.Model} device.");
        if (updateOnly) { log.Write("Update complete. Launch the game from the headset when ready."); return; }
        await device.Bootstrap(token);
        await device.Run(["shell", "am", "force-stop", QuestDevice.Package], token);

        if (!VariantInstaller.WantsAny(options))
        {
            install?.Report(InstallStage.InstallingGameFiles, detail: "Verifying installed headset game files…");
            var managedCheck = await device.Shell("test -f " + QuestDevice.Quote(QuestDevice.GameData + "/variants/MANAGED.txt") + " && echo MANAGED", token, check: false);
            if (!managedCheck.Output.Contains("MANAGED", StringComparison.Ordinal))
            {
                var legacyCheck = await device.Shell("test -f " + QuestDevice.Quote(QuestDevice.GameData + "/models/gta3.img") + " && echo LEGACY", token, check: false);
                if (!legacyCheck.Output.Contains("LEGACY", StringComparison.Ordinal))
                    throw new IOException("No game files are installed on the headset. Choose your PC or Original Xbox copy on Your game files.");
                if (options.ConvertRadioStations)
                    await new RadioStations(settings, runner, log).ConvertAndInstall(device, null, token);
                await CopyPortAssets(device, portFiles, includeHands: true, token);
            }
            else
            {
                foreach (var id in new[] { "pc", "xbox" })
                {
                    var label = id == "pc" ? "PC" : "Original Xbox";
                    var inspection = await AssetVerification.InspectQuestVariant(device, id, settings.Repository,
                        portFiles, options.ConvertRadioStations, options.CacheAstcTextures, forceReinstall: false, token);
                    if (inspection.State == VariantInstallState.PortRefreshOnly)
                    {
                        install?.Report(InstallStage.InstallingGameFiles, detail: $"Refreshing {label} port assets on headset…");
                        await AssetVerification.ApplyQuestPortRefresh(device, inspection, settings.Repository, portFiles, log, token);
                    }
                    else if (inspection.State == VariantInstallState.UpToDate)
                        log.Write($"Headset variant {id} is verified and up to date.");
                    else if (inspection.State != VariantInstallState.Missing)
                        throw new IOException($"Headset variant {id} needs repair ({inspection.Reason}). Select your {(id == "pc" ? "PC" : "Original Xbox")} game files and try again.");
                }
            }
        }
        else
        {
            foreach (var id in new[] { "pc", "xbox" }.Where(id => id == "pc" ? VariantInstaller.WantsPc(options) : options.InstallXboxVariant))
            {
                var label = id == "pc" ? "PC" : "Original Xbox";
                var hasInspection = remoteInspections.TryGetValue(id, out var inspection);
                if (hasInspection && inspection!.State == VariantInstallState.UpToDate)
                {
                    install?.Report(InstallStage.InstallingGameFiles, detail: $"{label} files verified on headset (skipping upload).");
                    log.Write($"Headset variant {id} is verified and up to date; skipping upload.");
                    continue;
                }
                if (hasInspection && inspection!.State == VariantInstallState.PortRefreshOnly)
                {
                    install?.Report(InstallStage.InstallingGameFiles, detail: $"Refreshing {label} port assets on headset…");
                    await AssetVerification.ApplyQuestPortRefresh(device, inspection, settings.Repository, portFiles, log, token);
                    continue;
                }
                if (!variants.TryGetValue(id, out var prepared)) continue;
                if (hasInspection && inspection!.State == VariantInstallState.Repairable)
                {
                    install?.Report(InstallStage.InstallingGameFiles, detail: $"Repairing {label} game files on headset…");
                    await AssetVerification.ApplyQuestTargetedRepair(device, inspection, prepared, log, token,
                        install is null ? null : (completed, total) => install.Report(InstallStage.InstallingGameFiles, completed, total, countingFiles: true, detail: $"Repairing {label} game files on headset…"));
                }
                else
                {
                    install?.Report(InstallStage.InstallingGameFiles, detail: $"Transferring {label} game files to headset…");
                    await VariantInstaller.InstallQuest(device, id, prepared, token, install is null ? null :
                        (completed, total) => install.Report(InstallStage.InstallingGameFiles, completed, total, countingFiles: true, detail: $"Transferring {label} game files to headset…"));
                }
            }
        }

        if (preparedUpstate is not null || installUpstate)
        {
            install?.Report(InstallStage.InstallingUpstate, detail: "Verifying and installing Upstate Liberty on headset…");
            var mods = new CuratedMods(settings, runner, log);
            var status = await mods.InstallOrRepairQuest(device, CuratedMods.Upstate,
                async () => preparedUpstate ?? await mods.Prepare(CuratedMods.Upstate, upstateArchive ?? "", token),
                options.ForceReinstallAssets, verifiedApkSupport: true, token);
            if (!status.Installed) throw new IOException("Setup could not verify Upstate Liberty installation on Quest.");
        }
        install?.Report(InstallStage.Finalizing, detail: "Finalizing headset installation…");
        await device.Run(["shell", "am", "force-stop", QuestDevice.Package], token);
        if (install is not null) install.Installed = true;
        log.Write("Installation complete. Launch Liberty City VR from the headset.");
    }

    internal static void RequireUpstateApk(string path)
    {
        using var apk = System.IO.Compression.ZipFile.OpenRead(path);
        // The full Quest CMake build links the selector with Upstate support
        // and packages both engines. A bring-up APK only contains libertyvr.
        foreach (var name in new[] { "libertyvr", "libertyvr_classic", "libertyvr_upstate" })
            if (apk.GetEntry($"lib/arm64-v8a/lib{name}.so") is not { Length: > 0 })
                throw new InvalidDataException("The built Quest APK does not include Upstate Liberty runtime support.");
    }

    public static async Task Assemble(string repository, string re3, string destination, string git,
        ICommandRunner runner, PrivateLog log, CancellationToken token)
    {
        if (Directory.Exists(destination) || File.Exists(destination)) throw new IOException("Assembly destination already exists.");
        if (Paths.Within(re3, destination) || Paths.Within(destination, re3) || Paths.Within(repository, destination) || Paths.Within(destination, repository))
            throw new IOException("Assembly destination must be separate from source trees.");
        if (!File.Exists(Path.Combine(re3, "src/core/main.cpp"))) throw new IOException("The selected source is not a re3 tree.");
        Paths.CopyTree(re3, destination, token);
        // git apply --no-index applies directly to the private copy; no temporary Git metadata is needed.
        foreach (var patch in Directory.GetFiles(Path.Combine(repository, "patches"), "*.patch").Order(StringComparer.Ordinal))
        {
            log.Write("Applying " + Path.GetFileName(patch));
            await runner.Run(git, ["apply", "--no-index", "--whitespace=nowarn", Path.GetFullPath(patch)], destination, token: token);
        }
        Paths.CopyTree(Path.Combine(repository, "overlay"), destination, token);
        Paths.CopyTree(Path.Combine(repository, "librw"), Path.Combine(destination, "vendor/librw"), token);
        Directory.CreateDirectory(Path.Combine(destination,"src/xr"));
        File.WriteAllText(Path.Combine(destination,"src/xr/SourceIdentity.h"),
            "#pragma once\n#define LCVR_SOURCE_IDENTITY \""+BenchmarkReports.SourceIdentity(repository)+"\"\n");
        // Android requires a shell wrapper inside diagnostic APKs. Keep its source in the manager,
        // and generate it only in the private build product.
        var wrapper = Path.Combine(destination, "android/diagnostics/asan-wrap.sh");
        Directory.CreateDirectory(Path.GetDirectoryName(wrapper)!);
        File.WriteAllText(wrapper, AuxiliaryTools.Sources["overlay/android/diagnostics/asan-wrap.sh"]);
    }

    public static List<string> ValidateGameDirectory(string root)
    {
        if (!Directory.Exists(root)) throw new IOException("Choose your legally owned GTA III PC installation in Settings before copying game data.");
        Paths.NoLinks(root);
        string[] required = ["data", "TEXT", "anim", "models", "movies", "Audio"];
        string[] optional = ["mp3", "skins", "txd"];
        var known = required.Concat(optional).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var directories = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var dir in Directory.GetDirectories(root))
        {
            var name = Path.GetFileName(dir);
            if (!known.Contains(name)) continue;
            if (!directories.TryAdd(name, dir))
                throw new IOException($"The game folder contains duplicate '{name}' directories with different casing. Merge or remove the duplicate folder and try again.");
        }
        if (required.Any(name => !directories.ContainsKey(name))) throw new IOException("The game folder must contain data, TEXT, anim, models, movies and Audio.");
        var audio = Directory.GetFiles(directories["Audio"]).Select(Path.GetFileName).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (!audio.Contains("sfx.raw") || !audio.Contains("sfx.sdt")) throw new IOException("Audio/sfx.RAW and sfx.SDT are required. Use a complete PC installation.");
        return required.Concat(optional.Where(directories.ContainsKey)).Select(n => directories[n]).ToList();
    }

    public static void PrepareWindowsData(string repository, string source, string destination, CancellationToken token)
    {
        Paths.RequireRepository(repository);
        var directories = ValidateGameDirectory(source);
        Paths.NoLinks(source); Paths.NoLinks(destination);
        if (Directory.Exists(destination) || File.Exists(destination)) throw new IOException("Windows data preparation requires a new destination.");
        if (Paths.Within(source, destination) || Paths.Within(destination, source) ||
            Paths.Within(repository, destination) || Paths.Within(destination, repository))
            throw new IOException("Windows game data must remain separate from source and repository directories.");
        Directory.CreateDirectory(destination);
        foreach (var directory in directories) Paths.CopyTree(directory, Path.Combine(destination, Path.GetFileName(directory)), token);
        RefreshWindowsPortFiles(repository,destination,token);
        // Marker is written last so an interrupted preparation cannot be launched as complete.
        File.WriteAllText(Path.Combine(destination, ".libertyvr-pcvr-data"), "Liberty City VR local Windows data v1\n");
    }

    internal static void RefreshVariantPortFiles(string repository, string variantDir, CancellationToken token)
    {
        var gamefiles = Path.Combine(repository, "overlay/gamefiles");
        CopyPortFilesIntoVariant(gamefiles, variantDir, token);
        token.ThrowIfCancellationRequested();
        var baseline = Paths.Child(repository, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
        CopyFileIfChanged(baseline, Paths.Child(variantDir, "vehicle_placements.bundled.ini"));
    }

    public static void RefreshWindowsPortFiles(string repository,string destination,CancellationToken token)
    {
        var gamefiles=Path.Combine(repository,"overlay/gamefiles");
        CopyTreeIfChanged(gamefiles,destination,token);
        var baseline=Paths.Child(repository,"overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
        var target=Paths.Child(destination,"vehicle_placements.bundled.ini");
        token.ThrowIfCancellationRequested();
        CopyFileIfChanged(baseline,target);

        // Also refresh and re-seal any already-installed managed variants only when
        // bundled port assets (such as models/vrhands) actually changed.
        var variantsRoot=Path.Combine(destination,"variants");
        if (!Directory.Exists(variantsRoot)) return;
        Paths.NoLinks(variantsRoot);
        foreach (var id in new[]{"pc","xbox"})
        {
            var variantDir=Path.Combine(variantsRoot,id);
            if (!Directory.Exists(variantDir)) continue;
            Paths.NoLinks(variantDir);
            if (!File.Exists(Path.Combine(variantDir,VariantInstaller.Marker)) ||
                !File.Exists(Path.Combine(variantDir,VariantInstaller.HashesFile)))
                continue;
            var changed = CopyPortFilesIntoVariant(gamefiles,variantDir,token);
            token.ThrowIfCancellationRequested();
            changed |= CopyFileIfChanged(baseline,Paths.Child(variantDir,"vehicle_placements.bundled.ini"));
            if (changed) VariantInstaller.Seal(variantDir,id);
        }
    }

    private static bool CopyFileIfChanged(string source, string target)
    {
        if (File.Exists(target) && new FileInfo(source).Length == new FileInfo(target).Length &&
            Digests.Sha256(source).Equals(Digests.Sha256(target), StringComparison.OrdinalIgnoreCase))
            return false;
        Directory.CreateDirectory(Path.GetDirectoryName(target)!);
        File.Copy(source, target, true);
        return true;
    }

    private static void CopyTreeIfChanged(string source, string destination, CancellationToken token)
    {
        Paths.NoLinks(source);
        Paths.NoLinks(destination);
        Directory.CreateDirectory(destination);
        foreach (var entry in Directory.EnumerateFileSystemEntries(source))
        {
            token.ThrowIfCancellationRequested();
            if (Path.GetFileName(entry) == ".git") continue;
            NoLinksEntry(entry);
            var target = Path.Combine(destination, Path.GetFileName(entry));
            NoLinksEntry(target);
            if (Directory.Exists(entry)) CopyTreeIfChanged(entry, target, token);
            else CopyFileIfChanged(entry, target);
        }
        static void NoLinksEntry(string path) => Paths.NoLinks(path);
    }

    private static bool CopyPortFilesIntoVariant(string sourceRoot,string variantRoot,CancellationToken token)
    {
        var changed = false;
        foreach (var source in OriginalXboxModels.SafeFiles(sourceRoot))
        {
            token.ThrowIfCancellationRequested();
            var relative=Path.GetRelativePath(sourceRoot,source).Replace('\\','/');
            var lower=relative.ToLowerInvariant();
            var lowerTarget=Paths.Child(variantRoot,lower);
            var target=File.Exists(lowerTarget)?lowerTarget:Paths.Child(variantRoot,relative);
            changed |= CopyFileIfChanged(source,target);
        }
        return changed;
    }

    public static async Task PushGameTree(QuestDevice device, string source, string relative, CancellationToken token, bool convertedRadio = false)
    {
        Paths.NoLinks(source);
        await device.Run(["shell", "content", "call", "--uri", QuestDevice.SaveUri, "--method", "mkdir", "--arg", QuestDevice.Quote(relative)], token);
        foreach (var directory in Directory.GetDirectories(source))
            await PushGameTree(device, directory, relative + "/" + Path.GetFileName(directory), token, convertedRadio);
        foreach (var file in Directory.GetFiles(source))
        {
            Paths.NoLinks(file);
            var radio = relative.Equals("Audio", StringComparison.OrdinalIgnoreCase);
            if (radio && (RadioStations.IsStation(file, ".m4a") || (convertedRadio && RadioStations.IsStation(file, ".wav")))) continue;
            var remote = QuestDevice.GameData + "/" + relative + "/" + Path.GetFileName(file);
            await device.Push(file, remote, token);
            if (radio && !convertedRadio && RadioStations.IsStation(file, ".wav"))
                await device.Shell("rm -f " + QuestDevice.Quote(RadioStations.CompressedPath(remote)), token);
        }
    }

    public static readonly string[] PortText = ["american.gxt", "english.gxt", "french.gxt", "german.gxt", "italian.gxt", "JAPANESE.gxt", "polish.gxt", "russian.gxt", "spanish.gxt"];
    public static readonly string[] PortModels = ["fonts_j.txd", "fonts_p.txd", "fonts_r.txd", "frontend_ds3.txd", "frontend_ds4.txd", "frontend_nsw.txd", "frontend_x360.txd", "frontend_xone.txd", "generic.txd", "menu.txd", "nswbtns.txd", "particle.txd", "ps3btns.txd", "x360btns.txd"];
    public static IEnumerable<string> PortAssets(bool includeHands) => PortText.Select(n => "TEXT/" + n).Concat(PortModels.Select(n => "models/" + n))
        .Concat(includeHands ? new[] { "BigHandLeft.uxrh", "BigHandRight.uxrh", "BigHandsAlbedo.png" }.Select(n => "models/vrhands/" + n) : []);

    private static async Task CopyPortAssets(QuestDevice device, string source, bool includeHands, CancellationToken token)
    {
        var assets = PortAssets(includeHands).ToArray();
        foreach (var relative in assets)
            if (!File.Exists(Paths.Child(source, relative))) throw new IOException("Required bundled asset is missing: " + relative);
        foreach (var relative in assets)
        {
            var remote = QuestDevice.GameData + "/" + relative;
            await device.Shell("mkdir -p " + QuestDevice.Quote(remote[..remote.LastIndexOf('/')]), token);
            await device.Push(Path.Combine(source, relative), remote, token);
        }
    }

    private async Task Repair(ActionOptions options, CancellationToken token)
    {
        string source;
        if (!string.IsNullOrWhiteSpace(options.GameFiles))
            source = Directory.Exists(Path.Combine(options.GameFiles, "gamefiles")) ? Path.Combine(options.GameFiles, "gamefiles") : options.GameFiles;
        else source = Path.Combine(await tools.Re3(token), "gamefiles");
        foreach (var relative in PortAssets(false))
            if (!File.Exists(Paths.Child(source, relative))) throw new IOException("Selected gamefiles directory lacks " + relative);
        var device = await Connect(token) ?? throw new IOException("Repair needs an authorized standalone headset.");
        var variants=await device.Shell("test -f "+QuestDevice.Quote(QuestDevice.GameData+"/variants/MANAGED.txt")+" && echo COMPLETE_VARIANTS",token,check:false);
        if(variants.Output.Contains("COMPLETE_VARIANTS",StringComparison.Ordinal)) {
            log.Write("Repair complete variants through Build and install: select the PC/Xbox variant to reinstall. The other variant and saves are preserved.");return;
        }
        await device.Shell("test -f " + QuestDevice.Quote(QuestDevice.GameData + "/models/gta3.img"), token);
        await device.Bootstrap(token);
        await device.Run(["shell", "am", "force-stop", QuestDevice.Package], token);
        await CopyPortAssets(device, source, false, token);
        log.Write("Port text and frontend files repaired. Launch Liberty City VR again.");
    }

    private async Task Editor(ActionOptions options, CancellationToken token)
    {
        LlvmMingwLayout? mingw = OperatingSystem.IsWindows()
            ? await new LlvmMingwTools(settings, runner, log).Resolve(token)
            : null;
        var cmake = await tools.EnsureCMake(token);
        var bin = Path.GetDirectoryName(cmake)!;
        var ctest = Path.Combine(bin, "ctest" + (OperatingSystem.IsWindows() ? ".exe" : ""));
        var cpack = Path.Combine(bin, "cpack" + (OperatingSystem.IsWindows() ? ".exe" : ""));
        var build = Path.Combine(settings.Workplace, OperatingSystem.IsWindows() ? "vehicle-editor-mingw-build" : "vehicle-editor-linux-build");
        var cache = Path.Combine(build, "CMakeCache.txt");
        if (File.Exists(cache) && !File.ReadAllText(cache).Contains("CMAKE_GENERATOR:INTERNAL=Ninja", StringComparison.Ordinal))
        {
            build = Path.Combine(settings.Workplace, "vehicle-editor-ninja-build");
            if (File.Exists(Path.Combine(build, "CMakeCache.txt")) && !File.ReadAllText(Path.Combine(build, "CMakeCache.txt")).Contains("CMAKE_GENERATOR:INTERNAL=Ninja", StringComparison.Ordinal))
                throw new IOException("The alternate editor build uses another generator. Preserve it and select a different workplace.");
            log.Write("Preserving the existing editor generator configuration; using " + build);
        }
        var output = string.IsNullOrWhiteSpace(options.EditorOutput) ? Path.Combine(settings.Workplace, "vehicle-editor") : Path.GetFullPath(options.EditorOutput);
        if (Paths.Within(settings.Repository, output) || Paths.Within(output, settings.Repository) || Paths.Within(build, output) || Paths.Within(output, build))
            throw new IOException("Editor output must be separate from the repository and its build directory.");
        Paths.NoLinks(build); Paths.NoLinks(output);
        List<string> arguments = ["-S", Path.Combine(settings.Repository, "tools/vehicle-editor"), "-B", build, "-DCMAKE_BUILD_TYPE=Release"];
        if (mingw is not null) arguments.AddRange(LlvmMingwTools.CMakeArguments(settings.Repository, mingw));
        if(!string.IsNullOrWhiteSpace(settings.Python))arguments.Add("-DPython3_EXECUTABLE="+settings.Python);
        var managerRuntime = Path.Combine(settings.Workplace, "editor-manager-runtime-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(managerRuntime);
        try
        {
            var cliProject = Path.Combine(settings.Repository, "tools", "cli", "LibertyCli.csproj");
            var dotnetExe = Paths.FindExecutable("dotnet");
            if (File.Exists(cliProject) && dotnetExe is not null)
            {
                await runner.Run(dotnetExe, ["build", cliProject, "-c", "Release", "-o", managerRuntime], settings.Repository, token: token);
            }
            else
            {
                foreach (var file in Directory.GetFiles(AppContext.BaseDirectory).Where(p => !p.EndsWith(".pdb", StringComparison.OrdinalIgnoreCase) &&
                             !Path.GetFileName(p).StartsWith("LibertyManager.previous", StringComparison.OrdinalIgnoreCase)))
                    File.Copy(file, Path.Combine(managerRuntime, Path.GetFileName(file)));
                foreach (var directory in Directory.GetDirectories(AppContext.BaseDirectory).Where(d => Directory.GetFiles(d, "*.resources.dll").Length > 0))
                    Paths.CopyTree(directory, Path.Combine(managerRuntime, Path.GetFileName(directory)), token);
            }
            arguments.Add("-DVEHICLE_EDITOR_MANAGER_RUNTIME=" + managerRuntime);
            if (!File.Exists(Path.Combine(build, "CMakeCache.txt")))
                arguments.AddRange(["-G", "Ninja"]);
            var ninja = await tools.EnsureNinja(cmake, token);
            arguments.Add("-DCMAKE_MAKE_PROGRAM=" + ninja);
            await runner.Run(cmake, arguments, token: token);
            await runner.Run(cmake, ["--build", build, "--config", "Release", "--target", "liberty-vehicle-editor", "placement-tests", "placement-runtime-tests", "placement-process-tests", "speedometer-tests", "--parallel"], token: token);
            await runner.Run(ctest, ["--test-dir", build, "-C", "Release", "--output-on-failure"], token: token);
            await runner.Run(cmake, ["--install", build, "--config", "Release", "--prefix", output], token: token);
            if (options.PackageEditor) await runner.Run(cpack, ["-G", "ZIP", "-C", "Release"], build, token: token);
            log.Write("Vehicle editor installed: " + output);
        }
        finally
        {
            if (Directory.Exists(managerRuntime))
            {
                try { Directory.Delete(managerRuntime, recursive: true); }
                catch (IOException) { }
                catch (UnauthorizedAccessException) { }
            }
        }
    }

    private async Task Update(ActionOptions options, CancellationToken token)
    {
        const string official = "https://github.com/kornacious/liberty-city-vr.git";
        var git = await tools.Git(token);
        var source = File.Exists(Path.Combine(settings.Repository, ".git")) || Directory.Exists(Path.Combine(settings.Repository, ".git"))
            ? settings.Repository : Path.Combine(settings.Workplace, "source-kit");
        async Task<string> Git(params string[] args) => (await runner.Run(git, new[] { "-C", source }.Concat(args), showOutput: false, token: token)).Output.Trim();
        async Task RequireClean()
        {
            if (await Git("status", "--porcelain", "--untracked-files=no") != "") throw new IOException("Tracked local changes prevent updating. Commit or preserve your work; nothing was reset or stashed.");
        }
        int ReadRepoVersion(string repoPath)
        {
            var versionFile = Path.Combine(repoPath, "overlay/VERSION");
            return ReadVersion(File.Exists(versionFile)
                ? File.ReadAllText(versionFile)
                : File.ReadAllText(Path.Combine(repoPath, "overlay/android/app/build.gradle.kts")));
        }
        async Task<int> ReadCommitVersion(string commit)
        {
            var verRes = await runner.Run(git, ["-C", source, "show", commit + ":overlay/VERSION"], showOutput: false, check: false, token: token);
            if (verRes.ExitCode == 0) return ReadVersion(verRes.Output);
            return ReadVersion(await Git("show", commit + ":overlay/android/app/build.gradle.kts"));
        }
        var floor = Math.Max(520, ReadRepoVersion(settings.Repository));
        if (!Directory.Exists(source))
        {
            if (options.UpdateDryRun) { log.Write("Dry run: would clone official main into the workplace. No network, build or installation."); return; }
            await runner.Run(git, ["clone", "--single-branch", "--branch", "main", official, source], token: token);
        }
        if (!Path.GetFullPath(await Git("rev-parse", "--show-toplevel")).Equals(Path.GetFullPath(source), Paths.Comparison)) throw new IOException("Update source must be the root of its own Git checkout.");
        if (await Git("symbolic-ref", "--short", "HEAD") != "main") throw new IOException("Update requires the main branch. Your branch was left untouched.");
        await RequireClean();
        var before = await Git("rev-parse", "HEAD");
        floor = Math.Max(floor, await ReadCommitVersion(before));
        if (options.UpdateDryRun) { log.Write($"Dry run: clean main; version floor {floor}. No network, build or installation."); return; }
        await Git("fetch", "--no-tags", official, "refs/heads/main");
        var fetched = await Git("rev-parse", "FETCH_HEAD");
        var version = await ReadCommitVersion(fetched);
        if (version < floor) throw new IOException("Official main is older than your source kit. Update stopped.");
        var assetMarker = await runner.Run(git, ["-C", source, "cat-file", "-e", fetched + ":tools/update-required-assets.txt"], showOutput: false, check: false, token: token);
        if (assetMarker.ExitCode == 0) throw new IOException("This update requires bundled assets. Use Build and install for that version.");
        await Git("merge-base", "--is-ancestor", before, fetched);
        await RequireClean();
        if (await Git("rev-parse", "HEAD") != before) throw new IOException("HEAD changed during update. Retry.");
        await Git("merge", "--ff-only", "--no-autostash", "--no-overwrite-ignore", fetched);
        await RequireClean();
        if (await Git("rev-parse", "HEAD") != fetched) throw new IOException("Updated checkout differs from verified commit.");
        var project = Path.Combine(source, "tools/cli/LibertyCli.csproj");
        var entryDll = "LibertyCli.dll";
        if (!File.Exists(project))
        {
            project = Path.Combine(source, "tools/manager/LibertyManager.csproj");
            entryDll = "LibertyManager.dll";
        }
        if (!File.Exists(project)) throw new IOException("Updated kit does not contain the integrated manager. Source updated; no APK was built or installed.");
        var dotnet = Paths.FindExecutable("dotnet") ?? throw new IOException("Install the .NET 10 SDK to rebuild the updated manager.");
        var updated = Path.Combine(settings.Workplace, "manager-updates", fetched);
        await runner.Run(dotnet, ["build", project, "-c", "Release", "-o", updated], token: token);
        var request = Path.Combine(settings.Workplace, ".update-request-" + Guid.NewGuid().ToString("N") + ".json");
        try
        {
            File.WriteAllText(request, System.Text.Json.JsonSerializer.Serialize(new RunRequest(settings with { Repository = source }, options with { CopyGameData = false })));
            await runner.Run(dotnet, [Path.Combine(updated, entryDll), "--update-build", request], token: token);
        }
        finally { if (File.Exists(request)) File.Delete(request); }
        log.Write("Update complete. Restart the manager to load the updated application.");
    }

    public static string FormatAdbInstallError(string output)
    {
        if (output.Contains("INSTALL_FAILED_UPDATE_INCOMPATIBLE", StringComparison.Ordinal))
            return "This build uses a different signing key from the installed game. Use the original key to keep your game data and saves.";
        if (output.Contains("INSTALL_FAILED_VERSION_DOWNGRADE", StringComparison.Ordinal))
            return "A newer game version is installed. Open Setup from a source kit at least as recent as that version.";
        if (output.Contains("INSTALL_FAILED_INSUFFICIENT_STORAGE", StringComparison.Ordinal))
            return "Free some storage on your headset and try again.";
        var match = Regex.Match(output, @"\b(INSTALL_(?:FAILED|PARSE_FAILED)_[A-Z0-9_]+)\b");
        return match.Success
            ? $"The headset did not accept the application ({match.Groups[1].Value})."
            : "The headset did not accept the application.";
    }

    public static int ReadVersion(string source)
    {
        var matches = Regex.Matches(source, @"(?m)^\s*(?:VERSION_CODE|versionCode)\s*=\s*(\d+)\s*$");
        if (matches.Count != 1 || !int.TryParse(matches[0].Groups[1].Value, out var version)) throw new InvalidDataException("Cannot read a unique numeric versionCode.");
        return version;
    }

    public static (int VersionCode, string VersionName) TryReadSourceKitVersion(string repository)
    {
        try
        {
            var versionFile = Path.Combine(repository, "overlay", "VERSION");
            var gradleFile = Path.Combine(repository, "overlay", "android", "app", "build.gradle.kts");
            var text = File.Exists(versionFile) ? File.ReadAllText(versionFile)
                : File.Exists(gradleFile) ? File.ReadAllText(gradleFile) : "";
            if (string.IsNullOrWhiteSpace(text)) return (0, "");
            var code = ReadVersion(text);
            var nameMatch = Regex.Match(text, @"(?m)^\s*(?:VERSION_NAME|versionName)\s*=\s*""?([^""\r\n]+)""?\s*$");
            var name = nameMatch.Success ? nameMatch.Groups[1].Value.Trim() : ReleaseInstallers.DefaultReleaseTag(repository).TrimStart('v', 'V');
            return (code, name);
        }
        catch (Exception)
        {
            return (0, "");
        }
    }

    public static void EnsureNoDowngrade(int sourceVersionCode, string sourceVersionName, InstalledApkVersion? installed, string headsetModel)
    {
        if (installed is null || sourceVersionCode <= 0 || sourceVersionCode >= installed.VersionCode)
            return;
        var srcDisplay = string.IsNullOrWhiteSpace(sourceVersionName) ? sourceVersionCode.ToString() : sourceVersionName.TrimStart('v', 'V');
        var instDisplay = installed.VersionName.TrimStart('v', 'V');
        throw new IOException(
            $"Cannot install Liberty City VR {srcDisplay} (code {sourceVersionCode}) over newer installed version {instDisplay} (code {installed.VersionCode}) on personal {headsetModel} device. " +
            $"Android blocks APK downgrades without uninstalling (which would erase saves). Update your repository to {instDisplay} or newer first.");
    }
}

public sealed record RunRequest(ManagerSettings Settings, ActionOptions Options);
