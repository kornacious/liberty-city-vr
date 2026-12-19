using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record VariantMetadata(
    int SchemaVersion,
    string VariantId,
    int PipelineVersion,
    string? XboxBuilderVersion,
    string RadioMode,
    string AstcVersion,
    string[] PortFiles,
    string? Bc7Version = null);

public static class VariantInstaller
{
    public const string Marker = "VARIANT_INFO.txt";
    public const string HashesFile = ".variant-hashes.json";
    public const string MetaFile = ".variant-meta.json";
    public const int PcPipelineVersion = 1;
    public const int XboxPipelineVersion = 1;
    public const int RadioPipelineVersion = 1;
    public const int AstcPipelineVersion = 2;
    public const int Bc7PipelineVersion = 1;
    public static bool WantsPc(ActionOptions o) => o.InstallPcVariant || o.CopyGameData || o.PcvrPrepareData;
    public static bool WantsAny(ActionOptions o) => WantsPc(o) || o.InstallXboxVariant;
    public static string Identity(string id) => id == "pc" ? "LCVR_VARIANT_PC_1" : id == "xbox" ? "LCVR_VARIANT_XBOX_1" : throw new InvalidDataException("Unknown variant.");
    public static readonly string[] Required = ["data/main.scm", "data/default.dat", "data/gta3.dat", "data/handling.cfg", "data/weapon.dat",
        "models/gta3.img", "models/gta3.dir", "models/frontend.txd", "models/menu.txd", "models/fonts.txd",
        "anim/ped.ifp", "anim/cuts.img", "anim/cuts.dir", "text/american.gxt", "audio/sfx.raw", "audio/sfx.sdt"];

    public static void ValidateSource(ManagerSettings s, ActionOptions o)
    {
        if (WantsPc(o)) Workflows.ValidateGameDirectory(s.GameDirectory);
        if (o.InstallXboxVariant && (string.IsNullOrWhiteSpace(o.XboxIsoPath) || !File.Exists(o.XboxIsoPath)))
            throw new IOException("Choose your local Original Xbox GTA III US ISO.");
    }
    public static Dictionary<string,string> Seal(string root, string id) => Seal(root, id, null);

