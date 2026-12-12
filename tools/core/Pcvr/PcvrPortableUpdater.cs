using System.Diagnostics;
using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record PortableUpdateManifest(
    int SchemaVersion,
    string Tag,
    string Target,
    string Revision);

public sealed record PortableReleaseOption(
    string Tag,
    string Title,
    string ReleaseUrl,
    string ArchiveName,
    string? ArchiveUrl,
    string? Sha256Url,
    bool IsLightweightUpdateArchive,
    bool IsNewer);

public sealed record PortableUpdateApplyResult(
    string Tag,
    string InstallRoot,
    bool AppUpdated,
    bool LauncherHandoffScheduled,
    string? HandoffStagedLauncherDir);

/// <summary>
/// Packages and applies lightweight PCVR updates containing strictly app/, launcher/,
/// and port overlay files — NEVER original game data (data/) or user saves/configs (user/).
/// </summary>
public static class PcvrPortableUpdater
{
    public const string ManifestFileName = "UPDATE-MANIFEST.json";
    public const string UpdateFolderName = "Liberty-City-VR-Update";
    private const string ReleasesApiUrl = "https://api.github.com/repos/kornacious/liberty-city-vr/releases?per_page=15";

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

    /// <summary>
    /// Stages and packages a lightweight PCVR update archive (app + launcher + tools + port overlays)
    /// from an already-built ReleaseInstallers staging tree. Never includes data/ or user/.
    /// </summary>
    public static async Task<ReleaseInstallerResult> PackageUpdateArchive(
        string stagedAppDir,
        string stagedLauncherRuntimeDir,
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
        CancellationToken token)
    {
        var linux = target == GameTarget.LinuxPcvr;
        PortablePcvrSetup.ValidateApp(stagedAppDir, target);

        var updateParent = Paths.Child(stagingDir, "update-pkg");
        var updateRoot = Paths.Child(updateParent, UpdateFolderName);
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

        // 2. Copy self-contained launcher/ runtime (without LibertySetup*) + tools/ + port-files/
        var outLauncher = Paths.Child(updateRoot, "launcher");
        LauncherProfiles.CopyLauncherRuntime(stagedLauncherRuntimeDir, outLauncher, target, token);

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

        var outPortFiles = Paths.Child(outLauncher, "port-files");
        var overlayGamefiles = Paths.Child(repository, "overlay/gamefiles");
        if (Directory.Exists(overlayGamefiles))
            Paths.CopyTree(overlayGamefiles, Paths.Child(outPortFiles, "overlay/gamefiles"), token);
        if (!string.IsNullOrWhiteSpace(portAssetsManifestPath) && File.Exists(portAssetsManifestPath))
        {
            Directory.CreateDirectory(outPortFiles);
            File.Copy(portAssetsManifestPath, Paths.Child(outPortFiles, PortablePortAssets.Manifest), overwrite: true);
        }

        // 3. Write platform launcher script (LAUNCHER.bat / LAUNCHER.sh) one folder above launcher/ and UPDATE-MANIFEST.json
        var parentScriptPath = LauncherProfiles.WriteParentLauncherScript(updateRoot, "launcher", target, "LAUNCHER");
        var parentScriptName = Path.GetFileName(parentScriptPath);

        var manifest = new PortableUpdateManifest(1, tag, target.ToString(), revision);
        File.WriteAllText(
            Paths.Child(updateRoot, ManifestFileName),
            JsonSerializer.Serialize(manifest, JsonOptions) + "\n",
            new UTF8Encoding(false));

        // Safety invariant: update archives must NEVER contain data/ or user/
        if (Directory.Exists(Path.Combine(updateRoot, "data")) || Directory.Exists(Path.Combine(updateRoot, "user")))
            throw new InvalidDataException("Update archive must never include data/ or user/ directories.");

        if (linux && !OperatingSystem.IsWindows())
        {
            var chmod = Paths.FindExecutable("chmod") ?? "chmod";
            var launcherExe = Paths.Child(outLauncher, "LibertyVRLauncher");
            if (File.Exists(launcherExe))
                await runner.Run(chmod, ["+x", launcherExe], showOutput: false, token: token);
            if (File.Exists(parentScriptPath))
                await runner.Run(chmod, ["+x", parentScriptPath], showOutput: false, token: token);
        }

        var archiveFileName = UpdateArchiveName(tag, target);
        var finalArchive = Path.Combine(outputDir, archiveFileName);
        var finalSha256 = finalArchive + ".sha256";
        if (File.Exists(finalArchive) || File.Exists(finalSha256))
            throw new IOException("Release update archive already exists: " + finalArchive);

        var engineName = linux ? "libertyvr-game" : "libertyvr-game.exe";
        var launcherName = linux ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        string[] requiredEntries =
        [
            $"{UpdateFolderName}/app/{engineName}",
            $"{UpdateFolderName}/launcher/{launcherName}",
            $"{UpdateFolderName}/{parentScriptName}",
            $"{UpdateFolderName}/{ManifestFileName}"
        ];

        Directory.CreateDirectory(outputDir);
        var stageArchive = Paths.Child(stagingDir, archiveFileName);
        log.Write($"Creating PCVR update archive {archiveFileName}...");
        if (linux)
        {
            var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to create the Linux PCVR update archive.");
            await runner.Run(tar, ["-czf", stageArchive, "-C", updateParent, UpdateFolderName], token: token);
            var listing = await runner.Run(tar, ["-tf", stageArchive], showOutput: false, token: token);
            var entries = listing.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries)
                .Select(line => line.Trim().TrimEnd('\r').TrimStart('.', '/'))
                .ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The PCVR update archive is missing an expected entry: " + required);
        }
        else
        {
            ZipFile.CreateFromDirectory(updateRoot, stageArchive, CompressionLevel.Optimal, includeBaseDirectory: true);
            using var zip = ZipFile.OpenRead(stageArchive);
            var entries = zip.Entries.Select(e => e.FullName.Replace('\\', '/')).ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The PCVR update archive is missing an expected entry: " + required);
        }

