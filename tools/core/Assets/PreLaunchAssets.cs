using System.Globalization;
using System.Text;

namespace LibertyManager;

public sealed record AssetVariantStatus(
    bool PcInstalled,
    bool PcLegacy,
    bool XboxInstalled,
    string? ActiveVariant,
    int RequestedModelSet,
    string SettingsPath)
{
    public bool AnyInstalled => PcInstalled || XboxInstalled;
    public bool BothInstalled => PcInstalled && XboxInstalled;

    public string ActiveDisplayName => ActiveVariant switch
    {
        "pc" => "PC Classic",
        "xbox" => "Original Xbox",
        _ => "Not installed"
    };

    public string InstalledSummary => (PcInstalled, XboxInstalled) switch
    {
        (true, true) => "PC Classic & Original Xbox installed",
        (true, false) => PcLegacy ? "PC Classic (legacy) installed" : "PC Classic installed",
        (false, true) => "Original Xbox installed",
        _ => "No complete base variant installed"
    };
}

public sealed record TriPackConfig(
    bool Installed,
    bool EngineSupported,
    int Batch,
    bool InstallDefaultsMarker,
    bool Vehicles,
    bool PoliceBeta,
    int PatriotLivery,
    int CubanLivery,
    int VehicleData,
    bool HudRadar,
    bool Weapons,
    bool Fonts,
    bool Particles,
    bool Claude)
{
    public static readonly string[] PoliceChoices = ["Release", "Beta"];
    public static readonly string[] PatriotLiveryChoices = ["Default", "Paint 1", "Paint 2", "Paint 3", "Paint 4", "Paint 5"];
    public static readonly string[] CubanLiveryChoices = ["GTA III", "Vice City"];
    public static readonly string[] VehicleDataChoices = ["Classic", "Tri-Pack"];

    public bool VehiclesAvailable => Installed && Batch >= 1;
    public bool PoliceAvailable => Installed && Batch >= 10;
    public bool HudAvailable => Installed && Batch >= 11;
    public bool WeaponsAvailable => Installed && Batch >= 12;
    public bool VehicleOptionsAvailable => Installed && Batch >= 13;
    public bool FontsAvailable => Installed && Batch >= 14;
    public bool ParticlesAvailable => Installed && Batch >= 15;
    public bool ClaudeAvailable => Installed && Batch >= 16;

    public int ActivePackCount =>
        (VehiclesAvailable && Vehicles ? 1 : 0) +
        (HudAvailable && HudRadar ? 1 : 0) +
        (WeaponsAvailable && Weapons ? 1 : 0) +
        (FontsAvailable && Fonts ? 1 : 0) +
        (ParticlesAvailable && Particles ? 1 : 0) +
        (ClaudeAvailable && Claude ? 1 : 0);

    public int AvailablePackCount =>
        (VehiclesAvailable ? 1 : 0) +
        (HudAvailable ? 1 : 0) +
        (WeaponsAvailable ? 1 : 0) +
        (FontsAvailable ? 1 : 0) +
        (ParticlesAvailable ? 1 : 0) +
        (ClaudeAvailable ? 1 : 0);

    public static TriPackConfig NotInstalled(bool engineSupported) => new(
        Installed: false,
        EngineSupported: engineSupported,
        Batch: 0,
        InstallDefaultsMarker: false,
        Vehicles: false,
        PoliceBeta: false,
        PatriotLivery: 0,
        CubanLivery: 0,
        VehicleData: 0,
        HudRadar: false,
        Weapons: false,
        Fonts: false,
        Particles: false,
        Claude: false);
}

public sealed record PcvrAssetState(
    PcvrPaths Paths,
    bool DataPrepared,
    AssetVariantStatus Variants,
    ModStatus? Upstate,
    TriPackConfig TriPack,
    bool PcBc7Available = false,
    bool XboxBc7Available = false,
    bool Bc7Requested = true,
    HdMenuMapStatus? HdMenuMaps = null)
{
    public bool Bc7AvailableForActive =>
        Variants.ActiveVariant == "xbox" ? XboxBc7Available :
        Variants.ActiveVariant == "pc" && PcBc7Available;
}

