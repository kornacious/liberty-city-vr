using System.Text.Json;
using LibertyManager;

namespace LibertyCli;

public static class CliRunner
{
    public static (ActionOptions Options, ManagerSettings Settings) ParseCreateInstallersArgs(
        string[] args, ManagerSettings baseSettings, bool? isWindowsOverride = null, bool? isLinuxOverride = null)
    {
        var isWindows = isWindowsOverride ?? OperatingSystem.IsWindows();
        var isLinux = isLinuxOverride ?? OperatingSystem.IsLinux();
        var settings = baseSettings with { };
        var options = new ActionOptions();
        var explicitTarget = false;

        for (var i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            string Next(string flag) => i + 1 < args.Length
                ? args[++i]
                : throw new ArgumentException($"Missing value for {flag}.");

            switch (arg)
            {
                case "--windows" or "-w":
                    options.ReleaseBuildWindows = true;
                    explicitTarget = true;
                    break;
                case "--linux" or "-l":
                    options.ReleaseBuildLinux = true;
                    explicitTarget = true;
                    break;
                case "--all" or "-a":
                    options.ReleaseBuildWindows = true;
                    options.ReleaseBuildLinux = true;
                    explicitTarget = true;
                    break;
                case "--tag":
                    options.ReleaseTag = Next(arg);
                    break;
                case "--output" or "-o":
                    options.ReleaseOutputDirectory = Next(arg);
                    break;
                case "--workplace":
                    settings.Workplace = Next(arg);
                    break;
                case "--repo":
                    settings.Repository = Next(arg);
                    break;
                case "--wsl-distro":
                    options.ReleaseWslDistro = Next(arg);
                    break;
                case "--wsl-workplace":
                    options.ReleaseWslWorkplace = Next(arg);
                    break;
                case "--win-7zip":
                    options.ReleaseWindowsSevenZip = Next(arg);
                    break;
                case "--linux-7zip":
                    options.ReleaseLinuxSevenZip = Next(arg);
                    break;
                case "--7zip-license":
                    options.ReleaseSevenZipLicense = Next(arg);
                    break;
                case "--7zip-source":
                    options.ReleaseSevenZipSource = Next(arg);
                    break;
                case "--no-downloads":
                    settings.AllowToolDownloads = false;
                    break;
                case "--launcher" or "--launcher-only":
                    options.ReleaseLauncherOnly = true;
                    options.ReleaseUpdateOnly = false;
                    break;
                case "--pcvr" or "--game" or "--update-only" or "--pcvr-only":
                    options.ReleaseUpdateOnly = true;
                    options.ReleaseLauncherOnly = false;
                    options.ReleaseIncludeUpdateArchive = true;
                    break;
                case "--no-update-archive":
                    options.ReleaseIncludeUpdateArchive = false;
                    options.ReleaseUpdateOnly = false;
                    break;
                default:
                    throw new ArgumentException("Unknown create-installers option: " + arg);
            }
        }

        if (!explicitTarget)
        {
            options.ReleaseBuildWindows = isWindows;
            options.ReleaseBuildLinux = isLinux;
        }

        return (options, settings);
    }

    public static (ActionOptions Options, ManagerSettings Settings) ParseBuildPcvrArgs(
        string[] args, ManagerSettings baseSettings)
    {
        var settings = baseSettings with { };
        var options = new ActionOptions
        {
            Target = PcvrWorkflow.HostTarget
        };

        for (var i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            string Next(string flag) => i + 1 < args.Length
                ? args[++i]
                : throw new ArgumentException($"Missing value for {flag}.");

            switch (arg)
            {
                case "--windows": options.Target = GameTarget.WindowsPcvr; break;
                case "--linux": options.Target = GameTarget.LinuxPcvr; break;
                case "--workplace": settings.Workplace = Next(arg); break;
                case "--repo": settings.Repository = Next(arg); break;
                case "--build-only": options.PcvrBuildOnly = true; break;
                case "--render-debug": options.PcvrBuildRenderDebug = true; break;
                case "--gpu-tests": options.PcvrGpuTests = true; break;
                case "--audio-tests": options.PcvrAudioTests = true; break;
                case "--shortcut": options.PcvrDesktopShortcut = true; break;
                case "--install-pc": options.InstallPcVariant = true; break;
                case "--install-xbox": options.InstallXboxVariant = true; break;
                case "--xbox-iso":
                    var iso = Next(arg);
                    options.XboxIsoPath = iso;
                    settings.XboxIsoPath = iso;
                    options.InstallXboxVariant = true;
                    break;
                case "--game-dir":
                    settings.GameDirectory = Next(arg);
                    options.InstallPcVariant = true;
                    break;
                case "--force-reinstall": options.ForceReinstallAssets = true; break;
                default: throw new ArgumentException("Unknown build-pcvr option: " + arg);
            }
        }

        if (options.InstallXboxVariant && string.IsNullOrWhiteSpace(options.XboxIsoPath))
            options.XboxIsoPath = settings.XboxIsoPath;

        return (options, settings);
    }