    public static Dictionary<string,string> Seal(string root, string id, VariantMetadata? metadata)
    {
        var files = OriginalXboxModels.SafeFiles(root).Where(p =>
            Path.GetFileName(p) is not (Marker or HashesFile or MetaFile))
            .ToDictionary(p => Path.GetRelativePath(root,p).Replace('\\','/'), p => p, StringComparer.Ordinal);
        if(files.Count>20000 || files.Keys.Any(p=>p.Contains("..",StringComparison.Ordinal)||p.Contains(':')||p.IndexOfAny(['\t','\r','\n'])>=0))throw new InvalidDataException("Unsafe or excessive variant inventory.");
        if (Required.Any(p => !files.ContainsKey(p))) throw new InvalidDataException("Incomplete " + id + " variant: missing " + string.Join(", ", Required.Where(p => !files.ContainsKey(p))));
        File.WriteAllText(Path.Combine(root, Marker), string.Join("\n", new[] { Identity(id) }.Concat(files.OrderBy(p => p.Key,StringComparer.Ordinal).Select(p => new FileInfo(p.Value).Length + "\t" + p.Key)))+"\n", new UTF8Encoding(false));
        if (metadata is not null)
            File.WriteAllText(Path.Combine(root, MetaFile), JsonSerializer.Serialize(metadata, new JsonSerializerOptions { WriteIndented = true }));
        var hashes = files.ToDictionary(p => p.Key,p => Digests.Sha256(p.Value),StringComparer.Ordinal);
        hashes[Marker] = Digests.Sha256(Path.Combine(root,Marker));
        var metaPath = Path.Combine(root, MetaFile);
        if (File.Exists(metaPath))
            hashes[MetaFile] = Digests.Sha256(metaPath);
        File.WriteAllText(Path.Combine(root, HashesFile), JsonSerializer.Serialize(hashes));
        return hashes;
    }
    public static Dictionary<string,string> Validate(string root,string id, bool allowAdditionalFiles = false)
    {
        Paths.NoLinks(root);
        var hashes=JsonSerializer.Deserialize<Dictionary<string,string>>(File.ReadAllText(Paths.Child(root, HashesFile))) ?? throw new InvalidDataException("Invalid variant manifest.");
        if(File.ReadLines(Paths.Child(root,Marker)).FirstOrDefault()!=Identity(id) || Required.Any(p=>!hashes.ContainsKey(p)))throw new InvalidDataException("Incomplete variant manifest.");
        var actual=OriginalXboxModels.SafeFiles(root).Select(p=>Path.GetRelativePath(root,p).Replace('\\','/')).ToHashSet(StringComparer.Ordinal);
        var expected = hashes.Keys.Append(HashesFile);
        if (!(allowAdditionalFiles ? actual.IsSupersetOf(expected) : actual.SetEquals(expected)))
            throw new InvalidDataException("Missing or unmanifested variant content.");
        foreach(var (p,h) in hashes)if(!Digests.Sha256(Paths.Child(root,p)).Equals(h,StringComparison.OrdinalIgnoreCase))throw new InvalidDataException("Variant checksum mismatch: "+p);
        return hashes;
    }
    public static async Task<Dictionary<string,string>> Prepare(ManagerSettings s,ActionOptions o,string portFiles,ICommandRunner runner,PrivateLog log,CancellationToken token,string? astcEncoder = null, string? xboxConverter = null, bool portable = false, string? customStagingParent = null, IReadOnlyList<string>? extraAstcRoots = null, bool deferBc7 = false)
    {
        ValidateSource(s,o); var prepared=new Dictionary<string,string>();
        foreach(var id in new[]{"pc","xbox"}.Where(id=>id=="pc"?WantsPc(o):o.InstallXboxVariant)) {
            string parent;
            if (!string.IsNullOrWhiteSpace(customStagingParent))
            {
                parent = Path.GetFullPath(customStagingParent);
            }
            else
            {
                parent = Path.Combine(s.Workplace, "prepared-variants");
                if (!portable) parent = Path.Combine(parent, Guid.NewGuid().ToString("N"));
            }
            Directory.CreateDirectory(parent);
            var stage=Path.Combine(parent,id);
            if (!string.IsNullOrWhiteSpace(customStagingParent) && Directory.Exists(stage))
            {
                Paths.NoLinks(stage);
                Directory.Delete(stage, recursive: true);
            }
            if(id=="pc") {
                Directory.CreateDirectory(stage);
                foreach(var dir in Workflows.ValidateGameDirectory(s.GameDirectory).Where(p=>Path.GetFileName(p).ToLowerInvariant() is not ("mp3" or "skins"))) CopyLower(dir,Path.Combine(stage,Path.GetFileName(dir).ToLowerInvariant()),token);
                if(o.ConvertRadioStations) {
                    s = await FfmpegTools.ResolveIfNeededAsync(s, runner, log, token);
                    await new RadioStations(s,runner,log).ConvertLocal(Path.Combine(stage,"audio"),token);
                }
            } else {
                s = await FfmpegTools.ResolveIfNeededAsync(s, runner, log, token);
                await new OriginalXboxModels(s,runner,log).Prepare(o with { CompleteVariant=true,ModelArchive=o.XboxIsoPath,ModelOutput=stage,ModelSource="",DownloadModels=false },token,xboxConverter);
            }
            foreach(var p in Workflows.PortAssets(true)) {
                var source = Path.Combine(portFiles, p);
                if (!File.Exists(source)) source = Path.Combine(s.Repository, "overlay", "gamefiles", p);
                if (!File.Exists(source)) throw new IOException("Missing bundled port asset: " + p);
                var relative=p.Replace('\\','/').ToLowerInvariant();var target=Paths.Child(stage,relative);
                if(id=="xbox" && relative.StartsWith("text/",StringComparison.Ordinal)) {
                    if(File.Exists(target))GxtMerge.Merge(target,source);
                    continue;
                }
                if(id=="xbox" && relative is "models/generic.txd" or "models/particle.txd")continue;
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);File.Copy(source,target,true);
            }
            Workflows.RefreshVariantPortFiles(s.Repository,stage,token);
            if (astcEncoder is not null)
                await AstcTextureCache.Build(stage, astcEncoder, runner, log, token, extraAstcRoots);
            bool bc7Built = false;
            if (!deferBc7 && astcEncoder is null && o.CacheBc7Textures && o.Target is GameTarget.WindowsPcvr or GameTarget.LinuxPcvr)
            {
                bc7Built = await Bc7TextureCache.BuildAsync(stage, log, token, throwIfEmpty: false) > 0;
            }
            // Normalize overlay file casing too, so runtime inventories are portable.
            var metadata = BuildMetadata(id, s.Repository, portFiles, o.ConvertRadioStations, astcEncoder is not null, bc7Built);
            Seal(stage,id,metadata); Validate(stage,id);prepared[id]=stage;
            log.Write("Complete "+id+" variant prepared and checksummed locally.");
        }
        return prepared;
    }
    public static VariantMetadata BuildMetadata(string id, string repository, string? portFiles, bool convertRadio, bool astcEnabled, bool bc7Enabled = false)
    {
        var portPaths = AssetVerification.ExpectedPortFiles(repository, portFiles, id).Keys.Order(StringComparer.Ordinal).ToArray();
        return new VariantMetadata(
            SchemaVersion: 1,
            VariantId: id,
            PipelineVersion: id == "pc" ? PcPipelineVersion : XboxPipelineVersion,
            XboxBuilderVersion: id == "xbox" ? OriginalXboxModels.Disc.BuilderVersion : null,
            RadioMode: id == "pc" && convertRadio ? $"aac-v{RadioPipelineVersion}" : "none",
            AstcVersion: astcEnabled ? $"astc-6x6-v{AstcPipelineVersion}" : "none",
            PortFiles: portPaths,
            Bc7Version: bc7Enabled ? $"bc7-mode6-v{Bc7PipelineVersion}" : null);
    }

    /// <summary>
    /// Builds or rebuilds texture-cache-bc7.bin inside an already-installed PCVR variant (PC Classic or Original Xbox),
    /// re-sealing VARIANT_INFO.txt and .variant-hashes.json cleanly if the variant is managed.
    /// </summary>
    public static async Task<int> BuildBc7ForInstalledVariantAsync(string dataRoot, string variantId, PrivateLog log, CancellationToken token, bool throwIfEmpty = true)
    {
        PcvrMods.RequireStopped();
        var normalized = variantId.Equals("xbox", StringComparison.OrdinalIgnoreCase) ? "xbox" : "pc";
        var managedDir = Paths.Child(dataRoot, "variants/" + normalized);
        string targetDir;
        bool isManaged;
        if (Directory.Exists(managedDir) && File.Exists(Paths.Child(managedDir, Marker)))
        {
            targetDir = managedDir;
            isManaged = true;
        }
        else if (normalized == "pc" && Directory.Exists(dataRoot))
        {
            targetDir = dataRoot;
            isManaged = false;
        }
        else
        {
            throw new IOException($"Installed {normalized} variant was not found under {dataRoot}.");
        }

        var extraModRoots = isManaged ? DiscoverModRootsForBc7(dataRoot, normalized) : [];
        var count = await Bc7TextureCache.BuildAsync(targetDir, log, token, throwIfEmpty: throwIfEmpty, extraRoots: extraModRoots);
        if (isManaged && count > 0)
        {
            VariantMetadata? meta = null;
            var metaPath = Paths.Child(targetDir, MetaFile);
            if (File.Exists(metaPath))
            {
                try { meta = JsonSerializer.Deserialize<VariantMetadata>(File.ReadAllText(metaPath)); }
                catch (Exception) { }
            }
            if (meta is not null)
                meta = meta with { Bc7Version = $"bc7-mode6-v{Bc7PipelineVersion}" };
            Seal(targetDir, normalized, meta);
            Validate(targetDir, normalized, allowAdditionalFiles: false);
        }
        return count;
    }

    /// <summary>
    /// Builds or rebuilds texture-cache-astc.bin locally for an installed standalone headset variant
    /// (including Upstate Liberty, Quest HD pause maps, and compatible custom mods) and pushes it to the headset.
    /// </summary>
    public static async Task<int> BuildAndDeployAstcForHeadsetVariantAsync(
        ManagerSettings settings,
        QuestDevice device,
        string variantId,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        IReadOnlyList<string>? extraRoots = null)
    {
        var normalized = variantId.Equals("xbox", StringComparison.OrdinalIgnoreCase) ? "xbox" : "pc";
        await device.Run(["shell", "am", "force-stop", QuestDevice.Package], token);

        var astcEncoder = await new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log).AstcEncoder(token);
        var stagingRoot = Path.Combine(Path.GetTempPath(), "lcvr-quest-astc-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stagingRoot);
        try
        {
            string? localPcvrData = null;
            try { localPcvrData = PcvrPaths.From(settings, PcvrWorkflow.HostTarget).Data; }
            catch (Exception) { }

            string? sourceVariantDir = null;
            string[] localVariantCandidates =
            [
                localPcvrData is not null ? Paths.Child(localPcvrData, "variants/" + normalized) : "",
                Paths.Child(settings.Workplace, "standalone/staging/variants/" + normalized)
            ];
            foreach (var candidate in localVariantCandidates)
            {
                if (!string.IsNullOrWhiteSpace(candidate) &&
                    Directory.Exists(candidate) &&
                    File.Exists(Paths.Child(candidate, Marker)))
                {
                    sourceVariantDir = candidate;
                    break;
                }
            }

            if (sourceVariantDir is null)
            {
                log.Write($"No local {normalized} variant copy found; pulling texture archives from personal {device.Model} device...");
                sourceVariantDir = Path.Combine(stagingRoot, "variant-" + normalized);
                Directory.CreateDirectory(sourceVariantDir);
                var remoteBase = $"{QuestDevice.GameData}/variants/{normalized}";
                foreach (var sub in new[] { "models", "txd" })
                {
                    var localSub = Path.Combine(sourceVariantDir, sub);
                    await device.Run(["pull", $"{remoteBase}/{sub}", localSub], token, check: false);
                }
                if (!Directory.Exists(Path.Combine(sourceVariantDir, "models")))
                    throw new IOException($"Could not locate {normalized} variant models locally or on the connected headset.");
            }

            var explicitAstcRoots = new List<string>();
            if (extraRoots is not null)
                explicitAstcRoots.AddRange(extraRoots);

            // Pull any Quest HD pause maps currently installed on the headset so they are included in ASTC.
            var pulledMapsDir = Path.Combine(stagingRoot, "hd-maps");
            Directory.CreateDirectory(pulledMapsDir);
            var pulledAnyMap = false;
            foreach (var mapFile in new[] { "menu_map_quest.txd", "menu_map_upstate_quest.txd" })
            {
                var localMap = Path.Combine(pulledMapsDir, mapFile);
                var pull = await device.Run(["pull", $"{QuestDevice.GameData}/models/{mapFile}", localMap], token, check: false);
                if (pull.ExitCode == 0 && File.Exists(localMap) && new FileInfo(localMap).Length > 0)
                    pulledAnyMap = true;
            }
            if (pulledAnyMap)
                explicitAstcRoots.Add(pulledMapsDir);

            // If Upstate Liberty is installed on the headset and not already present in local PCVR data, pull its textures.
            var upstateStatus = await new CuratedMods(settings, runner, log).Status(device, CuratedMods.Upstate, token);
            if (upstateStatus.Installed)
            {
                var localUpstate = localPcvrData is not null ? Paths.Child(localPcvrData, "mods/" + CuratedMods.Upstate.Id) : null;
                if (string.IsNullOrWhiteSpace(localUpstate) || !Directory.Exists(localUpstate))
                {
                    var pulledUpstate = Path.Combine(stagingRoot, "upstate");
                    Directory.CreateDirectory(pulledUpstate);
                    await device.Run(["pull", $"{QuestDevice.GameData}/mods/{CuratedMods.Upstate.Id}", pulledUpstate], token, check: false);
                    if (Directory.Exists(pulledUpstate))
                        explicitAstcRoots.Add(pulledUpstate);
                }
            }

            var allExtraRoots = DiscoverModRootsForAstc(localPcvrData, explicitAstcRoots.ToArray());
            var tempAstcPath = Path.Combine(stagingRoot, PreLaunchAssets.AstcCacheFileName);
            var count = await AstcTextureCache.Build(sourceVariantDir, astcEncoder, runner, log, token, allExtraRoots, outputPath: tempAstcPath);

            var remoteAstc = $"{QuestDevice.GameData}/variants/{normalized}/{PreLaunchAssets.AstcCacheFileName}";
            log.Write($"Pushing ASTC texture cache ({count:N0} textures) to personal {device.Model} device...");
            await device.Push(tempAstcPath, remoteAstc, token, Digests.Sha256(tempAstcPath));
            await PreLaunchAssets.SetHeadsetAstcAsync(device, true, token);
            return count;
        }
        finally
        {
            try { if (Directory.Exists(stagingRoot)) Directory.Delete(stagingRoot, recursive: true); } catch (IOException) { }
        }
    }

    internal static IReadOnlyList<string> DiscoverModRootsForBc7(string dataRoot, string normalizedVariantId)
    {
        var result = new List<string>();
        var modelsRoot = Paths.Child(dataRoot, "models");
        if (Directory.Exists(modelsRoot))
        {
            var modelsInfo = new DirectoryInfo(modelsRoot);
            if (modelsInfo.LinkTarget is null && (modelsInfo.Attributes & FileAttributes.ReparsePoint) == 0)
                result.Add(modelsRoot);
        }

        var modsRoot = Paths.Child(dataRoot, "mods");
        if (!Directory.Exists(modsRoot))
            return result;

        foreach (var dir in Directory.EnumerateDirectories(modsRoot).OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(dir);
            if (string.IsNullOrWhiteSpace(name) || name.StartsWith('.'))
                continue;
            if (normalizedVariantId == "xbox" && name.Equals(PcvrTriPack.Id, StringComparison.OrdinalIgnoreCase))
                continue;
            var info = new DirectoryInfo(dir);
            if (info.LinkTarget is not null || (info.Attributes & FileAttributes.ReparsePoint) != 0)
                continue;
            result.Add(dir);
        }
        return result;
    }

    internal static IReadOnlyList<string> DiscoverModRootsForAstc(string? dataRoot, params string?[] explicitRoots)
    {
        var seen = new HashSet<string>(StringComparer.FromComparison(Paths.Comparison));
        var result = new List<string>();

        void TryAdd(string? dir)
        {
            if (string.IsNullOrWhiteSpace(dir) || !Directory.Exists(dir)) return;
            var full = Path.GetFullPath(dir);
            var info = new DirectoryInfo(full);
            if (info.LinkTarget is not null || (info.Attributes & FileAttributes.ReparsePoint) != 0) return;
            if (seen.Add(full)) result.Add(full);
        }

        foreach (var root in explicitRoots)
            TryAdd(root);

        if (string.IsNullOrWhiteSpace(dataRoot))
            return result;

        TryAdd(Paths.Child(dataRoot, "models"));

        var modsRoot = Paths.Child(dataRoot, "mods");
        if (!Directory.Exists(modsRoot))
            return result;

        foreach (var dir in Directory.EnumerateDirectories(modsRoot).OrderBy(p => p, StringComparer.Ordinal))
        {
            var name = Path.GetFileName(dir);
            if (string.IsNullOrWhiteSpace(name) || name.StartsWith('.'))
                continue;
            if (name.Equals(PcvrTriPack.Id, StringComparison.OrdinalIgnoreCase))
                continue;
            if (IsPcvrOnlyModDirectory(dir))
                continue;
            TryAdd(dir);
        }
        return result;
    }

    private static bool IsPcvrOnlyModDirectory(string modDir)
    {
        var manifestPath = Path.Combine(modDir, ModPackageManager.ManifestFileName);
        if (!File.Exists(manifestPath)) return false;
        try
        {
            using var doc = JsonDocument.Parse(File.ReadAllText(manifestPath));
            if (doc.RootElement.TryGetProperty("platform", out var prop) && prop.ValueKind == JsonValueKind.String)
            {
                var platform = prop.GetString()?.Trim();
                if (string.Equals(platform, "pcvr", StringComparison.OrdinalIgnoreCase))
                    return true;
            }
        }
        catch (Exception ex) when (ex is IOException or JsonException or UnauthorizedAccessException) { }
        return false;
    }
    private static void CopyLower(string source,string destination,CancellationToken token)
    {
        Paths.NoLinks(source); Directory.CreateDirectory(destination);
        foreach(var entry in Directory.EnumerateFileSystemEntries(source)) {
            token.ThrowIfCancellationRequested();Paths.NoLinks(entry);var target=Path.Combine(destination,Path.GetFileName(entry).ToLowerInvariant());
            if(Directory.Exists(entry))CopyLower(entry,target,token);else File.Copy(entry,target,false);
        }
    }
    public static void InstallLocal(string root,string id,string source,CancellationToken token)
    {
        foreach(var name in OperatingSystem.IsLinux()?new[]{"libertyvr-game","libertyvr-upstate","libertyvr-upstat"}:new[]{"libertyvr-game","libertyvr-upstate"}) {
            var processes=System.Diagnostics.Process.GetProcessesByName(name);
            try{if(processes.Length>0)throw new IOException("Quit PCVR before installing complete variants.");}
            finally{foreach(var process in processes)process.Dispose();}
        }
        Validate(source,id);Paths.NoLinks(root);var variants=Paths.Child(root,"variants");Directory.CreateDirectory(variants);
        var stage=Path.Combine(variants,".stage-"+id+"-"+Guid.NewGuid().ToString("N"));Paths.CopyTree(source,stage,token);Validate(stage,id);
        var final=Path.Combine(variants,id);var backup=Path.Combine(variants,".backup-"+id+"-"+Guid.NewGuid().ToString("N"));
        if(Directory.Exists(final)&&!File.Exists(Path.Combine(final,Marker)))throw new IOException("Refusing to replace unmarked variant data.");
        var existed=Directory.Exists(final);if(existed)Directory.Move(final,backup);
        try{Directory.Move(stage,final);}catch{if(existed)Directory.Move(backup,final);throw;}
        File.WriteAllText(Path.Combine(variants,"MANAGED.txt"),"Liberty City VR complete variants v1\n");
        File.WriteAllText(Path.Combine(root,".libertyvr-pcvr-data"),"Liberty City VR local Windows data v1\n");
    }
    public static Task InstallQuest(QuestDevice device, string id, string source, CancellationToken token) =>
        InstallQuest(device, id, source, token, null);

    internal static async Task InstallQuest(QuestDevice device,string id,string source,CancellationToken token,
        Action<int, int>? onVerified)
    {
        var hashes=Validate(source,id);hashes[".variant-hashes.json"]=Digests.Sha256(Path.Combine(source,".variant-hashes.json"));
        var root=QuestDevice.GameData+"/variants";var stamp=Guid.NewGuid().ToString("N");
        var stage=root+"/.stage-"+id+"-"+stamp;
        var created=new HashSet<string>(StringComparer.Ordinal);
        var verified = 0;
        onVerified?.Invoke(verified, hashes.Count);
        foreach(var (p,h) in hashes) {var remote=stage+"/"+p;
            var directory="variants/.stage-"+id+"-"+stamp+"/"+(p.Contains('/')?p[..p.LastIndexOf('/')]:"");
            if(created.Add(directory))await device.Run(["shell","content","call","--uri",QuestDevice.SaveUri,"--method","mkdir","--arg",QuestDevice.Quote(directory.TrimEnd('/'))],token);
            await device.Push(Paths.Child(source,p),remote,token,h);
            onVerified?.Invoke(++verified, hashes.Count);
        }
        await ActivateQuest(device,id,".stage-"+id+"-"+stamp,token);
    }
    public static async Task ActivateQuest(QuestDevice device,string id,string stagingName,CancellationToken token)
    {
        Identity(id);
        if(!System.Text.RegularExpressions.Regex.IsMatch(stagingName,"\\A\\.stage-"+id+"-[a-f0-9]{32}\\z"))throw new InvalidDataException("Invalid variant staging name.");
        var result=await device.Run(["shell","content","call","--uri",QuestDevice.SaveUri,"--method","activate-variant","--arg",QuestDevice.Quote(id+":"+stagingName)],token);
        if(!result.Output.Contains("status=activated",StringComparison.Ordinal))throw new IOException("Application could not activate the staged variant: "+result.Output.Trim());
    }
}
