using System.Formats.Tar;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record ReleaseCatalogEntry(
    string Tag,
    string Title,
    string ReleaseUrl,
    bool IsNewer,
    string? PcvrArchiveName,
    string? PcvrArchiveUrl,
    string? PcvrSha256Url,
    bool IsLightweightPcvrArchive,
    string SourceTarballUrl,
    string SourceZipballUrl);

public sealed record StandaloneSourceImportResult(
    string Tag,
    string SourceDirectory,
    int VersionCode,
    string VersionName);

public sealed record StandaloneCacheSummary(
    long BuildBytes,
    long StagingBytes,
    string? LatestApkPath,
    string? InstalledSourceTag)
{
    public long TotalCacheBytes => BuildBytes + StagingBytes;
}

/// <summary>
/// Manages GitHub Release catalog discovery, GitHub auto-generated Source code (.tar.gz/.zip)
/// downloads and local imports for Standalone APK builds, and clean single-workspace cache management.
/// </summary>
public static class ReleaseSourceManager
{
    public const string SourceTagFile = "SOURCE-TAG.txt";
    private const string ReleasesApiUrl = "https://api.github.com/repos/kornacious/liberty-city-vr/releases?per_page=30";
    private const string GithubRepoBase = "https://github.com/kornacious/liberty-city-vr";

    public static string GithubSourceTarballUrl(string tag) =>
        $"{GithubRepoBase}/archive/refs/tags/{Uri.EscapeDataString(tag.Trim())}.tar.gz";

    public static string GithubSourceZipballUrl(string tag) =>
        $"{GithubRepoBase}/archive/refs/tags/{Uri.EscapeDataString(tag.Trim())}.zip";

    public static bool IsTrustedSourceArchiveUrl(string? url)
    {
        if (string.IsNullOrWhiteSpace(url) || !Uri.TryCreate(url.Trim(), UriKind.Absolute, out var uri))
            return false;
        if (!string.Equals(uri.Scheme, Uri.UriSchemeHttps, StringComparison.OrdinalIgnoreCase))
            return false;
        if (string.Equals(uri.Host, "github.com", StringComparison.OrdinalIgnoreCase))
            return uri.AbsolutePath.StartsWith("/kornacious/liberty-city-vr/archive/", StringComparison.OrdinalIgnoreCase);
        if (string.Equals(uri.Host, "api.github.com", StringComparison.OrdinalIgnoreCase))
            return uri.AbsolutePath.StartsWith("/repos/kornacious/liberty-city-vr/", StringComparison.OrdinalIgnoreCase);
        return false;
    }

    public static string? ReadInstalledSourceTag(StandaloneWorkspacePaths standalone)
    {
        try
        {
            if (!Paths.IsRepository(standalone.SourceDirectory))
                return null;
            var marker = Path.Combine(standalone.SourceDirectory, SourceTagFile);
            if (File.Exists(marker))
            {
                var raw = File.ReadAllText(marker).Trim();
                if (!string.IsNullOrWhiteSpace(raw))
                    return raw.StartsWith('v') || raw.StartsWith('V') ? raw : "v" + raw;
            }
            return ReleaseInstallers.DefaultReleaseTag(standalone.SourceDirectory);
        }
        catch (Exception)
        {
            return null;
        }
    }

    public static async Task<IReadOnlyList<ReleaseCatalogEntry>> FetchReleaseCatalogAsync(
        string currentTag,
        GameTarget desktopTarget,
        CancellationToken token = default)
    {
        var results = new List<ReleaseCatalogEntry>();
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(10));
            using var client = new HttpClient();
            client.DefaultRequestHeaders.UserAgent.ParseAdd("LibertyCityVR-Launcher/1.0");
            client.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
            using var response = await client.GetAsync(ReleasesApiUrl, timeout.Token);
            if (!response.IsSuccessStatusCode)
                return await FallbackSingleReleaseAsync(currentTag, desktopTarget, token);

            await using var stream = await response.Content.ReadAsStreamAsync(timeout.Token);
            using var doc = await JsonDocument.ParseAsync(stream, cancellationToken: timeout.Token);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return await FallbackSingleReleaseAsync(currentTag, desktopTarget, token);