    public static async Task<int> ExecuteAsync(string[] rawArgs, CancellationToken cancellationToken)
    {
        string? settingsOverride = null;
        var filtered = new List<string>(rawArgs.Length);
        for (var i = 0; i < rawArgs.Length; i++)
        {
            if (rawArgs[i] == "--settings" && i + 1 < rawArgs.Length)
            {
                settingsOverride = rawArgs[++i];
                continue;
            }
            filtered.Add(rawArgs[i]);
        }
        var args = filtered.ToArray();

        if (args.Length == 0 || args is ["--help"] or ["-h"] or ["help"])
        {
            PrintHelp();
            return 0;
        }

        var cmd = args[0];
        var rest = args.Skip(1).ToArray();

        SettingsStore CreateStore() => settingsOverride is not null ? new SettingsStore(settingsOverride) : new SettingsStore();
        ManagerSettings LoadSettings()
        {
            var store = CreateStore();
            try { return store.Load(); }
            catch (Exception) { return new ManagerSettings(); }
        }

        // 0. Quiet, token-efficient test runner
        if (cmd is "test" or "--test")
        {
            return await CliMaintenance.RunTestCommandAsync(rest, LoadSettings(), cancellationToken);
        }

        // 1. Out-of-the-box Release Installer creation
        if (cmd is "create-installers" or "--create-installers")
        {
            if (rest is ["--help"] or ["-h"])
            {
                PrintCreateInstallersHelp();
                return 0;
            }
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var (options, settings) = ParseCreateInstallersArgs(rest, LoadSettings());
                settings.Validate();
                var runner = new CommandRunner(log);
                await new ReleaseInstallers(settings, runner, log).Create(options, cancellationToken);
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 2. Headless PCVR build with optional Vulkan GPU & audio tests
        if (cmd is "build-pcvr")
        {
            if (rest is ["--help"] or ["-h"])
            {
                Console.WriteLine("Usage: LibertyCli build-pcvr [--windows|--linux] [--build-only] [--quiet] [--workplace DIR] [--repo DIR] [--render-debug] [--gpu-tests] [--audio-tests] [--install-pc] [--install-xbox] [--xbox-iso PATH] [--game-dir PATH] [--shortcut] [--force-reinstall]");
                return 0;
            }
            var (quiet, buildRest) = CliMaintenance.ExtractQuietFlag(rest);
            var repo = ManagerSettings.FindRepository();
            return await CliMaintenance.RunWithOptionalQuietLogAsync(repo, "build-pcvr", quiet, async log =>
            {
                var (options, settings) = ParseBuildPcvrArgs(buildRest, LoadSettings());
                settings.Validate();
                var runner = new CommandRunner(log);
                await new Workflows(settings, runner, log).Perform(ManagerAction.BuildAndInstall, options, cancellationToken);
            });
        }

        // 2b. Optional HD pause-menu map TXD generator
        if (cmd is "hd-menu-maps" or "--hd-menu-maps")
        {
            if (rest is ["--help"] or ["-h"])
            {
                Console.WriteLine("""
                    Usage: LibertyCli hd-menu-maps [OPTIONS]

                    Generates optional AI-upscaled pause-menu & LovePad map TXDs (2048x2048/tile for PCVR,
                    1024x1024/tile for Quest) using Python (pillow + numpy) and realesrgan-ncnn-vulkan.

                    Options:
                      --windows               Target Windows PCVR data root
                      --linux                 Target Linux PCVR data root
                      --data DIR              Override PCVR data root (reads menu.txd and optional Upstate ul.img/ul.dir)
                      --output DIR            Write all generated TXDs (PCVR + Quest) to DIR instead of installing into PCVR data/models
                      --realesrgan PATH       Path to realesrgan-ncnn-vulkan executable (default: auto-detect on PATH)
                      --model NAME            Real-ESRGAN model name (default: realesrgan-x4plus-anime)
                      --no-bc7                Skip automatic PCVR BC7 texture cache refresh after generating maps
                      --status                Show current HD menu map status for the PCVR data root without generating
                    """);
                return 0;
            }
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var target = PcvrWorkflow.HostTarget;
                string? dataRoot = null, outputDir = null, realesrgan = null, model = null;
                var statusOnly = false;
                var rebuildBc7 = true;
                for (var i = 0; i < rest.Length; i++)
                {
                    switch (rest[i])
                    {
                        case "--windows": target = GameTarget.WindowsPcvr; break;
                        case "--linux": target = GameTarget.LinuxPcvr; break;
                        case "--status": statusOnly = true; break;
                        case "--no-bc7": rebuildBc7 = false; break;
                        case "--data":
                            if (i + 1 >= rest.Length) throw new ArgumentException("--data requires a directory.");
                            dataRoot = rest[++i];
                            break;
                        case "--output" or "-o":
                            if (i + 1 >= rest.Length) throw new ArgumentException("--output requires a directory.");
                            outputDir = rest[++i];
                            break;
                        case "--realesrgan":
                            if (i + 1 >= rest.Length) throw new ArgumentException("--realesrgan requires a path.");
                            realesrgan = rest[++i];
                            break;
                        case "--model":
                            if (i + 1 >= rest.Length) throw new ArgumentException("--model requires a model name.");
                            model = rest[++i];
                            break;
                        default:
                            throw new ArgumentException("Unknown hd-menu-maps option: " + rest[i]);
                    }
                }
                var settings = LoadSettings();
                var resolvedData = string.IsNullOrWhiteSpace(dataRoot)
                    ? PcvrPaths.From(settings, target).Data
                    : Path.GetFullPath(dataRoot);
                if (statusOnly)
                {
                    var st = HdMenuMapGenerator.InspectPcvr(resolvedData);
                    Console.WriteLine($"PCVR data root: {resolvedData}");
                    Console.WriteLine($"Stock HD map (menu_map_pcvr.txd): {(st.StockInstalled ? "installed" : "missing")}");
                    Console.WriteLine($"Upstate HD map (menu_map_upstate_pcvr.txd): {(st.UpstateInstalled ? "installed" : st.UpstateDataAvailable ? "missing (Upstate data found)" : "not applicable (Upstate not installed)")}");
                    return 0;
                }
                var runner = new CommandRunner(log);
                if (!string.IsNullOrWhiteSpace(outputDir))
                {
                    var menuTxd = HdMenuMapGenerator.FindMenuTxd(resolvedData)
                        ?? throw new IOException($"Could not find models/menu.txd under {resolvedData}.");
                    var upstate = HdMenuMapGenerator.FindUpstateArchive(resolvedData);
                    var generated = await HdMenuMapGenerator.GenerateToDirectoryAsync(
                        settings, menuTxd, outputDir, runner, log, cancellationToken,
                        realesrganPath: realesrgan, modelName: model,
                        ulDirPath: upstate?.DirPath, ulImgPath: upstate?.ImgPath);
                    Console.WriteLine($"Generated {generated.Count} HD menu map file(s) in {Path.GetFullPath(outputDir)}.");
                }
                else
                {
                    var result = await HdMenuMapGenerator.GenerateForPcvrAsync(
                        settings, target, runner, log, cancellationToken,
                        realesrganPath: realesrgan, modelName: model, customDataRoot: dataRoot,
                        rebuildBc7IfPresent: rebuildBc7);
                    var bc7Note = result.RebuiltBc7Variants is { Count: > 0 }
                        ? $" (BC7 cache refreshed for: {string.Join(", ", result.RebuiltBc7Variants)})"
                        : "";
                    Console.WriteLine($"Installed {result.GeneratedFiles.Count} HD menu map file(s) for {target}{bc7Note}.");
                }
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 3. Legacy Quest game files repair
        if (cmd is "repair-quest")
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var gameFiles = rest is ["--gamefiles", var dir] ? dir : rest.FirstOrDefault() ?? "";
                var settings = LoadSettings();
                var runner = new CommandRunner(log);
                await new Workflows(settings, runner, log).Perform(ManagerAction.RepairGameFiles, new ActionOptions { GameFiles = gameFiles }, cancellationToken);
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 4. Internal / Release helper: --build-pcvr-setup
        if (cmd == "--build-pcvr-setup" && rest.Length is 2 or 3)
        {
            var settingsPath = rest[0];
            var outputPath = rest[1];
            var targetRid = rest.Length == 3 ? rest[2] : null;
            using var log = new PrivateLog();
            log.Line += Console.Error.WriteLine;
            try
            {
                var settings = JsonSerializer.Deserialize<ManagerSettings>(File.ReadAllText(settingsPath))
                    ?? throw new InvalidDataException("Missing PCVR release build settings.");
                Paths.RequireRepository(settings.Repository);
                if (!Path.IsPathFullyQualified(settings.Workplace))
                    throw new IOException("Choose an absolute PCVR release workspace.");
                Paths.NoLinks(settings.Workplace);
                var output = Path.GetFullPath(outputPath);
                if (Directory.Exists(output) || File.Exists(output))
                    throw new IOException("Use a fresh PCVR release staging directory.");
                Directory.CreateDirectory(output);
                var runner = new CommandRunner(log);
                var target = targetRid switch
                {
                    null => PcvrWorkflow.HostTarget,
                    "win-x64" => GameTarget.WindowsPcvr,
                    "linux-x64" => GameTarget.LinuxPcvr,
                    _ => throw new InvalidDataException("Unsupported PCVR setup target (use win-x64 or linux-x64): " + targetRid)
                };
                var app = Paths.Child(output, "app");
                var assets = await new PcvrWorkflow(settings, runner, log, target).BuildPortablePackage(app, cancellationToken);
                PortablePcvrSetup.ValidateApp(app, target);
                PortablePortAssets.Write(settings.Repository, assets, Paths.Child(output, PortablePortAssets.Manifest));
                Console.WriteLine(await new OriginalXboxModels(settings, runner, log).Converter(cancellationToken, target: target));
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 5. Internal / WSL release builder: --build-release-installer
        if (cmd == "--build-release-installer" && rest.Length == 1)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var request = JsonSerializer.Deserialize<ReleaseInstallerRequest>(File.ReadAllText(rest[0]))
                    ?? throw new InvalidDataException("Missing release installer request.");
                var runner = new CommandRunner(log);
                var result = await new ReleaseInstallers(new ManagerSettings { Repository = request.Repository, Workplace = request.Workplace }, runner, log)
                    .BuildFromRequest(request, cancellationToken);
                log.Write($"Created release installer: {result.ArchivePath}  SHA256={result.Sha256}");
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 6. Vehicle bridge (validate / format / Python device bridge)
        if (cmd is "vehicle-bridge" or "--vehicle-bridge")
        {
            if (rest.Length is 2 or 3 && rest[0] is "validate" or "format")
            {
                using var log = new PrivateLog();
                try
                {
                    var mode = rest[0];
                    var inputPath = rest[1];
                    Paths.NoLinks(inputPath);
                    var parsed = VehiclePlacementBridge.Parse(File.ReadAllText(inputPath));
                    if (mode == "validate")
                    {
                        Console.WriteLine($"Valid vehicle placement pack: {parsed.Count} vehicle section(s).");
                        return 0;
                    }
                    if (mode == "format" && rest.Length == 3)
                    {
                        var outputPath = rest[2];
                        if (File.Exists(outputPath)) Paths.NoLinks(outputPath);
                        File.WriteAllText(outputPath, VehiclePlacementBridge.Serialize(parsed), new System.Text.UTF8Encoding(false));
                        Console.WriteLine($"Formatted {parsed.Count} vehicle section(s) to {outputPath}");
                        return 0;
                    }
                }
                catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
            }
            using var bridgeLog = new PrivateLog();
            bridgeLog.Line += Console.WriteLine;
            try
            {
                var toolSettings = LoadSettings();
                await new AuxiliaryTools(toolSettings, new CommandRunner(bridgeLog), bridgeLog).Bridge(rest, cancellationToken);
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(bridgeLog.Sanitize(error.Message)); return 1; }
        }

        // 7. Export redacted diagnostics bundle
        if (cmd is "export-diagnostics" or "--export-diagnostics")
        {
            using var log = new PrivateLog();
            try
            {
                var store = CreateStore();
                var settings = LoadSettings();
                var output = rest.Length >= 1 && !string.IsNullOrWhiteSpace(rest[0])
                    ? rest[0]
                    : DiagnosticsBundle.DefaultOutputPath();
                var result = DiagnosticsBundle.Export(settings, output, Path.Combine(store.DirectoryPath, "logs"), store.DirectoryPath);
                Console.WriteLine($"Exported redacted diagnostics bundle: {result.OutputPath} ({result.EntryCount} files, {result.ByteSize} bytes)");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 8b. Optional local-network / cloud-folder save sync
        if (cmd is "save-sync" or "--save-sync" && rest.Length >= 2)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var localDir = Path.GetFullPath(rest[0]);
                var syncDir = Path.GetFullPath(rest[1]);
                var profile = rest.Length >= 3 && rest[2].Equals("upstate", StringComparison.OrdinalIgnoreCase)
                    ? SaveProfile.Upstate : SaveProfile.Classic;
                var policy = rest.Length >= 4 && rest[3].Equals("push", StringComparison.OrdinalIgnoreCase)
                    ? SaveSyncPolicy.PushLocalToSync
                    : rest.Length >= 4 && rest[3].Equals("pull", StringComparison.OrdinalIgnoreCase)
                        ? SaveSyncPolicy.PullSyncToLocal
                        : SaveSyncPolicy.NewestWins;
                var store = new SettingsStore();
                var settings = store.Load();
                var backupRoot = Path.Combine(settings.Workplace, "save-transfer");
                var res = SaveSync.Synchronize(localDir, syncDir, profile, policy, backupRoot, dryRun: false, log: log);
                Console.WriteLine($"SaveSync ({res.Profile}): pushed={res.PushedCount}, pulled={res.PulledCount}, unchanged={res.UnchangedCount}, skipped={res.SkippedCount}");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 8c. Custom ModLoader package management (PCVR & Standalone ADB)
        if (cmd is "mod" or "--mod" && rest.Length >= 1)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var sub = rest[0].ToLowerInvariant();
                var settings = LoadSettings();
                var runner = new CommandRunner(log);
                async Task<QuestDevice> RequireHeadset()
                {
                    var adb = new Toolchain(settings, runner, log).FindAdb() ?? throw new IOException("ADB was not found.");
                    return await QuestDevice.Connect(runner, log, adb, null, cancellationToken, allowQuest2: true, allowPico4: true)
                        ?? throw new IOException("No authorized standalone headset found.");
                }

                if (sub == "list")
                {
                    var isQuest = rest.Length >= 2 && rest[1].Equals("quest", StringComparison.OrdinalIgnoreCase);
                    var mods = isQuest
                        ? (await ModTransfer.InspectHeadsetModsAsync(await RequireHeadset(), cancellationToken)).Mods
                        : ModPackageManager.InspectInstalledMods(ModPackageManager.ResolvePcvrModsRoot(settings));
                    foreach (var m in mods)
                        Console.WriteLine($"#{m.OrderIndex + 1} [{(m.Enabled ? "ON " : "OFF")}] {m.Id} ({m.Name} v{m.Version}) platform={m.Platform}");
                    return 0;
                }
                if (sub == "install" && rest.Length >= 2)
                {
                    var source = Path.GetFullPath(rest[1]);
                    var isQuest = rest.Skip(2).Any(a => a.Equals("quest", StringComparison.OrdinalIgnoreCase));
                    var overwrite = rest.Skip(2).Any(a => a.Equals("--overwrite", StringComparison.OrdinalIgnoreCase));
                    if (isQuest)
                    {
                        var res = await ModTransfer.InstallArchiveToHeadsetAsync(source, await RequireHeadset(), settings, runner, log, cancellationToken, overwrite);
                        Console.WriteLine(res.Summary);
                    }
                    else
                    {
                        var info = await ModPackageManager.InstallFromSourceAsync(source, ModPackageManager.ResolvePcvrModsRoot(settings), settings, runner, log, cancellationToken, overwrite);
                        Console.WriteLine($"Installed PCVR mod '{info.Id}' ({info.Name} v{info.Version}).");
                    }
                    return 0;
                }
                if (sub == "order" && rest.Length >= 2)
                {
                    var ids = rest[1].Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                    var isQuest = rest.Length >= 3 && rest[2].Equals("quest", StringComparison.OrdinalIgnoreCase);
                    if (isQuest) await ModTransfer.SaveHeadsetLoadOrderAsync(await RequireHeadset(), ids, cancellationToken);
                    else ModPackageManager.SaveLoadOrder(ModPackageManager.ResolvePcvrModsRoot(settings), ids);
                    Console.WriteLine($"Updated {(isQuest ? "headset" : "PCVR")} load order ({ids.Length} entries).");
                    return 0;
                }
                if ((sub is "enable" or "disable" or "remove") && rest.Length >= 2)
                {
                    var modId = rest[1];
                    var isQuest = rest.Length >= 3 && rest[2].Equals("quest", StringComparison.OrdinalIgnoreCase);
                    if (isQuest)
                    {
                        var device = await RequireHeadset();
                        if (sub == "remove") await ModTransfer.RemoveHeadsetModAsync(device, modId, cancellationToken);
                        else await ModTransfer.SetHeadsetModEnabledAsync(device, modId, sub == "enable", cancellationToken);
                    }
                    else
                    {
                        var root = ModPackageManager.ResolvePcvrModsRoot(settings);
                        if (sub == "remove") ModPackageManager.RemoveMod(root, modId);
                        else ModPackageManager.SetModEnabled(root, modId, sub == "enable");
                    }
                    Console.WriteLine($"Custom mod '{modId}': {sub} complete.");
                    return 0;
                }
                if (sub == "transfer" && rest.Length >= 3)
                {
                    var dir = rest[1].ToLowerInvariant();
                    var ids = rest[2].Split(',', StringSplitOptions.RemoveEmptyEntries | StringSplitOptions.TrimEntries);
                    var device = await RequireHeadset();
                    var root = ModPackageManager.ResolvePcvrModsRoot(settings);
                    var res = dir is "pcvr-to-quest" or "to-quest"
                        ? await ModTransfer.TransferPcvrToHeadsetAsync(root, device, ids, log, cancellationToken)
                        : dir is "quest-to-pcvr" or "to-pcvr"
                            ? await ModTransfer.TransferHeadsetToPcvrAsync(device, root, ids, log, cancellationToken)
                            : throw new ArgumentException("Direction must be pcvr-to-quest or quest-to-pcvr.");
                    Console.WriteLine(res.Summary);
                    return 0;
                }
                Console.Error.WriteLine("Usage: mod list [pcvr|quest] | install PATH [pcvr|quest] [--overwrite] | order ID1,ID2 [pcvr|quest] | enable|disable|remove ID [pcvr|quest] | transfer pcvr-to-quest|quest-to-pcvr ID1,ID2");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 8. Visual regression checks
        if (cmd is "regression-check" or "--regression-check" && rest.Length >= 3)
        {
            using var log = new PrivateLog();
            try
            {
                var mode = rest[0];
                var baselinePath = Path.GetFullPath(rest[1]);
                var candidatePath = Path.GetFullPath(rest[2]);
                Paths.NoLinks(baselinePath);
                Paths.NoLinks(candidatePath);
                if (mode == "metrics")
                {
                    var baseline = VisualRegressionTool.LoadMetricsJson(baselinePath);
                    var candidate = VisualRegressionTool.LoadMetricsJson(candidatePath);
                    var result = VisualRegressionTool.CompareMetrics(baseline, candidate);
                    Console.WriteLine(result.Summary);
                    return result.Passed ? 0 : 1;
                }
                if (mode == "image")
                {
                    var result = VisualRegressionTool.ComparePpmImages(baselinePath, candidatePath);
                    Console.WriteLine(result.Summary);
                    return result.Passed ? 0 : 1;
                }
                Console.Error.WriteLine("Usage: regression-check metrics BASE.json CAND.json | image BASE.ppm CAND.ppm");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 9. HRTF validate / convert
        if (cmd is "hrtf" or "--hrtf" && rest.Length is 2 or 3)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var mode = rest[0];
                if (mode == "validate" && rest.Length == 2)
                {
                    var inputPath = Path.GetFullPath(rest[1]);
                    Paths.NoLinks(inputPath);
                    var info = HrirTool.Validate(inputPath);
                    Console.WriteLine($"Valid LCVRHRIR v{info.Version}: {info.SampleRate} Hz, {info.ResponseCount}x2x{info.Taps}, peak={info.PeakAmplitude:F4}, rms={info.RmsAmplitude:F5} ({info.ByteSize} bytes)");
                    return 0;
                }
                if (mode == "convert" && rest.Length == 3)
                {
                    var repo = ManagerSettings.FindRepository();
                    var script = Path.Combine(repo, "tools", "sofa-to-hrir.py");
                    if (!File.Exists(script)) throw new FileNotFoundException("Missing converter script: " + script);
                    var inputPath = Path.GetFullPath(rest[1]);
                    var outputPath = Path.GetFullPath(rest[2]);
                    Paths.NoLinks(inputPath);
                    if (File.Exists(outputPath)) Paths.NoLinks(outputPath);
                    var runner = new CommandRunner(log);
                    var python = OperatingSystem.IsWindows() ? "python" : "python3";
                    await runner.Run(python, [script, inputPath, outputPath], repo, token: cancellationToken);
                    var info = HrirTool.Validate(outputPath);
                    Console.WriteLine($"Converted & verified LCVRHRIR v{info.Version}: {outputPath} ({info.ByteSize} bytes, peak={info.PeakAmplitude:F4})");
                    return 0;
                }
                Console.Error.WriteLine("Usage: hrtf validate FILE.hrir | convert INPUT.sofa OUTPUT.hrir");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 10. Maintainer dev commands
        if (cmd is "dev" or "--dev" && rest.Length >= 1)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var subcommand = rest[0];
                var repo = ManagerSettings.FindRepository();
                if (subcommand == "patch-status")
                {
                    var report = PatchSeriesTool.AnalyzePatchDirectory(Path.Combine(repo, "patches"));
                    foreach (var p in report.Patches)
                        Console.WriteLine($"  {p.FileName,-34} {p.FileCount,4} files   {p.ByteSize / 1024.0,7:F1} KB");
                    Console.WriteLine($"Total: {report.Patches.Count} patch(es), {report.Patches.Sum(p => p.FileCount)} file diffs, {report.BaseSeriesOverlaps.Count} base overlap(s).");
                    if (report.BaseSeriesOverlaps.Count > 0)
                    {
                        Console.Error.WriteLine("Overlaps: " + string.Join("; ", report.BaseSeriesOverlaps));
                        return 1;
                    }
                    return 0;
                }
                if (subcommand == "patch-check" && rest.Length == 2)
                {
                    var runner = new CommandRunner(log);
                    await PatchSeriesTool.CheckPatchSeriesAsync(repo, Path.GetFullPath(rest[1]), "git", runner, log, cancellationToken);
                    return 0;
                }
                if (subcommand == "patch-split" && rest.Length == 2)
                {
                    var sourcePatch = Path.GetFullPath(rest[1]);
                    var buckets = PatchSeriesTool.SplitMonolithicPatch(File.ReadAllText(sourcePatch));
                    var patchesDir = Path.Combine(repo, "patches");
                    PatchSeriesTool.WriteSplitPatches(patchesDir, buckets);
                    foreach (var name in PatchSeriesTool.CanonicalBasePatches)
                        Console.WriteLine($"  wrote {name}: {buckets[name].Count} files");
                    var canonical = PatchSeriesTool.CanonicalBasePatches.ToHashSet(StringComparer.Ordinal);
                    var layered = Directory.GetFiles(patchesDir, "*.patch")
                        .Select(Path.GetFileName)
                        .Where(n => n is not null && !canonical.Contains(n))
                        .Order(StringComparer.Ordinal)
                        .ToArray();
                    if (layered.Length > 0)
                        Console.Error.WriteLine("Warning: layered patch(es) still exist alongside 01..04 (" +
                            string.Join(", ", layered) +
                            "). If your input diff already included their hunks, remove or re-extract them before running --dev patch-check.");
                    return 0;
                }
                if (subcommand == "patch-show")
                {
                    return CliMaintenance.RunPatchShow(rest.Skip(1).ToArray(), repo);
                }
                if (subcommand == "doctor")
                {
                    var checks = PatchSeriesTool.RunDoctor(repo);
                    foreach (var c in checks)
                        Console.WriteLine($"  [{(c.Ok ? "OK" : "MISSING")}] {c.Name,-20} {c.Detail}");
                    return checks.Take(3).All(c => c.Ok) ? 0 : 1;
                }
                if (subcommand == "clean-workplace")
                {
                    return CliMaintenance.RunCleanWorkplace(rest.Skip(1).ToArray(), LoadSettings());
                }
                Console.Error.WriteLine("Usage: dev patch-status | patch-check RE3_DIR | patch-show FILE | patch-split PATCH_FILE | doctor | clean-workplace");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 11. Privacy guard (Git hooks & history scans)
        if (cmd is "privacy" or "--privacy" && rest.Length >= 1)
        {
            try
            {
                await new PrivacyGuard(ManagerSettings.FindRepository()).Run(rest[0], rest.ElementAtOrDefault(1));
                Console.WriteLine("Privacy check passed.");
                return 0;
            }
            catch
            {
                Console.Error.WriteLine("Privacy check failed. Sensitive content and diagnostic values are suppressed.");
                return 1;
            }
        }

        // 12. Tools & tests catalog / runner
        if (cmd == "--list-tools" || (cmd == "tool" && rest is ["--list"] or ["list"]))
        {
            foreach (var tool in AuxiliaryTools.Catalog)
                Console.WriteLine(tool.Category + "  " + tool.Path);
            return 0;
        }
        if (cmd is "tool" or "--tool" && rest.Length >= 1)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var toolSettings = LoadSettings();
                var host = new AuxiliaryTools(toolSettings, new CommandRunner(log), log);
                var toolArgs = rest.Skip(rest.ElementAtOrDefault(1) == "--" ? 2 : 1).ToArray();
                await host.Run(rest[0], toolArgs, cancellationToken);
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 13. Benchmarks
        if (cmd == "benchmark" && rest.Length >= 1)
        {
            var sub = rest[0];
            var bArgs = rest.Skip(1).ToArray();
            return sub switch
            {
                "compare" when bArgs.Length == 2 => RunBenchmarkCompare(bArgs[0], bArgs[1]),
                "collect" when bArgs.Length == 1 => await RunBenchmarkCollect(bArgs[0], CreateStore(), cancellationToken),
                "inventory" when bArgs.Length is 1 or 2 => await RunBenchmarkAsset("--benchmark-inventory", bArgs[0], bArgs.ElementAtOrDefault(1), CreateStore(), cancellationToken),
                "align-quest" when bArgs.Length is 1 or 2 => await RunBenchmarkAsset("--benchmark-align-quest", bArgs[0], bArgs.ElementAtOrDefault(1), CreateStore(), cancellationToken),
                _ => InvalidUsage("Usage: benchmark compare LEFT RIGHT | collect OUTPUT | inventory OUTPUT [REQ.json] | align-quest OUTPUT [REQ.json]")
            };
        }
        if (cmd == "--benchmark-compare" && rest.Length == 2) return RunBenchmarkCompare(rest[0], rest[1]);
        if (cmd == "--benchmark-collect" && rest.Length == 1) return await RunBenchmarkCollect(rest[0], CreateStore(), cancellationToken);
        if (cmd is "--benchmark-inventory" or "--benchmark-align-quest" && rest.Length is 1 or 2)
            return await RunBenchmarkAsset(cmd, rest[0], rest.ElementAtOrDefault(1), CreateStore(), cancellationToken);

        // 14. Assemble / Prepare Windows data
        if (cmd is "prepare-windows-data" or "--prepare-windows-data" && rest.Length == 2)
        {
            try
            {
                Workflows.PrepareWindowsData(ManagerSettings.FindRepository(), Path.GetFullPath(rest[0]), Path.GetFullPath(rest[1]), cancellationToken);
                Console.WriteLine("Windows game data prepared locally; original files and saves preserved.");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(error.Message); return 1; }
        }
        if (cmd is "assemble" or "--assemble" && rest.Length == 2)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var runner = new CommandRunner(log);
                var git = Paths.FindExecutable("git") ?? throw new IOException("Git is required for source assembly.");
                var source = Path.GetFullPath(rest[0]);
                var head = await runner.Run(git, ["-C", source, "rev-parse", "HEAD"], showOutput: false, token: cancellationToken);
                var changes = await runner.Run(git, ["-C", source, "status", "--porcelain"], showOutput: false, token: cancellationToken);
                if (head.Output.Trim() != Toolchain.Re3Commit || changes.Output.Trim().Length != 0)
                    throw new IOException("Source assembly requires the clean pinned public re3 checkout. Existing sources were not changed.");
                await Workflows.Assemble(ManagerSettings.FindRepository(), source, Path.GetFullPath(rest[1]), git, runner, log, cancellationToken);
                log.Write("Source assembly complete. No game data or device access.");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        // 15. Unattended JSON --run / --update-build
        if (cmd is "run" or "--run")
        {
            var (quiet, runRest) = CliMaintenance.ExtractQuietFlag(rest);
            if (runRest.Length == 2 && Enum.TryParse<ManagerAction>(runRest[0], true, out var action))
            {
                var repo = ManagerSettings.FindRepository();
                return await CliMaintenance.RunWithOptionalQuietLogAsync(repo, $"run-{action.ToString().ToLowerInvariant()}", quiet, async log =>
                {
                    var request = JsonSerializer.Deserialize<RunRequest>(File.ReadAllText(runRest[1]))
                        ?? throw new InvalidDataException("Invalid action request.");
                    await new Workflows(request.Settings, new CommandRunner(log), log).Perform(action, request.Options, cancellationToken);
                });
            }
        }
        if (cmd == "--update-build" && rest.Length == 1)
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var request = JsonSerializer.Deserialize<RunRequest>(File.ReadAllText(rest[0]))
                    ?? throw new InvalidDataException("Invalid update request.");
                request.Settings.Validate();
                await new Workflows(request.Settings, new CommandRunner(log), log).Build(request.Options, true, cancellationToken);
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }

        Console.Error.WriteLine("Unknown command or arguments. Run 'LibertyCli --help' for usage.");
        return 2;
    }

    private static int InvalidUsage(string message)
    {
        Console.Error.WriteLine(message);
        return 2;
    }

    private static int RunBenchmarkCompare(string leftRun, string rightRun)
    {
        try
        {
            var comparison = BenchmarkReports.Compare(leftRun, rightRun);
            Console.WriteLine(JsonSerializer.Serialize(comparison, new JsonSerializerOptions { WriteIndented = true }));
            return comparison.WorkloadMatched ? 0 : 2;
        }
        catch (Exception error) { Console.Error.WriteLine(error.Message); return 1; }
    }

    private static async Task<int> RunBenchmarkCollect(string benchmarkOutput, SettingsStore store, CancellationToken token)
    {
        using var log = new PrivateLog();
        log.Line += Console.WriteLine;
        try
        {
            var settings = store.Load();
            var runner = new CommandRunner(log);
            var adb = new Toolchain(settings, runner, log).FindAdb() ?? throw new IOException("Configure ADB to collect local Quest diagnostics.");
            var device = await QuestDevice.Connect(runner, log, adb, null, token) ?? throw new IOException("Connect the personal Quest 3 device.");
            await BenchmarkTransfer.Collect(device, benchmarkOutput, log, token);
            return 0;
        }
        catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
    }

    private static async Task<int> RunBenchmarkAsset(string mode, string destinationArg, string? requestPath, SettingsStore store, CancellationToken token)
    {
        using var log = new PrivateLog();
        log.Line += Console.WriteLine;
        try
        {
            var settings = requestPath is not null
                ? (JsonSerializer.Deserialize<RunRequest>(File.ReadAllText(requestPath)) ?? throw new InvalidDataException("Invalid benchmark settings request.")).Settings
                : store.Load();
            settings.Validate();
            var runner = new CommandRunner(log);
            var adb = new Toolchain(settings, runner, log).FindAdb() ?? throw new IOException("Configure ADB for local benchmark preparation.");
            var device = await QuestDevice.Connect(runner, log, adb, null, token) ?? throw new IOException("Connect the personal Quest 3 device.");
            var reference = await BenchmarkAssets.Inventory(device, token);
            var assetPaths = PcvrPaths.From(settings, PcvrWorkflow.HostTarget);
            assetPaths.Validate(settings);
            if (mode == "--benchmark-inventory")
            {
                var destination = Path.GetFullPath(destinationArg);
                Paths.NoLinks(destination);
                if (Directory.Exists(destination) || File.Exists(destination))
                    throw new IOException("Choose a new inventory output directory.");
                var differences = BenchmarkAssets.Compare(reference, BenchmarkAssets.LocalInventory(assetPaths.Data));
                Directory.CreateDirectory(destination);
                File.WriteAllText(Paths.Child(destination, "quest-inventory.json"), JsonSerializer.Serialize(reference, new JsonSerializerOptions { WriteIndented = true }));
                File.WriteAllText(Paths.Child(destination, "differences.json"), JsonSerializer.Serialize(differences, new JsonSerializerOptions { WriteIndented = true }));
                log.Write($"Compared local asset inventories: {differences.Length} differences. No game assets or saves transferred.");
            }
            else
            {
                var setup = await BenchmarkAssets.Prepare(settings, destinationArg, reference, (asset, path, ct) => BenchmarkAssets.CopyFromDevice(device, asset, path, ct), token);
                log.Write($"Prepared isolated benchmark data: {setup.LocalCopies} local copies, {setup.DeviceCopies} verified headset copies. Existing data and saves preserved.");
            }
            return 0;
        }
        catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
    }

    private static void PrintCreateInstallersHelp()
    {
        Console.WriteLine("""
            LibertyCli create-installers — Out-of-the-box GitHub Release Setup, Launcher & PCVR builder

            Builds decoupled Setup + Launcher releases (--launcher, tag launcher-v<LAUNCHER_VERSION_NAME>)
            or lean PCVR game releases (--pcvr, tag v<VERSION_NAME>), or both when run with no mode flag,
            writing outputs and .sha256 checksums into <workplace>/releases/<tag>.

            Options:
              -w, --windows            Build Windows x64 release artifacts
              -l, --linux              Build Linux x64 release artifacts (uses WSL on Windows)
              -a, --all                Build both Windows x64 and Linux x64 release artifacts
              --launcher               Build decoupled Setup executable + Launcher self-update archive (no PCVR game build)
              --pcvr, --game           Build lean PCVR game archive only (app + port-files; no Setup or Launcher)
              --pcvr-only              Alias for --pcvr
              --update-only            Alias for --pcvr
              --tag TAG                Override release tag (default: tools/LAUNCHER_VERSION for --launcher, overlay/VERSION otherwise)
              -o, --output DIR         Override output folder (default: workplace/releases/<tag>)
              --workplace DIR          Override build workplace folder
              --wsl-distro NAME        WSL distribution name when building Linux on Windows
              --wsl-workplace DIR      WSL workplace path (default: ~/LCVRBuild)
              --win-7zip PATH          Optional custom Windows 7za.exe override
              --linux-7zip PATH        Optional custom Linux 7zz override
              --7zip-license PATH      Optional custom 7-Zip License.txt override
              --7zip-source PATH       Optional custom 7zNNNN-src.tar.xz override
              --no-downloads           Disable automatic pinned tool downloads
            """);
    }

    private static void PrintHelp()
    {
        Console.WriteLine("""
            Liberty City VR CLI (.NET 10) — Headless Tools, Tests & Release Packaging

            Primary commands:
              test SUITE [OPTIONS]          Run quiet filtered test suites: fast, host, manager, fuzz, modelsets, vehicle-editor, java, patches
              create-installers [OPTIONS]   Build GitHub release Setup kits out-of-the-box (.zip / .tar.gz + .sha256)
              tool --list                   List embedded auxiliary tools and test adapters
              tool NAME [-- ARGS...]        Run an integrated auxiliary tool or regression adapter
              build-pcvr [OPTIONS]          Build PCVR headlessly (supports --quiet, --gpu-tests, --audio-tests, --render-debug)
              hd-menu-maps [OPTIONS]        Generate optional AI-upscaled HD pause-menu map TXDs (PCVR / Quest)
              repair-quest [--gamefiles D]  Repair legacy Quest replacement text/frontend assets
              privacy MODE [FILE]           Run privacy guard: staged, message, history, pre-push, install-hooks
              dev CMD [ARGS...]             Maintainer tools: patch-status, patch-check RE3, patch-show FILE, patch-split PATCH, doctor, clean-workplace
              benchmark SUBCMD [ARGS...]    compare, collect, inventory, align-quest
              run ACTION REQUEST.json       Run any ManagerAction headlessly from a JSON request (supports --quiet)
              assemble RE3 OUTPUT           Assemble patched sources locally without building
              prepare-windows-data GTA OUT  Prepare an isolated local PCVR data copy
              export-diagnostics [ZIP]      Export a privacy-filtered diagnostics ZIP
              vehicle-bridge MODE ...       Validate/format vehicle_placements.*.ini or run device bridge
              hrtf MODE ...                 Validate .hrir tables or convert .sofa to custom_hrtf.hrir
              save-sync LOCAL SYNC [PROF]   Synchronize Classic/Upstate saves with a folder or LAN share
              mod SUBCMD [ARGS...]          Manage/sync custom ModLoader mods (list, install, order, enable, disable, remove, transfer)
              regression-check MODE ...     Compare draw-call/GPU JSON or PPM screenshot baselines

            Global options:
              --settings DIR                Use an alternate settings directory
              -h, --help                    Show this help text

            Note: Legacy --flag forms (--privacy, --dev, --tool, --list-tools, --run, --benchmark-*, etc.)
            remain supported for existing scripts and hooks.
            """);
    }
}
