using System.Text;

namespace LibertyManager;

public sealed record HeadsetModsSnapshot(
    string DeviceModel,
    IReadOnlyList<InstalledModInfo> Mods,
    string? Warning = null);

public sealed record ModTransferItemResult(
    string ModId,
    string Name,
    bool Transferred,
    bool SkippedIncompatible,
    int FilesCopied,
    int FilesSkippedUnchanged,
    string Detail);

public sealed record ModTransferResult(
    string DirectionLabel,
    int TransferredMods,
    int SkippedMods,
    int FilesCopied,
    int FilesUnchanged,
    IReadOnlyList<ModTransferItemResult> Items)
{
    public string Summary =>
        $"{DirectionLabel}: {TransferredMods} mod(s) synced ({FilesCopied} file(s) copied, {FilesUnchanged} unchanged)" +
        (SkippedMods > 0 ? $", {SkippedMods} skipped." : ".");
}

/// <summary>
/// Inspects, manages, and bidirectionally transfers custom VrModLoader mods between PCVR and standalone headsets
/// (Quest 3, Quest 2, Pico 4 / 4 Pro) over ADB without touching curated mods (Upstate Liberty, Tri-Pack III) or saves.
/// </summary>
public static class ModTransfer
{
    public const string RemoteModsRoot = QuestDevice.GameData + "/mods";
    private const string MarkerOrderBegin = "===LCVR_ORDER_BEGIN===";
    private const string MarkerOrderEnd = "===LCVR_ORDER_END===";
    private const string MarkerModBegin = "===LCVR_MOD_BEGIN:";
    private const string MarkerJsonEnd = "===LCVR_JSON_END===";
    private const string MarkerModEnd = "===LCVR_MOD_END===";

    private static string Q(string text) => QuestDevice.Quote(text);

    public static async Task<HeadsetModsSnapshot> InspectHeadsetModsAsync(QuestDevice device, CancellationToken token)
    {
        var script =
            "ROOT=" + Q(RemoteModsRoot) + "; " +
            "if [ ! -d \"$ROOT\" ] || [ -L \"$ROOT\" ]; then exit 0; fi; " +
            "echo " + Q(MarkerOrderBegin) + "; " +
            "if [ -f \"$ROOT/" + ModPackageManager.LoadOrderFileName + "\" ] && [ ! -L \"$ROOT/" + ModPackageManager.LoadOrderFileName + "\" ]; then " +
            "cat \"$ROOT/" + ModPackageManager.LoadOrderFileName + "\"; fi; " +
            "echo " + Q(MarkerOrderEnd) + "; " +
            "for d in \"$ROOT\"/*; do " +
            "[ -d \"$d\" ] && [ ! -L \"$d\" ] || continue; " +
            "id=$(basename \"$d\"); " +
            "case \"$id\" in .*|upstate-liberty|tri-pack-iii) continue;; esac; " +
            "[ -f \"$d/mod.json\" ] && [ ! -L \"$d/mod.json\" ] || continue; " +
            "printf '%s%s===\\n' " + Q(MarkerModBegin) + " \"$id\"; " +
            "cat \"$d/mod.json\"; printf '\\n'; " +
            "echo " + Q(MarkerJsonEnd) + "; " +
            "(cd \"$d\" && find . -type f 2>/dev/null | sed 's|^\\./||' | sort | while IFS= read -r f; do " +
            "[ -z \"$f\" ] && continue; " +
            "sz=$(wc -c < \"$f\" 2>/dev/null || echo 0); " +
            "printf '%s\\t%s\\n' \"$sz\" \"$f\"; done); " +
            "echo " + Q(MarkerModEnd) + "; " +
            "done; true";

        var result = await device.Shell(script, token, check: false);
        var mods = ParseRemoteSnapshotOutput(result.StandardOutput);
        return new HeadsetModsSnapshot(device.Model, mods);
    }

