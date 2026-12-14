using System.Globalization;
using System.Security.Cryptography;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record MusicSyncResult(
    int CopiedCount,
    int SkippedCount,
    int TotalTargetTracks,
    string Summary);

/// <summary>
/// Manages local PCVR custom radio music inside &lt;PcvrData&gt;/mp3 using the exact same
/// .playlist-v1, .original-names-v1, and .rescan contract as QuestMusic.cpp and Android MusicProvider.
/// </summary>
public sealed class LocalMusicLibrary(ManagerSettings settings, ICommandRunner runner, PrivateLog log, GameTarget target)
{
    private const string PlaylistFileName = ".playlist-v1";
    private const string OriginalNamesFileName = ".original-names-v1";
    private const string RescanMarkerFileName = ".rescan";
    private const string CatalogCacheFileName = ".launcher-catalog-v1.json";

    private static readonly HashSet<string> SupportedExtensions = new(StringComparer.OrdinalIgnoreCase)
    {
        ".mp3", ".m4a", ".ogg", ".opus", ".wav", ".flac"
    };

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true
    };

    private sealed record CachedTrackRecord(long Bytes, long ModifiedUtcTicks, MusicEntry Entry);

    public string DataDirectory => PcvrPaths.From(settings, target).Data;
    public string MusicDirectory => Path.Combine(DataDirectory, "mp3");

    public static string ResolvePcvrMusicDirectory(ManagerSettings settings, GameTarget target) =>
        Path.Combine(PcvrPaths.From(settings, target).Data, "mp3");

    public static bool IsSupportedAudioFile(string path) =>
        !string.IsNullOrWhiteSpace(path) && SupportedExtensions.Contains(Path.GetExtension(path));

    public static IReadOnlyList<string> OrderedNames(IEnumerable<string> names, IEnumerable<string> playlistLines)
    {
        var sorted = names.OrderBy(n => n, StringComparer.Ordinal).ToList();
        var remaining = new SortedSet<string>(sorted, StringComparer.Ordinal);
        var ordered = new List<string>(sorted.Count);
        var lineCount = 0;
        foreach (var raw in playlistLines)
        {
            if (lineCount++ >= 1000) break;
            var name = raw.TrimEnd('\r');
            if (name.Length <= 200 && remaining.Remove(name))
                ordered.Add(name);
        }
        ordered.AddRange(remaining);
        return ordered;
    }

    public async Task<MusicLibrarySnapshot> ReadAsync(CancellationToken token)
    {
        var root = MusicDirectory;
        if (!Directory.Exists(root))
        {
            var emptyRev = ComputeRevision(root, []);
            return new MusicLibrarySnapshot(emptyRev, []);
        }

        Paths.NoLinks(root);
        var files = EnumerateMusicFiles(root);
        var playlistLines = ReadPlaylistLines(root);
        var orderedNames = OrderedNames(files.Keys, playlistLines);
        var originalNames = ReadOriginalNames(root);
        var cache = ReadCatalogCache(root);
        var updatedCache = new Dictionary<string, CachedTrackRecord>(StringComparer.Ordinal);
        var ffprobe = await TryResolveFfprobeAsync(token);

        var entries = new List<MusicEntry>(orderedNames.Count);
        var cacheDirty = false;
        foreach (var name in orderedNames)
        {
            token.ThrowIfCancellationRequested();
            if (!files.TryGetValue(name, out var info)) continue;
            var displayFilename = originalNames.TryGetValue(name, out var orig) && !string.IsNullOrWhiteSpace(orig)
                ? orig
                : name;

            if (cache.TryGetValue(name, out var cached) &&
                cached.Bytes == info.Length &&
                cached.ModifiedUtcTicks == info.LastWriteTimeUtc.Ticks &&
                string.Equals(cached.Entry.Filename, displayFilename, StringComparison.Ordinal))
            {
                entries.Add(cached.Entry);
                updatedCache[name] = cached;
                continue;
            }

            var entry = await ProbeEntryAsync(info, displayFilename, ffprobe, token);
            entries.Add(entry);
            updatedCache[name] = new CachedTrackRecord(info.Length, info.LastWriteTimeUtc.Ticks, entry);
            cacheDirty = true;
        }

        if (cacheDirty || updatedCache.Count != cache.Count)
            TryWriteCatalogCache(root, updatedCache);

        var revision = ComputeRevision(root, orderedNames.Select(n => files[n]).ToArray());
        log.Write($"Loaded {entries.Count} PCVR music files.");
        return new MusicLibrarySnapshot(revision, entries);
    }

    public async Task ApplyAsync(string revision, string[] names, string[] deleted, CancellationToken token)
    {
        var all = names.Concat(deleted).ToArray();
        if (all.Length > 1000 ||
            all.Distinct(StringComparer.Ordinal).Count() != all.Length ||
            all.Any(n => string.IsNullOrEmpty(n) || n.Length > 200 || n.StartsWith('.') || n.Contains('/') || n.Contains('\\') || n.Any(char.IsControl)))
            throw new ArgumentException("Refresh the PCVR music library before saving changes.");

        var root = MusicDirectory;
        Directory.CreateDirectory(root);
        Paths.NoLinks(root);

        var currentFiles = EnumerateMusicFiles(root);
        var currentOrdered = OrderedNames(currentFiles.Keys, ReadPlaylistLines(root));
        var currentRevision = ComputeRevision(root, currentOrdered.Select(n => currentFiles[n]).ToArray());
        if (!string.IsNullOrWhiteSpace(revision) && !string.Equals(revision, currentRevision, StringComparison.Ordinal))
            throw new IOException("PCVR music folder changed on disk. Refresh the library before applying changes.");

        var originals = ReadOriginalNames(root);
        var originalsChanged = false;
        var deletedCount = 0;
        foreach (var del in deleted)
        {
            token.ThrowIfCancellationRequested();
            var full = Paths.Child(root, del);
            if (File.Exists(full))
            {
                Paths.NoLinks(full);
                File.Delete(full);
                deletedCount++;
            }
            if (originals.Remove(del)) originalsChanged = true;
        }

        var remainingFiles = EnumerateMusicFiles(root);
        var cleanOrder = names.Where(remainingFiles.ContainsKey).ToList();
        foreach (var extra in remainingFiles.Keys.OrderBy(k => k, StringComparer.Ordinal))
        {
            if (!cleanOrder.Contains(extra, StringComparer.Ordinal))
                cleanOrder.Add(extra);
        }

        WritePlaylistAtomic(root, cleanOrder);
        if (originalsChanged) WriteOriginalNamesAtomic(root, originals);
        WriteRescanMarker(root);
        log.Write($"PCVR playlist saved; {deletedCount} music file(s) deleted. The custom station refreshes automatically.");
        await Task.CompletedTask;
    }

    public async Task<int> ImportAsync(ActionOptions options, CancellationToken token)
    {
        var paths = MusicImporter.SourcePaths(options);
        if (paths.Length == 0 && string.IsNullOrWhiteSpace(options.BoardExport))
            throw new IOException("Choose a music file, a folder containing audio, or a board export destination.");

        var ffprobe = paths.Length > 0 ? await ResolveFfprobeRequiredAsync(token) : "";
        var accepted = new List<MusicTrack>();
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);

        foreach (var path in paths)
        {
            token.ThrowIfCancellationRequested();
            Paths.NoLinks(path);
            var file = new FileInfo(path);
            if (!file.Exists) throw new IOException("Music file does not exist: " + path);
            var probe = await runner.Run(ffprobe, ["-v", "error", "-show_format", "-show_streams", "-of", "json", file.FullName], showOutput: false, token: token);
            var duration = MusicImporter.ValidateProbe(file.Extension, file.Length, probe.StandardOutput);
            var hash = Digests.Sha256(file.FullName);
            if (!seen.Add(hash))
            {
                log.Write("Skipping duplicate: " + file.Name);
                continue;
            }
            accepted.Add(new MusicTrack(file.FullName, file.Length, duration, hash, MusicImporter.SafeName(file.Name, hash)));
            log.Write("Validated " + file.Name);
        }

        if (accepted.Count > 1000 || accepted.Sum(t => t.Duration) > MusicImporter.MaximumDuration)
            throw new IOException("Selection exceeds 1000 tracks or 24 days total duration.");

        if (options.ValidateMusicOnly)
        {
            log.Write($"Validation complete: {accepted.Count} track(s). No files copied.");
            return 0;
        }

        if (!string.IsNullOrWhiteSpace(options.BoardExport))
            ExportRadioBoard(options.BoardExport);

        if (accepted.Count == 0) return 0;

        var root = MusicDirectory;
        Directory.CreateDirectory(root);
        Paths.NoLinks(root);

        var existingFiles = EnumerateMusicFiles(root);
        var existingByHash = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var (existingName, existingInfo) in existingFiles)
        {
            token.ThrowIfCancellationRequested();
            try { existingByHash[Digests.Sha256(existingInfo.FullName)] = existingName; }
            catch (IOException) { }
        }

        var ordered = OrderedNames(existingFiles.Keys, ReadPlaylistLines(root)).ToList();
        var originals = ReadOriginalNames(root);
        var imported = 0;

        foreach (var track in accepted)
        {
            token.ThrowIfCancellationRequested();
            var sourceFileName = Path.GetFileName(track.Path);
            if (existingByHash.TryGetValue(track.Sha256, out var existingName))
            {
                if (!originals.ContainsKey(existingName))
                    originals[existingName] = sourceFileName;
                log.Write("Already present in PCVR library: " + sourceFileName);
                continue;
            }

            if (ordered.Count >= 1000)
                throw new IOException("PCVR music library limit is 1000 tracks.");

            var targetName = track.Name;
            var destination = Paths.Child(root, targetName);
            var temp = Paths.Child(root, ".incoming-" + Guid.NewGuid().ToString("N") + ".tmp");
            try
            {
                File.Copy(track.Path, temp, overwrite: true);
                if (!Digests.Sha256(temp).Equals(track.Sha256, StringComparison.OrdinalIgnoreCase))
                    throw new IOException("Copied PCVR music file checksum mismatch.");
                File.Move(temp, destination, overwrite: false);
            }
            finally
            {
                if (File.Exists(temp)) File.Delete(temp);
            }

            originals[targetName] = sourceFileName;
            ordered.Add(targetName);
            existingByHash[track.Sha256] = targetName;
            imported++;
            log.Write("Imported to PCVR: " + sourceFileName);
        }

        WritePlaylistAtomic(root, ordered);
        WriteOriginalNamesAtomic(root, originals);
        WriteRescanMarker(root);
        log.Write($"PCVR music import complete: {imported} imported. The game rescans automatically.");
        return imported;
    }

    public void ExportRadioBoard(string destinationPath)
    {
        if (File.Exists(destinationPath))
            throw new IOException("Board export destination already exists. Choose a new filename.");
        var source = Path.Combine(DataDirectory, "radio_board_export.ini");
        if (!File.Exists(source))
            throw new IOException("Export a saved vehicle placement from the in-game Radio settings first.");
        Paths.NoLinks(source);
        var text = File.ReadAllText(source, Encoding.UTF8);
        if (!text.Contains("[RadioBoard]", StringComparison.Ordinal) ||
            !text.Contains("[Vehicle.", StringComparison.Ordinal) ||
            Encoding.UTF8.GetByteCount(text) > 65536)
            throw new IOException("PCVR radio board export file is invalid. Export again from in-game Radio settings.");
        File.WriteAllText(destinationPath, text, new UTF8Encoding(false));
        log.Write("PCVR radio board placement exported.");
    }

    public void RecordOriginalNameAndOrder(IReadOnlyDictionary<string, string> newOriginals, IReadOnlyList<string> preferredOrder)
    {
        var root = MusicDirectory;
        Directory.CreateDirectory(root);
        Paths.NoLinks(root);

        var existingFiles = EnumerateMusicFiles(root);
        var originals = ReadOriginalNames(root);
        foreach (var (storedName, originalFilename) in newOriginals)
        {
            if (existingFiles.ContainsKey(storedName) && !string.IsNullOrWhiteSpace(originalFilename))
                originals[storedName] = originalFilename;
        }

        var existingOrdered = OrderedNames(existingFiles.Keys, ReadPlaylistLines(root));
        var mergedOrder = new List<string>(existingFiles.Count);
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var name in preferredOrder)
        {
            if (existingFiles.ContainsKey(name) && seen.Add(name))
                mergedOrder.Add(name);
        }
        foreach (var name in existingOrdered)
        {
            if (seen.Add(name))
                mergedOrder.Add(name);
        }

        WritePlaylistAtomic(root, mergedOrder);
        WriteOriginalNamesAtomic(root, originals);
        WriteRescanMarker(root);
    }

    private static Dictionary<string, FileInfo> EnumerateMusicFiles(string root)
    {
        var map = new Dictionary<string, FileInfo>(StringComparer.Ordinal);
        foreach (var path in Directory.EnumerateFiles(root, "*", SearchOption.TopDirectoryOnly))
        {
            var name = Path.GetFileName(path);
            if (string.IsNullOrEmpty(name) || name.StartsWith('.') || !IsSupportedAudioFile(name)) continue;
            try
            {
                Paths.NoLinks(path);
                var info = new FileInfo(path);
                if (info.Exists && info.Length > 0)
                    map[name] = info;
            }
            catch (IOException) { }
        }
        return map;
    }

    private static string[] ReadPlaylistLines(string root)
    {
        var playlistPath = Path.Combine(root, PlaylistFileName);
        if (!File.Exists(playlistPath)) return [];
        try { return File.ReadAllLines(playlistPath, Encoding.UTF8); }
        catch (IOException) { return []; }
    }

    internal static Dictionary<string, string> ReadOriginalNames(string root)
    {
        var map = new Dictionary<string, string>(StringComparer.Ordinal);
        var path = Path.Combine(root, OriginalNamesFileName);
        if (!File.Exists(path)) return map;
        try
        {
            foreach (var raw in File.ReadAllLines(path, Encoding.UTF8))
            {
                var line = raw.Trim();
                if (line.Length == 0 || line.StartsWith('#') || line.StartsWith('!')) continue;
                var sep = line.IndexOf('=');
                if (sep <= 0) continue;
                var key = UnescapeProperty(line[..sep].Trim());
                var val = UnescapeProperty(line[(sep + 1)..].Trim());
                if (key.Length > 0 && val.Length > 0)
                    map[key] = val;
            }
        }
        catch (IOException) { }
        return map;
    }

    private static void WriteOriginalNamesAtomic(string root, Dictionary<string, string> originals)
    {
        var sb = new StringBuilder();
        sb.AppendLine("# Liberty City VR original music filenames");
        foreach (var (key, value) in originals.OrderBy(kv => kv.Key, StringComparer.Ordinal))
            sb.Append(EscapeProperty(key)).Append('=').AppendLine(EscapeProperty(value));
        WriteFileAtomic(Path.Combine(root, OriginalNamesFileName), Encoding.UTF8.GetBytes(sb.ToString()));
    }

    private static string EscapeProperty(string s) =>
        s.Replace("\\", "\\\\").Replace("=", "\\=").Replace("\n", "").Replace("\r", "");

    private static string UnescapeProperty(string s)
    {
        var sb = new StringBuilder(s.Length);
        for (var i = 0; i < s.Length; i++)
        {
            if (s[i] == '\\' && i + 1 < s.Length)
            {
                i++;
                sb.Append(s[i]);
            }
            else sb.Append(s[i]);
        }
        return sb.ToString();
    }

    private static void WritePlaylistAtomic(string root, IReadOnlyList<string> orderedNames)
    {
        var content = orderedNames.Count == 0 ? "" : string.Join("\n", orderedNames) + "\n";
        WriteFileAtomic(Path.Combine(root, PlaylistFileName), Encoding.UTF8.GetBytes(content));
    }

    private static void WriteRescanMarker(string root) =>
        WriteFileAtomic(Path.Combine(root, RescanMarkerFileName), Encoding.ASCII.GetBytes(DateTime.UtcNow.Ticks.ToString(CultureInfo.InvariantCulture)));

    private static void WriteFileAtomic(string path, byte[] bytes)
    {
        var temp = path + "." + Guid.NewGuid().ToString("N") + ".tmp";
        try
        {
            File.WriteAllBytes(temp, bytes);
            File.Move(temp, path, overwrite: true);
        }
        finally
        {
            if (File.Exists(temp)) File.Delete(temp);
        }
    }

    private static Dictionary<string, CachedTrackRecord> ReadCatalogCache(string root)
    {
        var path = Path.Combine(root, CatalogCacheFileName);
        if (!File.Exists(path)) return new(StringComparer.Ordinal);
        try
        {
            return JsonSerializer.Deserialize<Dictionary<string, CachedTrackRecord>>(File.ReadAllText(path, Encoding.UTF8), JsonOptions)
                ?? new(StringComparer.Ordinal);
        }
        catch (Exception) { return new(StringComparer.Ordinal); }
    }

    private static void TryWriteCatalogCache(string root, Dictionary<string, CachedTrackRecord> cache)
    {
        try
        {
            var bytes = JsonSerializer.SerializeToUtf8Bytes(cache, JsonOptions);
            WriteFileAtomic(Path.Combine(root, CatalogCacheFileName), bytes);
        }
        catch (IOException) { }
    }

    private static string ComputeRevision(string root, FileInfo[] orderedFiles)
    {
        var sb = new StringBuilder();
        foreach (var file in orderedFiles)
            sb.Append(file.Name).Append('\t').Append(file.Length).Append('\t').Append(file.LastWriteTimeUtc.Ticks).Append('\n');
        var hash = SHA256.HashData(Encoding.UTF8.GetBytes(sb.ToString()));
        return Convert.ToHexString(hash).ToLowerInvariant();
    }

    private async Task<MusicEntry> ProbeEntryAsync(FileInfo info, string displayFilename, string? ffprobe, CancellationToken token)
    {
        var ext = info.Extension.TrimStart('.').ToUpperInvariant();
        if (string.IsNullOrWhiteSpace(ffprobe))
        {
            return new MusicEntry
            {
                Name = info.Name,
                Filename = displayFilename,
                Bytes = info.Length,
                Format = ext
            };
        }

        try
        {
            var result = await runner.Run(ffprobe, ["-v", "error", "-show_format", "-show_streams", "-of", "json", info.FullName], showOutput: false, check: false, token: token);
            if (result.ExitCode != 0 || string.IsNullOrWhiteSpace(result.StandardOutput))
                return new MusicEntry { Name = info.Name, Filename = displayFilename, Bytes = info.Length, Format = ext };

            using var doc = JsonDocument.Parse(result.StandardOutput);
            var root = doc.RootElement;
            string artist = "", album = "", title = "", track = "", genre = "", year = "", codec = "";
            int sampleRate = 0, channels = 0, bitrate = 0;
            long durationMs = 0;

            if (root.TryGetProperty("streams", out var streams) && streams.ValueKind == JsonValueKind.Array)
            {
                foreach (var s in streams.EnumerateArray())
                {
                    if (s.TryGetProperty("codec_type", out var ct) && ct.GetString() == "audio")
                    {
                        if (s.TryGetProperty("codec_name", out var cn)) codec = cn.GetString() ?? "";
                        if (s.TryGetProperty("sample_rate", out var sr) && int.TryParse(sr.ToString(), out var parsedSr)) sampleRate = parsedSr;
                        if (s.TryGetProperty("channels", out var ch)) channels = ch.GetInt32();
                        if (s.TryGetProperty("bit_rate", out var br) && int.TryParse(br.ToString(), out var parsedBr)) bitrate = parsedBr;
                        if (s.TryGetProperty("duration", out var sd) && double.TryParse(sd.ToString(), NumberStyles.Float, CultureInfo.InvariantCulture, out var sSec) && double.IsFinite(sSec) && sSec > 0)
                            durationMs = (long)(sSec * 1000);
                        ReadTags(s, ref artist, ref album, ref title, ref track, ref genre, ref year);
                        break;
                    }
                }
            }

            if (root.TryGetProperty("format", out var format) && format.ValueKind == JsonValueKind.Object)
            {
                if (format.TryGetProperty("duration", out var fd) && double.TryParse(fd.ToString(), NumberStyles.Float, CultureInfo.InvariantCulture, out var fSec) && double.IsFinite(fSec) && fSec > 0)
                    durationMs = (long)(fSec * 1000);
                if (bitrate == 0 && format.TryGetProperty("bit_rate", out var fbr) && int.TryParse(fbr.ToString(), out var parsedFbr))
                    bitrate = parsedFbr;
                ReadTags(format, ref artist, ref album, ref title, ref track, ref genre, ref year);
            }

            return new MusicEntry
            {
                Name = info.Name,
                Filename = displayFilename,
                Artist = artist,
                Album = album,
                Title = title,
                Track = track,
                Genre = genre,
                Year = year,
                Bytes = info.Length,
                Duration = durationMs,
                Format = ext,
                Mime = codec,
                SampleRate = sampleRate,
                Channels = channels,
                Bitrate = bitrate
            };
        }
        catch (Exception)
        {
            return new MusicEntry { Name = info.Name, Filename = displayFilename, Bytes = info.Length, Format = ext };
        }
    }

    private static void ReadTags(JsonElement element, ref string artist, ref string album, ref string title, ref string track, ref string genre, ref string year)
    {
        if (!element.TryGetProperty("tags", out var tags) || tags.ValueKind != JsonValueKind.Object) return;
        foreach (var prop in tags.EnumerateObject())
        {
            var val = prop.Value.GetString() ?? "";
            if (string.IsNullOrWhiteSpace(val)) continue;
            switch (prop.Name.ToLowerInvariant())
            {
                case "artist" when artist.Length == 0: artist = val; break;
                case "album" when album.Length == 0: album = val; break;
                case "title" when title.Length == 0: title = val; break;
                case "track" when track.Length == 0: track = val; break;
                case "genre" when genre.Length == 0: genre = val; break;
                case "date" or "year" when year.Length == 0: year = val; break;
            }
        }
    }

    private async Task<string?> TryResolveFfprobeAsync(CancellationToken token)
    {
        try { return await ResolveFfprobeRequiredAsync(token); }
        catch (Exception) { return null; }
    }

    private async Task<string> ResolveFfprobeRequiredAsync(CancellationToken token)
    {
        if (!string.IsNullOrWhiteSpace(settings.Ffprobe))
        {
            var configured = Paths.FindExecutable(settings.Ffprobe);
            if (configured is not null) return configured;
            if (Path.IsPathRooted(settings.Ffprobe) && File.Exists(settings.Ffprobe)) return settings.Ffprobe;
            if (runner is not CommandRunner) return settings.Ffprobe;
        }
        if (Paths.FindExecutable("ffprobe") is { } onPath) return onPath;
        try
        {
            var resolved = await new FfmpegTools(settings, runner, log).Resolve(token);
            if (!string.IsNullOrWhiteSpace(resolved.Ffprobe)) return resolved.Ffprobe;
        }
        catch (Exception) when (!settings.AllowToolDownloads) { }
        throw new IOException("ffprobe executable was not found. Configure ffprobe in Settings → Common Tools & General or enable pinned tool downloads.");
    }
}

