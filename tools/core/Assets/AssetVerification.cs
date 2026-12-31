using System.Text.Json;

namespace LibertyManager;

public enum VariantInstallState
{
    Missing,
    UpToDate,
    PortRefreshOnly,
    Repairable,
    StageRebuildNeeded,
    FullReinstallNeeded
}

public sealed record VariantInspection(
    string VariantId,
    VariantInstallState State,
    IReadOnlyDictionary<string, string> OutdatedPortFiles,
    IReadOnlyList<string> MissingOrCorruptRetailFiles,
    IReadOnlyList<string> MissingOrCorruptAudioFiles,
    IReadOnlyList<string> UnexpectedFiles,
    bool NeedsAstcRebuild,
    bool NeedsXboxModelRebuild,
    bool NeedsRadioConversion,
    string Reason,
    IReadOnlyDictionary<string, string>? ExistingHashes = null,
    VariantMetadata? ExistingMetadata = null);

public enum ModInstallState { Missing, UpToDate, Repairable }

public sealed record ModInspection(ModInstallState State, IReadOnlyList<string> MismatchedFiles, string Reason);

public static class AssetVerification
{
    public static Dictionary<string, string> ExpectedPortFiles(string repository, string? portFilesRoot, string variantId)
    {
        var portAssetsLower = Workflows.PortAssets(true)
            .Select(p => p.Replace('\\', '/').ToLowerInvariant())
            .ToHashSet(StringComparer.Ordinal);
        var result = new Dictionary<string, string>(StringComparer.Ordinal);
        if (!string.IsNullOrWhiteSpace(portFilesRoot) && Directory.Exists(portFilesRoot))
        {
            foreach (var p in Workflows.PortAssets(true))
            {
                var relative = p.Replace('\\', '/').ToLowerInvariant();
                if (variantId == "xbox" && (relative is "models/generic.txd" or "models/particle.txd" ||
                    relative.StartsWith("text/", StringComparison.Ordinal)))
                    continue;
                var source = Path.Combine(portFilesRoot, p);
                if (!File.Exists(source)) source = Path.Combine(repository, "overlay", "gamefiles", p);
                if (File.Exists(source)) result[relative] = source;
            }
        }

        var gamefiles = Path.Combine(repository, "overlay", "gamefiles");
        if (Directory.Exists(gamefiles))
        {
            foreach (var file in OriginalXboxModels.SafeFiles(gamefiles))
            {
                var original = Path.GetRelativePath(gamefiles, file).Replace('\\', '/');
                var lower = original.ToLowerInvariant();
                var key = portAssetsLower.Contains(lower) || result.ContainsKey(lower) ? lower : original;
                result[key] = file;
            }
        }

        var baseline = Paths.Child(repository, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
        if (File.Exists(baseline))
            result["vehicle_placements.bundled.ini"] = baseline;

        return result;
    }

    public static VariantInspection InspectLocalVariant(
        string variantDir,
        string id,
        string repository,
        string? portFilesRoot,
        bool convertRadio,
        bool wantAstc,
        bool forceReinstall,
        bool verifyChecksums = true)
    {
        if (forceReinstall)
        {
            return new(id, VariantInstallState.FullReinstallNeeded,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Force reinstall requested.");
        }
        if (!Directory.Exists(variantDir))
        {
            return new(id, VariantInstallState.Missing,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Variant is not installed.");
        }

        Paths.NoLinks(variantDir);
        var markerPath = Paths.Child(variantDir, VariantInstaller.Marker);
        var hashesPath = Paths.Child(variantDir, VariantInstaller.HashesFile);
        if (!File.Exists(markerPath) || !File.Exists(hashesPath))
        {
            return new(id, VariantInstallState.FullReinstallNeeded,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Variant manifest is missing.");
        }

        Dictionary<string, string>? hashes;
        try
        {
            if (File.ReadLines(markerPath).FirstOrDefault() != VariantInstaller.Identity(id))
            {
                return new(id, VariantInstallState.FullReinstallNeeded,
                    new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                    "Variant identity mismatch.");
            }
            hashes = JsonSerializer.Deserialize<Dictionary<string, string>>(File.ReadAllText(hashesPath));
            if (hashes is null || VariantInstaller.Required.Any(req => !hashes.ContainsKey(req)))
            {
                return new(id, VariantInstallState.FullReinstallNeeded,
                    new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                    "Variant manifest is incomplete.");
            }
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or JsonException)
        {
            return new(id, VariantInstallState.FullReinstallNeeded,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Variant manifest is unreadable.");
        }

        var actualFiles = OriginalXboxModels.SafeFiles(variantDir)
            .Select(p => Path.GetRelativePath(variantDir, p).Replace('\\', '/'))
            .ToHashSet(StringComparer.Ordinal);

        var expectedDiskFiles = hashes.Keys.Append(VariantInstaller.HashesFile).ToHashSet(StringComparer.Ordinal);
        var unexpected = actualFiles.Except(expectedDiskFiles, StringComparer.Ordinal).Order(StringComparer.Ordinal).ToList();
        var missingOrCorrupt = new List<string>();
        foreach (var (relative, expectedHash) in hashes.OrderBy(p => p.Key, StringComparer.Ordinal))
        {
            if (!actualFiles.Contains(relative))
            {
                missingOrCorrupt.Add(relative);
                continue;
            }
            if (verifyChecksums && !Digests.Sha256(Paths.Child(variantDir, relative)).Equals(expectedHash, StringComparison.OrdinalIgnoreCase))
                missingOrCorrupt.Add(relative);
        }

        var meta = ReadOrInferMetadata(variantDir, id, hashes);
        var expectedPort = ExpectedPortFiles(repository, portFilesRoot, id);

        return ClassifyInspection(
            id, meta, hashes, expectedPort, missingOrCorrupt, unexpected,
            convertRadio, wantAstc,
            xboxBuildInfoValid: id != "xbox" || HasValidXboxBuildInfo(variantDir, missingOrCorrupt));
    }

    public static async Task<VariantInspection> InspectQuestVariant(
        QuestDevice device,
        string id,
        string repository,
        string? portFilesRoot,
        bool convertRadio,
        bool wantAstc,
        bool forceReinstall,
        CancellationToken token)
    {
        if (forceReinstall)
        {
            return new(id, VariantInstallState.FullReinstallNeeded,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Force reinstall requested.");
        }

        var remoteDir = $"{QuestDevice.GameData}/variants/{id}";
        var markerText = await device.TryReadRemoteFile($"{remoteDir}/{VariantInstaller.Marker}", token);
        var hashesText = await device.TryReadRemoteFile($"{remoteDir}/{VariantInstaller.HashesFile}", token);
        if (markerText is null || hashesText is null)
        {
            return new(id, VariantInstallState.Missing,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Variant is not installed on headset.");
        }

        Dictionary<string, string>? hashes;
        try
        {
            var firstLine = markerText.Replace("\r", "").Split('\n').FirstOrDefault();
            if (firstLine != VariantInstaller.Identity(id))
            {
                return new(id, VariantInstallState.FullReinstallNeeded,
                    new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                    "Headset variant identity mismatch.");
            }
            hashes = JsonSerializer.Deserialize<Dictionary<string, string>>(hashesText);
            if (hashes is null || VariantInstaller.Required.Any(req => !hashes.ContainsKey(req)))
            {
                return new(id, VariantInstallState.FullReinstallNeeded,
                    new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                    "Headset variant manifest is incomplete.");
            }
        }
        catch (Exception ex) when (ex is JsonException or InvalidDataException)
        {
            return new(id, VariantInstallState.FullReinstallNeeded,
                new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", convertRadio,
                "Headset variant manifest is unreadable.");
        }

        VariantMetadata? meta = null;
        var metaText = await device.TryReadRemoteFile($"{remoteDir}/{VariantInstaller.MetaFile}", token);
        if (metaText is not null)
        {
            try { meta = JsonSerializer.Deserialize<VariantMetadata>(metaText); }
            catch (JsonException) { meta = null; }
        }
        var buildInfoText = id == "xbox" ? await device.TryReadRemoteFile($"{remoteDir}/BUILD_INFO.txt", token) : null;
        meta ??= InferMetadata(id, hashes, buildInfoText);

        var mismatches = await device.VerifyRemoteHashes(remoteDir, hashes, token);
        var expectedPort = ExpectedPortFiles(repository, portFilesRoot, id);

        var xboxInfoOk = id != "xbox" || (buildInfoText is not null &&
            buildInfoText.Contains($"BuilderVersion={OriginalXboxModels.Disc.BuilderVersion}", StringComparison.Ordinal) &&
            !mismatches.Contains("BUILD_INFO.txt", StringComparer.Ordinal));

        return ClassifyInspection(
            id, meta, hashes, expectedPort, mismatches, [],
            convertRadio, wantAstc, xboxInfoOk);
    }

    private static VariantInspection ClassifyInspection(
        string id,
        VariantMetadata meta,
        Dictionary<string, string> hashes,
        Dictionary<string, string> expectedPort,
        IReadOnlyList<string> missingOrCorrupt,
        IReadOnlyList<string> unexpected,
        bool convertRadio,
        bool wantAstc,
        bool xboxBuildInfoValid)
    {
        if (unexpected.Count > 0)
        {
            var preview = string.Join(", ", unexpected.Take(3));
            if (unexpected.Count > 3) preview += $", +{unexpected.Count - 3} more";
            return new(id, VariantInstallState.FullReinstallNeeded,
                new Dictionary<string, string>(), [], [], unexpected, wantAstc, id == "xbox", false,
                $"Variant has {unexpected.Count} unmanifested file(s): {preview}.", hashes, meta);
        }

        if (missingOrCorrupt.Contains(VariantInstaller.Marker, StringComparer.Ordinal) ||
            missingOrCorrupt.Contains(VariantInstaller.MetaFile, StringComparer.Ordinal))
        {
            if (missingOrCorrupt.Count == 1)
            {
                return new(id, VariantInstallState.FullReinstallNeeded,
                    new Dictionary<string, string>(), [], [], [], wantAstc, id == "xbox", false,
                    "Variant metadata checksum mismatch.", hashes, meta);
            }
        }

        var expectedPortCi = new HashSet<string>(expectedPort.Keys, StringComparer.OrdinalIgnoreCase);
        var outdatedPort = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var (relative, sourcePath) in expectedPort)
        {
            var expectedHash = Digests.Sha256(sourcePath);
            var existingKey = hashes.ContainsKey(relative)
                ? relative
                : hashes.Keys.FirstOrDefault(k => k.Equals(relative, StringComparison.OrdinalIgnoreCase));
            if (existingKey is null ||
                !hashes[existingKey].Equals(expectedHash, StringComparison.OrdinalIgnoreCase) ||
                missingOrCorrupt.Contains(existingKey, StringComparer.Ordinal))
            {
                outdatedPort[existingKey ?? relative] = sourcePath;
            }
        }

        var missingRetail = new List<string>();
        var missingAudio = new List<string>();
        bool missingAstc = false;
        bool needsXboxRebuild = id == "xbox" && (!xboxBuildInfoValid ||
            meta.XboxBuilderVersion != OriginalXboxModels.Disc.BuilderVersion ||
            meta.PipelineVersion != VariantInstaller.XboxPipelineVersion);

        foreach (var file in missingOrCorrupt)
        {
            if (file is VariantInstaller.Marker or VariantInstaller.MetaFile) continue;
            if (expectedPortCi.Contains(file)) continue;
            if (file == "texture-cache-astc.bin")
            {
                missingAstc = true;
                continue;
            }
            if (file == Bc7TextureCache.FileName)
                continue;
            if (id == "xbox")
            {
                if (file.StartsWith("audio/", StringComparison.Ordinal) && file.EndsWith(".flac", StringComparison.Ordinal))
                    missingAudio.Add(file);
                else
                    needsXboxRebuild = true;
            }
            else
            {
                if (file.StartsWith("audio/", StringComparison.Ordinal) &&
                    (file.EndsWith(".m4a", StringComparison.Ordinal) || RadioStations.IsStation(file, ".wav")))
                    missingAudio.Add(file);
                else
                    missingRetail.Add(file);
            }
        }

        bool needsRadioConversion = id == "pc" && convertRadio &&
            (meta.RadioMode != $"aac-v{VariantInstaller.RadioPipelineVersion}" ||
             hashes.Keys.Any(k => k.StartsWith("audio/", StringComparison.Ordinal) && RadioStations.IsStation(k, ".wav")));

        if (id == "pc" && meta.PipelineVersion != VariantInstaller.PcPipelineVersion)
            needsXboxRebuild = false;

        var expectedAstc = wantAstc ? $"astc-6x6-v{VariantInstaller.AstcPipelineVersion}" : "none";
        bool needsAstcRebuild = wantAstc && (meta.AstcVersion != expectedAstc || missingAstc);
        if (!wantAstc && missingAstc)
            needsAstcRebuild = true;

        // When port textures/dictionaries change on Quest and ASTC cache is active, rebuild ASTC too.
        if (wantAstc && outdatedPort.Keys.Any(k => k.EndsWith(".txd", StringComparison.OrdinalIgnoreCase)))
            needsAstcRebuild = true;

        if (id == "xbox" && outdatedPort.Keys.Any(k => k.StartsWith("text/", StringComparison.Ordinal)))
            needsXboxRebuild = true;

        if (needsXboxRebuild || (id == "pc" && meta.PipelineVersion != VariantInstaller.PcPipelineVersion))
        {
            return new(id, VariantInstallState.FullReinstallNeeded,
                outdatedPort, missingRetail, missingAudio, unexpected, needsAstcRebuild, true, needsRadioConversion,
                "Variant pipeline or converted models require rebuild.", hashes, meta);
        }

        if (missingRetail.Count > 0 || missingAudio.Count > 0 || needsRadioConversion)
        {
            var repairCount = missingRetail.Count + missingAudio.Count;
            var reason = repairCount == 0
                ? "Radio stations need AAC conversion."
                : $"{repairCount} file(s) need repair{(needsRadioConversion ? " and radio conversion" : "")}.";
            return new(id, VariantInstallState.Repairable,
                outdatedPort, missingRetail, missingAudio, unexpected, needsAstcRebuild, false, needsRadioConversion,
                reason, hashes, meta);
        }

        if (needsAstcRebuild)
        {
            return new(id, VariantInstallState.StageRebuildNeeded,
                outdatedPort, [], [], [], true, false, false,
                "Quest ASTC texture cache needs preparation.", hashes, meta);
        }

        if (outdatedPort.Count > 0)
        {
            return new(id, VariantInstallState.PortRefreshOnly,
                outdatedPort, [], [], [], false, false, false,
                $"{outdatedPort.Count} port asset(s) can be refreshed.", hashes, meta);
        }

        return new(id, VariantInstallState.UpToDate,
            new Dictionary<string, string>(), [], [], [], false, false, false,
            "Installed and verified.", hashes, meta);
    }

    public static async Task RepairOrRefreshLocalVariant(
        string variantDir,
        VariantInspection inspection,
        ManagerSettings settings,
        ActionOptions options,
        string repository,
        string? portFilesRoot,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        string? astcEncoder = null,
        IReadOnlyList<string>? extraAstcRoots = null)
    {
        var id = inspection.VariantId;
        if (inspection.State == VariantInstallState.UpToDate)
        {
            log.Write($"Verified {id} variant is up to date; skipping reinstall.");
            return;
        }

        if (inspection.State is VariantInstallState.Missing or VariantInstallState.FullReinstallNeeded)
            throw new InvalidOperationException($"Variant {id} requires a full install rather than targeted repair.");

        if (id == "pc" && (inspection.MissingOrCorruptRetailFiles.Count > 0 ||
            inspection.MissingOrCorruptAudioFiles.Count > 0 || inspection.NeedsRadioConversion))
        {
            if (string.IsNullOrWhiteSpace(settings.GameDirectory) || !Directory.Exists(settings.GameDirectory))
            {
                var sample = string.Join(", ", inspection.MissingOrCorruptRetailFiles.Concat(inspection.MissingOrCorruptAudioFiles).Take(3));
                throw new IOException($"The {id} variant needs repair ({sample}). Select your GTA III PC folder to restore those files.");
            }
            Workflows.ValidateGameDirectory(settings.GameDirectory);

            foreach (var relative in inspection.MissingOrCorruptRetailFiles)
            {
                token.ThrowIfCancellationRequested();
                var source = FindCaseInsensitiveFile(settings.GameDirectory, relative)
                    ?? throw new IOException($"Missing file in selected GTA III PC folder for repair: {relative}");
                var target = Paths.Child(variantDir, relative);
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                File.Copy(source, target, overwrite: true);
                log.Write($"Repaired {id} file: {relative}");
            }

            if (inspection.MissingOrCorruptAudioFiles.Count > 0 || inspection.NeedsRadioConversion)
            {
                var radio = new RadioStations(settings, runner, log);
                var toConvert = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                var repairedStations = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
                foreach (var audioFile in inspection.MissingOrCorruptAudioFiles)
                {
                    token.ThrowIfCancellationRequested();
                    if (audioFile.EndsWith(".m4a", StringComparison.Ordinal))
                    {
                        var station = Path.GetFileNameWithoutExtension(audioFile);
                        toConvert.Add(station);
                        repairedStations.Add(station);
                    }
                    else
                    {
                        var source = FindCaseInsensitiveFile(settings.GameDirectory, audioFile)
                            ?? throw new IOException($"Missing audio file in selected GTA III PC folder for repair: {audioFile}");
                        if (options.ConvertRadioStations && RadioStations.IsStation(audioFile, ".wav"))
                        {
                            var station = Path.GetFileNameWithoutExtension(audioFile);
                            toConvert.Add(station);
                            repairedStations.Add(station);
                        }
                        else
                        {
                            var target = Paths.Child(variantDir, audioFile);
                            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                            File.Copy(source, target, overwrite: true);
                            log.Write($"Repaired {id} audio: {audioFile}");
                        }
                    }
                }

                if (inspection.NeedsRadioConversion)
                {
                    var audioDir = Paths.Child(variantDir, "audio");
                    if (Directory.Exists(audioDir))
                    {
                        foreach (var wav in Directory.EnumerateFiles(audioDir).Where(p => RadioStations.IsStation(p, ".wav")))
                            toConvert.Add(Path.GetFileNameWithoutExtension(wav));
                    }
                }

                if (toConvert.Count > 0)
                {
                    settings = await FfmpegTools.ResolveIfNeededAsync(settings, runner, log, token);
                    radio = new RadioStations(settings, runner, log);
                }

                foreach (var station in toConvert.Order(StringComparer.OrdinalIgnoreCase))
                {
                    token.ThrowIfCancellationRequested();
                    var sourceWav = FindCaseInsensitiveFile(settings.GameDirectory, $"audio/{station}.wav")
                        ?? throw new IOException($"Missing radio WAV in GTA III PC folder: audio/{station}.wav");
                    var destinationM4a = Paths.Child(variantDir, $"audio/{station.ToLowerInvariant()}.m4a");
                    await radio.ConvertStationLocal(sourceWav, destinationM4a, token);
                    var strayWav = Paths.Child(variantDir, $"audio/{station.ToLowerInvariant()}.wav");
                    if (File.Exists(strayWav)) File.Delete(strayWav);
                    log.Write(repairedStations.Contains(station)
                        ? $"Repaired {id} radio station: {station}"
                        : $"Converted {id} radio station to AAC: {station}");
                }
            }
        }
        else if (id == "xbox" && inspection.MissingOrCorruptAudioFiles.Count > 0)
        {
            if (string.IsNullOrWhiteSpace(options.XboxIsoPath) || !File.Exists(options.XboxIsoPath))
            {
                var sample = string.Join(", ", inspection.MissingOrCorruptAudioFiles.Take(3));
                throw new IOException($"The Xbox variant needs audio repair ({sample}). Select your Original Xbox GTA III ISO.");
            }
            using var iso = new XboxIso(options.XboxIsoPath);
            OriginalXboxModels.CheckDiscFiles(iso, options.AllowUnverifiedXboxIso);
            var scratch = Path.Combine(Path.GetDirectoryName(variantDir)!, ".xbox-repair-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(scratch);
            try
            {
                settings = await FfmpegTools.ResolveIfNeededAsync(settings, runner, log, token);
                var xboxAudio = new OriginalXboxAudio(settings, runner, log);
                foreach (var flacRelative in inspection.MissingOrCorruptAudioFiles)
                {
                    token.ThrowIfCancellationRequested();
                    var sourceKey = OriginalXboxModels.Disc.Files.Keys.FirstOrDefault(k =>
                        OriginalXboxAudio.ConvertedPath(k).Equals(flacRelative, StringComparison.Ordinal))
                        ?? throw new IOException("Cannot map Xbox audio track for repair: " + flacRelative);
                    var extracted = Paths.Child(scratch, sourceKey);
                    iso.Extract(sourceKey, extracted, token);
                    if (!options.AllowUnverifiedXboxIso &&
                        !Digests.Sha256(extracted).Equals(OriginalXboxModels.Disc.Files[sourceKey].Sha256, StringComparison.OrdinalIgnoreCase))
                        throw new InvalidDataException("Xbox US source fingerprint mismatch: " + sourceKey);
                    await xboxAudio.ConvertTrack(sourceKey, extracted, Paths.Child(variantDir, flacRelative), token);
                }
            }
            finally
            {
                if (Directory.Exists(scratch)) Directory.Delete(scratch, recursive: true);
            }
        }

        foreach (var (relative, sourcePath) in inspection.OutdatedPortFiles)
        {
            token.ThrowIfCancellationRequested();
            var target = Paths.Child(variantDir, relative);
            Directory.CreateDirectory(Path.GetDirectoryName(target)!);
            File.Copy(sourcePath, target, overwrite: true);
        }
        if (inspection.OutdatedPortFiles.Count > 0)
            log.Write($"Refreshed {inspection.OutdatedPortFiles.Count} port asset(s) in {id} variant.");

        if (inspection.NeedsAstcRebuild)
        {
            if (string.IsNullOrWhiteSpace(astcEncoder))
                throw new IOException("Arm astcenc is required to rebuild the Quest ASTC texture cache.");
            await AstcTextureCache.Build(variantDir, astcEncoder, runner, log, token, extraAstcRoots);
        }

        var metadata = VariantInstaller.BuildMetadata(id, repository, portFilesRoot,
            options.ConvertRadioStations || (inspection.ExistingMetadata?.RadioMode?.StartsWith("aac-", StringComparison.Ordinal) == true && !inspection.NeedsRadioConversion),
            astcEncoder is not null || (inspection.ExistingMetadata?.AstcVersion is not null and not "none"));
        VariantInstaller.Seal(variantDir, id, metadata);
        VariantInstaller.Validate(variantDir, id);
    }

    public static string? FindCaseInsensitiveFile(string root, string relative)
    {
        var current = Path.GetFullPath(root);
        var parts = relative.Replace('\\', '/').Split('/', StringSplitOptions.RemoveEmptyEntries);
        foreach (var part in parts)
        {
            if (!Directory.Exists(current)) return null;
            var exact = Path.Combine(current, part);
            if (File.Exists(exact) || Directory.Exists(exact))
            {
                current = exact;
                continue;
            }
            var match = Directory.EnumerateFileSystemEntries(current)
                .FirstOrDefault(entry => Path.GetFileName(entry).Equals(part, StringComparison.OrdinalIgnoreCase));
            if (match is null) return null;
            current = match;
        }
        return File.Exists(current) ? current : null;
    }

    private static VariantMetadata ReadOrInferMetadata(string variantDir, string id, IReadOnlyDictionary<string, string> hashes)
    {
        var metaPath = Path.Combine(variantDir, VariantInstaller.MetaFile);
        if (File.Exists(metaPath))
        {
            try
            {
                var parsed = JsonSerializer.Deserialize<VariantMetadata>(File.ReadAllText(metaPath));
                if (parsed is not null && parsed.VariantId == id) return parsed;
            }
            catch (JsonException) { }
        }
        var buildInfoPath = Path.Combine(variantDir, "BUILD_INFO.txt");
        var buildInfo = id == "xbox" && File.Exists(buildInfoPath) ? File.ReadAllText(buildInfoPath) : null;
        return InferMetadata(id, hashes, buildInfo);
    }

    private static VariantMetadata InferMetadata(string id, IReadOnlyDictionary<string, string> hashes, string? buildInfo)
    {
        string? xboxBuilder = null;
        if (id == "xbox" && buildInfo is not null)
        {
            foreach (var line in buildInfo.Replace("\r", "").Split('\n'))
            {
                if (line.StartsWith("BuilderVersion=", StringComparison.Ordinal))
                {
                    xboxBuilder = line["BuilderVersion=".Length..].Trim();
                    break;
                }
            }
        }
        var hasAac = hashes.Keys.Any(k => k.StartsWith("audio/", StringComparison.Ordinal) &&
            k.EndsWith(".m4a", StringComparison.Ordinal));
        var hasAstc = hashes.ContainsKey("texture-cache-astc.bin");
        return new VariantMetadata(
            SchemaVersion: 1,
            VariantId: id,
            PipelineVersion: id == "pc" ? VariantInstaller.PcPipelineVersion : VariantInstaller.XboxPipelineVersion,
            XboxBuilderVersion: xboxBuilder,
            RadioMode: hasAac ? $"aac-v{VariantInstaller.RadioPipelineVersion}" : "none",
            AstcVersion: hasAstc ? $"astc-6x6-v{VariantInstaller.AstcPipelineVersion}" : "none",
            PortFiles: []);
    }

    private static bool HasValidXboxBuildInfo(string variantDir, IReadOnlyList<string> missingOrCorrupt)
    {
        var buildInfoPath = Path.Combine(variantDir, "BUILD_INFO.txt");
        if (!File.Exists(buildInfoPath) || missingOrCorrupt.Contains("BUILD_INFO.txt", StringComparer.Ordinal))
            return false;
        return File.ReadLines(buildInfoPath).Any(line =>
            line == "BuilderVersion=" + OriginalXboxModels.Disc.BuilderVersion);
    }

    public static ModInspection InspectInstalledLocalMod(string dataDir, CuratedMod mod)
    {
        var modDir = Paths.Child(dataDir, "mods/" + mod.Id);
        if (!Directory.Exists(modDir))
            return new(ModInstallState.Missing, [], "Mod is not installed.");
        Paths.NoLinks(modDir);
        var manifestPath = Path.Combine(modDir, CuratedMods.Manifest);
        if (!File.Exists(manifestPath))
            return new(ModInstallState.Missing, [], "Mod manifest is missing.");
        try
        {
            var package = JsonSerializer.Deserialize<ModPackage>(File.ReadAllText(manifestPath));
            if (package is null || package.Id != mod.Id || package.Version != mod.Version ||
                package.ArchiveSha256 != mod.Sha256 || package.Files is null ||
                CuratedMods.Required.Any(req => !package.Files.ContainsKey(req)))
                return new(ModInstallState.Missing, [], "Mod version or archive hash differs.");
            var mismatches = new List<string>();
            foreach (var (relative, expected) in package.Files.OrderBy(p => p.Key, StringComparer.Ordinal))
            {
                var file = Paths.Child(modDir, relative);
                if (!File.Exists(file) || !Digests.Sha256(file).Equals(expected, StringComparison.OrdinalIgnoreCase))
                    mismatches.Add(relative);
            }
            var actual = OriginalXboxModels.SafeFiles(modDir)
                .Select(p => Path.GetRelativePath(modDir, p).Replace('\\', '/'))
                .ToHashSet(StringComparer.Ordinal);
            if (!actual.IsSupersetOf(package.Files.Keys.Append(CuratedMods.Manifest)))
                return new(ModInstallState.Repairable, mismatches, "Mod files are missing.");
            if (actual.Count != package.Files.Count + 1)
                return new(ModInstallState.Repairable, mismatches.Concat(actual.Except(package.Files.Keys.Append(CuratedMods.Manifest))).ToList(), "Unexpected files in mod folder.");
            return mismatches.Count == 0
                ? new(ModInstallState.UpToDate, [], $"{mod.Name} v{mod.Version} is installed and verified.")
                : new(ModInstallState.Repairable, mismatches, $"{mismatches.Count} mod file(s) need repair.");
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or JsonException)
        {
            return new(ModInstallState.Missing, [], "Mod manifest could not be read.");
        }
    }

    public static async Task<ModInspection> InspectInstalledQuestMod(QuestDevice device, CuratedMod mod, CancellationToken token)
    {
        var remoteDir = $"{QuestDevice.GameData}/mods/{mod.Id}";
        var manifestText = await device.TryReadRemoteFile($"{remoteDir}/{CuratedMods.Manifest}", token);
        if (manifestText is null)
            return new(ModInstallState.Missing, [], "Mod is not installed on headset.");
        try
        {
            var package = JsonSerializer.Deserialize<ModPackage>(manifestText);
            if (package is null || package.Id != mod.Id || package.Version != mod.Version ||
                package.ArchiveSha256 != mod.Sha256 || package.Files is null ||
                CuratedMods.Required.Any(req => !package.Files.ContainsKey(req)))
                return new(ModInstallState.Missing, [], "Headset mod version or hash differs.");
            var mismatches = await device.VerifyRemoteHashes(remoteDir, package.Files, token);
            return mismatches.Count == 0
                ? new(ModInstallState.UpToDate, [], $"{mod.Name} v{mod.Version} is installed and verified on headset.")
                : new(ModInstallState.Repairable, mismatches, $"{mismatches.Count} mod file(s) need repair on headset.");
        }
        catch (JsonException)
        {
            return new(ModInstallState.Missing, [], "Headset mod manifest is unreadable.");
        }
    }

    public static async Task ApplyQuestPortRefresh(
        QuestDevice device,
        VariantInspection inspection,
        string repository,
        string? portFilesRoot,
        PrivateLog log,
        CancellationToken token)
    {
        var id = inspection.VariantId;
        var remoteDir = $"{QuestDevice.GameData}/variants/{id}";
        var infoText = await device.TryReadRemoteFile($"{remoteDir}/{VariantInstaller.Marker}", token)
            ?? throw new IOException($"Missing {VariantInstaller.Marker} on headset for {id}.");
        var lines = infoText.Replace("\r", "").Split('\n', StringSplitOptions.RemoveEmptyEntries);
        if (lines.Length == 0 || lines[0] != VariantInstaller.Identity(id))
            throw new InvalidDataException($"Invalid {VariantInstaller.Marker} header on headset for {id}.");

        var sizes = new Dictionary<string, long>(StringComparer.Ordinal);
        foreach (var line in lines.Skip(1))
        {
            var tab = line.IndexOf('\t');
            if (tab > 0 && long.TryParse(line[..tab], out var len))
                sizes[line[(tab + 1)..]] = len;
        }

        var updatedHashes = new Dictionary<string, string>(
            inspection.ExistingHashes ?? throw new InvalidOperationException("Missing remote variant hashes."),
            StringComparer.Ordinal);

        var tempDir = Path.Combine(Path.GetTempPath(), "lcvr-quest-refresh-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tempDir);
        try
        {
            var createdDirs = new HashSet<string>(StringComparer.Ordinal);
            foreach (var (relative, sourcePath) in inspection.OutdatedPortFiles)
            {
                token.ThrowIfCancellationRequested();
                var remoteTarget = $"{remoteDir}/{relative}";
                var subdir = relative.Contains('/') ? $"variants/{id}/{relative[..relative.LastIndexOf('/')]}" : $"variants/{id}";
                if (createdDirs.Add(subdir))
                    await device.Run(["shell", "content", "call", "--uri", QuestDevice.SaveUri, "--method", "mkdir", "--arg", QuestDevice.Quote(subdir)], token);
                var hash = Digests.Sha256(sourcePath);
                await device.Push(sourcePath, remoteTarget, token, hash);
                sizes[relative] = new FileInfo(sourcePath).Length;
                updatedHashes[relative] = hash;
                log.Write($"Refreshed headset {id} port asset: {relative}");
            }

            var newInfo = string.Join("\n", new[] { VariantInstaller.Identity(id) }
                .Concat(sizes.OrderBy(p => p.Key, StringComparer.Ordinal).Select(p => $"{p.Value}\t{p.Key}"))) + "\n";
            var infoPath = Path.Combine(tempDir, VariantInstaller.Marker);
            File.WriteAllText(infoPath, newInfo, new System.Text.UTF8Encoding(false));
            updatedHashes[VariantInstaller.Marker] = Digests.Sha256(infoPath);

            var existingMeta = inspection.ExistingMetadata;
            var meta = VariantInstaller.BuildMetadata(id, repository, portFilesRoot,
                existingMeta?.RadioMode?.StartsWith("aac-", StringComparison.Ordinal) == true,
                existingMeta?.AstcVersion is not null and not "none");
            var metaPath = Path.Combine(tempDir, VariantInstaller.MetaFile);
            File.WriteAllText(metaPath, JsonSerializer.Serialize(meta, new JsonSerializerOptions { WriteIndented = true }));
            updatedHashes[VariantInstaller.MetaFile] = Digests.Sha256(metaPath);

            var hashesPath = Path.Combine(tempDir, VariantInstaller.HashesFile);
            File.WriteAllText(hashesPath, JsonSerializer.Serialize(updatedHashes));

            await device.Push(infoPath, $"{remoteDir}/{VariantInstaller.Marker}", token, updatedHashes[VariantInstaller.Marker]);
            await device.Push(metaPath, $"{remoteDir}/{VariantInstaller.MetaFile}", token, updatedHashes[VariantInstaller.MetaFile]);
            await device.Push(hashesPath, $"{remoteDir}/{VariantInstaller.HashesFile}", token);
        }
        finally
        {
            if (Directory.Exists(tempDir)) Directory.Delete(tempDir, recursive: true);
        }
    }

    public static async Task ApplyQuestTargetedRepair(
        QuestDevice device,
        VariantInspection inspection,
        string preparedDir,
        PrivateLog log,
        CancellationToken token,
        Action<int, int>? onVerified = null)
    {
        var id = inspection.VariantId;
        var remoteDir = $"{QuestDevice.GameData}/variants/{id}";
        var hashes = VariantInstaller.Validate(preparedDir, id);
        var hashesCi = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var k in hashes.Keys) hashesCi.TryAdd(k, k);
        var toPush = new HashSet<string>(StringComparer.Ordinal);
        foreach (var f in inspection.MissingOrCorruptRetailFiles) toPush.Add(f);
        foreach (var f in inspection.MissingOrCorruptAudioFiles) toPush.Add(f);
        foreach (var f in inspection.OutdatedPortFiles.Keys)
            toPush.Add(hashes.ContainsKey(f) ? f : hashesCi.GetValueOrDefault(f, f));
        if (inspection.NeedsAstcRebuild && hashes.ContainsKey("texture-cache-astc.bin"))
            toPush.Add("texture-cache-astc.bin");
        if (inspection.NeedsRadioConversion)
            foreach (var k in hashes.Keys.Where(k => k.StartsWith("audio/", StringComparison.Ordinal) && k.EndsWith(".m4a", StringComparison.Ordinal)))
                toPush.Add(k);
        toPush.Add(VariantInstaller.Marker);
        if (hashes.ContainsKey(VariantInstaller.MetaFile)) toPush.Add(VariantInstaller.MetaFile);

        var pushList = toPush.Where(hashes.ContainsKey).Order(StringComparer.Ordinal).ToList();
        var total = pushList.Count + 1;
        var completed = 0;
        onVerified?.Invoke(completed, total);

        var createdDirs = new HashSet<string>(StringComparer.Ordinal);
        foreach (var relative in pushList)
        {
            token.ThrowIfCancellationRequested();
            var remoteTarget = $"{remoteDir}/{relative}";
            var subdir = relative.Contains('/') ? $"variants/{id}/{relative[..relative.LastIndexOf('/')]}" : $"variants/{id}";
            if (createdDirs.Add(subdir))
                await device.Run(["shell", "content", "call", "--uri", QuestDevice.SaveUri, "--method", "mkdir", "--arg", QuestDevice.Quote(subdir)], token);
            await device.Push(Paths.Child(preparedDir, relative), remoteTarget, token, hashes[relative]);
            log.Write($"Repaired headset {id} file: {relative}");
            onVerified?.Invoke(++completed, total);
        }
        await device.Push(Paths.Child(preparedDir, VariantInstaller.HashesFile), $"{remoteDir}/{VariantInstaller.HashesFile}", token);
        onVerified?.Invoke(++completed, total);
    }
}
