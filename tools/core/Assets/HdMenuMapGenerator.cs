namespace LibertyManager;

public sealed record HdMenuMapStatus(
    bool StockInstalled,
    bool UpstateInstalled,
    bool UpstateDataAvailable)
{
    public bool AllApplicableInstalled => StockInstalled && (!UpstateDataAvailable || UpstateInstalled);
    public bool AnyInstalled => StockInstalled || UpstateInstalled;
}

public sealed record HdMenuMapGenerationResult(
    IReadOnlyList<string> GeneratedFiles,
    HdMenuMapStatus Status,
    IReadOnlyList<string>? RebuiltBc7Variants = null);

/// <summary>
/// Optional local generator for AI-upscaled HD pause-menu / LovePad map TXDs
/// (2048x2048/tile for PCVR, 1024x1024/tile for Quest) using the embedded
/// generate-hd-menu-maps.py script, Python (Pillow + NumPy), and realesrgan-ncnn-vulkan.
/// </summary>
public static class HdMenuMapGenerator
{
    public const string ScriptResourceName = "LibertyManager.GenerateHdMenuMaps.py";
    public const string DefaultModel = "realesrgan-x4plus-anime";

    public const string PcvrStockRelative = "models/menu_map_pcvr.txd";
    public const string PcvrUpstateRelative = "models/menu_map_upstate_pcvr.txd";
    public const string QuestStockRelative = "models/menu_map_quest.txd";
    public const string QuestUpstateRelative = "models/menu_map_upstate_quest.txd";

    public static HdMenuMapStatus InspectPcvr(string dataRoot)
    {
        if (string.IsNullOrWhiteSpace(dataRoot) || !Directory.Exists(dataRoot))
            return new HdMenuMapStatus(false, false, false);

        var stock = File.Exists(Paths.Child(dataRoot, PcvrStockRelative));
        var upstate = File.Exists(Paths.Child(dataRoot, PcvrUpstateRelative));
        var upstateData = FindUpstateArchive(dataRoot) is not null;
        return new HdMenuMapStatus(stock, upstate, upstateData);
    }

    public static string? FindMenuTxd(string dataRoot)
    {
        if (string.IsNullOrWhiteSpace(dataRoot) || !Directory.Exists(dataRoot))
            return null;

        string[] candidates =
        [
            "variants/pc/models/menu.txd",
            "variants/xbox/models/menu.txd",
            "models/menu.txd"
        ];
        foreach (var rel in candidates)
        {
            var direct = Paths.Child(dataRoot, rel);
            if (File.Exists(direct))
                return direct;
            if (AssetVerification.FindCaseInsensitiveFile(dataRoot, rel) is { } found)
                return found;
        }
        return null;
    }

    public static (string DirPath, string ImgPath)? FindUpstateArchive(string dataRoot)
    {
        if (string.IsNullOrWhiteSpace(dataRoot) || !Directory.Exists(dataRoot))
            return null;

        var ulDir = Paths.Child(dataRoot, "mods/upstate-liberty/data/maps/UL/ul.dir");
        var ulImg = Paths.Child(dataRoot, "mods/upstate-liberty/data/maps/UL/ul.img");
        if (File.Exists(ulDir) && File.Exists(ulImg))
            return (ulDir, ulImg);
        return null;
    }

    public static string? FindRealEsrgan(string? explicitPath = null)
    {
        if (!string.IsNullOrWhiteSpace(explicitPath))
            return Paths.FindExecutable(explicitPath);

        return Paths.FindExecutable(OperatingSystem.IsWindows()
            ? "realesrgan-ncnn-vulkan.exe"
            : "realesrgan-ncnn-vulkan");
    }

    internal static async Task<string> FindPythonWithDepsAsync(
        ManagerSettings settings, ICommandRunner runner, CancellationToken token)
    {
        var candidates = new List<string>();
        if (string.IsNullOrWhiteSpace(settings.Python))
        {
            if (OperatingSystem.IsWindows())
                candidates.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Python/bin/python.exe"));
            candidates.Add("python3");
            candidates.Add("python");
        }
        else
        {
            candidates.Add(settings.Python);
        }

        var python = candidates
            .Select(Paths.FindExecutable)
            .FirstOrDefault(p => p is not null && !p.Contains("WindowsApps", StringComparison.OrdinalIgnoreCase));

        if (python is null)
            throw new IOException("Python 3.10+ with pillow and numpy is required to generate HD menu maps. Install Python or set its path in Settings.");

        var verCheck = await runner.Run(python, ["-c", "import sys; sys.exit(sys.version_info < (3, 10))"],
            check: false, showOutput: false, token: token);
        if (verCheck.ExitCode != 0)
            throw new IOException("Python 3.10 or newer is required to generate HD menu maps.");

        var depsCheck = await runner.Run(python, ["-c", "import PIL, numpy"],
            check: false, showOutput: false, token: token);
        if (depsCheck.ExitCode != 0)
            throw new IOException("HD menu map generation requires Python packages 'pillow' and 'numpy' (e.g., pip install pillow numpy).");

        return python;
    }