            foreach (var rel in doc.RootElement.EnumerateArray())
            {
                if (rel.TryGetProperty("draft", out var draftProp) && draftProp.GetBoolean()) continue;
                var tag = rel.TryGetProperty("tag_name", out var tagProp) ? tagProp.GetString() : null;
                if (string.IsNullOrWhiteSpace(tag) || !ReleaseUpdateChecker.IsLauncherEligibleTag(tag)) continue;

                var title = rel.TryGetProperty("name", out var nameProp) && !string.IsNullOrWhiteSpace(nameProp.GetString())
                    ? nameProp.GetString()!
                    : $"Liberty City VR {tag}";
                var htmlUrl = rel.TryGetProperty("html_url", out var urlProp) && !string.IsNullOrWhiteSpace(urlProp.GetString())
                    ? urlProp.GetString()!
                    : ReleaseUpdateChecker.LatestReleaseUrl;

                var pcvrName = ReleaseInstallers.ArchiveName(tag, desktopTarget);
                var legacyUpdateName = PcvrPortableUpdater.UpdateArchiveName(tag, desktopTarget);
                var assetsByName = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
                if (rel.TryGetProperty("assets", out var assetsProp) && assetsProp.ValueKind == JsonValueKind.Array)
                {
                    foreach (var asset in assetsProp.EnumerateArray())
                    {
                        var name = asset.TryGetProperty("name", out var n) ? n.GetString() : null;
                        var url = asset.TryGetProperty("browser_download_url", out var u) ? u.GetString() : null;
                        if (!string.IsNullOrWhiteSpace(name) && !string.IsNullOrWhiteSpace(url) &&
                            Uri.TryCreate(url, UriKind.Absolute, out var parsed) && parsed.Scheme == Uri.UriSchemeHttps)
                        {
                            assetsByName[name] = url;
                        }
                    }
                }

                string? chosenName = null;
                string? archiveUrl = null;
                string? shaUrl = null;
                var isLight = false;
                if (assetsByName.TryGetValue(pcvrName, out var mainUrl))
                {
                    chosenName = pcvrName;
                    archiveUrl = mainUrl;
                    assetsByName.TryGetValue(pcvrName + ".sha256", out shaUrl);
                    isLight = true;
                }
                else if (assetsByName.TryGetValue(legacyUpdateName, out var updateUrl))
                {
                    chosenName = legacyUpdateName;
                    archiveUrl = updateUrl;
                    assetsByName.TryGetValue(legacyUpdateName + ".sha256", out shaUrl);
                    isLight = true;
                }

                results.Add(new ReleaseCatalogEntry(
                    Tag: tag,
                    Title: title,
                    ReleaseUrl: htmlUrl,
                    IsNewer: ReleaseUpdateChecker.IsNewer(tag, currentTag),
                    PcvrArchiveName: chosenName ?? pcvrName,
                    PcvrArchiveUrl: archiveUrl,
                    PcvrSha256Url: shaUrl,
                    IsLightweightPcvrArchive: isLight,
                    SourceTarballUrl: GithubSourceTarballUrl(tag),
                    SourceZipballUrl: GithubSourceZipballUrl(tag)));
            }
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or OperationCanceledException or JsonException)
        {
            return await FallbackSingleReleaseAsync(currentTag, desktopTarget, token);
        }

        return results;
    }

    private static async Task<IReadOnlyList<ReleaseCatalogEntry>> FallbackSingleReleaseAsync(
        string currentTag, GameTarget desktopTarget, CancellationToken token)
    {
        var status = await ReleaseUpdateChecker.CheckAsync(currentTag, token);
        if (status is null || !ReleaseUpdateChecker.IsLauncherEligibleTag(status.LatestTag))
            return [];
        return
        [
            new ReleaseCatalogEntry(
                Tag: status.LatestTag,
                Title: $"Liberty City VR {status.LatestTag}",
                ReleaseUrl: status.ReleaseUrl,
                IsNewer: status.IsUpdateAvailable,
                PcvrArchiveName: ReleaseInstallers.ArchiveName(status.LatestTag, desktopTarget),
                PcvrArchiveUrl: null,
                PcvrSha256Url: null,
                IsLightweightPcvrArchive: true,
                SourceTarballUrl: GithubSourceTarballUrl(status.LatestTag),
                SourceZipballUrl: GithubSourceZipballUrl(status.LatestTag))
        ];
    }

    /// <summary>
    /// Downloads GitHub's automatic Source code (.tar.gz, with .zip fallback) for a tagged release,
    /// validates the extracted repository structure and overlay/VERSION tag match, and atomically
    /// installs it into standalone/source/.
    /// </summary>
    public static async Task<StandaloneSourceImportResult> DownloadAndExtractSourceAsync(
        ReleaseCatalogEntry release,
        StandaloneWorkspacePaths standalone,
        string downloadsDir,
        PrivateLog log,
        CancellationToken token)
    {
        if (!ReleaseUpdateChecker.IsLauncherEligibleTag(release.Tag))
            throw new InvalidDataException($"Release {release.Tag} is below the minimum supported tag ({ReleaseUpdateChecker.MinimumLauncherTag}).");

        if (!IsTrustedSourceArchiveUrl(release.SourceTarballUrl) && !IsTrustedSourceArchiveUrl(release.SourceZipballUrl))
            throw new InvalidDataException("Refusing to download source archive from an untrusted URL.");

        Directory.CreateDirectory(downloadsDir);
        var safeTag = release.Tag.Trim().Replace('/', '_').Replace('\\', '_');
        var tarPath = Paths.Child(downloadsDir, $"liberty-city-vr-source-{safeTag}.tar.gz");
        var zipPath = Paths.Child(downloadsDir, $"liberty-city-vr-source-{safeTag}.zip");

        string downloadedArchive;
        if (IsTrustedSourceArchiveUrl(release.SourceTarballUrl))
        {
            try
            {
                log.Write($"Downloading GitHub source archive ({release.Tag}.tar.gz)…");
                await DownloadFreshAsync(release.SourceTarballUrl, tarPath, log, token);
                downloadedArchive = tarPath;
            }
            catch (Exception ex) when (ex is HttpRequestException or IOException && IsTrustedSourceArchiveUrl(release.SourceZipballUrl))
            {
                log.Write($"Source .tar.gz download failed ({ex.Message}); trying .zip fallback…");
                await DownloadFreshAsync(release.SourceZipballUrl, zipPath, log, token);
                downloadedArchive = zipPath;
            }
        }
        else
        {
            log.Write($"Downloading GitHub source archive ({release.Tag}.zip)…");
            await DownloadFreshAsync(release.SourceZipballUrl, zipPath, log, token);
            downloadedArchive = zipPath;
        }

        return ExtractAndInstallSourceArchive(downloadedArchive, standalone, expectedTag: release.Tag, log: log, token: token);
    }

    /// <summary>
    /// Validates and extracts a local GitHub Source code (.zip or .tar.gz) archive into standalone/source/.
    /// </summary>
    public static StandaloneSourceImportResult ImportLocalSourceArchive(
        string archivePath,
        StandaloneWorkspacePaths standalone,
        PrivateLog log,
        CancellationToken token)
    {
        if (string.IsNullOrWhiteSpace(archivePath) || !File.Exists(archivePath))
            throw new IOException("Choose an existing Liberty City VR source archive (.zip or .tar.gz).");
        Paths.NoLinks(archivePath);
        return ExtractAndInstallSourceArchive(archivePath, standalone, expectedTag: null, log: log, token: token);
    }

    internal static StandaloneSourceImportResult ExtractAndInstallSourceArchive(
        string archivePath,
        StandaloneWorkspacePaths standalone,
        string? expectedTag,
        PrivateLog log,
        CancellationToken token)
    {
        Directory.CreateDirectory(standalone.Root);
        var staging = Path.Combine(standalone.Root, ".source-stage-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(staging);

        try
        {
            log.Write($"Extracting source archive {Path.GetFileName(archivePath)}…");
            if (archivePath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            {
                Toolchain.ExtractZip(archivePath, staging, token);
            }
            else if (archivePath.EndsWith(".tar.gz", StringComparison.OrdinalIgnoreCase) ||
                     archivePath.EndsWith(".tgz", StringComparison.OrdinalIgnoreCase))
            {
                ExtractTarGzSafely(archivePath, staging, token);
            }
            else
            {
                throw new InvalidDataException("Unsupported source archive format. Choose a .zip or .tar.gz archive.");
            }

            // Unwrap GitHub's single top-level directory (e.g., liberty-city-vr-0.9.13/) if present.
            var sourceRoot = LocateRepositoryRoot(staging)
                ?? throw new InvalidDataException("The source archive does not contain a valid Liberty City VR repository (missing overlay/android/app/build.gradle.kts, patches/, or librw/).");

            var (versionCode, versionName) = Workflows.TryReadSourceKitVersion(sourceRoot);
            if (versionCode <= 0 || string.IsNullOrWhiteSpace(versionName))
                throw new InvalidDataException("The source archive is missing a valid overlay/VERSION file.");

            var detectedTag = versionName.StartsWith('v') || versionName.StartsWith('V') ? versionName : "v" + versionName;
            if (!ReleaseUpdateChecker.IsGameReleaseTag(detectedTag))
                throw new InvalidDataException($"Source archive version {detectedTag} is below the minimum supported game release ({ReleaseUpdateChecker.MinimumGameTag}).");

            var overlayVersionFile = Path.Combine(sourceRoot, "overlay", "VERSION");
            if (File.Exists(overlayVersionFile))
            {
                var minLauncher = ReleaseUpdateChecker.ParseMinLauncherVersion(File.ReadAllText(overlayVersionFile));
                var currentLauncher = LauncherProfiles.GetEmbeddedLauncherTag();
                if (!ReleaseUpdateChecker.MeetsMinLauncherVersion(currentLauncher, minLauncher))
                    throw new InvalidDataException($"Liberty City VR {detectedTag} requires Launcher {ReleaseUpdateChecker.FormatLauncherDisplayVersion(minLauncher)} or newer (installed: {ReleaseUpdateChecker.FormatLauncherDisplayVersion(currentLauncher)}). Update the Launcher first in Version & Update.");
            }

            if (!string.IsNullOrWhiteSpace(expectedTag))
            {
                var normExpected = expectedTag.Trim().TrimStart('v', 'V');
                var normDetected = detectedTag.Trim().TrimStart('v', 'V');
                if (!string.Equals(normExpected, normDetected, StringComparison.OrdinalIgnoreCase))
                    throw new InvalidDataException($"Source archive overlay/VERSION ({detectedTag}) does not match selected release tag ({expectedTag}).");
            }

            var finalTag = string.IsNullOrWhiteSpace(expectedTag) ? detectedTag : expectedTag.Trim();
            if (!finalTag.StartsWith('v') && !finalTag.StartsWith('V'))
                finalTag = "v" + finalTag;

            File.WriteAllText(Paths.Child(sourceRoot, SourceTagFile), finalTag + "\n", Encoding.ASCII);

            // Atomic swap into standalone/source/
            var backup = Path.Combine(standalone.Root, ".source-prev-" + Guid.NewGuid().ToString("N"));
            var hadExisting = Directory.Exists(standalone.SourceDirectory);
            if (hadExisting)
                Directory.Move(standalone.SourceDirectory, backup);
            try
            {
                Directory.Move(sourceRoot, standalone.SourceDirectory);
                if (hadExisting && Directory.Exists(backup))
                    Directory.Delete(backup, recursive: true);
            }
            catch
            {
                if (hadExisting && !Directory.Exists(standalone.SourceDirectory) && Directory.Exists(backup))
                    Directory.Move(backup, standalone.SourceDirectory);
                throw;
            }

            log.Write($"Prepared standalone source kit {finalTag} (versionCode {versionCode}) at {standalone.SourceDirectory}.");
            return new StandaloneSourceImportResult(finalTag, standalone.SourceDirectory, versionCode, versionName);
        }
        finally
        {
            if (Directory.Exists(staging))
            {
                try { Directory.Delete(staging, recursive: true); } catch (IOException) { }
            }
        }
    }

    public static StandaloneCacheSummary InspectCache(StandaloneWorkspacePaths standalone)
    {
        var buildBytes = MeasureDirectoryBytes(standalone.BuildDirectory);
        var stagingBytes = MeasureDirectoryBytes(standalone.StagingDirectory);
        string? latestApk = null;
        if (Directory.Exists(standalone.ApksDirectory))
        {
            latestApk = Directory.EnumerateFiles(standalone.ApksDirectory, "*.apk", SearchOption.TopDirectoryOnly)
                .OrderByDescending(File.GetLastWriteTimeUtc)
                .FirstOrDefault();
        }
        return new StandaloneCacheSummary(
            BuildBytes: buildBytes,
            StagingBytes: stagingBytes,
            LatestApkPath: latestApk,
            InstalledSourceTag: ReadInstalledSourceTag(standalone));
    }

    /// <summary>
    /// Cleans standalone/build/ (and optionally standalone/staging/) to reclaim disk space,
    /// leaving standalone/re3/, standalone/source/, standalone/apks/, and tools/ intact.
    /// </summary>
    public static long CleanStandaloneBuildCache(StandaloneWorkspacePaths standalone, bool includeStaging = false)
    {
        long reclaimed = 0;
        if (Directory.Exists(standalone.BuildDirectory))
        {
            Paths.NoLinks(standalone.BuildDirectory);
            reclaimed += MeasureDirectoryBytes(standalone.BuildDirectory);
            Directory.Delete(standalone.BuildDirectory, recursive: true);
        }
        if (includeStaging && Directory.Exists(standalone.StagingDirectory))
        {
            Paths.NoLinks(standalone.StagingDirectory);
            reclaimed += MeasureDirectoryBytes(standalone.StagingDirectory);
            Directory.Delete(standalone.StagingDirectory, recursive: true);
        }
        return reclaimed;
    }

    private static async Task DownloadFreshAsync(string url, string destination, PrivateLog log, CancellationToken token)
    {
        var temp = destination + ".dl-" + Guid.NewGuid().ToString("N");
        try
        {
            await Toolchain.DownloadFile(url, temp, log, token);
            File.Move(temp, destination, overwrite: true);
        }
        finally
        {
            if (File.Exists(temp)) File.Delete(temp);
        }
    }

    private static string? LocateRepositoryRoot(string extractedRoot)
    {
        if (IsCompleteSourceKit(extractedRoot))
            return extractedRoot;
        var subDirs = Directory.GetDirectories(extractedRoot);
        if (subDirs.Length == 1 && IsCompleteSourceKit(subDirs[0]))
            return subDirs[0];
        return null;
    }

    private static bool IsCompleteSourceKit(string dir) =>
        Paths.IsRepository(dir) &&
        Directory.Exists(Path.Combine(dir, "librw")) &&
        Directory.EnumerateFiles(Path.Combine(dir, "patches"), "*.patch").Any() &&
        File.Exists(Path.Combine(dir, "overlay", "VERSION"));

    private static void ExtractTarGzSafely(string tarGzPath, string destination, CancellationToken token)
    {
        Directory.CreateDirectory(destination);
        using var fileStream = File.OpenRead(tarGzPath);
        using var gzipStream = new GZipStream(fileStream, CompressionMode.Decompress);
        using var reader = new TarReader(gzipStream);
        while (reader.GetNextEntry() is { } entry)
        {
            token.ThrowIfCancellationRequested();
            if (entry.EntryType is TarEntryType.GlobalExtendedAttributes or TarEntryType.ExtendedAttributes)
                continue;
            if (entry.EntryType is TarEntryType.SymbolicLink or TarEntryType.HardLink)
                throw new InvalidDataException("Source archive contains a symbolic or hard link.");
            var rawName = entry.Name.Replace('\\', '/').TrimStart('/');
            if (rawName.StartsWith("./", StringComparison.Ordinal))
                rawName = rawName[2..];
            rawName = rawName.TrimEnd('/');
            if (rawName.Length == 0 || rawName == ".")
                continue;

            var target = Paths.Child(destination, rawName);
            if (entry.EntryType == TarEntryType.Directory)
            {
                Directory.CreateDirectory(target);
            }
            else if (entry.EntryType is TarEntryType.RegularFile or TarEntryType.V7RegularFile)
            {
                Directory.CreateDirectory(Path.GetDirectoryName(target)!);
                entry.ExtractToFile(target, overwrite: true);
            }
        }
    }

    private static long MeasureDirectoryBytes(string path)
    {
        if (!Directory.Exists(path)) return 0;
        long total = 0;
        try
        {
            foreach (var file in Directory.EnumerateFiles(path, "*", SearchOption.AllDirectories))
            {
                try { total += new FileInfo(file).Length; } catch (IOException) { }
            }
        }
        catch (Exception) { }
        return total;
    }
}
