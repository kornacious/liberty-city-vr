using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record PortableUpdateManifest(
    int SchemaVersion,
    string Tag,
    string Target,
    string Revision,
    string? MinLauncherVersion = null);

public sealed record PortableReleaseOption(
    string Tag,
    string Title,
    string ReleaseUrl,
    string ArchiveName,
    string? ArchiveUrl,
    string? Sha256Url,
    bool IsLightweightUpdateArchive,
    bool IsNewer);

public sealed record LauncherReleaseOption(
    string Tag,
    string DisplayVersion,
    string Title,
    string ReleaseUrl,
    string ArchiveName,
    string? ArchiveUrl,
    string? Sha256Url,
    string? SetupUrl,
    bool IsNewer);

public sealed record PortableUpdateApplyResult(
    string Tag,
    string InstallRoot,
    bool AppUpdated,
    bool LauncherHandoffScheduled,
    string? HandoffStagedLauncherDir);

public sealed record InstalledPcvrInstallOptions(
    string? PcFolder = null,
    string? XboxIsoPath = null,
    bool AllowUnverifiedXboxIso = false,
    bool InstallUpstate = false,
    string? UpstateArchive = null,
    bool InstallTriPack = false,
    string? TriPackArchive = null,
    bool ForceReinstallAssets = false);

public sealed record LegacyPcvrMigrationResult(
    int CopiedVariants,
    bool CopiedSaves,
    bool CopiedUpstate,
    bool CopiedTriPack);