/// <summary>
/// Non-destructively synchronizes custom radio music libraries and playlist order
/// between PCVR (&lt;PcvrData&gt;/mp3) and a connected standalone headset (gamedata/mp3).
/// </summary>
public static class MusicSync
{
    public static async Task<MusicSyncResult> SyncPcvrToHeadsetAsync(
        ManagerSettings settings,
        GameTarget pcvrTarget,
        QuestDevice device,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        var local = new LocalMusicLibrary(settings, runner, log, pcvrTarget);
        var pcvrSnapshot = await local.ReadAsync(token);
        if (pcvrSnapshot.Tracks.Count == 0)
            throw new IOException("No PCVR music tracks found to sync. Import tracks into PCVR first.");

        var sourcePaths = pcvrSnapshot.Tracks
            .Select(t => Paths.Child(local.MusicDirectory, t.Name))
            .Where(File.Exists)
            .ToArray();
        var originalNamesByHash = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var pcvrSafeOrder = new List<string>(sourcePaths.Length);

        var importer = new MusicImporter(settings, runner, log, _ => Task.FromResult<QuestDevice?>(device));
        var beforeClient = new MusicLibraryClient(device, settings, log);
        var before = await beforeClient.Read(token);
        var existingBefore = before.Tracks.Select(t => t.Name).ToHashSet(StringComparer.Ordinal);

        await importer.Import(new ActionOptions { MusicSources = sourcePaths }, token);

        foreach (var path in sourcePaths)
        {
            token.ThrowIfCancellationRequested();
            var hash = Digests.Sha256(path);
            var storedOnPcvr = Path.GetFileName(path);
            var entry = pcvrSnapshot.Tracks.FirstOrDefault(t => string.Equals(t.Name, storedOnPcvr, StringComparison.Ordinal));
            var safeName = MusicImporter.SafeName(storedOnPcvr, hash);
            pcvrSafeOrder.Add(safeName);
            if (!string.IsNullOrWhiteSpace(entry?.Filename))
                originalNamesByHash[safeName] = entry.Filename;
        }

        // Preserve original human-readable filenames on headset when PCVR stored SafeName
        var info = await MusicImporter.Provider(device, "info", null, token);
        var supportsOriginalName = info.TryGetProperty("version", out var ver) && ver.GetInt32() >= 2;
        if (supportsOriginalName)
        {
            foreach (var (safeName, origName) in originalNamesByHash)
            {
                token.ThrowIfCancellationRequested();
                try
                {
                    await MusicImporter.Provider(device, "original-name",
                        JsonSerializer.Serialize(new { name = safeName, filename = origName }), token);
                }
                catch (IOException) { }
            }
        }

        var after = await beforeClient.Read(token);
        var afterNames = after.Tracks.Select(t => t.Name).ToHashSet(StringComparer.Ordinal);
        var mergedOrder = new List<string>(after.Tracks.Count);
        var seen = new HashSet<string>(StringComparer.Ordinal);
        foreach (var safeName in pcvrSafeOrder)
        {
            if (afterNames.Contains(safeName) && seen.Add(safeName))
                mergedOrder.Add(safeName);
        }
        foreach (var track in after.Tracks)
        {
            if (seen.Add(track.Name))
                mergedOrder.Add(track.Name);
        }

        if (!after.Tracks.Select(t => t.Name).SequenceEqual(mergedOrder, StringComparer.Ordinal))
            await beforeClient.SaveOrder(after.Revision, [.. mergedOrder], token);

        var copied = after.Tracks.Count(t => !existingBefore.Contains(t.Name));
        var skipped = Math.Max(0, sourcePaths.Length - copied);
        var summary = $"Synced PCVR → Headset: {copied} uploaded, {skipped} already present ({mergedOrder.Count} total on headset).";
        log.Write(summary);
        return new MusicSyncResult(copied, skipped, mergedOrder.Count, summary);
    }