public sealed record HeadsetAssetState(
    string Model,
    InstalledApkVersion? InstalledApk,
    AssetVariantStatus Variants,
    ModStatus Upstate,
    bool PcAstcAvailable,
    bool XboxAstcAvailable,
    bool AstcRequested,
    HdMenuMapStatus? HdMenuMaps = null)
{
    public bool AstcAvailableForActive =>
        Variants.ActiveVariant == "xbox" ? XboxAstcAvailable :
        Variants.ActiveVariant == "pc" && PcAstcAvailable;
}

/// <summary>
/// Pre-launch asset validation and configuration for PCVR (Windows/Linux) and standalone headsets.
/// Reads and updates [VR] keys in vr_settings.ini without disturbing unrelated settings or comments.
/// </summary>
public static class PreLaunchAssets
{
    public const string VrSettingsFile = "vr_settings.ini";
    public const string RemoteVrSettings = QuestDevice.GameData + "/" + VrSettingsFile;
    public const string AstcCacheFileName = "texture-cache-astc.bin";
    public const string Bc7CacheFileName = Bc7TextureCache.FileName;
    private const string TriPackCapability = "tri-pack-iii/1";

    public static PcvrPaths ResolvePcvrPaths(ManagerSettings settings, GameTarget target, string? selectedBuildDirectory = null)
    {
        var paths = PcvrPaths.From(settings, target);
        if (!string.IsNullOrWhiteSpace(selectedBuildDirectory) && Directory.Exists(selectedBuildDirectory))
        {
            try
            {
                if (File.Exists(Paths.Child(selectedBuildDirectory, PcvrBuilds.Config)))
                {
                    var (data, user) = PcvrBuilds.ReadPaths(selectedBuildDirectory);
                    return new PcvrPaths(selectedBuildDirectory, data, user, target);
                }
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                // Fall back to default target layout when a build directory is incomplete.
            }
        }
        return paths;
    }

    public static string ResolvePcvrSettingsPath(PcvrPaths paths)
    {
        var isPortable = Directory.Exists(paths.Install) && File.Exists(Paths.Child(paths.Install, ".portable-pcvr"));
        return isPortable
            ? Paths.Child(paths.User, "configs/" + VrSettingsFile)
            : Paths.Child(paths.Data, VrSettingsFile);
    }

    public static PcvrAssetState InspectPcvr(ManagerSettings settings, GameTarget target, string? selectedBuildDirectory = null)
    {
        var paths = ResolvePcvrPaths(settings, target, selectedBuildDirectory);
        var settingsPath = ResolvePcvrSettingsPath(paths);
        var dataPrepared = Directory.Exists(paths.Data) && File.Exists(Paths.Child(paths.Data, ".libertyvr-pcvr-data"));

        var pcManaged = Directory.Exists(paths.Data) && IsCompleteLocalVariant(paths.Data, "pc");
        var pcLegacy = !pcManaged && Directory.Exists(paths.Data) && IsLegacyLocalPc(paths.Data);
        var pcInstalled = pcManaged || pcLegacy;
        var xboxInstalled = Directory.Exists(paths.Data) && IsCompleteLocalVariant(paths.Data, "xbox");

        var iniText = TryReadLocalFile(settingsPath) ?? "";
        var vrValues = ReadVrSection(iniText);
        var requestedModelSet = ParseModelSet(vrValues);
        var activeVariant = ResolveActiveVariant(pcInstalled, xboxInstalled, requestedModelSet);
        var variants = new AssetVariantStatus(pcInstalled, pcLegacy, xboxInstalled, activeVariant, requestedModelSet, settingsPath);

        ModStatus? upstate = null;
        if (dataPrepared)
        {
            try { upstate = PcvrMods.Status(paths, CuratedMods.Upstate); }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { }
        }

        var triPack = InspectLocalTriPack(paths, vrValues);
        var pcBc7 = Directory.Exists(paths.Data) && (
            File.Exists(Paths.Child(paths.Data, "variants/pc/" + Bc7CacheFileName)) ||
            (pcLegacy && File.Exists(Paths.Child(paths.Data, Bc7CacheFileName))));
        var xboxBc7 = Directory.Exists(paths.Data) &&
            File.Exists(Paths.Child(paths.Data, "variants/xbox/" + Bc7CacheFileName));
        var bc7Requested = !vrValues.TryGetValue("Bc7Textures", out var bc7Val) || bc7Val != "0";
        var hdMenuMaps = dataPrepared ? HdMenuMapGenerator.InspectPcvr(paths.Data) : null;
        return new PcvrAssetState(paths, dataPrepared, variants, upstate, triPack, pcBc7, xboxBc7, bc7Requested, hdMenuMaps);
    }