    internal static IReadOnlyList<InstalledModInfo> ParseRemoteSnapshotOutput(string stdout)
    {
        if (string.IsNullOrWhiteSpace(stdout))
            return [];

        var lines = stdout.Replace("\r", "").Split('\n');
        var loadOrder = new List<string>();
        var parsedMods = new List<(ModManifestData Manifest, List<string> Files, long Bytes, List<string> Warnings)>();

        int i = 0;
        while (i < lines.Length)
        {
            var line = lines[i++];
            if (line == MarkerOrderBegin)
            {
                while (i < lines.Length && lines[i] != MarkerOrderEnd)
                {
                    var trimmed = lines[i++].Trim();
                    if (!string.IsNullOrEmpty(trimmed) && !trimmed.StartsWith('#') && !trimmed.StartsWith(';') &&
                        !ModPackageManager.IsReservedId(trimmed) &&
                        !loadOrder.Contains(trimmed, StringComparer.OrdinalIgnoreCase))
                        loadOrder.Add(trimmed);
                }
                if (i < lines.Length && lines[i] == MarkerOrderEnd) i++;
                continue;
            }

            if (line.StartsWith(MarkerModBegin, StringComparison.Ordinal) && line.EndsWith("===", StringComparison.Ordinal))
            {
                var dirId = line[MarkerModBegin.Length..^3].Trim();
                var jsonSb = new StringBuilder();
                while (i < lines.Length && lines[i] != MarkerJsonEnd && lines[i] != MarkerModEnd)
                {
                    jsonSb.AppendLine(lines[i++]);
                }
                if (i < lines.Length && lines[i] == MarkerJsonEnd) i++;

                var files = new List<string>();
                long totalBytes = 0;
                while (i < lines.Length && lines[i] != MarkerModEnd)
                {
                    var fline = lines[i++];
                    var tab = fline.IndexOf('\t');
                    if (tab <= 0) continue;
                    var sizeStr = fline[..tab].Trim();
                    var rel = fline[(tab + 1)..].Trim().Replace('\\', '/');
                    if (string.IsNullOrEmpty(rel) ||
                        rel.Equals(ModPackageManager.ManifestFileName, StringComparison.OrdinalIgnoreCase) ||
                        rel.Equals(ModPackageManager.HashesFileName, StringComparison.OrdinalIgnoreCase))
                        continue;
                    if (long.TryParse(sizeStr, out var sz) && sz > 0)
                        totalBytes += sz;
                    files.Add(rel);
                }
                if (i < lines.Length && lines[i] == MarkerModEnd) i++;

                if (!ModPackageManager.IsValidModId(dirId)) continue;
                try
                {
                    var warnings = new List<string>();
                    var manifest = ModPackageManager.ParseManifestJson(jsonSb.ToString(), dirId, rootForValidation: null, warnings);
                    if (!ModPackageManager.IsValidModId(manifest.Id)) continue;
                    parsedMods.Add((manifest, files, totalBytes, warnings));
                }
                catch (Exception) { }
            }
        }

        var rank = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);
        for (int r = 0; r < loadOrder.Count; r++)
            rank.TryAdd(loadOrder[r], r);

        parsedMods.Sort((a, b) =>
        {
            var hasA = rank.TryGetValue(a.Manifest.Id, out var ra);
            var hasB = rank.TryGetValue(b.Manifest.Id, out var rb);
            if (hasA != hasB) return hasA ? -1 : 1;
            if (hasA && ra != rb) return ra.CompareTo(rb);
            if (a.Manifest.Priority != b.Manifest.Priority) return b.Manifest.Priority.CompareTo(a.Manifest.Priority);
            return StringComparer.OrdinalIgnoreCase.Compare(a.Manifest.Id, b.Manifest.Id);
        });