        var sha256 = Digests.Sha256(stageArchive).ToLowerInvariant();
        var tempArchive = Path.Combine(outputDir, $".{archiveFileName}.{Guid.NewGuid():N}.tmp");
        var tempSha = Path.Combine(outputDir, $".{archiveFileName}.sha256.{Guid.NewGuid():N}.tmp");
        try
        {
            File.Copy(stageArchive, tempArchive, overwrite: true);
            if (!Digests.Sha256(tempArchive).ToLowerInvariant().Equals(sha256, StringComparison.Ordinal))
                throw new IOException("PCVR update archive checksum changed while copying.");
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
    /// Queries GitHub Releases for Launcher-compatible releases (>= v0.9.11) and resolves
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
    /// Downloads a verified release archive + .sha256 from GitHub and applies it to a portable PCVR install.
    /// </summary>
    public static async Task<PortableUpdateApplyResult> DownloadAndApplyUpdateAsync(
        ResolvedLauncherProfile profile,
        PortableReleaseOption release,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token,
        bool applyLauncherImmediately = false)
    {
        if (!profile.IsPcvrPortable || string.IsNullOrWhiteSpace(profile.InstallRoot))
            throw new InvalidOperationException("Portable self-update is only available in Portable PCVR mode.");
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
                applyLauncherImmediately);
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
    /// Applies a verified local PCVR update archive (lightweight -update OR full Setup kit) to installRoot.
    /// Atomically replaces app/, refreshes port overlay files inside existing data/variants/*, preserves all
    /// user game data, mods, saves, and configs, and stages (or immediately applies) the updated launcher/.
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
        bool applyLauncherImmediately = false)
    {
        Paths.NoLinks(installRoot);
        ReleaseInstallers.VerifySha256File(archivePath, sha256Path);
        PcvrMods.RequireStopped();

        var liveApp = Paths.Child(installRoot, "app");
        var liveData = Paths.Child(installRoot, "data");
        var liveUser = Paths.Child(installRoot, "user");
        var liveLauncher = Paths.Child(installRoot, "launcher");
        if (!PortablePcvrSetup.OwnsApp(liveApp, target))
            throw new IOException("Target folder is not a recognized portable PCVR installation for this platform.");

        var work = Paths.Child(installRoot, "tools/.update-apply-" + Guid.NewGuid().ToString("N"));
        var extractDir = Paths.Child(work, "extracted");
        var incomingApp = Paths.Child(work, "incoming-app");
        var previousApp = Paths.Child(work, "previous-app");
        Directory.CreateDirectory(extractDir);

        try
        {
            log.Write("Extracting verified update archive…");
            if (archivePath.EndsWith(".zip", StringComparison.OrdinalIgnoreCase))
            {
                Toolchain.ExtractZip(archivePath, extractDir, token);
            }
            else if (archivePath.EndsWith(".tar.gz", StringComparison.OrdinalIgnoreCase))
            {
                var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to unpack Linux PCVR updates.");
                await runner.Run(tar, ["-xzf", archivePath, "-C", extractDir], token: token);
            }
            else
            {
                throw new InvalidDataException("Unsupported update archive format: " + Path.GetFileName(archivePath));
            }

            // Locate update root (supports both lightweight Liberty-City-VR-Update and full Setup kit fallback)
            var lightRoot = Paths.Child(extractDir, UpdateFolderName);
            var fullRoot = Paths.Child(extractDir, ReleaseInstallers.KitFolderName);
            string extractedApp;
            string? extractedLauncher;
            string? extractedPortOverlay = null;
            var rid = ReleaseInstallers.Rid(target);

            if (Directory.Exists(lightRoot))
            {
                if (Directory.Exists(Path.Combine(lightRoot, "data")) || Directory.Exists(Path.Combine(lightRoot, "user")))
                    throw new InvalidDataException("Update archive must not contain data/ or user/ folders.");
                extractedApp = Paths.Child(lightRoot, "app");
                extractedLauncher = Paths.Child(lightRoot, "launcher");
                var candidatePort = Paths.Child(lightRoot, "launcher/port-files/overlay/gamefiles");
                if (Directory.Exists(candidatePort)) extractedPortOverlay = candidatePort;
            }
            else if (Directory.Exists(fullRoot))
            {
                extractedApp = Paths.Child(fullRoot, $"PCVR/{rid}/app");
                extractedLauncher = Paths.Child(fullRoot, "Setup");
                var candidatePort = Paths.Child(fullRoot, "overlay/gamefiles");
                if (Directory.Exists(candidatePort)) extractedPortOverlay = candidatePort;
            }
            else
            {
                throw new InvalidDataException("Unrecognized PCVR update archive layout.");
            }

            // Stage & validate incoming app/
            PcvrBuilds.CopyPackage(extractedApp, incomingApp, token);
            PcvrBuilds.WritePaths(incomingApp, liveApp, liveData, liveUser);
            File.WriteAllText(Paths.Child(incomingApp, ".portable-pcvr"), target.ToString());
            File.WriteAllText(Paths.Child(incomingApp, PcvrBuilds.Identity), DateTime.UtcNow.ToString("yyyyMMdd-HHmmss"));
            PortablePcvrSetup.ValidateApp(incomingApp, target);

            // Atomic swap of app/ with rollback on failure (never touches data/ or user/!)
            log.Write("Updating portable PCVR application binaries…");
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

            // Non-destructively refresh port overlay files inside existing variants (if present)
            if (extractedPortOverlay is not null && Directory.Exists(liveData))
            {
                var fakeRepo = Directory.GetParent(Directory.GetParent(extractedPortOverlay)!.FullName)!.FullName;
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

            // Stage updated launcher/ preserving launcher-profile.json (with bumped InstalledTag)
            string? stagedLauncherDir = null;
            if (!string.IsNullOrWhiteSpace(extractedLauncher) && Directory.Exists(extractedLauncher))
            {
                var pendingDir = Paths.Child(installRoot, "tools/.pending-launcher-update-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(pendingDir);
                LauncherProfiles.CopyLauncherRuntime(extractedLauncher, pendingDir, target, token);

                // Copy updated tools/ and port-files/ if included inside lightweight update
                var incomingTools = Directory.Exists(Paths.Child(extractedLauncher, "tools"))
                    ? Paths.Child(extractedLauncher, "tools")
                    : Directory.Exists(Paths.Child(fullRoot, $"Setup/tools/{rid}"))
                        ? Paths.Child(fullRoot, $"Setup/tools/{rid}")
                        : null;
                if (incomingTools is not null)
                    Paths.CopyTree(incomingTools, Paths.Child(pendingDir, "tools"), token);

                var incomingPortFiles = Paths.Child(extractedLauncher, "port-files");
                if (Directory.Exists(incomingPortFiles))
                    Paths.CopyTree(incomingPortFiles, Paths.Child(pendingDir, "port-files"), token);

                // Write updated launcher-profile.json keeping InstallRoot=".."
                var updatedProfile = new LauncherProfile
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
                    log.Write($"Updated Liberty City VR PCVR app and launcher to {tag}.");
                    return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: true, LauncherHandoffScheduled: false, HandoffStagedLauncherDir: null);
                }

                LauncherProfiles.WriteParentLauncherScript(installRoot, "launcher", target, "LAUNCHER");
                stagedLauncherDir = pendingDir;
                log.Write($"PCVR app updated to {tag}; staged launcher update for restart handoff.");
            }

            return new PortableUpdateApplyResult(tag, installRoot, AppUpdated: true, LauncherHandoffScheduled: stagedLauncherDir is not null, HandoffStagedLauncherDir: stagedLauncherDir);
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