    public static async Task<MusicSyncResult> SyncHeadsetToPcvrAsync(
        ManagerSettings settings,
        GameTarget pcvrTarget,
        QuestDevice device,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        var headsetClient = new MusicLibraryClient(device, settings, log);
        var headsetSnapshot = await headsetClient.Read(token);
        if (headsetSnapshot.Tracks.Count == 0)
            throw new IOException("No custom music tracks found on the connected headset.");

        var local = new LocalMusicLibrary(settings, runner, log, pcvrTarget);
        var pcvrDir = local.MusicDirectory;
        Directory.CreateDirectory(pcvrDir);
        Paths.NoLinks(pcvrDir);

        var remoteMp3Dir = QuestDevice.GameData + "/mp3";
        var copied = 0;
        var skipped = 0;
        var newOriginals = new Dictionary<string, string>(StringComparer.Ordinal);
        var preferredOrder = new List<string>(headsetSnapshot.Tracks.Count);

        foreach (var track in headsetSnapshot.Tracks)
        {
            token.ThrowIfCancellationRequested();
            if (string.IsNullOrWhiteSpace(track.Name) || track.Name.Contains('/') || track.Name.Contains('\\') || track.Name.StartsWith('.'))
                continue;

            var destination = Paths.Child(pcvrDir, track.Name);
            preferredOrder.Add(track.Name);
            if (!string.IsNullOrWhiteSpace(track.Filename))
                newOriginals[track.Name] = track.Filename;

            var remotePath = remoteMp3Dir + "/" + track.Name;
            var shaResult = await device.Shell("sha256sum " + QuestDevice.Quote(remotePath), token, check: false);
            var remoteHash = shaResult.ExitCode == 0
                ? shaResult.StandardOutput.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault()
                : null;

            if (File.Exists(destination))
            {
                Paths.NoLinks(destination);
                var existingInfo = new FileInfo(destination);
                var hashMatches = !string.IsNullOrWhiteSpace(remoteHash) && remoteHash.Length == 64 &&
                    Digests.Sha256(destination).Equals(remoteHash, StringComparison.OrdinalIgnoreCase);
                var sizeMatches = string.IsNullOrWhiteSpace(remoteHash) && track.Bytes > 0 && existingInfo.Length == track.Bytes;
                if (hashMatches || sizeMatches)
                {
                    skipped++;
                    log.Write("Already present in PCVR: " + (string.IsNullOrWhiteSpace(track.Filename) ? track.Name : track.Filename));
                    continue;
                }
            }

            var tempLocal = Paths.Child(pcvrDir, ".pull-" + Guid.NewGuid().ToString("N") + ".tmp");
            try
            {
                await device.Run(["pull", remotePath, tempLocal], token);
                if (!File.Exists(tempLocal) || new FileInfo(tempLocal).Length == 0)
                    throw new IOException("Pulled headset music track was empty: " + track.Name);
                if (!string.IsNullOrWhiteSpace(remoteHash) && remoteHash.Length == 64)
                {
                    var localHash = Digests.Sha256(tempLocal);
                    if (!localHash.Equals(remoteHash, StringComparison.OrdinalIgnoreCase))
                        throw new IOException("Pulled headset music track checksum mismatch: " + track.Name);
                }
                File.Move(tempLocal, destination, overwrite: true);
                copied++;
                log.Write("Pulled to PCVR: " + (string.IsNullOrWhiteSpace(track.Filename) ? track.Name : track.Filename));
            }
            finally
            {
                if (File.Exists(tempLocal)) File.Delete(tempLocal);
            }
        }

        local.RecordOriginalNameAndOrder(newOriginals, preferredOrder);
        var finalSnapshot = await local.ReadAsync(token);
        var summary = $"Synced Headset → PCVR: {copied} pulled, {skipped} already present ({finalSnapshot.Tracks.Count} total in PCVR).";
        log.Write(summary);
        return new MusicSyncResult(copied, skipped, finalSnapshot.Tracks.Count, summary);
    }
}