    public static void SetPcvrBc7(PcvrPaths paths, bool enable)
    {
        PcvrMods.RequireStopped();
        var settingsPath = ResolvePcvrSettingsPath(paths);
        UpdateLocalVrKeys(settingsPath, new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["Bc7Textures"] = enable ? "1" : "0"
        });
    }

    public static void SetPcvrVariant(PcvrPaths paths, string variant)
    {
        var normalized = NormalizeVariant(variant);
        PcvrMods.RequireStopped();
        var pcAvailable = IsCompleteLocalVariant(paths.Data, "pc") || IsLegacyLocalPc(paths.Data);
        var xboxAvailable = IsCompleteLocalVariant(paths.Data, "xbox");
        if (normalized == "pc" && !pcAvailable)
            throw new IOException("PC Classic variant is not installed in the active PCVR data directory.");
        if (normalized == "xbox" && !xboxAvailable)
            throw new IOException("Original Xbox variant is not installed in the active PCVR data directory.");

        var settingsPath = ResolvePcvrSettingsPath(paths);
        UpdateLocalVrKeys(settingsPath, new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["ModelSet"] = normalized == "xbox" ? "1" : "0"
        });
    }

    public static void SavePcvrTriPack(PcvrPaths paths, TriPackConfig config)
    {
        if (paths.Target is not (GameTarget.WindowsPcvr or GameTarget.LinuxPcvr))
            throw new PlatformNotSupportedException("Tri-Pack III settings apply to PCVR.");
        PcvrMods.RequireStopped();
        if (!TryReadTriPackBatch(paths.Data, out _))
            throw new IOException("Tri-Pack III is not installed in the active PCVR data directory.");

        var settingsPath = ResolvePcvrSettingsPath(paths);
        var updates = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["TriPackVehicles"] = config.Vehicles ? "1" : "0",
            ["TriPackPoliceBeta"] = config.PoliceBeta ? "1" : "0",
            ["TriPackPatriotLivery"] = Math.Clamp(config.PatriotLivery, 0, TriPackConfig.PatriotLiveryChoices.Length - 1).ToString(CultureInfo.InvariantCulture),
            ["TriPackCubanLivery"] = Math.Clamp(config.CubanLivery, 0, TriPackConfig.CubanLiveryChoices.Length - 1).ToString(CultureInfo.InvariantCulture),
            ["TriPackVehicleData"] = Math.Clamp(config.VehicleData, 0, TriPackConfig.VehicleDataChoices.Length - 1).ToString(CultureInfo.InvariantCulture),
            ["TriPackHudRadar"] = config.HudRadar ? "1" : "0",
            ["TriPackWeapons"] = config.Weapons ? "1" : "0",
            ["TriPackFonts"] = config.Fonts ? "1" : "0",
            ["TriPackParticles"] = config.Particles ? "1" : "0",
            ["TriPackClaude"] = config.Claude ? "1" : "0"
        };
        UpdateLocalVrKeys(settingsPath, updates);
    }

    public static ModStatus SetPcvrUpstate(PcvrPaths paths, bool enable, CancellationToken token) =>
        PcvrMods.Change(paths, CuratedMods.Upstate, enable ? ModOperation.Enable : ModOperation.Disable, token);

    public static async Task<HeadsetAssetState> InspectHeadsetAsync(
        QuestDevice device,
        ManagerSettings settings,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        var installedApk = await device.GetInstalledApkVersionAsync(token);

        var probeScript = BuildHeadsetVariantProbeScript();
        var probe = await device.Shell(probeScript, token, check: false);
        var flags = probe.StandardOutput
            .Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries)
            .ToHashSet(StringComparer.Ordinal);

        var pcManaged = flags.Contains("PC_VARIANT");
        var pcLegacy = !pcManaged && flags.Contains("PC_LEGACY");
        var pcInstalled = pcManaged || pcLegacy;
        var xboxInstalled = flags.Contains("XBOX_VARIANT");
        var pcAstc = flags.Contains("PC_ASTC");
        var xboxAstc = flags.Contains("XBOX_ASTC");

        var iniText = await device.TryReadRemoteFile(RemoteVrSettings, token) ?? "";
        var vrValues = ReadVrSection(iniText);
        var requestedModelSet = ParseModelSet(vrValues);
        var activeVariant = ResolveActiveVariant(pcInstalled, xboxInstalled, requestedModelSet);
        var astcRequested = ReadBool(vrValues, "AstcTextures", defaultValue: true);

        var upstate = await new CuratedMods(settings, runner, log).Status(device, CuratedMods.Upstate, token);
        var variants = new AssetVariantStatus(pcInstalled, pcLegacy, xboxInstalled, activeVariant, requestedModelSet, RemoteVrSettings);
        var hdMenuMaps = new HdMenuMapStatus(
            StockInstalled: flags.Contains("HD_MAP_STOCK"),
            UpstateInstalled: flags.Contains("HD_MAP_UPSTATE"),
            UpstateDataAvailable: upstate.Installed);

        return new HeadsetAssetState(
            Model: device.Model,
            InstalledApk: installedApk,
            Variants: variants,
            Upstate: upstate,
            PcAstcAvailable: pcAstc,
            XboxAstcAvailable: xboxAstc,
            AstcRequested: astcRequested,
            HdMenuMaps: hdMenuMaps);
    }

    public static async Task SetHeadsetVariantAsync(QuestDevice device, string variant, CancellationToken token)
    {
        var normalized = NormalizeVariant(variant);
        await UpdateHeadsetVrKeysAsync(device, new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["ModelSet"] = normalized == "xbox" ? "1" : "0"
        }, token);
    }

    public static async Task SetHeadsetAstcAsync(QuestDevice device, bool enableAstc, CancellationToken token)
    {
        await UpdateHeadsetVrKeysAsync(device, new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase)
        {
            ["AstcTextures"] = enableAstc ? "1" : "0"
        }, token);
    }

    public static async Task<ModStatus> SetHeadsetUpstateAsync(
        QuestDevice device,
        ManagerSettings settings,
        ICommandRunner runner,
        PrivateLog log,
        bool enable,
        CancellationToken token)
    {
        return await new CuratedMods(settings, runner, log)
            .Change(device, CuratedMods.Upstate, enable ? ModOperation.Enable : ModOperation.Disable, token);
    }

    private static async Task UpdateHeadsetVrKeysAsync(
        QuestDevice device,
        IReadOnlyDictionary<string, string> updates,
        CancellationToken token)
    {
        var installed = await device.Run(["shell", "pm", "path", QuestDevice.Package], token);
        if (!installed.Output.Contains("package:", StringComparison.Ordinal))
            throw new IOException("Install Liberty City VR on the headset first.");
        await device.Run(["shell", "am", "force-stop", QuestDevice.Package], token);

        var existing = await device.TryReadRemoteFile(RemoteVrSettings, token) ?? "";
        var updated = UpdateVrKeysInText(existing, updates);

        var tempLocal = Path.Combine(Path.GetTempPath(), "lcvr-vr-settings-" + Guid.NewGuid().ToString("N") + ".ini");
        var remoteTemp = QuestDevice.GameData + "/.vr_settings.tmp-" + Guid.NewGuid().ToString("N");
        try
        {
            await File.WriteAllTextAsync(tempLocal, updated, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false), token);
            await device.Shell(
                "set -e; " +
                "if [ -L " + QuestDevice.Quote(QuestDevice.GameData) + " ] || [ -L " + QuestDevice.Quote(RemoteVrSettings) + " ]; then exit 1; fi; " +
                "mkdir -p " + QuestDevice.Quote(QuestDevice.GameData),
                token);
            await device.Push(tempLocal, remoteTemp, token);
            await device.Shell("set -e; mv " + QuestDevice.Quote(remoteTemp) + " " + QuestDevice.Quote(RemoteVrSettings), token);
        }
        finally
        {
            if (File.Exists(tempLocal))
            {
                try { File.Delete(tempLocal); } catch (IOException) { }
            }
            using var cleanup = new CancellationTokenSource(TimeSpan.FromSeconds(5));
            try { await device.Shell("rm -f " + QuestDevice.Quote(remoteTemp), cleanup.Token, check: false); }
            catch (Exception ex) when (ex is IOException or OperationCanceledException) { }
        }
    }

    internal static string BuildHeadsetVariantProbeScript()
    {
        var gd = QuestDevice.Quote(QuestDevice.GameData);
        var pcInfo = QuestDevice.Quote(QuestDevice.GameData + "/variants/pc/" + VariantInstaller.Marker);
        var xboxInfo = QuestDevice.Quote(QuestDevice.GameData + "/variants/xbox/" + VariantInstaller.Marker);
        var pcImg = QuestDevice.Quote(QuestDevice.GameData + "/variants/pc/models/gta3.img");
        var pcScm = QuestDevice.Quote(QuestDevice.GameData + "/variants/pc/data/main.scm");
        var xboxImg = QuestDevice.Quote(QuestDevice.GameData + "/variants/xbox/models/gta3.img");
        var xboxScm = QuestDevice.Quote(QuestDevice.GameData + "/variants/xbox/data/main.scm");
        var legacyImg = QuestDevice.Quote(QuestDevice.GameData + "/models/gta3.img");
        var legacyScm = QuestDevice.Quote(QuestDevice.GameData + "/data/main.scm");
        var pcAstc = QuestDevice.Quote(QuestDevice.GameData + "/variants/pc/" + AstcCacheFileName);
        var xboxAstc = QuestDevice.Quote(QuestDevice.GameData + "/variants/xbox/" + AstcCacheFileName);
        var hdStock = QuestDevice.Quote(QuestDevice.GameData + "/" + HdMenuMapGenerator.QuestStockRelative);
        var hdUpstate = QuestDevice.Quote(QuestDevice.GameData + "/" + HdMenuMapGenerator.QuestUpstateRelative);

        return
            "if [ -L " + gd + " ]; then exit 1; fi; " +
            "if [ ! -L " + pcInfo + " ] && [ -f " + pcInfo + " ] && [ -f " + pcImg + " ] && [ -f " + pcScm + " ] && " +
            "head -n 1 " + pcInfo + " | tr -d '\\r' | grep -qxF 'LCVR_VARIANT_PC_1'; then echo PC_VARIANT; fi; " +
            "if [ ! -L " + xboxInfo + " ] && [ -f " + xboxInfo + " ] && [ -f " + xboxImg + " ] && [ -f " + xboxScm + " ] && " +
            "head -n 1 " + xboxInfo + " | tr -d '\\r' | grep -qxF 'LCVR_VARIANT_XBOX_1'; then echo XBOX_VARIANT; fi; " +
            "if [ -f " + legacyImg + " ] && [ -f " + legacyScm + " ]; then echo PC_LEGACY; fi; " +
            "if [ -f " + pcAstc + " ]; then echo PC_ASTC; fi; " +
            "if [ -f " + xboxAstc + " ]; then echo XBOX_ASTC; fi; " +
            "if [ -f " + hdStock + " ]; then echo HD_MAP_STOCK; fi; " +
            "if [ -f " + hdUpstate + " ]; then echo HD_MAP_UPSTATE; fi; true";
    }

    internal static bool IsCompleteLocalVariant(string dataRoot, string id)
    {
        try
        {
            var baseDir = Paths.Child(dataRoot, "variants/" + id);
            if (!Directory.Exists(baseDir)) return false;
            Paths.NoLinks(dataRoot);
            Paths.NoLinks(Paths.Child(dataRoot, "variants"));
            Paths.NoLinks(baseDir);

            var marker = Paths.Child(baseDir, VariantInstaller.Marker);
            if (!File.Exists(marker)) return false;
            var expectedHeader = VariantInstaller.Identity(id);
            var listed = new HashSet<string>(StringComparer.Ordinal);
            using var reader = new StreamReader(marker);
            var header = reader.ReadLine()?.TrimEnd('\r');
            if (!string.Equals(header, expectedHeader, StringComparison.Ordinal)) return false;

            var count = 0;
            while (reader.ReadLine() is { } rawLine)
            {
                var line = rawLine.TrimEnd('\r');
                var tab = line.IndexOf('\t');
                if (tab <= 0) return false;
                if (!long.TryParse(line[..tab], NumberStyles.None, CultureInfo.InvariantCulture, out var expectedBytes))
                    return false;
                var rel = line[(tab + 1)..];
                if (string.IsNullOrEmpty(rel) || rel.StartsWith('/') || rel.Contains('\\') || rel.Contains(':') || rel.Contains("..", StringComparison.Ordinal))
                    return false;
                if (!listed.Add(rel) || ++count > 20000) return false;
                var filePath = Paths.Child(baseDir, rel);
                var info = new FileInfo(filePath);
                if (!info.Exists || info.Attributes.HasFlag(FileAttributes.ReparsePoint) || info.Length != expectedBytes)
                    return false;
            }
            return VariantInstaller.Required.All(listed.Contains);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    internal static bool IsLegacyLocalPc(string dataRoot)
    {
        try
        {
            if (!Directory.Exists(dataRoot)) return false;
            foreach (var rel in VariantInstaller.Required)
            {
                if (!FileExistsCaseInsensitive(dataRoot, rel)) return false;
            }
            return true;
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    private static bool FileExistsCaseInsensitive(string root, string relative)
    {
        var current = root;
        var parts = relative.Split('/');
        for (var i = 0; i < parts.Length; i++)
        {
            var isLast = i == parts.Length - 1;
            var exact = Path.Combine(current, parts[i]);
            if (isLast ? File.Exists(exact) : Directory.Exists(exact))
            {
                current = exact;
                continue;
            }
            if (!Directory.Exists(current)) return false;
            var entries = isLast
                ? Directory.EnumerateFiles(current)
                : Directory.EnumerateDirectories(current);
            var match = entries.FirstOrDefault(e => string.Equals(Path.GetFileName(e), parts[i], StringComparison.OrdinalIgnoreCase));
            if (match is null) return false;
            current = match;
        }
        return File.Exists(current);
    }

    private static TriPackConfig InspectLocalTriPack(PcvrPaths paths, IReadOnlyDictionary<string, string> vrValues)
    {
        var engineSupported = false;
        if (paths.Target is GameTarget.WindowsPcvr or GameTarget.LinuxPcvr)
        {
            try
            {
                var app = Directory.Exists(paths.Install) && File.Exists(Paths.Child(paths.Install, ".portable-pcvr"))
                    ? paths.Install
                    : PcvrWorkflow.ResolveInstallation(paths.Install, paths.Target);
                var cap = Paths.Child(app, PcvrMods.Capabilities);
                engineSupported = File.Exists(cap) && File.ReadLines(cap).Contains(TriPackCapability, StringComparer.Ordinal);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException) { }
        }

        if (!TryReadTriPackBatch(paths.Data, out var batch))
            return TriPackConfig.NotInstalled(engineSupported);

        var packageDir = Paths.Child(paths.Data, "mods/" + PcvrTriPack.Id);
        var installDefaults = batch >= 16 && File.Exists(Paths.Child(packageDir, ".install-defaults"));

        return new TriPackConfig(
            Installed: true,
            EngineSupported: engineSupported,
            Batch: batch,
            InstallDefaultsMarker: installDefaults,
            Vehicles: ReadBool(vrValues, "TriPackVehicles", installDefaults),
            PoliceBeta: ReadBool(vrValues, "TriPackPoliceBeta", false),
            PatriotLivery: ReadInt(vrValues, "TriPackPatriotLivery", 0, 0, TriPackConfig.PatriotLiveryChoices.Length - 1),
            CubanLivery: ReadInt(vrValues, "TriPackCubanLivery", 0, 0, TriPackConfig.CubanLiveryChoices.Length - 1),
            VehicleData: ReadInt(vrValues, "TriPackVehicleData", 0, 0, TriPackConfig.VehicleDataChoices.Length - 1),
            HudRadar: ReadBool(vrValues, "TriPackHudRadar", installDefaults),
            Weapons: ReadBool(vrValues, "TriPackWeapons", installDefaults),
            Fonts: ReadBool(vrValues, "TriPackFonts", installDefaults),
            Particles: ReadBool(vrValues, "TriPackParticles", installDefaults),
            Claude: ReadBool(vrValues, "TriPackClaude", installDefaults));
    }

    internal static bool TryReadTriPackBatch(string dataRoot, out int batch)
    {
        batch = 0;
        try
        {
            var packageDir = Paths.Child(dataRoot, "mods/" + PcvrTriPack.Id);
            var inventory = Paths.Child(packageDir, "inventory.txt");
            if (!File.Exists(inventory)) return false;
            var first = File.ReadLines(inventory).FirstOrDefault()?.Trim();
            const string prefix = "LCVR_TRI_PACK_PC_";
            if (first is null || !first.StartsWith(prefix, StringComparison.Ordinal)) return false;
            if (!int.TryParse(first[prefix.Length..], NumberStyles.None, CultureInfo.InvariantCulture, out var parsed) || parsed < 1 || parsed > 16)
                return false;
            batch = parsed;
            return true;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    internal static string? ResolveActiveVariant(bool pcInstalled, bool xboxInstalled, int requestedModelSet)
    {
        if (pcInstalled && xboxInstalled)
            return requestedModelSet == 1 ? "xbox" : "pc";
        if (pcInstalled) return "pc";
        if (xboxInstalled) return "xbox";
        return null;
    }

    private static string NormalizeVariant(string variant) =>
        variant.Trim().ToLowerInvariant() switch
        {
            "pc" or "classic" or "0" => "pc",
            "xbox" or "modern" or "1" => "xbox",
            _ => throw new InvalidDataException("Unknown asset variant: " + variant)
        };

    private static string? TryReadLocalFile(string path)
    {
        try
        {
            if (!File.Exists(path)) return null;
            Paths.NoLinks(path);
            return File.ReadAllText(path);
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            return null;
        }
    }

    private static void UpdateLocalVrKeys(string settingsPath, IReadOnlyDictionary<string, string> updates)
    {
        Paths.NoLinks(settingsPath);
        var dir = Path.GetDirectoryName(settingsPath);
        if (!string.IsNullOrWhiteSpace(dir)) Directory.CreateDirectory(dir);
        var existing = File.Exists(settingsPath) ? File.ReadAllText(settingsPath) : "";
        var updated = UpdateVrKeysInText(existing, updates);
        var temp = settingsPath + ".tmp-" + Guid.NewGuid().ToString("N");
        try
        {
            File.WriteAllText(temp, updated, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
            File.Move(temp, settingsPath, overwrite: true);
        }
        finally
        {
            if (File.Exists(temp))
            {
                try { File.Delete(temp); } catch (IOException) { }
            }
        }
    }

    public static Dictionary<string, string> ReadVrSection(string iniText)
    {
        var values = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        if (string.IsNullOrEmpty(iniText)) return values;
        var inVr = false;
        foreach (var rawLine in SplitLines(iniText))
        {
            var trimmed = StripBom(rawLine).Trim();
            if (trimmed.Length == 0 || trimmed[0] is ';' or '#') continue;
            if (trimmed.Length >= 2 && trimmed[0] == '[' && trimmed[^1] == ']')
            {
                inVr = trimmed[1..^1].Trim().Equals("VR", StringComparison.OrdinalIgnoreCase);
                continue;
            }
            if (!inVr) continue;
            var eq = trimmed.IndexOf('=');
            if (eq <= 0) continue;
            var key = trimmed[..eq].Trim();
            var value = StripInlineComment(trimmed[(eq + 1)..]);
            if (key.Length > 0) values[key] = value;
        }
        return values;
    }

    public static string UpdateVrKeysInText(string existingContent, IReadOnlyDictionary<string, string> updates)
    {
        if (updates.Count == 0) return existingContent;
        var lines = SplitLines(existingContent);
        var pending = new Dictionary<string, string>(updates, StringComparer.OrdinalIgnoreCase);

        var inVr = false;
        var vrSectionFound = false;
        var vrInsertIndex = -1;

        for (var i = 0; i < lines.Count; i++)
        {
            var trimmed = StripBom(lines[i]).Trim();
            if (trimmed.Length >= 2 && trimmed[0] == '[' && trimmed[^1] == ']')
            {
                if (inVr) vrInsertIndex = i;
                inVr = trimmed[1..^1].Trim().Equals("VR", StringComparison.OrdinalIgnoreCase);
                if (inVr)
                {
                    vrSectionFound = true;
                    vrInsertIndex = i + 1;
                }
                continue;
            }
            if (!inVr) continue;
            if (trimmed.Length == 0 || trimmed[0] is ';' or '#') continue;
            var eq = trimmed.IndexOf('=');
            if (eq <= 0) continue;
            var key = trimmed[..eq].Trim();
            vrInsertIndex = i + 1;
            if (pending.TryGetValue(key, out var newValue))
            {
                lines[i] = $"{key}={newValue}";
                pending.Remove(key);
            }
        }

        if (pending.Count > 0)
        {
            if (vrSectionFound)
            {
                var insertAt = vrInsertIndex >= 0 ? vrInsertIndex : lines.Count;
                while (insertAt > 0 && string.IsNullOrWhiteSpace(lines[insertAt - 1]))
                    insertAt--;
                var toInsert = pending.Select(kv => $"{kv.Key}={kv.Value}").ToList();
                lines.InsertRange(insertAt, toInsert);
            }
            else
            {
                if (lines.Count > 0 && !string.IsNullOrWhiteSpace(lines[^1]))
                    lines.Add("");
                lines.Add("[VR]");
                foreach (var (k, v) in pending)
                    lines.Add($"{k}={v}");
            }
        }

        return lines.Count == 0 ? "" : string.Join("\n", lines) + "\n";
    }

    private static int ParseModelSet(IReadOnlyDictionary<string, string> vrValues)
    {
        if (!vrValues.TryGetValue("ModelSet", out var raw)) return 0;
        return raw is "1" or "2" ? 1 : 0;
    }

    private static bool ReadBool(IReadOnlyDictionary<string, string> vrValues, string key, bool defaultValue)
    {
        if (!vrValues.TryGetValue(key, out var raw) || !int.TryParse(raw, NumberStyles.Integer, CultureInfo.InvariantCulture, out var value))
            return defaultValue;
        return value != 0;
    }

    private static int ReadInt(IReadOnlyDictionary<string, string> vrValues, string key, int defaultValue, int min, int max)
    {
        if (!vrValues.TryGetValue(key, out var raw) || !int.TryParse(raw, NumberStyles.Integer, CultureInfo.InvariantCulture, out var value))
            return defaultValue;
        return value >= min && value <= max ? value : defaultValue;
    }

    private static string StripBom(string line) =>
        line.StartsWith('\uFEFF') ? line[1..] : line;

    private static string StripInlineComment(string raw)
    {
        var idx = raw.IndexOfAny([';', '#']);
        var cleaned = idx >= 0 ? raw[..idx] : raw;
        return cleaned.Trim();
    }

    private static List<string> SplitLines(string text)
    {
        if (string.IsNullOrEmpty(text)) return [];
        var normalized = text.Replace("\r\n", "\n").Replace("\r", "\n");
        var lines = normalized.Split('\n').ToList();
        if (lines.Count > 0 && lines[^1].Length == 0)
            lines.RemoveAt(lines.Count - 1);
        return lines;
    }
}