        var result = new List<InstalledModInfo>(parsedMods.Count);
        for (int idx = 0; idx < parsedMods.Count; idx++)
        {
            var (m, files, bytes, warnings) = parsedMods[idx];
            int cleoCount = files.Count(f => f.EndsWith(".cs", StringComparison.OrdinalIgnoreCase) || f.EndsWith(".cm", StringComparison.OrdinalIgnoreCase));
            int luaCount = files.Count(f => f.EndsWith(".lua", StringComparison.OrdinalIgnoreCase));
            int fxtCount = m.Fxt.Length + files.Count(f => f.EndsWith(".fxt", StringComparison.OrdinalIgnoreCase) && !m.Fxt.Contains(f, StringComparer.OrdinalIgnoreCase));
            int looseCount = Math.Max(0, files.Count - cleoCount - luaCount - m.Images.Length * 2 - m.Ide.Length - m.Ipl.Length);

            result.Add(new InstalledModInfo(
                Id: m.Id,
                Name: m.Name,
                Version: m.Version,
                Enabled: m.Enabled,
                OrderIndex: idx,
                Platform: m.Platform,
                AutoGenerated: m.AutoGenerated,
                ImageCount: m.Images.Length,
                IdeCount: m.Ide.Length,
                IplCount: m.Ipl.Length,
                FxtCount: fxtCount,
                CleoCount: cleoCount,
                LuaCount: luaCount,
                LooseFileCount: looseCount,
                TotalBytes: bytes,
                RootDirectory: RemoteModsRoot + "/" + m.Id,
                Conflicts: [],
                Warnings: warnings));
        }
        return result;
    }

    public static async Task SaveHeadsetLoadOrderAsync(QuestDevice device, IEnumerable<string> orderedIds, CancellationToken token)
    {
        var tempFile = Path.Combine(Path.GetTempPath(), "lcvr-load-order-" + Guid.NewGuid().ToString("N") + ".txt");
        try
        {
            await File.WriteAllTextAsync(tempFile, ModPackageManager.FormatLoadOrderText(orderedIds), new UTF8Encoding(false), token);
            await device.Shell("mkdir -p " + Q(RemoteModsRoot), token);
            var remoteTmp = RemoteModsRoot + "/.load_order-" + Guid.NewGuid().ToString("N");
            await device.Push(tempFile, remoteTmp, token);
            await device.Shell("mv -f " + Q(remoteTmp) + " " + Q(RemoteModsRoot + "/" + ModPackageManager.LoadOrderFileName), token);
        }
        finally
        {
            try { if (File.Exists(tempFile)) File.Delete(tempFile); } catch (Exception) { }
        }
    }

    public static async Task SetHeadsetModEnabledAsync(QuestDevice device, string modId, bool enabled, CancellationToken token)
    {
        if (!ModPackageManager.IsValidModId(modId))
            throw new InvalidDataException($"Cannot modify reserved or invalid mod ID '{modId}'.");
        var remoteManifest = $"{RemoteModsRoot}/{modId}/{ModPackageManager.ManifestFileName}";
        var raw = await device.TryReadRemoteFile(remoteManifest, token)
            ?? throw new FileNotFoundException($"Headset mod '{modId}' manifest was not found.");
        var updated = ModPackageManager.UpdateEnabledInManifestJson(raw, enabled, modId);
        var tempFile = Path.Combine(Path.GetTempPath(), "lcvr-modjson-" + Guid.NewGuid().ToString("N") + ".json");
        try
        {
            await File.WriteAllTextAsync(tempFile, updated, new UTF8Encoding(false), token);
            var remoteTmp = $"{RemoteModsRoot}/{modId}/.modjson-{Guid.NewGuid():N}";
            await device.Push(tempFile, remoteTmp, token);
            await device.Shell("mv -f " + Q(remoteTmp) + " " + Q(remoteManifest), token);
        }
        finally
        {
            try { if (File.Exists(tempFile)) File.Delete(tempFile); } catch (Exception) { }
        }
    }

    public static async Task RemoveHeadsetModAsync(QuestDevice device, string modId, CancellationToken token)
    {
        if (!ModPackageManager.IsValidModId(modId))
            throw new InvalidDataException($"Cannot remove reserved or invalid mod ID '{modId}'.");
        var remoteDir = RemoteModsRoot + "/" + modId;
        var trash = RemoteModsRoot + "/.deleted-" + Guid.NewGuid().ToString("N");
        await device.Shell(
            "if [ -d " + Q(remoteDir) + " ] && [ ! -L " + Q(remoteDir) + " ]; then mv " + Q(remoteDir) + " " + Q(trash) + " && rm -rf " + Q(trash) + "; fi",
            token);
        var snapshot = await InspectHeadsetModsAsync(device, token);
        await SaveHeadsetLoadOrderAsync(device, snapshot.Mods.Select(m => m.Id), token);
    }

    public static async Task<ModTransferResult> InstallArchiveToHeadsetAsync(
        string archiveOrFolderPath,
        QuestDevice device,
        ManagerSettings settings,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        bool overwrite = true)
    {
        var tempRoot = Path.Combine(Path.GetTempPath(), "lcvr-hs-mod-" + Guid.NewGuid().ToString("N"));
        try
        {
            Directory.CreateDirectory(tempRoot);
            var installed = await ModPackageManager.InstallFromSourceAsync(
                archiveOrFolderPath, tempRoot, settings, runner, log, token, overwrite: overwrite);
            if (!installed.IsCompatibleWith(GameTarget.Quest))
                throw new InvalidDataException($"Mod '{installed.Name}' is marked PCVR-only and cannot be installed on a standalone headset.");
            return await TransferPcvrToHeadsetAsync(tempRoot, device, [installed.Id], log, token);
        }
        finally
        {
            try { if (Directory.Exists(tempRoot)) Directory.Delete(tempRoot, recursive: true); } catch (Exception) { }
        }
    }

    public static async Task<ModTransferResult> TransferPcvrToHeadsetAsync(
        string pcvrModsRoot,
        QuestDevice device,
        IReadOnlyList<string> selectedModIds,
        PrivateLog log,
        CancellationToken token)
    {
        var installed = ModPackageManager.InspectInstalledMods(pcvrModsRoot)
            .ToDictionary(m => m.Id, StringComparer.OrdinalIgnoreCase);
        var headsetBefore = await InspectHeadsetModsAsync(device, token);
        var targetOrder = headsetBefore.Mods.Select(m => m.Id).ToList();

        var items = new List<ModTransferItemResult>();
        int transferred = 0, skipped = 0, totalCopied = 0, totalUnchanged = 0;

        await device.Shell("mkdir -p " + Q(RemoteModsRoot), token);

        foreach (var rawId in selectedModIds)
        {
            token.ThrowIfCancellationRequested();
            if (!ModPackageManager.IsValidModId(rawId) || !installed.TryGetValue(rawId, out var mod))
            {
                skipped++;
                items.Add(new ModTransferItemResult(rawId, rawId, false, false, 0, 0, "Not found in PCVR mods or reserved."));
                continue;
            }
            if (!mod.IsCompatibleWith(GameTarget.Quest))
            {
                skipped++;
                items.Add(new ModTransferItemResult(mod.Id, mod.Name, false, true, 0, 0, "Skipped: marked PCVR-only."));
                continue;
            }

            var localHashes = ModPackageManager.ComputeFileHashes(mod.RootDirectory);
            var remoteDir = RemoteModsRoot + "/" + mod.Id;
            await device.Shell("mkdir -p " + Q(remoteDir), token);

            var mismatched = (await device.VerifyRemoteHashes(remoteDir, localHashes, token)).ToHashSet(StringComparer.Ordinal);
            int copied = 0;
            int unchanged = localHashes.Count - mismatched.Count;

            // Ensure remote subdirectories exist and push only changed/missing files.
            var dirsNeeded = mismatched
                .Select(rel => Path.GetDirectoryName(rel)?.Replace('\\', '/'))
                .Where(d => !string.IsNullOrEmpty(d))
                .Distinct(StringComparer.Ordinal)
                .ToArray();
            if (dirsNeeded.Length > 0)
            {
                var mkdirCmd = string.Join(" && ", dirsNeeded.Select(d => "mkdir -p " + Q(remoteDir + "/" + d)));
                await device.Shell(mkdirCmd, token);
            }

            foreach (var rel in mismatched.Order(StringComparer.Ordinal))
            {
                token.ThrowIfCancellationRequested();
                var localFile = Paths.Child(mod.RootDirectory, rel);
                var remoteFile = remoteDir + "/" + rel;
                await device.Push(localFile, remoteFile, token, expectedHash: localHashes[rel]);
                copied++;
            }

            // Clean up any stale files on the headset copy that no longer exist in PCVR.
            var remoteFilesResult = await device.Shell(
                "cd " + Q(remoteDir) + " && find . -type f 2>/dev/null | sed 's|^\\./||'", token, check: false);
            foreach (var remoteRel in remoteFilesResult.StandardOutput.Replace("\r", "").Split('\n', StringSplitOptions.RemoveEmptyEntries))
            {
                var cleanRel = remoteRel.Trim();
                if (string.IsNullOrEmpty(cleanRel) || localHashes.ContainsKey(cleanRel) || cleanRel.Contains(".."))
                    continue;
                await device.Shell("rm -f " + Q(remoteDir + "/" + cleanRel), token, check: false);
            }

            if (!targetOrder.Contains(mod.Id, StringComparer.OrdinalIgnoreCase))
                targetOrder.Add(mod.Id);

            transferred++;
            totalCopied += copied;
            totalUnchanged += unchanged;
            items.Add(new ModTransferItemResult(mod.Id, mod.Name, true, false, copied, unchanged,
                copied == 0 ? "Up to date on headset." : $"Transferred {copied} file(s) ({unchanged} unchanged)."));
            log.Write($"PCVR -> Standalone mod '{mod.Id}': {copied} copied, {unchanged} unchanged.");
        }

        if (transferred > 0)
            await SaveHeadsetLoadOrderAsync(device, targetOrder, token);

        return new ModTransferResult("PCVR → Standalone Headset", transferred, skipped, totalCopied, totalUnchanged, items);
    }

    public static async Task<ModTransferResult> TransferHeadsetToPcvrAsync(
        QuestDevice device,
        string pcvrModsRoot,
        IReadOnlyList<string> selectedModIds,
        PrivateLog log,
        CancellationToken token)
    {
        Directory.CreateDirectory(pcvrModsRoot);
        Paths.NoLinks(pcvrModsRoot);

        var headset = await InspectHeadsetModsAsync(device, token);
        var headsetMap = headset.Mods.ToDictionary(m => m.Id, StringComparer.OrdinalIgnoreCase);
        var pcvrOrder = ModPackageManager.ReadLoadOrder(pcvrModsRoot);

        var items = new List<ModTransferItemResult>();
        int transferred = 0, skipped = 0, totalCopied = 0, totalUnchanged = 0;

        foreach (var rawId in selectedModIds)
        {
            token.ThrowIfCancellationRequested();
            if (!ModPackageManager.IsValidModId(rawId) || !headsetMap.TryGetValue(rawId, out var mod))
            {
                skipped++;
                items.Add(new ModTransferItemResult(rawId, rawId, false, false, 0, 0, "Not found on headset or reserved."));
                continue;
            }
            if (!mod.IsCompatibleWith(PcvrWorkflow.HostTarget))
            {
                skipped++;
                items.Add(new ModTransferItemResult(mod.Id, mod.Name, false, true, 0, 0, "Skipped: marked Standalone-only."));
                continue;
            }

            var remoteDir = RemoteModsRoot + "/" + mod.Id;
            var remoteHashCmd =
                "cd " + Q(remoteDir) + " && find . -type f 2>/dev/null | sed 's|^\\./||' | sort | " +
                "while IFS= read -r f; do [ -z \"$f\" ] && continue; [ ! -L \"$f\" ] && sha256sum -- \"$f\"; done";
            var remoteHashesOut = await device.Shell(remoteHashCmd, token, check: false);
            var remoteHashes = ParseSha256List(remoteHashesOut.StandardOutput);
            if (remoteHashes.Count == 0)
            {
                skipped++;
                items.Add(new ModTransferItemResult(mod.Id, mod.Name, false, false, 0, 0, "No readable files found on headset."));
                continue;
            }

            var localFinalDir = Paths.Child(pcvrModsRoot, mod.Id);
            var existingLocalHashes = ModPackageManager.ComputeFileHashes(localFinalDir);

            var stageDir = Paths.Child(pcvrModsRoot, ".pull-" + Guid.NewGuid().ToString("N"));
            var backupDir = Paths.Child(pcvrModsRoot, ".previous-" + Guid.NewGuid().ToString("N"));
            int copied = 0, unchanged = 0;

            try
            {
                Directory.CreateDirectory(stageDir);
                foreach (var (rel, expectedHash) in remoteHashes)
                {
                    token.ThrowIfCancellationRequested();
                    if (rel.Equals(ModPackageManager.HashesFileName, StringComparison.OrdinalIgnoreCase))
                        continue;
                    var stagedFile = Paths.Child(stageDir, rel);
                    Directory.CreateDirectory(Path.GetDirectoryName(stagedFile)!);

                    if (existingLocalHashes.TryGetValue(rel, out var localHash) &&
                        localHash.Equals(expectedHash, StringComparison.OrdinalIgnoreCase))
                    {
                        File.Copy(Paths.Child(localFinalDir, rel), stagedFile, overwrite: true);
                        unchanged++;
                    }
                    else
                    {
                        await device.Run(["pull", remoteDir + "/" + rel, stagedFile], token);
                        var pulledHash = Digests.Sha256(stagedFile);
                        if (!pulledHash.Equals(expectedHash, StringComparison.OrdinalIgnoreCase))
                            throw new IOException($"SHA-256 verification failed while pulling '{mod.Id}/{rel}'.");
                        copied++;
                    }
                }

                // Run full safety inspection before committing pulled mod to PCVR.
                var inspection = ModPackageManager.InspectDirectory(stageDir, mod.Id);
                if (!inspection.Supported)
                    throw new InvalidDataException(inspection.RejectionReason ?? $"Pulled mod '{mod.Id}' failed safety validation.");

                ModPackageManager.WriteHashesManifest(stageDir);

                var had = Directory.Exists(localFinalDir);
                var moved = false;
                if (had) Directory.Move(localFinalDir, backupDir);
                try
                {
                    Directory.Move(stageDir, localFinalDir);
                    moved = true;
                }
                catch
                {
                    if (moved) Directory.Move(localFinalDir, stageDir);
                    if (had && Directory.Exists(backupDir)) Directory.Move(backupDir, localFinalDir);
                    throw;
                }
                if (had && Directory.Exists(backupDir))
                    Directory.Delete(backupDir, recursive: true);

                if (!pcvrOrder.Contains(mod.Id, StringComparer.OrdinalIgnoreCase))
                    pcvrOrder.Add(mod.Id);

                transferred++;
                totalCopied += copied;
                totalUnchanged += unchanged;
                items.Add(new ModTransferItemResult(mod.Id, mod.Name, true, false, copied, unchanged,
                    copied == 0 ? "Up to date on PCVR." : $"Transferred {copied} file(s) ({unchanged} unchanged)."));
                log.Write($"Standalone -> PCVR mod '{mod.Id}': {copied} copied, {unchanged} unchanged.");
            }
            finally
            {
                try { if (Directory.Exists(stageDir)) Directory.Delete(stageDir, recursive: true); } catch (Exception) { }
            }
        }

        if (transferred > 0)
            ModPackageManager.SaveLoadOrder(pcvrModsRoot, pcvrOrder);

        return new ModTransferResult("Standalone Headset → PCVR", transferred, skipped, totalCopied, totalUnchanged, items);
    }

    internal static Dictionary<string, string> ParseSha256List(string output)
    {
        var map = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var raw in output.Replace("\r", "").Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            var trimmed = raw.Trim();
            if (trimmed.Length < 67) continue;
            var hash = trimmed[..64];
            if (!hash.All(c => (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F')))
                continue;
            var path = trimmed[64..].TrimStart();
            if (path.StartsWith('*')) path = path[1..];
            if (path.StartsWith("./", StringComparison.Ordinal)) path = path[2..];
            path = path.Replace('\\', '/');
            if (string.IsNullOrEmpty(path) || path.StartsWith('/') || path.Contains(".."))
                continue;
            map[path] = hash.ToLowerInvariant();
        }
        return map;
    }
}
