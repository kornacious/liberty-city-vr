using System.Text.Json;
using Terminal.Gui.App;

namespace LibertyManager;

internal static class Program
{
    public static async Task<int> Main(string[] args)
    {
        if (args.Length is 3 or 4 && args[0] == "--build-pcvr-setup")
        {
            var settingsPath = args[1];
            var outputPath = args[2];
            var targetRid = args.Length == 4 ? args[3] : null;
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
                var assets = await new PcvrWorkflow(settings, runner, log, target).BuildPortablePackage(app, default);
                PortablePcvrSetup.ValidateApp(app, target);
                PortablePortAssets.Write(settings.Repository, assets, Paths.Child(output, PortablePortAssets.Manifest));
                Console.WriteLine(await new OriginalXboxModels(settings, runner, log).Converter(default, target: target));
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args is ["--build-release-installer", var releaseRequestPath])
        {
            using var releaseCancellation = new CancellationTokenSource();
            Console.CancelKeyPress += (_, e) => { e.Cancel = true; releaseCancellation.Cancel(); };
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var request = JsonSerializer.Deserialize<ReleaseInstallerRequest>(File.ReadAllText(releaseRequestPath))
                    ?? throw new InvalidDataException("Missing release installer request.");
                var runner = new CommandRunner(log);
                var result = await new ReleaseInstallers(new ManagerSettings { Repository = request.Repository, Workplace = request.Workplace }, runner, log)
                    .BuildFromRequest(request, releaseCancellation.Token);
                log.Write($"Created release installer: {result.ArchivePath}  SHA256={result.Sha256}");
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args.Length is 3 or 4 && args[0] == "--vehicle-bridge")
        {
            using var log = new PrivateLog();
            try
            {
                var mode = args[1];
                var inputPath = args[2];
                Paths.NoLinks(inputPath);
                var parsed = VehiclePlacementBridge.Parse(File.ReadAllText(inputPath));
                if (mode == "validate")
                {
                    Console.WriteLine($"Valid vehicle placement pack: {parsed.Count} vehicle section(s).");
                    return 0;
                }
                if (mode == "format" && args.Length == 4)
                {
                    var outputPath = args[3];
                    if (File.Exists(outputPath)) Paths.NoLinks(outputPath);
                    File.WriteAllText(outputPath, VehiclePlacementBridge.Serialize(parsed), new System.Text.UTF8Encoding(false));
                    Console.WriteLine($"Formatted {parsed.Count} vehicle section(s) to {outputPath}");
                    return 0;
                }
                Console.Error.WriteLine("Usage: --vehicle-bridge validate INPUT.ini | format INPUT.ini OUTPUT.ini");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args.Length is 1 or 2 && args[0] == "--export-diagnostics")
        {
            using var log = new PrivateLog();
            try
            {
                var store = new SettingsStore();
                ManagerSettings settings;
                try { settings = store.Load(); }
                catch (Exception) { settings = new ManagerSettings(); }
                var output = args.Length == 2 && !string.IsNullOrWhiteSpace(args[1])
                    ? args[1]
                    : DiagnosticsBundle.DefaultOutputPath();
                var result = DiagnosticsBundle.Export(settings, output, Path.Combine(store.DirectoryPath, "logs"), store.DirectoryPath);
                Console.WriteLine($"Exported redacted diagnostics bundle: {result.OutputPath} ({result.EntryCount} files, {result.ByteSize} bytes)");
                return 0;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args.Length >= 4 && args[0] == "--regression-check")
        {
            using var log = new PrivateLog();
            try
            {
                var mode = args[1];
                var baselinePath = Path.GetFullPath(args[2]);
                var candidatePath = Path.GetFullPath(args[3]);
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
                Console.Error.WriteLine("Usage: --regression-check metrics BASE.json CAND.json | image BASE.ppm CAND.ppm");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args.Length is 3 or 4 && args[0] == "--hrtf")
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var mode = args[1];
                if (mode == "validate" && args.Length == 3)
                {
                    var inputPath = Path.GetFullPath(args[2]);
                    Paths.NoLinks(inputPath);
                    var info = HrirTool.Validate(inputPath);
                    Console.WriteLine($"Valid LCVRHRIR v{info.Version}: {info.SampleRate} Hz, {info.ResponseCount}x2x{info.Taps}, peak={info.PeakAmplitude:F4}, rms={info.RmsAmplitude:F5} ({info.ByteSize} bytes)");
                    return 0;
                }
                if (mode == "convert" && args.Length == 4)
                {
                    var repo = ManagerSettings.FindRepository();
                    var script = Path.Combine(repo, "tools", "sofa-to-hrir.py");
                    if (!File.Exists(script))
                        throw new FileNotFoundException("Missing converter script: " + script);
                    var inputPath = Path.GetFullPath(args[2]);
                    var outputPath = Path.GetFullPath(args[3]);
                    Paths.NoLinks(inputPath);
                    if (File.Exists(outputPath)) Paths.NoLinks(outputPath);
                    var runner = new CommandRunner(log);
                    var python = OperatingSystem.IsWindows() ? "python" : "python3";
                    await runner.Run(python, [script, inputPath, outputPath], repo, token: default);
                    var info = HrirTool.Validate(outputPath);
                    Console.WriteLine($"Converted & verified LCVRHRIR v{info.Version}: {outputPath} ({info.ByteSize} bytes, peak={info.PeakAmplitude:F4})");
                    return 0;
                }
                Console.Error.WriteLine("Usage: --hrtf validate FILE.hrir | convert INPUT.sofa OUTPUT.hrir");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args.Length >= 2 && args[0] == "--dev")
        {
            using var log = new PrivateLog();
            log.Line += Console.WriteLine;
            try
            {
                var subcommand = args[1];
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
                if (subcommand == "patch-check" && args.Length == 3)
                {
                    var runner = new CommandRunner(log);
                    await PatchSeriesTool.CheckPatchSeriesAsync(repo, Path.GetFullPath(args[2]), "git", runner, log, default);
                    return 0;
                }
                if (subcommand == "patch-split" && args.Length == 3)
                {
                    var sourcePatch = Path.GetFullPath(args[2]);
                    var buckets = PatchSeriesTool.SplitMonolithicPatch(File.ReadAllText(sourcePatch));
                    var patchesDir = Path.Combine(repo, "patches");
                    PatchSeriesTool.WriteSplitPatches(patchesDir, buckets);
                    foreach (var name in PatchSeriesTool.CanonicalBasePatches)
                        Console.WriteLine($"  wrote {name}: {buckets[name].Count} files");
                    return 0;
                }
                if (subcommand == "doctor")
                {
                    var checks = PatchSeriesTool.RunDoctor(repo);
                    foreach (var c in checks)
                        Console.WriteLine($"  [{(c.Ok ? "OK" : "MISSING")}] {c.Name,-20} {c.Detail}");
                    return checks.Take(3).All(c => c.Ok) ? 0 : 1;
                }
                Console.Error.WriteLine("Usage: --dev patch-status | patch-check RE3_DIR | patch-split PATCH_FILE | doctor");
                return 2;
            }
            catch (Exception error) { Console.Error.WriteLine(log.Sanitize(error.Message)); return 1; }
        }
        if (args.Length >= 2 && args[0] == "--privacy")
        {
            try
            {
                await new PrivacyGuard(ManagerSettings.FindRepository()).Run(args[1], args.ElementAtOrDefault(2));
                Console.WriteLine("Privacy check passed."); return 0;
            }
            catch { Console.Error.WriteLine("Privacy check failed. Sensitive content and diagnostic values are suppressed."); return 1; }
        }
        if (args is ["--help"] or ["-h"])
        {
            Console.WriteLine("""
                Liberty City VR Manager (.NET 10 / Terminal.Gui 2.5.0)
                Run with no arguments to open the TUI.
                --run ACTION REQUEST.json   Run a configured action without the TUI.
                --assemble RE3 OUTPUT       Assemble patched sources locally without building or accessing a device.
                --prepare-windows-data GTA OUTPUT  Prepare an isolated local PCVR data copy; never overwrites a directory.
                --benchmark-compare LEFT.run.csv RIGHT.run.csv  Compare local matched captures; JSON, exit 2 on mismatch.
                --benchmark-collect OUTPUT  Copy recent Quest profiles/routes/captures into a new local folder.
                --benchmark-inventory OUTPUT  Compare local Quest/PCVR asset hashes into a new diagnostic folder.
                --benchmark-align-quest OUTPUT  Prepare a new isolated PCVR benchmark copy matching local Quest assets.
                Actions: BuildAndInstall, BuildVehicleEditor, ManageMusic (ImportMusic alias),
                         InstallModernModels, RepairGameFiles, Update, TransferSave, ManageMods,
                         LaunchPcvr, DiagnosePcvr, LaunchRenderDebug, CreateInstallers.
                CreateInstallers options: ReleaseTag (blank: current version), ReleaseOutputDirectory,
                                          ReleaseBuildWindows (cross-builds via llvm-mingw on Linux),
                                          ReleaseBuildLinux (uses WSL on Windows),
                                          ReleaseWslDistro, ReleaseWslWorkplace (blank: ~/LCVRBuild),
                                          optional ReleaseWindowsSevenZip, ReleaseLinuxSevenZip,
                                          ReleaseSevenZipLicense, ReleaseSevenZipSource (blank: pinned 7-Zip).
                BuildAndInstall Target: 0 Quest (default), 1 WindowsPcvr, 2 LinuxPcvr.
                Variant options: InstallPcVariant, InstallXboxVariant, XboxIsoPath.
                AllowUnverifiedXboxIso opts into importing a trusted US GTA III image without retail fingerprints.
                Both variants may be selected. PC uses Settings.GameDirectory.
                Leave both unchecked for an application-only build/update.
                PCVR options: PcvrBuildOnly, PcvrBuildRenderDebug, PcvrGpuTests, PcvrAudioTests.
                ManageMods options: ModId "upstate-liberty", ModArchive (blank downloads v1.1.2),
                                    Target 0 Quest (default), 1 WindowsPcvr, 2 LinuxPcvr,
                                    ModOperation 0 Status, 1 Install, 2 Enable, 3 Disable,
                                                 4 Delete, 5 Validate locally (no device access).
                Tri-Pack III: ModId "tri-pack-iii", Target 1, operation 0, 1 or 5.
                ModArchive accepts the local RAR or a direct HTTPS URL. Blank tries the source host.
                TransferSave options: SaveDirection 0 (Quest to PC) or 1 (PC to Quest),
                                      SaveSlots [1..9], PcSaveDirectory (9 = Autosave).
                                      Legacy SaveSlot selects one slot when SaveSlots is omitted.
                Request JSON: {"Settings":{...},"Options":{...}}
                --settings PATH            Use another local settings directory.
                --page ACTION              Open an action page (or Settings/Tools).
                --list-tools               List embedded auxiliary tools and test adapters.
                --tool NAME [-- ARGS...]    Run an integrated auxiliary tool.
                --export-diagnostics [ZIP] Export a privacy-filtered diagnostics ZIP (logs, settings, status).
                --vehicle-bridge MODE ...  Validate or format vehicle_placements.*.ini without Python.
                --hrtf MODE ...            Validate .hrir tables or convert AES69 .sofa to custom_hrtf.hrir.
                --regression-check MODE .. Compare draw-call/GPU JSON or PPM screenshot baselines.
                --dev CMD [ARGS...]        Maintainer CLI: patch-status, patch-check RE3_DIR, patch-split PATCH, doctor.
                --privacy MODE [FILE]      staged, message, history, pre-push, install-hooks.
                Auxiliary modules require their Python 3, PowerShell 7 or Bash runtime.
                """);
            return 0;
        }
        using var cancellation = new CancellationTokenSource();
        Console.CancelKeyPress += (_, e) => { e.Cancel = true; cancellation.Cancel(); };
        try
        {
            if(args.Length is 2 or 3 && args[0] is "--benchmark-inventory" or "--benchmark-align-quest")
            {
                var benchmarkMode=args[0];var benchmarkDestination=args[1];
                var assetSettings=args.Length==3 ? (JsonSerializer.Deserialize<RunRequest>(File.ReadAllText(args[2]))??throw new InvalidDataException("Invalid benchmark settings request.")).Settings : new SettingsStore().Load();
                assetSettings.Validate();using var assetLog=new PrivateLog();assetLog.Line+=Console.WriteLine;
                var assetRunner=new CommandRunner(assetLog);
                var assetAdb=new Toolchain(assetSettings,assetRunner,assetLog).FindAdb() ?? throw new IOException("Configure ADB for local benchmark preparation.");
                var assetDevice=await QuestDevice.Connect(assetRunner,assetLog,assetAdb,null,cancellation.Token) ?? throw new IOException("Connect the personal Quest 3 device.");
                var reference=await BenchmarkAssets.Inventory(assetDevice,cancellation.Token);
                var assetPaths=PcvrPaths.From(assetSettings,PcvrWorkflow.HostTarget);assetPaths.Validate(assetSettings);
                if(benchmarkMode=="--benchmark-inventory") {
                    var destination=Path.GetFullPath(benchmarkDestination);Paths.NoLinks(destination);
                    if(Directory.Exists(destination) || File.Exists(destination))throw new IOException("Choose a new inventory output directory.");
                    var differences=BenchmarkAssets.Compare(reference,BenchmarkAssets.LocalInventory(assetPaths.Data));Directory.CreateDirectory(destination);
                    File.WriteAllText(Paths.Child(destination,"quest-inventory.json"),JsonSerializer.Serialize(reference,new JsonSerializerOptions{WriteIndented=true}));
                    File.WriteAllText(Paths.Child(destination,"differences.json"),JsonSerializer.Serialize(differences,new JsonSerializerOptions{WriteIndented=true}));
                    assetLog.Write($"Compared local asset inventories: {differences.Length} differences. No game assets or saves transferred.");
                } else {
                    var setup=await BenchmarkAssets.Prepare(assetSettings,benchmarkDestination,reference,(asset,path,token)=>BenchmarkAssets.CopyFromDevice(assetDevice,asset,path,token),cancellation.Token);
                    assetLog.Write($"Prepared isolated benchmark data: {setup.LocalCopies} local copies, {setup.DeviceCopies} verified headset copies. Existing data and saves preserved.");
                }
                return 0;
            }
            if(args is ["--benchmark-collect",var benchmarkOutput])
            {
                var benchmarkSettings=new SettingsStore().Load();using var log=new PrivateLog();log.Line+=Console.WriteLine;
                var runner=new CommandRunner(log);
                var adb=new Toolchain(benchmarkSettings,runner,log).FindAdb() ?? throw new IOException("Configure ADB to collect local Quest diagnostics.");
                var device=await QuestDevice.Connect(runner,log,adb,null,cancellation.Token) ?? throw new IOException("Connect the personal Quest 3 device.");
                await BenchmarkTransfer.Collect(device,benchmarkOutput,log,cancellation.Token);return 0;
            }
            if(args is ["--benchmark-compare",var leftRun,var rightRun])
            {
                var comparison=BenchmarkReports.Compare(leftRun,rightRun);
                Console.WriteLine(JsonSerializer.Serialize(comparison,new JsonSerializerOptions { WriteIndented=true }));
                return comparison.WorkloadMatched?0:2;
            }
            if (args is ["--prepare-windows-data", var retailSource, var dataOutput])
            {
                Workflows.PrepareWindowsData(ManagerSettings.FindRepository(), Path.GetFullPath(retailSource),
                    Path.GetFullPath(dataOutput), cancellation.Token);
                Console.WriteLine("Windows game data prepared locally; original files and saves preserved.");
                return 0;
            }
            if (args is ["--assemble", var re3Source, var outputDirectory])
            {
                using var log = new PrivateLog(); log.Line += Console.WriteLine;
                var runner = new CommandRunner(log);
                var git = Paths.FindExecutable("git") ?? throw new IOException("Git is required for source assembly.");
                var source = Path.GetFullPath(re3Source);
                var head = await runner.Run(git, ["-C", source, "rev-parse", "HEAD"], showOutput: false, token: cancellation.Token);
                var changes = await runner.Run(git, ["-C", source, "status", "--porcelain"], showOutput: false, token: cancellation.Token);
                if (head.Output.Trim() != Toolchain.Re3Commit || changes.Output.Trim().Length != 0)
                    throw new IOException("Source assembly requires the clean pinned public re3 checkout. Existing sources were not changed.");
                await Workflows.Assemble(ManagerSettings.FindRepository(), Path.GetFullPath(re3Source),
                    Path.GetFullPath(outputDirectory), git, runner, log, cancellation.Token);
                log.Write("Source assembly complete. No game data or device access.");
                return 0;
            }
            if (args is ["--list-tools"])
            {
                foreach (var tool in AuxiliaryTools.Catalog) Console.WriteLine(tool.Category + "  " + tool.Path);
                return 0;
            }
            if (args.Length >= 2 && args[0] is "--tool" or "--vehicle-bridge")
            {
                var toolSettings = new SettingsStore().Load();
                using var log = new PrivateLog(); log.Line += Console.WriteLine;
                var host = new AuxiliaryTools(toolSettings, new CommandRunner(log), log);
                if (args[0] == "--vehicle-bridge") await host.Bridge(args.Skip(1).ToArray(), cancellation.Token);
                else await host.Run(args[1], args.Skip(args.ElementAtOrDefault(2) == "--" ? 3 : 2).ToArray(), cancellation.Token);
                return 0;
            }
            if (args is ["--run", var name, var file] && Enum.TryParse<ManagerAction>(name, true, out var action))
            {
                var request = JsonSerializer.Deserialize<RunRequest>(File.ReadAllText(file)) ?? throw new InvalidDataException("Invalid action request.");
                using var log = new PrivateLog(); log.Line += Console.WriteLine;
                await new Workflows(request.Settings, new CommandRunner(log), log).Perform(action, request.Options, cancellation.Token);
                return 0;
            }
            if (args is ["--update-build", var requestFile])
            {
                var request = JsonSerializer.Deserialize<RunRequest>(File.ReadAllText(requestFile)) ?? throw new InvalidDataException("Invalid update request.");
                request.Settings.Validate();
                using var log = new PrivateLog(); log.Line += Console.WriteLine;
                await new Workflows(request.Settings, new CommandRunner(log), log).Build(request.Options, true, cancellation.Token);
                return 0;
            }
            var page = 0;
            SaveTransferDirection? saveDirection = null;
            if (args is ["--ui-check", _, var checkPage] && (!int.TryParse(checkPage, out page) || page is < 0 or > ManagerUi.LastPage)) throw new ArgumentException("Invalid check page.");
            if (args is ["--page", var pageName])
            {
                if ((pageName.Equals(nameof(SaveTransferDirection.PcToQuest), StringComparison.OrdinalIgnoreCase) || pageName.Equals(nameof(SaveTransferDirection.QuestToPc), StringComparison.OrdinalIgnoreCase)) && Enum.TryParse<SaveTransferDirection>(pageName, true, out var direction))
                { page = (int)ManagerAction.TransferSave; saveDirection = direction; }
                else page = pageName.Equals("Settings", StringComparison.OrdinalIgnoreCase) ? ManagerUi.SettingsPage : pageName.Equals("Tools", StringComparison.OrdinalIgnoreCase) ? ManagerUi.ToolsPage
                    : Enum.TryParse<ManagerAction>(pageName, true, out var parsedPage) && Enum.IsDefined(parsedPage) ? (int)parsedPage : throw new ArgumentException("Unknown page.");
            }
            var store = args is ["--settings", var directory] ? new SettingsStore(directory) : new SettingsStore();
            if (args.Length > 0 && args is not ["--settings", _] and not ["--page", _] and not ["--ui-check", _] and not ["--ui-check", _, _]) throw new ArgumentException("Unknown arguments. Use --help.");
            var settings = store.Load();
            if (saveDirection is { } preset)
            {
                settings.Actions.TryGetValue(ManagerAction.TransferSave, out var savedTransfer);
                settings.Actions[ManagerAction.TransferSave] = (savedTransfer ?? new ActionOptions()) with { SaveDirection = preset };
            }
            using var app = Application.Create().Init();
            using var ui = new ManagerUi(app, store, settings);
            ui.Initialize(page);
            if (args.Length >= 2 && args[0] == "--ui-check")
            {
                app.AddTimeout(TimeSpan.FromMilliseconds(800), () => { File.WriteAllText(args[1], app.ToString()); app.RequestStop(); return false; });
            }
            app.Run(ui.Window);
            return 0;
        }
        catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
        catch (Exception error)
        {
            using var log = new PrivateLog();
            Console.Error.WriteLine(log.Sanitize("Manager failed: " + error.Message));
            return 1;
        }
    }
}