    internal static string ExtractScriptTo(string directory)
    {
        using var stream = typeof(HdMenuMapGenerator).Assembly.GetManifestResourceStream(ScriptResourceName)
            ?? throw new InvalidOperationException("Embedded HD menu map generator script is missing.");
        var scriptPath = Path.Combine(directory, "generate-hd-menu-maps.py");
        using var output = File.Create(scriptPath);
        stream.CopyTo(output);
        return scriptPath;
    }

    public static async Task<HdMenuMapGenerationResult> GenerateForPcvrAsync(
        ManagerSettings settings,
        GameTarget target,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        string? realesrganPath = null,
        string? modelName = null,
        string? customDataRoot = null,
        bool rebuildBc7IfPresent = true)
    {
        if (target is not (GameTarget.WindowsPcvr or GameTarget.LinuxPcvr))
            throw new PlatformNotSupportedException("PCVR HD menu map generation targets Windows PCVR or Linux PCVR.");

        PcvrMods.RequireStopped();
        var dataRoot = string.IsNullOrWhiteSpace(customDataRoot)
            ? PcvrPaths.From(settings, target).Data
            : Path.GetFullPath(customDataRoot);
        PcvrWorkflow.ValidatePreparedData(dataRoot);

        var menuTxd = FindMenuTxd(dataRoot)
            ?? throw new IOException($"Could not find models/menu.txd under {dataRoot}. Install a complete PC or Original Xbox variant first.");

        var upstate = FindUpstateArchive(dataRoot);
        var stagingRoot = Path.Combine(Path.GetTempPath(), "lcvr-hd-maps-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stagingRoot);
        try
        {
            var generated = await GenerateToDirectoryAsync(
                settings, menuTxd, stagingRoot, runner, log, token,
                realesrganPath: realesrganPath,
                modelName: modelName,
                ulDirPath: upstate?.DirPath,
                ulImgPath: upstate?.ImgPath,
                targetMode: "pcvr");

            var modelsDir = Paths.Child(dataRoot, "models");
            Directory.CreateDirectory(modelsDir);

            var installed = new List<string>();
            foreach (var fileName in new[] { "menu_map_pcvr.txd", "menu_map_upstate_pcvr.txd" })
            {
                var staged = Path.Combine(stagingRoot, fileName);
                if (!File.Exists(staged)) continue;
                var destination = Path.Combine(modelsDir, fileName);
                var tempDest = destination + ".tmp-" + Guid.NewGuid().ToString("N");
                File.Copy(staged, tempDest, overwrite: true);
                File.Move(tempDest, destination, overwrite: true);
                installed.Add(destination);
                log.Write($"Installed HD pause map: {destination}");
            }

            if (installed.Count == 0)
                throw new IOException("HD menu map generator did not produce any PCVR map TXD files.");

            var rebuiltBc7 = new List<string>();
            if (rebuildBc7IfPresent)
            {
                foreach (var variantId in new[] { "pc", "xbox" })
                {
                    var variantDir = Paths.Child(dataRoot, "variants/" + variantId);
                    if (!File.Exists(Paths.Child(variantDir, Bc7TextureCache.FileName)))
                        continue;
                    log.Write($"Refreshing PCVR BC7 texture cache for '{variantId}' variant to include HD pause map textures...");
                    await VariantInstaller.BuildBc7ForInstalledVariantAsync(dataRoot, variantId, log, token);
                    rebuiltBc7.Add(variantId);
                }
            }

            return new HdMenuMapGenerationResult(installed, InspectPcvr(dataRoot), rebuiltBc7);
        }
        finally
        {
            try { if (Directory.Exists(stagingRoot)) Directory.Delete(stagingRoot, recursive: true); } catch (IOException) { }
        }
    }

    public static async Task<HdMenuMapGenerationResult> GenerateForQuestAsync(
        ManagerSettings settings,
        QuestDevice device,
        string activeVariantId,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        string? realesrganPath = null,
        string? modelName = null,
        bool rebuildAstcIfPresent = true)
    {
        var normalizedVariant = activeVariantId.Equals("xbox", StringComparison.OrdinalIgnoreCase) ? "xbox" : "pc";
        await device.Run(["shell", "am", "force-stop", QuestDevice.Package], token);

        var stagingRoot = Path.Combine(Path.GetTempPath(), "lcvr-quest-hd-maps-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stagingRoot);
        try
        {
            string? localPcvrData = null;
            try { localPcvrData = PcvrPaths.From(settings, PcvrWorkflow.HostTarget).Data; }
            catch (Exception) { }

            // Resolve base menu.txd: prefer local PCVR/staged copy, otherwise pull from headset.
            var menuTxd = localPcvrData is not null ? FindMenuTxd(localPcvrData) : null;
            if (menuTxd is null)
            {
                var pulledMenu = Path.Combine(stagingRoot, "menu.txd");
                string[] remoteCandidates =
                [
                    $"{QuestDevice.GameData}/variants/{normalizedVariant}/models/menu.txd",
                    $"{QuestDevice.GameData}/variants/pc/models/menu.txd",
                    $"{QuestDevice.GameData}/variants/xbox/models/menu.txd",
                    $"{QuestDevice.GameData}/models/menu.txd"
                ];
                foreach (var remote in remoteCandidates.Distinct(StringComparer.Ordinal))
                {
                    var pull = await device.Run(["pull", remote, pulledMenu], token, check: false);
                    if (pull.ExitCode == 0 && File.Exists(pulledMenu) && new FileInfo(pulledMenu).Length > 0)
                    {
                        menuTxd = pulledMenu;
                        break;
                    }
                }
            }
            if (menuTxd is null)
                throw new IOException("Could not find models/menu.txd locally or on the connected headset. Install a complete PC or Original Xbox variant first.");

            // Check whether Upstate Liberty is installed on the headset; if so, resolve ul.dir / ul.img.
            var upstateStatus = await new CuratedMods(settings, runner, log).Status(device, CuratedMods.Upstate, token);
            (string DirPath, string ImgPath)? upstate = null;
            if (upstateStatus.Installed)
            {
                if (localPcvrData is not null)
                    upstate = FindUpstateArchive(localPcvrData);
                if (upstate is null)
                {
                    var ulDir = Path.Combine(stagingRoot, "ul.dir");
                    var ulImg = Path.Combine(stagingRoot, "ul.img");
                    var remoteBase = $"{QuestDevice.GameData}/mods/{CuratedMods.Upstate.Id}/data/maps/UL";
                    var p1 = await device.Run(["pull", $"{remoteBase}/ul.dir", ulDir], token, check: false);
                    var p2 = await device.Run(["pull", $"{remoteBase}/ul.img", ulImg], token, check: false);
                    if (p1.ExitCode == 0 && p2.ExitCode == 0 && File.Exists(ulDir) && File.Exists(ulImg))
                        upstate = (ulDir, ulImg);
                }
            }

            var outputDir = Path.Combine(stagingRoot, "out");
            Directory.CreateDirectory(outputDir);
            _ = await GenerateToDirectoryAsync(
                settings, menuTxd, outputDir, runner, log, token,
                realesrganPath: realesrganPath,
                modelName: modelName,
                ulDirPath: upstate?.DirPath,
                ulImgPath: upstate?.ImgPath,
                targetMode: "quest");

            await device.Run(["shell", "content", "call", "--uri", QuestDevice.SaveUri, "--method", "mkdir", "--arg", QuestDevice.Quote("models")], token);

            var installed = new List<string>();
            foreach (var fileName in new[] { "menu_map_quest.txd", "menu_map_upstate_quest.txd" })
            {
                var staged = Path.Combine(outputDir, fileName);
                if (!File.Exists(staged)) continue;
                var remoteDest = $"{QuestDevice.GameData}/models/{fileName}";
                await device.Push(staged, remoteDest, token, Digests.Sha256(staged));
                installed.Add(remoteDest);
                log.Write($"Installed standalone HD pause map on headset: {remoteDest}");
            }

            if (installed.Count == 0)
                throw new IOException("HD menu map generator did not produce any standalone Quest map TXD files.");

            var rebuiltAstc = new List<string>();
            if (rebuildAstcIfPresent)
            {
                var checkAstc = await device.Shell(
                    "test -f " + QuestDevice.Quote($"{QuestDevice.GameData}/variants/{normalizedVariant}/{PreLaunchAssets.AstcCacheFileName}") + " && echo HAS_ASTC",
                    token, check: false);
                if (checkAstc.StandardOutput.Contains("HAS_ASTC", StringComparison.Ordinal))
                {
                    log.Write($"Refreshing standalone ASTC texture cache for '{normalizedVariant}' variant to include HD pause map textures...");
                    await VariantInstaller.BuildAndDeployAstcForHeadsetVariantAsync(
                        settings, device, normalizedVariant, runner, log, token, extraRoots: [outputDir]);
                    rebuiltAstc.Add(normalizedVariant);
                }
            }

            var finalState = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, token);
            return new HdMenuMapGenerationResult(
                installed,
                finalState.HdMenuMaps ?? new HdMenuMapStatus(true, installed.Any(p => p.Contains("upstate", StringComparison.OrdinalIgnoreCase)), upstateStatus.Installed),
                rebuiltAstc);
        }
        finally
        {
            try { if (Directory.Exists(stagingRoot)) Directory.Delete(stagingRoot, recursive: true); } catch (IOException) { }
        }
    }

    public static async Task<IReadOnlyList<string>> GenerateToDirectoryAsync(
        ManagerSettings settings,
        string menuTxdPath,
        string outputDirectory,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        string? realesrganPath = null,
        string? modelName = null,
        string? ulDirPath = null,
        string? ulImgPath = null,
        string targetMode = "all")
    {
        if (!File.Exists(menuTxdPath))
            throw new IOException("Base menu.txd was not found: " + menuTxdPath);

        var esrgan = FindRealEsrgan(realesrganPath)
            ?? throw new IOException("realesrgan-ncnn-vulkan was not found on PATH. Install realesrgan-ncnn-vulkan or pass --realesrgan <path>.");

        var python = await FindPythonWithDepsAsync(settings, runner, token);
        var model = string.IsNullOrWhiteSpace(modelName) ? DefaultModel : modelName.Trim();

        Directory.CreateDirectory(outputDirectory);
        var scriptDir = Path.Combine(Path.GetTempPath(), "lcvr-hd-map-script-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(scriptDir);
        try
        {
            var scriptPath = ExtractScriptTo(scriptDir);
            var normalizedTarget = targetMode is "pcvr" or "quest" ? targetMode : "all";
            var args = new List<string>
            {
                scriptPath,
                "--menu-txd", Path.GetFullPath(menuTxdPath),
                "--realesrgan", esrgan,
                "--model", model,
                "--output-dir", Path.GetFullPath(outputDirectory),
                "--target", normalizedTarget
            };
            if (!string.IsNullOrWhiteSpace(ulDirPath) && !string.IsNullOrWhiteSpace(ulImgPath) &&
                File.Exists(ulDirPath) && File.Exists(ulImgPath))
            {
                args.Add("--ul-dir");
                args.Add(Path.GetFullPath(ulDirPath));
                args.Add("--ul-img");
                args.Add(Path.GetFullPath(ulImgPath));
            }

            var targetLabel = normalizedTarget switch
            {
                "pcvr" => "PCVR 2048×2048",
                "quest" => "Standalone 1024×1024",
                _ => "PCVR + Standalone"
            };
            log.Write($"Generating {targetLabel} HD pause-menu map TXDs ({(args.Contains("--ul-dir") ? "Stock + Upstate Liberty" : "Stock Liberty City")}) using {Path.GetFileName(esrgan)} ({model})...");
            await runner.Run(python, args, check: true, showOutput: true, token: token);

            var outputs = new List<string>();
            foreach (var name in new[] { "menu_map_quest.txd", "menu_map_pcvr.txd", "menu_map_upstate_quest.txd", "menu_map_upstate_pcvr.txd" })
            {
                var path = Path.Combine(outputDirectory, name);
                if (File.Exists(path)) outputs.Add(path);
            }
            return outputs;
        }
        finally
        {
            try { if (Directory.Exists(scriptDir)) Directory.Delete(scriptDir, recursive: true); } catch (IOException) { }
        }
    }
}