/// <summary>
/// Packages, installs, migrates, and updates portable PCVR installations containing strictly
/// app/, launcher/, tools/, and port overlay files — NEVER original game data (data/) or user saves/configs (user/).
/// Supports both unified LauncherMode.Installed (&lt;Root&gt;/pcvr/{app,data,user}) and legacy LauncherMode.PcvrPortable.
/// </summary>
public static class PcvrPortableUpdater
{
    public const string ManifestFileName = "UPDATE-MANIFEST.json";
    public const string UpdateFolderName = "Liberty-City-VR-Update";
    public const string PcvrReleaseFolderName = "Liberty-City-VR-PCVR";
    public const string PcvrReleaseManifestFileName = "RELEASE-MANIFEST.json";
    public const string LauncherReleaseFolderName = "Liberty-City-VR-Launcher";
    public const string LauncherReleaseManifestFileName = "LAUNCHER-MANIFEST.json";
    private const string ReleasesApiUrl = "https://api.github.com/repos/kornacious/liberty-city-vr/releases?per_page=30";

    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true
    };

    public static string UpdateArchiveName(string releaseTag, GameTarget target) => target switch
    {
        GameTarget.WindowsPcvr => $"Liberty-City-VR-{releaseTag}-Windows-PCVR-x64-update.zip",
        GameTarget.LinuxPcvr => $"Liberty-City-VR-{releaseTag}-Linux-PCVR-x64-update.tar.gz",
        _ => throw new InvalidDataException("PCVR update archives apply only to Windows PCVR or Linux PCVR.")
    };

    public static Task<ReleaseInstallerResult> PackagePcvrReleaseArchive(
        string stagedAppDir,
        string? stagedLauncherRuntimeDir,
        string? stagedToolsDir,
        string repository,
        string? portAssetsManifestPath,
        string tag,
        string revision,
        GameTarget target,
        string outputDir,
        string stagingDir,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token) =>
        PackageArchiveCore(
            stagedAppDir,
            stagedLauncherRuntimeDir,
            stagedToolsDir,
            repository,
            portAssetsManifestPath,
            tag,
            revision,
            target,
            outputDir,
            stagingDir,
            runner,
            log,
            token,
            folderName: PcvrReleaseFolderName,
            manifestFileName: PcvrReleaseManifestFileName,
            archiveFileName: ReleaseInstallers.ArchiveName(tag, target),
            stagingSubdir: "pcvr-release-pkg");

    /// <summary>
    /// Stages and packages a lightweight PCVR update archive (app + port overlays + optional launcher/tools)
    /// from an already-built ReleaseInstallers staging tree. Never includes data/ or user/.
    /// </summary>
    public static Task<ReleaseInstallerResult> PackageUpdateArchive(
        string stagedAppDir,
        string? stagedLauncherRuntimeDir,
        string? stagedToolsDir,
        string repository,
        string? portAssetsManifestPath,
        string tag,
        string revision,
        GameTarget target,
        string outputDir,
        string stagingDir,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token) =>
        PackageArchiveCore(
            stagedAppDir,
            stagedLauncherRuntimeDir,
            stagedToolsDir,
            repository,
            portAssetsManifestPath,
            tag,
            revision,
            target,
            outputDir,
            stagingDir,
            runner,
            log,
            token,
            folderName: UpdateFolderName,
            manifestFileName: ManifestFileName,
            archiveFileName: UpdateArchiveName(tag, target),
            stagingSubdir: "update-pkg");

    private static async Task<ReleaseInstallerResult> PackageArchiveCore(
        string stagedAppDir,
        string? stagedLauncherRuntimeDir,
        string? stagedToolsDir,
        string repository,
        string? portAssetsManifestPath,
        string tag,
        string revision,
        GameTarget target,
        string outputDir,
        string stagingDir,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        string folderName,
        string manifestFileName,
        string archiveFileName,
        string stagingSubdir)
    {
        var linux = target == GameTarget.LinuxPcvr;
        PortablePcvrSetup.ValidateApp(stagedAppDir, target);

        var updateParent = Paths.Child(stagingDir, stagingSubdir);
        var updateRoot = Paths.Child(updateParent, folderName);
        if (Directory.Exists(updateParent)) Directory.Delete(updateParent, recursive: true);
        Directory.CreateDirectory(updateRoot);

        // 1. Copy validated app/
        var outApp = Paths.Child(updateRoot, "app");
        PcvrBuilds.CopyPackage(stagedAppDir, outApp, token);
        foreach (var notice in new[] { "LICENSE", "NOTICE.md" })
        {
            var src = Paths.Child(repository, notice);
            if (File.Exists(src)) File.Copy(src, Paths.Child(outApp, notice), overwrite: true);
        }

        // 2. Optionally copy self-contained launcher/ runtime (omitted for decoupled game-only PCVR archives)
        var includeLauncher = !string.IsNullOrWhiteSpace(stagedLauncherRuntimeDir) && Directory.Exists(stagedLauncherRuntimeDir);
        string? parentScriptName = null;
        if (includeLauncher)
        {
            var outLauncher = Paths.Child(updateRoot, "launcher");
            LauncherProfiles.CopyLauncherRuntime(stagedLauncherRuntimeDir!, outLauncher, target, token);

            if (!string.IsNullOrWhiteSpace(stagedToolsDir) && Directory.Exists(stagedToolsDir))
            {
                var outTools = Paths.Child(outLauncher, "tools");
                Directory.CreateDirectory(outTools);
                foreach (var file in Directory.EnumerateFiles(stagedToolsDir, "*", SearchOption.TopDirectoryOnly))
                {
                    token.ThrowIfCancellationRequested();
                    var name = Path.GetFileName(file);
                    if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
                    File.Copy(file, Paths.Child(outTools, name), overwrite: true);
                }
            }

            var parentScriptPath = LauncherProfiles.WriteParentLauncherScript(updateRoot, "launcher", target, "LAUNCHER");
            parentScriptName = Path.GetFileName(parentScriptPath);

            if (linux && !OperatingSystem.IsWindows())
            {
                var chmod = Paths.FindExecutable("chmod") ?? "chmod";
                var launcherExe = Paths.Child(outLauncher, "LibertyVRLauncher");
                if (File.Exists(launcherExe))
                    await runner.Run(chmod, ["+x", launcherExe], showOutput: false, token: token);
                if (File.Exists(parentScriptPath))
                    await runner.Run(chmod, ["+x", parentScriptPath], showOutput: false, token: token);
            }
        }

        // 3. Stage port-files/ (inside launcher/port-files when launcher is bundled, or root port-files/ for lean game-only archives)
        var outPortFiles = includeLauncher
            ? Paths.Child(updateRoot, "launcher/port-files")
            : Paths.Child(updateRoot, "port-files");
        var overlayGamefiles = Paths.Child(repository, "overlay/gamefiles");
        if (Directory.Exists(overlayGamefiles))
            Paths.CopyTree(overlayGamefiles, Paths.Child(outPortFiles, "overlay/gamefiles"), token);
        var vehicleBaseline = Paths.Child(repository, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
        if (File.Exists(vehicleBaseline))
        {
            var outBaseline = Paths.Child(outPortFiles, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
            Directory.CreateDirectory(Path.GetDirectoryName(outBaseline)!);
            File.Copy(vehicleBaseline, outBaseline, overwrite: true);
        }
        if (!string.IsNullOrWhiteSpace(portAssetsManifestPath) && File.Exists(portAssetsManifestPath))
        {
            Directory.CreateDirectory(outPortFiles);
            File.Copy(portAssetsManifestPath, Paths.Child(outPortFiles, PortablePortAssets.Manifest), overwrite: true);
        }

        string? minLauncherVersion = null;
        var versionFile = Path.Combine(repository, "overlay", "VERSION");
        if (File.Exists(versionFile))
            minLauncherVersion = ReleaseUpdateChecker.ParseMinLauncherVersion(File.ReadAllText(versionFile));

        var manifest = new PortableUpdateManifest(1, tag, target.ToString(), revision, minLauncherVersion);
        File.WriteAllText(
            Paths.Child(updateRoot, manifestFileName),
            JsonSerializer.Serialize(manifest, JsonOptions) + "\n",
            new UTF8Encoding(false));

        // Safety invariant: release/update archives must NEVER contain data/ or user/
        if (Directory.Exists(Path.Combine(updateRoot, "data")) || Directory.Exists(Path.Combine(updateRoot, "user")))
            throw new InvalidDataException("PCVR archive must never include data/ or user/ directories.");

        var finalArchive = Path.Combine(outputDir, archiveFileName);
        var finalSha256 = finalArchive + ".sha256";
        if (File.Exists(finalArchive) || File.Exists(finalSha256))
            throw new IOException("Release archive already exists: " + finalArchive);

        var engineName = linux ? "libertyvr-game" : "libertyvr-game.exe";
        var launcherName = linux ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        var requiredEntries = new List<string>
        {
            $"{folderName}/app/{engineName}",
            $"{folderName}/{manifestFileName}"
        };
        if (includeLauncher)
        {
            requiredEntries.Add($"{folderName}/launcher/{launcherName}");
            if (!string.IsNullOrWhiteSpace(parentScriptName))
                requiredEntries.Add($"{folderName}/{parentScriptName}");
        }

        Directory.CreateDirectory(outputDir);
        var stageArchive = Paths.Child(stagingDir, archiveFileName);
        log.Write($"Creating PCVR archive {archiveFileName}...");
        if (linux)
        {
            var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to create the Linux PCVR archive.");
            await runner.Run(tar, ["-czf", stageArchive, "-C", updateParent, folderName], token: token);
            var listing = await runner.Run(tar, ["-tf", stageArchive], showOutput: false, token: token);
            var entries = listing.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries)
                .Select(line => line.Trim().TrimEnd('\r').TrimStart('.', '/'))
                .ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The PCVR archive is missing an expected entry: " + required);
        }
        else
        {
            ZipFile.CreateFromDirectory(updateRoot, stageArchive, CompressionLevel.Optimal, includeBaseDirectory: true);
            using var zip = ZipFile.OpenRead(stageArchive);
            var entries = zip.Entries.Select(e => e.FullName.Replace('\\', '/')).ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The PCVR archive is missing an expected entry: " + required);
        }

        var sha256 = Digests.Sha256(stageArchive).ToLowerInvariant();
        var tempArchive = Path.Combine(outputDir, $".{archiveFileName}.{Guid.NewGuid():N}.tmp");
        var tempSha = Path.Combine(outputDir, $".{archiveFileName}.sha256.{Guid.NewGuid():N}.tmp");
        try
        {
            File.Copy(stageArchive, tempArchive, overwrite: true);
            if (!Digests.Sha256(tempArchive).ToLowerInvariant().Equals(sha256, StringComparison.Ordinal))
                throw new IOException("PCVR archive checksum changed while copying.");
            File.WriteAllText(tempSha, ReleaseInstallers.FormatSha256Line(sha256, archiveFileName), Encoding.ASCII);
            File.Move(tempArchive, finalArchive, overwrite: false);
            File.Move(tempSha, finalSha256, overwrite: false);
        }
        finally
        {
            if (File.Exists(tempArchive)) File.Delete(tempArchive);
            if (File.Exists(tempSha)) File.Delete(tempSha);
        }

        ReleaseInstallers.VerifySha256File(finalArchive, finalSha256);
        return new(target, finalArchive, finalSha256, sha256);
    }

    /// <summary>
    /// Packages a decoupled Launcher self-update archive (launcher/ runtime + tools/ + LAUNCHER-MANIFEST.json)
    /// used to self-update Installed Launchers for both PCVR and Standalone-only users.
    /// </summary>
    public static async Task<ReleaseInstallerResult> PackageLauncherReleaseArchive(
        string stagedLauncherRuntimeDir,
        string? stagedToolsDir,
        string repository,
        string tag,
        string revision,
        GameTarget target,
        string outputDir,
        string stagingDir,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var archiveFileName = ReleaseInstallers.LauncherArchiveName(tag, target);
        var pkgParent = Paths.Child(stagingDir, "launcher-release-pkg");
        var pkgRoot = Paths.Child(pkgParent, LauncherReleaseFolderName);
        if (Directory.Exists(pkgParent)) Directory.Delete(pkgParent, recursive: true);
        Directory.CreateDirectory(pkgRoot);

        var outLauncher = Paths.Child(pkgRoot, "launcher");
        LauncherProfiles.CopyLauncherRuntime(stagedLauncherRuntimeDir, outLauncher, target, token);
        foreach (var notice in new[] { "LICENSE", "NOTICE.md" })
        {
            var src = Paths.Child(repository, notice);
            if (File.Exists(src) && !File.Exists(Paths.Child(outLauncher, notice)))
                File.Copy(src, Paths.Child(outLauncher, notice), overwrite: true);
        }

        if (!string.IsNullOrWhiteSpace(stagedToolsDir) && Directory.Exists(stagedToolsDir))
        {
            var outTools = Paths.Child(pkgRoot, "tools");
            Directory.CreateDirectory(outTools);
            foreach (var file in Directory.EnumerateFiles(stagedToolsDir, "*", SearchOption.TopDirectoryOnly))
            {
                token.ThrowIfCancellationRequested();
                var name = Path.GetFileName(file);
                if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
                File.Copy(file, Paths.Child(outTools, name), overwrite: true);
            }
        }

        var manifest = new PortableUpdateManifest(1, tag, target.ToString(), revision);
        File.WriteAllText(
            Paths.Child(pkgRoot, LauncherReleaseManifestFileName),
            JsonSerializer.Serialize(manifest, JsonOptions) + "\n",
            new UTF8Encoding(false));

        if (linux && !OperatingSystem.IsWindows())
        {
            var chmod = Paths.FindExecutable("chmod") ?? "chmod";
            var launcherExe = Paths.Child(outLauncher, "LibertyVRLauncher");
            if (File.Exists(launcherExe))
                await runner.Run(chmod, ["+x", launcherExe], showOutput: false, token: token);
        }

        var finalArchive = Path.Combine(outputDir, archiveFileName);
        var finalSha256 = finalArchive + ".sha256";
        if (File.Exists(finalArchive) || File.Exists(finalSha256))
            throw new IOException("Release Launcher archive already exists: " + finalArchive);

        var launcherName = linux ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        string[] requiredEntries =
        [
            $"{LauncherReleaseFolderName}/launcher/{launcherName}",
            $"{LauncherReleaseFolderName}/{LauncherReleaseManifestFileName}"
        ];

        Directory.CreateDirectory(outputDir);
        var stageArchive = Paths.Child(stagingDir, archiveFileName);
        log.Write($"Creating Launcher update archive {archiveFileName}...");
        if (linux)
        {
            var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to create the Linux Launcher archive.");
            await runner.Run(tar, ["-czf", stageArchive, "-C", pkgParent, LauncherReleaseFolderName], token: token);
            var listing = await runner.Run(tar, ["-tf", stageArchive], showOutput: false, token: token);
            var entries = listing.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries)
                .Select(line => line.Trim().TrimEnd('\r').TrimStart('.', '/'))
                .ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The Launcher archive is missing an expected entry: " + required);
        }
        else
        {
            ZipFile.CreateFromDirectory(pkgRoot, stageArchive, CompressionLevel.Optimal, includeBaseDirectory: true);
            using var zip = ZipFile.OpenRead(stageArchive);
            var entries = zip.Entries.Select(e => e.FullName.Replace('\\', '/')).ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The Launcher archive is missing an expected entry: " + required);
        }

        var sha256 = Digests.Sha256(stageArchive).ToLowerInvariant();
        var tempArchive = Path.Combine(outputDir, $".{archiveFileName}.{Guid.NewGuid():N}.tmp");
        var tempSha = Path.Combine(outputDir, $".{archiveFileName}.sha256.{Guid.NewGuid():N}.tmp");
        try
        {
            File.Copy(stageArchive, tempArchive, overwrite: true);
            if (!Digests.Sha256(tempArchive).ToLowerInvariant().Equals(sha256, StringComparison.Ordinal))
                throw new IOException("Launcher archive checksum changed while copying.");
            File.WriteAllText(tempSha, ReleaseInstallers.FormatSha256Line(sha256, archiveFileName), Encoding.ASCII);
            File.Move(tempArchive, finalArchive, overwrite: false);
            File.Move(tempSha, finalSha256, overwrite: false);
        }
        finally
        {
            if (File.Exists(tempArchive)) File.Delete(tempArchive);
            if (File.Exists(tempSha)) File.Delete(tempSha);
        }

        ReleaseInstallers.VerifySha256File(finalArchive, finalSha256);
        return new(target, finalArchive, finalSha256, sha256,
            LauncherArchivePath: finalArchive, LauncherSha256Path: finalSha256, LauncherSha256: sha256);
    }

    /// <summary>
    /// Queries GitHub Releases for decoupled Setup &amp; Launcher releases (launcher-v1.0.0+).
    /// </summary>
    public static async Task<IReadOnlyList<LauncherReleaseOption>> FetchLauncherReleasesAsync(
        string currentLauncherTag,
        GameTarget target,
        CancellationToken token = default)
    {
        var results = new List<LauncherReleaseOption>();
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(10));
            using var client = new HttpClient();
            client.DefaultRequestHeaders.UserAgent.ParseAdd("LibertyCityVR-Launcher/1.0");
            client.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
            using var response = await client.GetAsync(ReleasesApiUrl, timeout.Token);
            if (!response.IsSuccessStatusCode)
                return results;

            await using var stream = await response.Content.ReadAsStreamAsync(timeout.Token);
            using var doc = await JsonDocument.ParseAsync(stream, cancellationToken: timeout.Token);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return results;

            foreach (var rel in doc.RootElement.EnumerateArray())
            {
                if (rel.TryGetProperty("draft", out var draftProp) && draftProp.GetBoolean()) continue;
                var tag = rel.TryGetProperty("tag_name", out var tagProp) ? tagProp.GetString() : null;
                if (string.IsNullOrWhiteSpace(tag) || !ReleaseUpdateChecker.IsLauncherReleaseTag(tag)) continue;
                if (ReleaseUpdateChecker.IsLauncherOlder(tag, currentLauncherTag)) continue;

                var displayVer = ReleaseUpdateChecker.FormatLauncherDisplayVersion(tag);
                var title = rel.TryGetProperty("name", out var nameProp) && !string.IsNullOrWhiteSpace(nameProp.GetString())
                    ? nameProp.GetString()!
                    : $"Liberty City VR Launcher {displayVer}";
                var htmlUrl = rel.TryGetProperty("html_url", out var urlProp) && !string.IsNullOrWhiteSpace(urlProp.GetString())
                    ? urlProp.GetString()!
                    : ReleaseUpdateChecker.AllReleasesUrl;

                var expectedArchive = ReleaseInstallers.LauncherArchiveName(tag, target);
                var expectedSetup = ReleaseInstallers.SetupExecutableName(tag, target);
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

                assetsByName.TryGetValue(expectedArchive, out var archiveUrl);
                assetsByName.TryGetValue(expectedArchive + ".sha256", out var shaUrl);
                assetsByName.TryGetValue(expectedSetup, out var setupUrl);

                results.Add(new LauncherReleaseOption(
                    Tag: tag,
                    DisplayVersion: displayVer,
                    Title: title,
                    ReleaseUrl: htmlUrl,
                    ArchiveName: expectedArchive,
                    ArchiveUrl: archiveUrl,
                    Sha256Url: shaUrl,
                    SetupUrl: setupUrl,
                    IsNewer: ReleaseUpdateChecker.IsLauncherNewer(tag, currentLauncherTag)));
            }
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or OperationCanceledException or JsonException)
        {
            return results;
        }

        return results;
    }

    /// <summary>
    /// Downloads and applies a decoupled Launcher self-update archive (launcher-v1.0.0+) to an Installed
    /// Launcher without modifying pcvr/, standalone/, launcher/config/, launcher/logs/, or launcher/port-files/.
    /// For same-version reinstall/repair, checks &lt;InstallRoot&gt;/tools/cache/launcher/ first and falls back
    /// to GitHub Releases if missing, corrupted, or invalid.
    /// </summary>
    public static async Task<PortableUpdateApplyResult> DownloadAndApplyLauncherUpdateAsync(
        ResolvedLauncherProfile profile,
        LauncherReleaseOption release,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        bool applyLauncherImmediately = false)
    {
        if (!profile.IsInstalled || string.IsNullOrWhiteSpace(profile.InstallRoot))
            throw new InvalidOperationException("Decoupled Launcher self-update is only available in Installed Launcher mode.");
        if (!ReleaseUpdateChecker.IsLauncherReleaseTag(release.Tag))
            throw new InvalidDataException($"Launcher release {release.Tag} is below the minimum supported Launcher tag ({ReleaseUpdateChecker.MinimumLauncherReleaseTag}).");
        var currentLauncherTag = profile.InstalledTag ?? LauncherProfiles.GetEmbeddedLauncherTag();
        if (ReleaseUpdateChecker.IsLauncherOlder(release.Tag, currentLauncherTag))
            throw new InvalidDataException($"Rolling back the Launcher from {ReleaseUpdateChecker.FormatLauncherDisplayVersion(currentLauncherTag)} to {ReleaseUpdateChecker.FormatLauncherDisplayVersion(release.Tag)} is not supported. Only upgrading to a newer version or reinstalling the current version is allowed.");

        var installRoot = profile.InstallRoot;
        var pcvrRoot = LauncherProfiles.FormatStoredInstalledRoot(profile.PcvrRoot, installRoot, "pcvr");
        var standaloneRoot = LauncherProfiles.FormatStoredInstalledRoot(profile.StandaloneRoot, installRoot, "standalone");

        // For same-version reinstall/repair, try the local cached archive first before hitting GitHub Releases.
        if (ReleaseUpdateChecker.IsLauncherSameVersion(release.Tag, currentLauncherTag) &&
            TryFindCachedLauncherArchive(installRoot, release.Tag, profile.DesktopTarget) is { } cached)
        {
            try
            {
                log.Write($"Verifying local cached Launcher archive {Path.GetFileName(cached.ArchivePath)}…");
                ReleaseInstallers.VerifySha256File(cached.ArchivePath, cached.Sha256Path);
                return await ApplyLauncherUpdateFromArchiveAsync(
                    installRoot,
                    profile.DesktopTarget,
                    cached.ArchivePath,
                    cached.Sha256Path,
                    release.Tag,
                    runner,
                    log,
                    token,
                    applyLauncherImmediately,
                    initialTarget: profile.InitialTarget,
                    pcvrRoot: pcvrRoot,
                    standaloneRoot: standaloneRoot,
                    updateLocalCache: false);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
            {
                log.Write($"Local cached Launcher archive could not be used ({ex.Message}); falling back to GitHub Releases…");
                TryDeleteCachedArchive(cached.ArchivePath, cached.Sha256Path);
            }
        }

        if (string.IsNullOrWhiteSpace(release.ArchiveUrl) || string.IsNullOrWhiteSpace(release.Sha256Url))
            throw new IOException($"Launcher release {release.DisplayVersion} does not publish a downloadable Launcher update archive with a .sha256 checksum. Download the Setup executable from GitHub Releases instead.");

        var scratch = Paths.Child(installRoot, "tools/.launcher-update-download-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(scratch);
        try
        {
            var archivePath = Paths.Child(scratch, release.ArchiveName);
            var shaPath = archivePath + ".sha256";
            log.Write($"Downloading checksum {Path.GetFileName(shaPath)}…");
            await Toolchain.DownloadFile(release.Sha256Url, shaPath, log, token);
            log.Write($"Downloading {release.ArchiveName}…");
            await Toolchain.DownloadFile(release.ArchiveUrl, archivePath, log, token);
            log.Write("Verifying Launcher archive SHA-256 checksum…");
            ReleaseInstallers.VerifySha256File(archivePath, shaPath);

            return await ApplyLauncherUpdateFromArchiveAsync(
                installRoot,
                profile.DesktopTarget,
                archivePath,
                shaPath,
                release.Tag,
                runner,
                log,
                token,
                applyLauncherImmediately,
                initialTarget: profile.InitialTarget,
                pcvrRoot: pcvrRoot,
                standaloneRoot: standaloneRoot,
                updateLocalCache: true);
        }
        finally
        {
            if (Directory.Exists(scratch))
            {
                try { Directory.Delete(scratch, recursive: true); } catch (IOException) { }
            }
        }
    }

    public static string LauncherCacheDirectory(string installRoot) =>
        Paths.Child(installRoot, "tools/cache/launcher");

    public static string SetupPayloadCacheArchiveName(string tag) =>
        $"Liberty-City-VR-Launcher-{ReleaseUpdateChecker.FormatLauncherDisplayVersion(tag)}-setup-payload.zip";

    public static (string ArchivePath, string Sha256Path)? TryFindCachedLauncherArchive(
        string installRoot,
        string tag,
        GameTarget target)
    {
        if (string.IsNullOrWhiteSpace(installRoot) || !ReleaseUpdateChecker.IsLauncherReleaseTag(tag))
            return null;
        var cacheDir = LauncherCacheDirectory(installRoot);
        if (!Directory.Exists(cacheDir))
            return null;

        var candidates = new[]
        {
            ReleaseInstallers.LauncherArchiveName(tag, target),
            SetupPayloadCacheArchiveName(tag)
        };
        foreach (var name in candidates)
        {
            var archive = Paths.Child(cacheDir, name);
            var sha = archive + ".sha256";
            if (File.Exists(archive) && File.Exists(sha))
                return (archive, sha);
        }
        return null;
    }

    public static void CacheLauncherArchive(
        string installRoot,
        string tag,
        string sourceArchivePath,
        string? sourceSha256Path,
        string? cachedFileNameOverride = null)
    {
        if (string.IsNullOrWhiteSpace(installRoot) || !File.Exists(sourceArchivePath))
            return;
        Paths.NoLinks(installRoot);
        Paths.NoLinks(sourceArchivePath);

        var cacheDir = LauncherCacheDirectory(installRoot);
        Directory.CreateDirectory(cacheDir);

        var fileName = string.IsNullOrWhiteSpace(cachedFileNameOverride)
            ? Path.GetFileName(sourceArchivePath)
            : cachedFileNameOverride;
        var destArchive = Paths.Child(cacheDir, fileName);
        var destSha = destArchive + ".sha256";

        // Prune older or stale cached launcher archives so only the current version is kept.
        foreach (var existing in Directory.EnumerateFiles(cacheDir))
        {
            if (!string.Equals(existing, destArchive, Paths.Comparison) &&
                !string.Equals(existing, destSha, Paths.Comparison))
            {
                try { File.Delete(existing); } catch (IOException) { }
            }
        }

        if (!string.Equals(Path.GetFullPath(sourceArchivePath), Path.GetFullPath(destArchive), Paths.Comparison))
            File.Copy(sourceArchivePath, destArchive, overwrite: true);

        if (!string.IsNullOrWhiteSpace(sourceSha256Path) && File.Exists(sourceSha256Path) &&
            string.Equals(Path.GetFileName(sourceArchivePath), fileName, StringComparison.Ordinal))
        {
            if (!string.Equals(Path.GetFullPath(sourceSha256Path), Path.GetFullPath(destSha), Paths.Comparison))
                File.Copy(sourceSha256Path, destSha, overwrite: true);
        }
        else
        {
            var hash = Digests.Sha256(destArchive);
            File.WriteAllText(destSha, ReleaseInstallers.FormatSha256Line(hash, fileName), Encoding.ASCII);
        }
    }

    private static void TryDeleteCachedArchive(string archivePath, string sha256Path)
    {
        try { if (File.Exists(archivePath)) File.Delete(archivePath); } catch (IOException) { }
        try { if (File.Exists(sha256Path)) File.Delete(sha256Path); } catch (IOException) { }
    }

    public static async Task<PortableUpdateApplyResult> ApplyLauncherUpdateFromArchiveAsync(
        string installRoot,
        GameTarget target,
        string archivePath,
        string sha256Path,
        string tag,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        bool applyLauncherImmediately = false,
        string? initialTarget = null,
        string? pcvrRoot = null,
        string? standaloneRoot = null,
        bool updateLocalCache = true)
    {
        Paths.NoLinks(installRoot);
        if (!ReleaseUpdateChecker.IsLauncherReleaseTag(tag))
            throw new InvalidDataException($"Launcher release {tag} is below the minimum supported Launcher tag ({ReleaseUpdateChecker.MinimumLauncherReleaseTag}).");
        ReleaseInstallers.VerifySha256File(archivePath, sha256Path);

        var liveLauncher = Paths.Child(installRoot, "launcher");
        var existingProfile = File.Exists(Path.Combine(liveLauncher, LauncherProfile.FileName))
            ? LauncherProfiles.Load(liveLauncher)
            : null;
        if (existingProfile?.InstalledTag is { Length: > 0 } installedLauncherTag &&
            ReleaseUpdateChecker.IsLauncherOlder(tag, installedLauncherTag))
        {
            throw new InvalidDataException($"Rolling back the Launcher from {ReleaseUpdateChecker.FormatLauncherDisplayVersion(installedLauncherTag)} to {ReleaseUpdateChecker.FormatLauncherDisplayVersion(tag)} is not supported. Only upgrading to a newer version or reinstalling the current version is allowed.");
        }
        var preservedPcvrRoot = LauncherProfiles.FormatStoredInstalledRoot(pcvrRoot ?? existingProfile?.PcvrRoot, installRoot, "pcvr");
        var preservedStandaloneRoot = LauncherProfiles.FormatStoredInstalledRoot(standaloneRoot ?? existingProfile?.StandaloneRoot, installRoot, "standalone");
        var work = Paths.Child(installRoot, "tools/.launcher-apply-" + Guid.NewGuid().ToString("N"));
        var extractDir = Paths.Child(work, "extracted");
        Directory.CreateDirectory(extractDir);

        try
        {
            log.Write("Extracting verified Launcher update archive…");
            await ExtractArchiveAsync(archivePath, extractDir, runner, token);

            var root = Paths.Child(extractDir, LauncherReleaseFolderName);
            var extractedLauncher = Paths.Child(root, "launcher");
            var extractedTools = Paths.Child(root, "tools");
            var exeName = target == GameTarget.LinuxPcvr ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
            if (!Directory.Exists(extractedLauncher) || !File.Exists(Path.Combine(extractedLauncher, exeName)))
            {
                // Support cached Setup payload/launcher.zip layout where LibertyVRLauncher sits at archive root.
                if (File.Exists(Path.Combine(extractDir, exeName)))
                {
                    extractedLauncher = extractDir;
                    extractedTools = "";
                }
                else
                {
                    throw new InvalidDataException("Launcher update archive is missing the LibertyVRLauncher runtime.");
                }
            }

            if (!string.IsNullOrWhiteSpace(extractedTools) && Directory.Exists(extractedTools))
            {
                var bundledDest = Paths.Child(installRoot, "tools/bundled");
                Directory.CreateDirectory(bundledDest);
                foreach (var file in Directory.EnumerateFiles(extractedTools, "*", SearchOption.TopDirectoryOnly))
                {
                    token.ThrowIfCancellationRequested();
                    var name = Path.GetFileName(file);
                    if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
                    File.Copy(file, Paths.Child(bundledDest, name), overwrite: true);
                }
            }

            var pendingDir = Paths.Child(installRoot, "tools/.pending-launcher-update-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(pendingDir);
            LauncherProfiles.CopyLauncherRuntime(extractedLauncher, pendingDir, target, token);

            // Preserve existing launcher/config, launcher/logs, and launcher/port-files across Launcher updates.
            foreach (var preserved in new[] { "config", "logs", "port-files" })
            {
                var existing = Path.Combine(liveLauncher, preserved);
                if (Directory.Exists(existing))
                    Paths.CopyTree(existing, Paths.Child(pendingDir, preserved), token);
            }

            var updatedProfile = new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = "..",
                Target = target.ToString(),
                InitialTarget = initialTarget ?? existingProfile?.InitialTarget,
                Workplace = "../tools",
                InstalledTag = ReleaseUpdateChecker.FormatLauncherTag(tag),
                ToolsDirectory = "../tools/bundled",
                PortFilesDirectory = "port-files",
                PcvrRoot = preservedPcvrRoot,
                StandaloneRoot = preservedStandaloneRoot
            };
            LauncherProfiles.Write(Paths.Child(pendingDir, LauncherProfile.FileName), updatedProfile);

            if (updateLocalCache)
            {
                try
                {
                    CacheLauncherArchive(installRoot, tag, archivePath, sha256Path);
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
                {
                    log.Write("Note: could not update local Launcher repair cache (" + ex.Message + ").");
                }
            }

            if (applyLauncherImmediately)
            {
                var prevLauncher = Paths.Child(work, "previous-launcher");
                if (Directory.Exists(liveLauncher)) Directory.Move(liveLauncher, prevLauncher);
                try
                {
                    Directory.Move(pendingDir, liveLauncher);
                }
                catch
                {
                    if (!Directory.Exists(liveLauncher) && Directory.Exists(prevLauncher))
                        Directory.Move(prevLauncher, liveLauncher);
                    throw;
                }
                LauncherProfiles.WriteParentLauncherScript(installRoot, "launcher", target, "LAUNCHER");
                log.Write($"Updated Liberty City VR Launcher to {ReleaseUpdateChecker.FormatLauncherDisplayVersion(tag)}.");
                return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: false, LauncherHandoffScheduled: false, HandoffStagedLauncherDir: null);
            }

            LauncherProfiles.WriteParentLauncherScript(installRoot, "launcher", target, "LAUNCHER");
            log.Write($"Prepared Launcher update to {ReleaseUpdateChecker.FormatLauncherDisplayVersion(tag)}; restarting to apply.");
            return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: false, LauncherHandoffScheduled: true, HandoffStagedLauncherDir: pendingDir);
        }
        finally
        {
            if (Directory.Exists(work))
            {
                try { Directory.Delete(work, recursive: true); } catch (IOException) { }
            }
        }
    }

    /// <summary>
    /// Queries GitHub Releases for Launcher-compatible releases (>= v0.9.14) and resolves
    /// either the lightweight -update archive or the full Setup kit archive for the target.
    /// </summary>
    public static async Task<IReadOnlyList<PortableReleaseOption>> FetchReleasesAsync(
        string currentTag,
        GameTarget target,
        CancellationToken token = default)
    {
        var results = new List<PortableReleaseOption>();
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(10));
            using var client = new HttpClient();
            client.DefaultRequestHeaders.UserAgent.ParseAdd("LibertyCityVR-Launcher/1.0");
            client.DefaultRequestHeaders.Accept.ParseAdd("application/vnd.github+json");
            using var response = await client.GetAsync(ReleasesApiUrl, timeout.Token);
            if (!response.IsSuccessStatusCode)
                return await FallbackSingleReleaseAsync(currentTag, target, token);

            await using var stream = await response.Content.ReadAsStreamAsync(timeout.Token);
            using var doc = await JsonDocument.ParseAsync(stream, cancellationToken: timeout.Token);
            if (doc.RootElement.ValueKind != JsonValueKind.Array)
                return await FallbackSingleReleaseAsync(currentTag, target, token);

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

                var updateName = UpdateArchiveName(tag, target);
                var fullName = ReleaseInstallers.ArchiveName(tag, target);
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

                string chosenName;
                string? archiveUrl;
                string? shaUrl;
                bool isLight;
                if (assetsByName.TryGetValue(updateName, out var lightUrl))
                {
                    chosenName = updateName;
                    archiveUrl = lightUrl;
                    assetsByName.TryGetValue(updateName + ".sha256", out shaUrl);
                    isLight = true;
                }
                else if (assetsByName.TryGetValue(fullName, out var kitUrl))
                {
                    chosenName = fullName;
                    archiveUrl = kitUrl;
                    assetsByName.TryGetValue(fullName + ".sha256", out shaUrl);
                    isLight = false;
                }
                else
                {
                    chosenName = updateName;
                    archiveUrl = null;
                    shaUrl = null;
                    isLight = false;
                }

                results.Add(new PortableReleaseOption(
                    Tag: tag,
                    Title: title,
                    ReleaseUrl: htmlUrl,
                    ArchiveName: chosenName,
                    ArchiveUrl: archiveUrl,
                    Sha256Url: shaUrl,
                    IsLightweightUpdateArchive: isLight,
                    IsNewer: ReleaseUpdateChecker.IsNewer(tag, currentTag)));
            }
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or OperationCanceledException or JsonException)
        {
            return await FallbackSingleReleaseAsync(currentTag, target, token);
        }

        return results;
    }

    private static async Task<IReadOnlyList<PortableReleaseOption>> FallbackSingleReleaseAsync(
        string currentTag, GameTarget target, CancellationToken token)
    {
        var status = await ReleaseUpdateChecker.CheckAsync(currentTag, token);
        if (status is null || !ReleaseUpdateChecker.IsLauncherEligibleTag(status.LatestTag))
            return [];
        return
        [
            new PortableReleaseOption(
                Tag: status.LatestTag,
                Title: $"Liberty City VR {status.LatestTag}",
                ReleaseUrl: status.ReleaseUrl,
                ArchiveName: UpdateArchiveName(status.LatestTag, target),
                ArchiveUrl: null,
                Sha256Url: null,
                IsLightweightUpdateArchive: true,
                IsNewer: status.IsUpdateAvailable)
        ];
    }

    /// <summary>
    /// Downloads a verified PCVR release archive + .sha256 from GitHub and installs PCVR into
    /// a unified Installed directory (&lt;InstallRoot&gt;/pcvr/{app,data,user}).
    /// </summary>
    public static async Task<string> DownloadAndInstallPcvrAsync(
        ResolvedLauncherProfile profile,
        ManagerSettings settings,
        PortableReleaseOption release,
        InstalledPcvrInstallOptions options,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        if (!profile.IsInstalled || string.IsNullOrWhiteSpace(profile.InstallRoot))
            throw new InvalidOperationException("PCVR release installation requires an Installed Launcher profile.");
        if (string.IsNullOrWhiteSpace(release.ArchiveUrl) || string.IsNullOrWhiteSpace(release.Sha256Url))
            throw new IOException($"Release {release.Tag} does not publish a downloadable PCVR archive with a .sha256 checksum. Download it manually from GitHub Releases and use Local Import.");

        var downloads = Paths.Child(profile.InstallRoot, "tools/.downloads");
        Directory.CreateDirectory(downloads);
        var archivePath = Paths.Child(downloads, release.ArchiveName);
        var shaPath = archivePath + ".sha256";
        log.Write($"Downloading checksum {Path.GetFileName(shaPath)}…");
        await Toolchain.DownloadFile(release.Sha256Url, shaPath, log, token);
        if (!File.Exists(archivePath) || !VerifySha256Quiet(archivePath, shaPath))
        {
            log.Write($"Downloading {release.ArchiveName}…");
            await Toolchain.DownloadFile(release.ArchiveUrl, archivePath, log, token);
        }
        else
        {
            log.Write($"Using cached verified {release.ArchiveName}.");
        }
        log.Write("Verifying PCVR archive SHA-256 checksum…");
        ReleaseInstallers.VerifySha256File(archivePath, shaPath);

        return await InstallPcvrFromArchiveAsync(
            profile,
            settings,
            archivePath,
            shaPath,
            release.Tag,
            options,
            runner,
            log,
            token);
    }

    /// <summary>
    /// Installs (or repairs) PCVR into &lt;InstallRoot&gt;/pcvr/{app,data,user} from a local or downloaded
    /// PCVR release archive (.zip or .tar.gz), preparing selected GTA III PC/Xbox variants and optional mods.
    /// </summary>
    public static async Task<string> InstallPcvrFromArchiveAsync(
        ResolvedLauncherProfile profile,
        ManagerSettings settings,
        string archivePath,
        string? sha256Path,
        string? tagOverride,
        InstalledPcvrInstallOptions options,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        if (!profile.IsInstalled || string.IsNullOrWhiteSpace(profile.InstallRoot) || profile.PortablePcvrPaths is not { } pcvr)
            throw new InvalidOperationException("PCVR archive installation requires an Installed Launcher profile.");
        if (string.IsNullOrWhiteSpace(archivePath) || !File.Exists(archivePath))
            throw new IOException("Choose an existing PCVR release archive (.zip or .tar.gz).");
        Paths.NoLinks(archivePath);

        if (!string.IsNullOrWhiteSpace(sha256Path))
            ReleaseInstallers.VerifySha256File(archivePath, sha256Path);
        else if (File.Exists(archivePath + ".sha256"))
            ReleaseInstallers.VerifySha256File(archivePath, archivePath + ".sha256");

        PcvrMods.RequireStopped();
        var installRoot = profile.InstallRoot;
        var pcvrRoot = profile.EffectivePcvrRoot ?? Path.GetDirectoryName(pcvr.Install)!;
        var target = profile.DesktopTarget;
        Directory.CreateDirectory(pcvrRoot);
        var work = Paths.Child(pcvrRoot, ".pcvr-install-" + Guid.NewGuid().ToString("N"));
        var extractDir = Paths.Child(work, "extracted");
        var incomingApp = Paths.Child(work, "incoming-app");
        var previousApp = Paths.Child(work, "previous-app");
        Directory.CreateDirectory(extractDir);

        try
        {
            log.Write($"Extracting PCVR archive {Path.GetFileName(archivePath)}…");
            await ExtractArchiveAsync(archivePath, extractDir, runner, token);

            var layout = ResolveExtractedLayout(extractDir, target);
            var tag = !string.IsNullOrWhiteSpace(tagOverride)
                ? tagOverride.Trim()
                : layout.ManifestTag ?? LauncherProfiles.GetEmbeddedBuildVersion();
            if (!tag.StartsWith('v') && !tag.StartsWith('V'))
                tag = "v" + tag;

            var currentLauncherVer = profile.InstalledTag ?? LauncherProfiles.GetEmbeddedLauncherTag();
            if (!ReleaseUpdateChecker.MeetsMinLauncherVersion(currentLauncherVer, layout.MinLauncherVersion))
                throw new InvalidDataException($"Liberty City VR {tag} requires Launcher {ReleaseUpdateChecker.FormatLauncherDisplayVersion(layout.MinLauncherVersion)} or newer (installed: {ReleaseUpdateChecker.FormatLauncherDisplayVersion(currentLauncherVer)}). Update the Launcher first in Version & Update.");

            Directory.CreateDirectory(pcvrRoot);
            Directory.CreateDirectory(pcvr.Data);
            Directory.CreateDirectory(Paths.Child(pcvr.Data, "variants"));
            Directory.CreateDirectory(pcvr.User);
            Directory.CreateDirectory(Paths.Child(pcvr.User, "configs"));
            Directory.CreateDirectory(Paths.Child(pcvr.User, "userfiles"));
            Directory.CreateDirectory(Paths.Child(pcvr.User, "logs"));

            // Refresh launcher/port-files/ so subsequent variant installs work offline/portably.
            var launcherPortFiles = Paths.Child(installRoot, "launcher/port-files");
            if (layout.PortFilesRoot is not null && Directory.Exists(layout.PortFilesRoot))
            {
                if (Directory.Exists(launcherPortFiles)) Directory.Delete(launcherPortFiles, recursive: true);
                Paths.CopyTree(layout.PortFilesRoot, launcherPortFiles, token);
            }
            else if (layout.PortOverlayDir is not null && Directory.Exists(layout.PortOverlayDir))
            {
                Paths.CopyTree(layout.PortOverlayDir, Paths.Child(launcherPortFiles, "overlay/gamefiles"), token);
            }
            if (layout.VehiclePlacementsBaselinePath is not null && File.Exists(layout.VehiclePlacementsBaselinePath))
            {
                var destBaseline = Paths.Child(launcherPortFiles, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
                Directory.CreateDirectory(Path.GetDirectoryName(destBaseline)!);
                File.Copy(layout.VehiclePlacementsBaselinePath, destBaseline, overwrite: true);
            }
            if (layout.PortAssetsManifestPath is not null && File.Exists(layout.PortAssetsManifestPath))
            {
                Directory.CreateDirectory(launcherPortFiles);
                File.Copy(layout.PortAssetsManifestPath, Paths.Child(launcherPortFiles, PortablePortAssets.Manifest), overwrite: true);
            }

            // Stage & validate incoming pcvr/app/
            PcvrBuilds.CopyPackage(layout.AppDir, incomingApp, token);
            PcvrBuilds.WritePaths(incomingApp, pcvr.Install, pcvr.Data, pcvr.User);
            File.WriteAllText(Paths.Child(incomingApp, ".portable-pcvr"), target.ToString());
            File.WriteAllText(Paths.Child(incomingApp, ".release-tag"), tag + "\n", Encoding.ASCII);
            File.WriteAllText(Paths.Child(incomingApp, PcvrBuilds.Identity), DateTime.UtcNow.ToString("yyyyMMdd-HHmmss"));
            PortablePcvrSetup.ValidateApp(incomingApp, target);

            // Prepare PC and/or Original Xbox variants if provided.
            var hasPc = !string.IsNullOrWhiteSpace(options.PcFolder);
            var hasXbox = !string.IsNullOrWhiteSpace(options.XboxIsoPath);
            var effectiveRepo = Directory.Exists(Paths.Child(launcherPortFiles, "overlay/gamefiles"))
                ? launcherPortFiles
                : settings.Repository;
            var local = settings with
            {
                Repository = effectiveRepo,
                Workplace = Paths.Child(installRoot, "tools"),
                GameDirectory = hasPc ? Path.GetFullPath(options.PcFolder!.Trim()) : settings.GameDirectory,
                XboxIsoPath = hasXbox ? Path.GetFullPath(options.XboxIsoPath!.Trim()) : settings.XboxIsoPath
            };

            var preparedVariantIds = new HashSet<string>(StringComparer.Ordinal);
            if (hasPc || hasXbox)
            {
                string? portAssetsDir = null;
                if (File.Exists(Paths.Child(launcherPortFiles, PortablePortAssets.Manifest)))
                    portAssetsDir = await PortablePortAssets.Prepare(launcherPortFiles, local, log, token);

                var variantStage = Paths.Child(work, "variants-stage");
                foreach (var id in new[] { "pc", "xbox" }.Where(id => (id == "pc" && hasPc) || (id == "xbox" && hasXbox)))
                {
                    token.ThrowIfCancellationRequested();
                    var destination = Paths.Child(pcvr.Data, "variants/" + id);
                    var inspection = AssetVerification.InspectLocalVariant(
                        destination, id, effectiveRepo, portAssetsDir,
                        convertRadio: false, wantAstc: false, forceReinstall: options.ForceReinstallAssets);
                    if (inspection.State == VariantInstallState.UpToDate)
                    {
                        log.Write($"PCVR variant {id} is already verified (keeping existing files).");
                        continue;
                    }

                    string? converter = null;
                    if (id == "xbox")
                    {
                        converter = profile.FindBundledXboxConverter() ?? SetupKitTools.XboxConverter(settings.Repository);
                        local = await new FfmpegTools(local, runner, log).Resolve(token);
                    }

                    var actionOpts = new ActionOptions
                    {
                        Target = target,
                        InstallPcVariant = id == "pc",
                        InstallXboxVariant = id == "xbox",
                        XboxIsoPath = id == "xbox" ? local.XboxIsoPath : "",
                        AllowUnverifiedXboxIso = options.AllowUnverifiedXboxIso,
                        ConvertRadioStations = false
                    };
                    var prepared = await VariantInstaller.Prepare(
                        local, actionOpts, portAssetsDir ?? Paths.Child(effectiveRepo, "overlay/gamefiles"),
                        runner, log, token, xboxConverter: converter, portable: true, customStagingParent: variantStage,
                        deferBc7: true);
                    var preparedDir = prepared[id];
                    VariantInstaller.Validate(preparedDir, id);

                    var backup = Paths.Child(pcvr.Data, "variants/.backup-" + id + "-" + Guid.NewGuid().ToString("N"));
                    var existed = Directory.Exists(destination);
                    if (existed) Directory.Move(destination, backup);
                    try
                    {
                        Directory.Move(preparedDir, destination);
                        if (existed) Directory.Delete(backup, recursive: true);
                    }
                    catch
                    {
                        if (existed && !Directory.Exists(destination) && Directory.Exists(backup))
                            Directory.Move(backup, destination);
                        throw;
                    }
                    preparedVariantIds.Add(id);
                }
            }

            File.WriteAllText(Paths.Child(pcvr.Data, "variants/MANAGED.txt"), "Liberty City VR complete variants v1\n");
            File.WriteAllText(Paths.Child(pcvr.Data, ".libertyvr-pcvr-data"), "Liberty City VR local Windows data v1\n");
            if (Directory.Exists(Paths.Child(effectiveRepo, "overlay/gamefiles")))
                Workflows.RefreshWindowsPortFiles(effectiveRepo, pcvr.Data, token);

            var installedVariants = new[] { "pc", "xbox" }.Where(id => Directory.Exists(Paths.Child(pcvr.Data, "variants/" + id))).ToArray();
            if (installedVariants.Length == 0)
                throw new IOException("Choose your GTA III PC folder, Original Xbox ISO, or migrate an existing PCVR installation before installing PCVR.");

            // Atomic swap of pcvr/app/
            var hadApp = Directory.Exists(pcvr.Install);
            if (hadApp) Directory.Move(pcvr.Install, previousApp);
            try
            {
                Directory.Move(incomingApp, pcvr.Install);
                if (hadApp && Directory.Exists(previousApp)) Directory.Delete(previousApp, recursive: true);
            }
            catch
            {
                if (hadApp && !Directory.Exists(pcvr.Install) && Directory.Exists(previousApp))
                    Directory.Move(previousApp, pcvr.Install);
                throw;
            }

            if (options.InstallTriPack)
            {
                await new PcvrTriPack(local, runner, log).Install(pcvr, options.TriPackArchive, validateOnly: false, token, options.ForceReinstallAssets);
            }
            if (options.InstallUpstate)
            {
                var mods = new CuratedMods(local, runner, log);
                var status = await PcvrMods.InstallOrRepair(pcvr, CuratedMods.Upstate,
                    () => mods.Prepare(CuratedMods.Upstate, options.UpstateArchive ?? "", token),
                    options.ForceReinstallAssets, log, token);
                if (!status.Enabled) throw new IOException("Could not enable Upstate Liberty.");
            }

            // Encode PCVR BC7 textures AFTER mods (Tri-Pack III / Upstate Liberty) are installed
            // so the BC7 cache includes both base variants and newly installed mod textures in one pass.
            foreach (var id in installedVariants)
            {
                var bc7Missing = !File.Exists(Paths.Child(pcvr.Data, $"variants/{id}/{Bc7TextureCache.FileName}"));
                var modAffectsVariant = options.InstallUpstate || (options.InstallTriPack && id == "pc");
                if (preparedVariantIds.Contains(id) || bc7Missing || modAffectsVariant)
                {
                    await VariantInstaller.BuildBc7ForInstalledVariantAsync(pcvr.Data, id, log, token);
                }
            }

            log.Write($"Installed Liberty City VR PCVR {tag} into {pcvr.Install}.");
            return tag;
        }
        finally
        {
            if (Directory.Exists(work))
            {
                try { Directory.Delete(work, recursive: true); } catch (IOException) { }
            }
        }
    }

    /// <summary>
    /// Non-destructively copies saves, personal configs, validated PC/Xbox variants, and curated mods
    /// from an older PCVR installation folder into &lt;InstallRoot&gt;/pcvr/{data,user}.
    /// The original installation folder is never modified.
    /// </summary>
    public static LegacyPcvrMigrationResult MigrateLegacyPcvrIntoInstalled(
        ResolvedLauncherProfile profile,
        string legacySourcePath,
        PrivateLog log,
        CancellationToken token)
    {
        if (!profile.IsInstalled || string.IsNullOrWhiteSpace(profile.InstallRoot) || profile.PortablePcvrPaths is not { } dest)
            throw new InvalidOperationException("PCVR migration requires an Installed Launcher profile.");
        if (string.IsNullOrWhiteSpace(legacySourcePath) || !Directory.Exists(legacySourcePath))
            throw new IOException("Choose an existing PCVR installation folder to migrate from.");

        var source = Path.GetFullPath(legacySourcePath.Trim());
        Paths.NoLinks(source);
        var pcvrRoot = profile.EffectivePcvrRoot ?? Path.GetDirectoryName(dest.Install)!;
        if (Paths.Within(profile.InstallRoot, source) || Paths.Within(source, profile.InstallRoot) ||
            Paths.Within(pcvrRoot, source) || Paths.Within(source, pcvrRoot))
            throw new IOException("Choose a legacy PCVR installation outside the current install and PCVR folders.");

        PcvrMods.RequireStopped();

        // Support legacy portable root (<Old>/app, <Old>/data, <Old>/user), pcvr/ root, or app/ directly.
        string sourceData;
        string sourceUser;
        if (Directory.Exists(Path.Combine(source, "data")) && Directory.Exists(Path.Combine(source, "user")))
        {
            sourceData = Paths.Child(source, "data");
            sourceUser = Paths.Child(source, "user");
        }
        else if (Directory.Exists(Path.Combine(source, "pcvr", "data")) && Directory.Exists(Path.Combine(source, "pcvr", "user")))
        {
            sourceData = Paths.Child(source, "pcvr/data");
            sourceUser = Paths.Child(source, "pcvr/user");
        }
        else
        {
            var appDir = Directory.Exists(Path.Combine(source, "app")) ? Paths.Child(source, "app") : source;
            var paths = PcvrBuilds.ReadPaths(appDir);
            sourceData = paths.Data;
            sourceUser = paths.User;
        }

        Paths.NoLinks(sourceData);
        Paths.NoLinks(sourceUser);
        if (!new[] { "pc", "xbox" }.Any(id => Directory.Exists(Paths.Child(sourceData, "variants/" + id))))
            throw new IOException("The selected folder does not contain managed PC or Original Xbox asset variants.");

        Directory.CreateDirectory(dest.Data);
        Directory.CreateDirectory(Paths.Child(dest.Data, "variants"));
        Directory.CreateDirectory(dest.User);
        Directory.CreateDirectory(Paths.Child(dest.User, "configs"));
        Directory.CreateDirectory(Paths.Child(dest.User, "userfiles"));
        Directory.CreateDirectory(Paths.Child(dest.User, "logs"));

        var copiedVariants = 0;
        foreach (var id in new[] { "pc", "xbox" })
        {
            var srcVariant = Paths.Child(sourceData, "variants/" + id);
            if (!Directory.Exists(srcVariant)) continue;
            VariantInstaller.Validate(srcVariant, id);
            var dstVariant = Paths.Child(dest.Data, "variants/" + id);
            if (Directory.Exists(dstVariant)) Directory.Delete(dstVariant, recursive: true);
            Paths.CopyTree(srcVariant, dstVariant, token);
            copiedVariants++;
        }

        File.WriteAllText(Paths.Child(dest.Data, "variants/MANAGED.txt"), "Liberty City VR complete variants v1\n");
        File.WriteAllText(Paths.Child(dest.Data, ".libertyvr-pcvr-data"), "Liberty City VR local Windows data v1\n");

        foreach (var mapFile in new[] { "models/menu_map_pcvr.txd", "models/menu_map_upstate_pcvr.txd" })
        {
            var srcMap = Paths.Child(sourceData, mapFile);
            if (!File.Exists(srcMap)) continue;
            var dstMap = Paths.Child(dest.Data, mapFile);
            Directory.CreateDirectory(Path.GetDirectoryName(dstMap)!);
            File.Copy(srcMap, dstMap, overwrite: true);
        }

        var copiedTriPack = false;
        var triPackRel = "mods/" + PcvrTriPack.Id;
        if (PcvrTriPack.IsInstalled(sourceData))
        {
            var dstTri = Paths.Child(dest.Data, triPackRel);
            if (Directory.Exists(dstTri)) Directory.Delete(dstTri, recursive: true);
            Paths.CopyTree(Paths.Child(sourceData, triPackRel), dstTri, token);
            copiedTriPack = true;
        }

        var copiedUpstate = false;
        var upstateRel = "mods/" + CuratedMods.Upstate.Id;
        var srcUpstate = Paths.Child(sourceData, upstateRel);
        if (Directory.Exists(srcUpstate))
        {
            CuratedMods.ValidatePackage(srcUpstate, CuratedMods.Upstate);
            var dstUpstate = Paths.Child(dest.Data, upstateRel);
            if (Directory.Exists(dstUpstate)) Directory.Delete(dstUpstate, recursive: true);
            Paths.CopyTree(srcUpstate, dstUpstate, token);
            var marker = Paths.Child(sourceData, upstateRel + ".enabled");
            if (File.Exists(marker))
                File.Copy(marker, Paths.Child(dest.Data, upstateRel + ".enabled"), overwrite: true);
            copiedUpstate = true;
        }

        var copiedSaves = false;
        var srcSaves = Paths.Child(sourceUser, "userfiles");
        if (Directory.Exists(srcSaves) && Directory.EnumerateFileSystemEntries(srcSaves).Any())
        {
            Paths.CopyTree(srcSaves, Paths.Child(dest.User, "userfiles"), token);
            copiedSaves = true;
        }

        var destConfigs = Paths.Child(dest.User, "configs");
        foreach (var name in PortablePcvrSetup.PersonalConfigs)
        {
            var configured = Paths.Child(sourceUser, "configs/" + name);
            var legacyRoot = Paths.Child(sourceUser, name);
            var dataFallback = Paths.Child(sourceData, name);
            var srcFile = File.Exists(configured) ? configured : File.Exists(legacyRoot) ? legacyRoot : File.Exists(dataFallback) ? dataFallback : null;
            if (srcFile is not null)
                IniMerge.MigratePersonalFile(srcFile, Paths.Child(destConfigs, name), mergeIfBothExist: name == "vr_settings.ini");
        }

        log.Write($"Migrated {copiedVariants} variant(s), saves={(copiedSaves ? "yes" : "none")}, Upstate={(copiedUpstate ? "yes" : "no")}, Tri-Pack={(copiedTriPack ? "yes" : "no")} from legacy PCVR install.");
        return new LegacyPcvrMigrationResult(copiedVariants, copiedSaves, copiedUpstate, copiedTriPack);
    }

    /// <summary>
    /// Downloads a verified release archive + .sha256 from GitHub and applies it to an Installed or Portable PCVR install.
    /// </summary>
    public static async Task<PortableUpdateApplyResult> DownloadAndApplyUpdateAsync(
        ResolvedLauncherProfile profile,
        PortableReleaseOption release,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        bool applyLauncherImmediately = false)
    {
        if ((!profile.IsPcvrPortable && !profile.IsInstalled) || string.IsNullOrWhiteSpace(profile.InstallRoot))
            throw new InvalidOperationException("Self-update is only available in Installed or Portable PCVR mode.");
        if (string.IsNullOrWhiteSpace(release.ArchiveUrl) || string.IsNullOrWhiteSpace(release.Sha256Url))
            throw new IOException($"Release {release.Tag} does not publish a downloadable PCVR archive with a .sha256 checksum. Open the GitHub Releases page to download manually.");

        var installRoot = profile.InstallRoot;
        var scratch = Paths.Child(installRoot, "tools/.update-download-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(scratch);
        try
        {
            var archivePath = Paths.Child(scratch, release.ArchiveName);
            var shaPath = archivePath + ".sha256";
            log.Write($"Downloading checksum {Path.GetFileName(shaPath)}…");
            await Toolchain.DownloadFile(release.Sha256Url, shaPath, log, token);
            log.Write($"Downloading {release.ArchiveName}…");
            await Toolchain.DownloadFile(release.ArchiveUrl, archivePath, log, token);
            log.Write("Verifying archive SHA-256 checksum…");
            ReleaseInstallers.VerifySha256File(archivePath, shaPath);

            return await ApplyUpdateFromArchiveAsync(
                installRoot,
                profile.DesktopTarget,
                archivePath,
                shaPath,
                release.Tag,
                runner,
                log,
                token,
                applyLauncherImmediately,
                isInstalledLayout: profile.IsInstalled,
                initialTarget: profile.InitialTarget);
        }
        finally
        {
            if (Directory.Exists(scratch))
            {
                try { Directory.Delete(scratch, recursive: true); } catch (IOException) { }
            }
        }
    }

    /// <summary>
    /// Applies a verified local PCVR release/update archive to installRoot.
    /// Atomically replaces app/ (if installed), refreshes port overlay files inside existing variants,
    /// preserves all user game data, mods, saves, standalone workspace, and launcher configs,
    /// and stages (or immediately applies) the updated launcher/ (and tools/bundled/ in Installed mode).
    /// </summary>
    public static async Task<PortableUpdateApplyResult> ApplyUpdateFromArchiveAsync(
        string installRoot,
        GameTarget target,
        string archivePath,
        string sha256Path,
        string tag,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        bool applyLauncherImmediately = false,
        bool? isInstalledLayout = null,
        string? initialTarget = null)
    {
        Paths.NoLinks(installRoot);
        ReleaseInstallers.VerifySha256File(archivePath, sha256Path);
        PcvrMods.RequireStopped();

        var liveLauncher = Paths.Child(installRoot, "launcher");
        var existingProfile = File.Exists(Path.Combine(liveLauncher, LauncherProfile.FileName))
            ? LauncherProfiles.Load(liveLauncher)
            : null;
        var installedMode = isInstalledLayout ?? (existingProfile?.IsInstalled == true);

        var installedPcvrRoot = installedMode
            ? (existingProfile?.EffectivePcvrRoot ?? Paths.Child(installRoot, "pcvr"))
            : installRoot;
        var liveApp = Paths.Child(installedPcvrRoot, "app");
        var liveData = Paths.Child(installedPcvrRoot, "data");
        var liveUser = Paths.Child(installedPcvrRoot, "user");
        var hasExistingPcvrApp = PortablePcvrSetup.OwnsApp(liveApp, target);

        if (!installedMode && !hasExistingPcvrApp)
            throw new IOException("Target folder is not a recognized portable PCVR installation for this platform.");

        var work = Paths.Child(installRoot, "tools/.update-apply-" + Guid.NewGuid().ToString("N"));
        var extractDir = Paths.Child(work, "extracted");
        var appStageRoot = installedMode && !string.Equals(installedPcvrRoot, Paths.Child(installRoot, "pcvr"), Paths.Comparison)
            ? Paths.Child(installedPcvrRoot, ".update-app-" + Guid.NewGuid().ToString("N"))
            : work;
        var incomingApp = Paths.Child(appStageRoot, "incoming-app");
        var previousApp = Paths.Child(appStageRoot, "previous-app");
        Directory.CreateDirectory(extractDir);
        if (hasExistingPcvrApp) Directory.CreateDirectory(appStageRoot);

        try
        {
            log.Write("Extracting verified update archive…");
            await ExtractArchiveAsync(archivePath, extractDir, runner, token);

            var layout = ResolveExtractedLayout(extractDir, target);
            var appUpdated = false;

            if (installedMode)
            {
                var currentLauncherVer = File.Exists(Path.Combine(liveLauncher, LauncherProfile.FileName))
                    ? (LauncherProfiles.Load(liveLauncher).InstalledTag ?? LauncherProfiles.GetEmbeddedLauncherTag())
                    : LauncherProfiles.GetEmbeddedLauncherTag();
                if (!ReleaseUpdateChecker.MeetsMinLauncherVersion(currentLauncherVer, layout.MinLauncherVersion))
                    throw new InvalidDataException($"Liberty City VR {tag} requires Launcher {ReleaseUpdateChecker.FormatLauncherDisplayVersion(layout.MinLauncherVersion)} or newer (installed: {ReleaseUpdateChecker.FormatLauncherDisplayVersion(currentLauncherVer)}). Update the Launcher first in Version & Update.");
            }

            if (hasExistingPcvrApp)
            {
                // Stage & validate incoming app/
                PcvrBuilds.CopyPackage(layout.AppDir, incomingApp, token);
                PcvrBuilds.WritePaths(incomingApp, liveApp, liveData, liveUser);
                File.WriteAllText(Paths.Child(incomingApp, ".portable-pcvr"), target.ToString());
                File.WriteAllText(Paths.Child(incomingApp, ".release-tag"), tag + "\n", Encoding.ASCII);
                File.WriteAllText(Paths.Child(incomingApp, PcvrBuilds.Identity), DateTime.UtcNow.ToString("yyyyMMdd-HHmmss"));
                PortablePcvrSetup.ValidateApp(incomingApp, target);

                // Atomic swap of app/ with rollback on failure (never touches data/ or user/!)
                log.Write("Updating PCVR application binaries…");
                PcvrMods.RequireStopped();
                Directory.Move(liveApp, previousApp);
                try
                {
                    Directory.Move(incomingApp, liveApp);
                }
                catch
                {
                    if (!Directory.Exists(liveApp) && Directory.Exists(previousApp))
                        Directory.Move(previousApp, liveApp);
                    throw;
                }
                appUpdated = true;

                // Refresh launcher/port-files/ in Installed mode so future PCVR variant installs use the updated game's port assets.
                if (installedMode)
                {
                    var launcherPortFiles = Paths.Child(installRoot, "launcher/port-files");
                    if (layout.PortFilesRoot is not null && Directory.Exists(layout.PortFilesRoot))
                    {
                        if (Directory.Exists(launcherPortFiles)) Directory.Delete(launcherPortFiles, recursive: true);
                        Paths.CopyTree(layout.PortFilesRoot, launcherPortFiles, token);
                    }
                    else if (layout.PortOverlayDir is not null && Directory.Exists(layout.PortOverlayDir))
                    {
                        Paths.CopyTree(layout.PortOverlayDir, Paths.Child(launcherPortFiles, "overlay/gamefiles"), token);
                    }
                    if (layout.VehiclePlacementsBaselinePath is not null && File.Exists(layout.VehiclePlacementsBaselinePath))
                    {
                        var destBaseline = Paths.Child(launcherPortFiles, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
                        Directory.CreateDirectory(Path.GetDirectoryName(destBaseline)!);
                        File.Copy(layout.VehiclePlacementsBaselinePath, destBaseline, overwrite: true);
                    }
                    if (layout.PortAssetsManifestPath is not null && File.Exists(layout.PortAssetsManifestPath))
                    {
                        Directory.CreateDirectory(launcherPortFiles);
                        File.Copy(layout.PortAssetsManifestPath, Paths.Child(launcherPortFiles, PortablePortAssets.Manifest), overwrite: true);
                    }
                }

                // Non-destructively refresh port overlay files inside existing variants (if present)
                if (layout.PortOverlayDir is not null && Directory.Exists(liveData))
                {
                    var fakeRepo = Directory.GetParent(Directory.GetParent(layout.PortOverlayDir)!.FullName)!.FullName;
                    try
                    {
                        Workflows.RefreshWindowsPortFiles(fakeRepo, liveData, token);
                        log.Write("Refreshed port overlay assets while preserving original game files, mods, and saves.");
                    }
                    catch (Exception ex) when (ex is IOException or InvalidDataException)
                    {
                        log.Write("Note: skipped optional port overlay refresh (" + ex.Message + ").");
                    }
                }
            }

            // In decoupled Installed mode, game releases update PCVR binaries & port-files only;
            // Launcher updates come exclusively from decoupled launcher-v* releases so switching
            // game versions never overwrites or downgrades the Launcher.
            if (installedMode)
            {
                if (!appUpdated)
                    throw new IOException("PCVR is not installed yet. Install PCVR from the Windows/Linux PCVR home screen first.");
                log.Write($"Updated Liberty City VR PCVR to {tag} (Launcher untouched).");
                return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: true, LauncherHandoffScheduled: false, HandoffStagedLauncherDir: null);
            }

            // Update tools/bundled/ in Installed mode if updated tools are present in the archive.
            if (installedMode && layout.ToolsDir is not null && Directory.Exists(layout.ToolsDir))
            {
                var bundledDest = Paths.Child(installRoot, "tools/bundled");
                Directory.CreateDirectory(bundledDest);
                foreach (var file in Directory.EnumerateFiles(layout.ToolsDir, "*", SearchOption.TopDirectoryOnly))
                {
                    token.ThrowIfCancellationRequested();
                    var name = Path.GetFileName(file);
                    if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
                    File.Copy(file, Paths.Child(bundledDest, name), overwrite: true);
                }
            }

            // Stage updated launcher/ preserving launcher-profile.json (with bumped InstalledTag)
            string? stagedLauncherDir = null;
            if (!string.IsNullOrWhiteSpace(layout.LauncherDir) && Directory.Exists(layout.LauncherDir))
            {
                var pendingDir = Paths.Child(installRoot, "tools/.pending-launcher-update-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(pendingDir);
                LauncherProfiles.CopyLauncherRuntime(layout.LauncherDir, pendingDir, target, token);

                if (!installedMode && layout.ToolsDir is not null && Directory.Exists(layout.ToolsDir))
                    Paths.CopyTree(layout.ToolsDir, Paths.Child(pendingDir, "tools"), token);

                if (layout.PortFilesRoot is not null && Directory.Exists(layout.PortFilesRoot))
                    Paths.CopyTree(layout.PortFilesRoot, Paths.Child(pendingDir, "port-files"), token);
                else if (layout.PortOverlayDir is not null && Directory.Exists(layout.PortOverlayDir))
                    Paths.CopyTree(layout.PortOverlayDir, Paths.Child(pendingDir, "port-files/overlay/gamefiles"), token);

                // Preserve existing launcher/config and launcher/logs during immediate swaps too.
                if (installedMode)
                {
                    var liveConfig = Path.Combine(liveLauncher, "config");
                    if (Directory.Exists(liveConfig))
                        Paths.CopyTree(liveConfig, Paths.Child(pendingDir, "config"), token);
                    var liveLogs = Path.Combine(liveLauncher, "logs");
                    if (Directory.Exists(liveLogs))
                        Paths.CopyTree(liveLogs, Paths.Child(pendingDir, "logs"), token);
                }

                var updatedProfile = installedMode
                    ? new LauncherProfile
                    {
                        Mode = nameof(LauncherMode.Installed),
                        InstallRoot = "..",
                        Target = target.ToString(),
                        InitialTarget = initialTarget ?? existingProfile?.InitialTarget,
                        Workplace = "../tools",
                        InstalledTag = tag,
                        ToolsDirectory = "../tools/bundled",
                        PortFilesDirectory = "port-files",
                        PcvrRoot = LauncherProfiles.FormatStoredInstalledRoot(existingProfile?.PcvrRoot, installRoot, "pcvr"),
                        StandaloneRoot = LauncherProfiles.FormatStoredInstalledRoot(existingProfile?.StandaloneRoot, installRoot, "standalone")
                    }
                    : new LauncherProfile
                    {
                        Mode = nameof(LauncherMode.PcvrPortable),
                        InstallRoot = "..",
                        Target = target.ToString(),
                        InstalledTag = tag,
                        ToolsDirectory = "tools",
                        PortFilesDirectory = "port-files"
                    };
                LauncherProfiles.Write(Paths.Child(pendingDir, LauncherProfile.FileName), updatedProfile);

                if (applyLauncherImmediately)
                {
                    var prevLauncher = Paths.Child(work, "previous-launcher");
                    if (Directory.Exists(liveLauncher)) Directory.Move(liveLauncher, prevLauncher);
                    try
                    {
                        Directory.Move(pendingDir, liveLauncher);
                    }
                    catch
                    {
                        if (!Directory.Exists(liveLauncher) && Directory.Exists(prevLauncher))
                            Directory.Move(prevLauncher, liveLauncher);
                        throw;
                    }
                    LauncherProfiles.WriteParentLauncherScript(installRoot, "launcher", target, "LAUNCHER");
                    log.Write($"Updated Liberty City VR to {tag}.");
                    return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: appUpdated, LauncherHandoffScheduled: false, HandoffStagedLauncherDir: null);
                }

                LauncherProfiles.WriteParentLauncherScript(installRoot, "launcher", target, "LAUNCHER");
                stagedLauncherDir = pendingDir;
                log.Write($"Prepared update to {tag}; staged launcher update for restart handoff.");
            }

            return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: appUpdated, LauncherHandoffScheduled: stagedLauncherDir is not null, HandoffStagedLauncherDir: stagedLauncherDir);
        }
        finally
        {
            if (Directory.Exists(work))
            {
                try { Directory.Delete(work, recursive: true); } catch (IOException) { }
            }
            if (!string.Equals(appStageRoot, work, Paths.Comparison) && Directory.Exists(appStageRoot))
            {
                try { Directory.Delete(appStageRoot, recursive: true); } catch (IOException) { }
            }
        }
    }

    private sealed record ExtractedArchiveLayout(
        string AppDir,
        string? LauncherDir,
        string? ToolsDir,
        string? PortFilesRoot,
        string? PortOverlayDir,
        string? PortAssetsManifestPath,
        string? VehiclePlacementsBaselinePath,
        string? ManifestTag,
        string? MinLauncherVersion);

    private static async Task ExtractArchiveAsync(string archivePath, string extractDir, ICommandRunner runner, CancellationToken token)
    {
        if (archivePath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
        {
            Toolchain.ExtractZip(archivePath, extractDir, token);
        }
        else if (archivePath.EndsWith(".tar.gz", StringComparison.OrdinalIgnoreCase) ||
                 archivePath.EndsWith(".tgz", StringComparison.OrdinalIgnoreCase))
        {
            var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to unpack Linux PCVR archives.");
            await runner.Run(tar, ["-xzf", archivePath, "-C", extractDir], token: token);
        }
        else
        {
            throw new InvalidDataException("Unsupported PCVR archive format: " + Path.GetFileName(archivePath));
        }
    }

    private static ExtractedArchiveLayout ResolveExtractedLayout(string extractDir, GameTarget target)
    {
        var pcvrRoot = Paths.Child(extractDir, PcvrReleaseFolderName);
        var lightRoot = Paths.Child(extractDir, UpdateFolderName);
        var fullRoot = Paths.Child(extractDir, ReleaseInstallers.KitFolderName);
        var rid = ReleaseInstallers.Rid(target);

        var structuredRoot = Directory.Exists(pcvrRoot) ? pcvrRoot
            : Directory.Exists(lightRoot) ? lightRoot
            : null;
        if (structuredRoot is not null)
        {
            if (Directory.Exists(Path.Combine(structuredRoot, "data")) || Directory.Exists(Path.Combine(structuredRoot, "user")))
                throw new InvalidDataException("PCVR release archive must not contain data/ or user/ folders.");

            var extractedApp = Paths.Child(structuredRoot, "app");
            var extractedLauncher = Paths.Child(structuredRoot, "launcher");
            // Support both lean decoupled game archives (<root>/port-files/) and combined archives (<root>/launcher/port-files/).
            var rootPortFiles = Paths.Child(structuredRoot, "port-files");
            var launcherPortFiles = Paths.Child(extractedLauncher, "port-files");
            var portRoot = Directory.Exists(rootPortFiles) ? rootPortFiles : launcherPortFiles;
            var overlayDir = Paths.Child(portRoot, "overlay/gamefiles");
            var manifestAsset = Paths.Child(portRoot, PortablePortAssets.Manifest);
            var baselineAsset = Paths.Child(portRoot, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
            var toolsDir = Paths.Child(extractedLauncher, "tools");

            string? manifestTag = null;
            string? minLauncherVersion = null;
            foreach (var manifestFile in new[] { PcvrReleaseManifestFileName, ManifestFileName })
            {
                var candidate = Path.Combine(structuredRoot, manifestFile);
                if (!File.Exists(candidate)) continue;
                try
                {
                    var parsedManifest = JsonSerializer.Deserialize<PortableUpdateManifest>(File.ReadAllText(candidate), JsonOptions);
                    manifestTag = parsedManifest?.Tag;
                    minLauncherVersion = parsedManifest?.MinLauncherVersion;
                    if (!string.IsNullOrWhiteSpace(manifestTag)) break;
                }
                catch (JsonException) { }
            }

            return new ExtractedArchiveLayout(
                AppDir: extractedApp,
                LauncherDir: Directory.Exists(extractedLauncher) ? extractedLauncher : null,
                ToolsDir: Directory.Exists(toolsDir) ? toolsDir : null,
                PortFilesRoot: Directory.Exists(portRoot) ? portRoot : null,
                PortOverlayDir: Directory.Exists(overlayDir) ? overlayDir : null,
                PortAssetsManifestPath: File.Exists(manifestAsset) ? manifestAsset : null,
                VehiclePlacementsBaselinePath: File.Exists(baselineAsset) ? baselineAsset : null,
                ManifestTag: manifestTag,
                MinLauncherVersion: minLauncherVersion);
        }

        if (Directory.Exists(fullRoot))
        {
            var extractedApp = Paths.Child(fullRoot, $"PCVR/{rid}/app");
            var extractedLauncher = Paths.Child(fullRoot, "Setup");
            var overlayDir = Paths.Child(fullRoot, "overlay/gamefiles");
            var manifestAsset = Paths.Child(fullRoot, $"PCVR/{rid}/{PortablePortAssets.Manifest}");
            var baselineAsset = Paths.Child(fullRoot, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
            var toolsDir = Paths.Child(fullRoot, $"Setup/tools/{rid}");
            return new ExtractedArchiveLayout(
                AppDir: extractedApp,
                LauncherDir: Directory.Exists(extractedLauncher) ? extractedLauncher : null,
                ToolsDir: Directory.Exists(toolsDir) ? toolsDir : null,
                PortFilesRoot: null,
                PortOverlayDir: Directory.Exists(overlayDir) ? overlayDir : null,
                PortAssetsManifestPath: File.Exists(manifestAsset) ? manifestAsset : null,
                VehiclePlacementsBaselinePath: File.Exists(baselineAsset) ? baselineAsset : null,
                ManifestTag: null,
                MinLauncherVersion: null);
        }

        throw new InvalidDataException("Unrecognized PCVR release archive layout.");
    }

    private static bool VerifySha256Quiet(string archivePath, string sha256Path)
    {
        try
        {
            ReleaseInstallers.VerifySha256File(archivePath, sha256Path);
            return true;
        }
        catch (Exception)
        {
            return false;
        }
    }

    /// <summary>
    /// Spawns a detached OS helper script that waits for the current Launcher PID to exit,
    /// swaps installRoot/launcher with stagedLauncherDir, and relaunches the updated LibertyVRLauncher.
    /// </summary>
    public static void SpawnLauncherUpdateHandoff(string installRoot, string stagedLauncherDir, GameTarget target)
    {
        var liveLauncher = Paths.Child(installRoot, "launcher");
        var backupLauncher = Paths.Child(installRoot, "tools/.launcher-backup-" + Guid.NewGuid().ToString("N"));
        var pid = Environment.ProcessId;

        if (OperatingSystem.IsWindows())
        {
            var scriptPath = Path.Combine(Path.GetTempPath(), $"lcvr-update-{Guid.NewGuid():N}.cmd");
            var exePath = Paths.Child(liveLauncher, "LibertyVRLauncher.exe");
            var script = $"""
                @echo off
                setlocal
                :wait
                tasklist /FI "PID eq {pid}" 2>NUL | find /I "{pid}" >NUL
                if not errorlevel 1 (
                    timeout /t 1 /nobreak >NUL
                    goto wait
                )
                timeout /t 1 /nobreak >NUL
                if exist "{liveLauncher}" move /Y "{liveLauncher}" "{backupLauncher}" >NUL
                move /Y "{stagedLauncherDir}" "{liveLauncher}" >NUL
                if errorlevel 1 (
                    if exist "{backupLauncher}" move /Y "{backupLauncher}" "{liveLauncher}" >NUL
                    exit /b 1
                )
                if exist "{backupLauncher}\config" (
                    if exist "{liveLauncher}\config" rmdir /S /Q "{liveLauncher}\config" >NUL
                    move /Y "{backupLauncher}\config" "{liveLauncher}\config" >NUL
                )
                if exist "{backupLauncher}\logs" (
                    if exist "{liveLauncher}\logs" rmdir /S /Q "{liveLauncher}\logs" >NUL
                    move /Y "{backupLauncher}\logs" "{liveLauncher}\logs" >NUL
                )
                if exist "{backupLauncher}" rmdir /S /Q "{backupLauncher}" >NUL
                start "" "{exePath}"
                del "%~f0"
                """;
            File.WriteAllText(scriptPath, script, Encoding.ASCII);
            Process.Start(new ProcessStartInfo("cmd.exe", $"/c \"{scriptPath}\"")
            {
                CreateNoWindow = true,
                UseShellExecute = false
            })?.Dispose();
        }
        else
        {
            var scriptPath = Path.Combine(Path.GetTempPath(), $"lcvr-update-{Guid.NewGuid():N}.sh");
            var exePath = Paths.Child(liveLauncher, "LibertyVRLauncher");
            var script =
                "#!/bin/sh\n" +
                $"while kill -0 {pid} 2>/dev/null; do sleep 0.5; done\n" +
                "sleep 0.5\n" +
                $"if [ -d {QuestDevice.Quote(liveLauncher)} ]; then mv {QuestDevice.Quote(liveLauncher)} {QuestDevice.Quote(backupLauncher)}; fi\n" +
                $"if mv {QuestDevice.Quote(stagedLauncherDir)} {QuestDevice.Quote(liveLauncher)}; then\n" +
                $"  if [ -d {QuestDevice.Quote(Path.Combine(backupLauncher, "config"))} ]; then rm -rf {QuestDevice.Quote(Path.Combine(liveLauncher, "config"))} && mv {QuestDevice.Quote(Path.Combine(backupLauncher, "config"))} {QuestDevice.Quote(Path.Combine(liveLauncher, "config"))}; fi\n" +
                $"  if [ -d {QuestDevice.Quote(Path.Combine(backupLauncher, "logs"))} ]; then rm -rf {QuestDevice.Quote(Path.Combine(liveLauncher, "logs"))} && mv {QuestDevice.Quote(Path.Combine(backupLauncher, "logs"))} {QuestDevice.Quote(Path.Combine(liveLauncher, "logs"))}; fi\n" +
                $"  rm -rf {QuestDevice.Quote(backupLauncher)}\n" +
                $"  chmod +x {QuestDevice.Quote(exePath)}\n" +
                $"  nohup {QuestDevice.Quote(exePath)} >/dev/null 2>&1 &\n" +
                "else\n" +
                $"  if [ -d {QuestDevice.Quote(backupLauncher)} ]; then mv {QuestDevice.Quote(backupLauncher)} {QuestDevice.Quote(liveLauncher)}; fi\n" +
                "fi\n" +
                "rm -f \"$0\"\n";
            File.WriteAllText(scriptPath, script, new UTF8Encoding(false));
            File.SetUnixFileMode(scriptPath, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
            Process.Start(new ProcessStartInfo("/bin/sh", scriptPath)
            {
                UseShellExecute = false
            })?.Dispose();
        }
    }
}
