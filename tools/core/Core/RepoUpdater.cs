using System.Diagnostics;
using System.Text;

namespace LibertyManager;

public sealed record RemoteTagInfo(string Tag, string Commit, ReleaseUpdateChecker.SemVer Version);

public sealed record BleedingEdgeInfo(string Branch, string RemoteCommit, string? LocalCommit, int? CommitsAhead, bool IsUpdateAvailable);

public sealed record RepositoryUpdateOverview(
    string RepositoryPath,
    bool IsGitCheckout,
    bool IsClean,
    string CurrentRefLabel,
    string? CurrentCommit,
    string CurrentVersionTag,
    IReadOnlyList<RemoteTagInfo> EligibleTags,
    BleedingEdgeInfo? BleedingEdge,
    bool HasUpdateForSelectedChannel,
    string? UpdateBannerText,
    string? Error = null);

public sealed record UpdateSwitchSelection(bool IsBleedingEdge, string? Tag, bool RebuildGameAfterRestart = false);

/// <summary>
/// Queries GitHub tags (>= v0.9.11) and origin/main HEAD, checks out the chosen
/// version cleanly without discarding user changes, rebuilds LibertyManager,
/// and performs a safe cross-platform restart handoff.
/// </summary>
public sealed class RepoUpdater(ManagerSettings settings, ICommandRunner runner, PrivateLog log)
{
    public const string OfficialRepoUrl = "https://github.com/kornacious/liberty-city-vr.git";
    public const int MinimumLauncherVersionCode = 911;

    public static bool IsGitRepository(string? path) =>
        !string.IsNullOrWhiteSpace(path) &&
        (Directory.Exists(Path.Combine(path, ".git")) || File.Exists(Path.Combine(path, ".git")));

    public static IReadOnlyList<RemoteTagInfo> ParseEligibleLsRemoteTags(string lsRemoteOutput)
    {
        var byTag = new Dictionary<string, RemoteTagInfo>(StringComparer.OrdinalIgnoreCase);
        foreach (var rawLine in lsRemoteOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            var line = rawLine.Trim();
            var parts = line.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
            if (parts.Length < 2) continue;
            var commit = parts[0];
            var refName = parts[1];
            const string prefix = "refs/tags/";
            if (!refName.StartsWith(prefix, StringComparison.Ordinal)) continue;
            var tag = refName[prefix.Length..];
            if (tag.EndsWith("^{}", StringComparison.Ordinal)) continue;
            if (!ReleaseUpdateChecker.IsLauncherEligibleTag(tag)) continue;
            if (!ReleaseUpdateChecker.TryParseSemVer(tag, out var semver)) continue;
            byTag[tag] = new(tag, commit, semver);
        }

        return byTag.Values
            .OrderByDescending(t => t.Version)
            .ThenByDescending(t => t.Tag, StringComparer.Ordinal)
            .ToArray();
    }

    public async Task<RepositoryUpdateOverview> FetchOverviewAsync(CancellationToken token, bool queryRemote = true, string? remoteUrl = null)
    {
        var repo = settings.Repository;
        var isGit = IsGitRepository(repo);
        var currentVersion = ReleaseInstallers.DefaultReleaseTag(repo);
        if (!currentVersion.StartsWith('v') && !currentVersion.StartsWith('V'))
            currentVersion = "v" + currentVersion;

        string? localCommit = null;
        string currentLabel = currentVersion;
        bool isClean = true;
        string? git = Paths.FindExecutable("git");

        if (isGit && git is not null)
        {
            try
            {
                var head = await runner.Run(git, ["-C", repo, "rev-parse", "HEAD"], showOutput: false, check: false, token: token);
                if (head.ExitCode == 0) localCommit = head.Output.Trim();

                var branch = await runner.Run(git, ["-C", repo, "symbolic-ref", "--short", "HEAD"], showOutput: false, check: false, token: token);
                var exactTag = await runner.Run(git, ["-C", repo, "describe", "--tags", "--exact-match"], showOutput: false, check: false, token: token);
                if (exactTag.ExitCode == 0 && !string.IsNullOrWhiteSpace(exactTag.Output))
                    currentLabel = exactTag.Output.Trim();
                else if (branch.ExitCode == 0 && !string.IsNullOrWhiteSpace(branch.Output))
                    currentLabel = $"{branch.Output.Trim()} ({(localCommit is { Length: >= 7 } ? localCommit[..7] : currentVersion)})";
                else if (localCommit is { Length: >= 7 })
                    currentLabel = $"detached @ {localCommit[..7]}";

                var status = await runner.Run(git, ["-C", repo, "status", "--porcelain", "--untracked-files=no"], showOutput: false, check: false, token: token);
                if (status.ExitCode == 0) isClean = string.IsNullOrWhiteSpace(status.Output);
            }
            catch (Exception) { }
        }

        if (!queryRemote || !settings.AllowToolDownloads)
        {
            return new(repo, isGit, isClean, currentLabel, localCommit, currentVersion, [], null, false, null);
        }

        var targetRemote = string.IsNullOrWhiteSpace(remoteUrl) ? OfficialRepoUrl : remoteUrl;
        IReadOnlyList<RemoteTagInfo> tags = [];
        BleedingEdgeInfo? bleeding = null;
        string? remoteError = null;

        try
        {
            git ??= await new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log).Git(token);
            using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
            limit.CancelAfter(TimeSpan.FromSeconds(12));

            var tagResult = await runner.Run(git, ["ls-remote", "--tags", "--refs", targetRemote], showOutput: false, check: false, token: limit.Token);
            if (tagResult.ExitCode == 0)
                tags = ParseEligibleLsRemoteTags(tagResult.Output);
            else
                remoteError = "Could not fetch tags from GitHub.";

            var headResult = await runner.Run(git, ["ls-remote", targetRemote, "refs/heads/main"], showOutput: false, check: false, token: limit.Token);
            if (headResult.ExitCode == 0)
            {
                var remoteSha = headResult.Output.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault();
                if (!string.IsNullOrWhiteSpace(remoteSha))
                {
                    int? ahead = null;
                    if (isGit && !string.IsNullOrWhiteSpace(localCommit) &&
                        !string.Equals(localCommit, remoteSha, StringComparison.OrdinalIgnoreCase))
                    {
                        var revList = await runner.Run(git, ["-C", repo, "rev-list", "--count", $"{localCommit}..{remoteSha}"], showOutput: false, check: false, token: limit.Token);
                        if (revList.ExitCode == 0 && int.TryParse(revList.Output.Trim(), out var count))
                            ahead = count;
                    }
                    var isDifferent = string.IsNullOrWhiteSpace(localCommit) ||
                                      !string.Equals(localCommit, remoteSha, StringComparison.OrdinalIgnoreCase);
                    bleeding = new("main", remoteSha, localCommit, ahead, isDifferent);
                }
            }
        }
        catch (Exception ex) when (ex is IOException or OperationCanceledException)
        {
            remoteError = "Update check unavailable offline.";
        }

        var hasUpdate = false;
        string? banner = null;
        if (settings.UpdateChannel == UpdateChannel.BleedingEdge)
        {
            if (bleeding is { IsUpdateAvailable: true })
            {
                hasUpdate = true;
                var shortSha = bleeding.RemoteCommit.Length >= 7 ? bleeding.RemoteCommit[..7] : bleeding.RemoteCommit;
                banner = bleeding.CommitsAhead is > 0
                    ? $"Bleeding edge: {bleeding.CommitsAhead} new commit(s) on main ({shortSha})"
                    : $"Bleeding edge update available: main @ {shortSha}";
            }
        }
        else
        {
            var latest = tags.FirstOrDefault();
            if (latest is not null && ReleaseUpdateChecker.IsNewer(latest.Tag, currentVersion))
            {
                hasUpdate = true;
                banner = $"Update available: {latest.Tag}";
            }
        }

        return new(repo, isGit, isClean, currentLabel, localCommit, currentVersion, tags, bleeding, hasUpdate, banner, remoteError);
    }

    public async Task<string> UpdateRepositoryAsync(UpdateSwitchSelection selection, CancellationToken token, string? remoteUrl = null)
    {
        if (!selection.IsBleedingEdge)
        {
            if (string.IsNullOrWhiteSpace(selection.Tag))
                throw new ArgumentException("Select a release tag to update to.");
            if (!ReleaseUpdateChecker.IsLauncherEligibleTag(selection.Tag))
                throw new InvalidDataException($"Only release tags {ReleaseUpdateChecker.MinimumLauncherTag} and newer are eligible for Launcher updates.");
        }

        var targetRemote = string.IsNullOrWhiteSpace(remoteUrl) ? OfficialRepoUrl : remoteUrl;
        var tools = new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log);
        var git = await tools.Git(token);
        var source = IsGitRepository(settings.Repository)
            ? Path.GetFullPath(settings.Repository)
            : Path.Combine(settings.Workplace, "source-kit");

        async Task<string> Git(params string[] args) =>
            (await runner.Run(git, new[] { "-C", source }.Concat(args), showOutput: false, token: token)).Output.Trim();

        if (!Directory.Exists(source))
        {
            log.Write("Cloning Liberty City VR repository into " + source + "...");
            await runner.Run(git, ["clone", "--branch", "main", targetRemote, source], token: token);
        }
        else if (!IsGitRepository(source))
        {
            throw new IOException("Target repository folder exists but is not a Git repository: " + source);
        }

        var topLevel = Path.GetFullPath(await Git("rev-parse", "--show-toplevel"));
        if (!topLevel.Equals(Path.GetFullPath(source), Paths.Comparison))
            throw new IOException("Update source must be the root of its own Git checkout.");

        var dirty = await Git("status", "--porcelain", "--untracked-files=no");
        if (!string.IsNullOrWhiteSpace(dirty))
            throw new IOException("Tracked local changes prevent updating. Commit or preserve your work; nothing was reset or stashed.");

        string targetCommit;
        if (selection.IsBleedingEdge)
        {
            log.Write("Fetching latest Bleeding Edge commits from main...");
            await runner.Run(git, ["-C", source, "fetch", "--no-tags", targetRemote, "refs/heads/main"], showOutput: false, token: token);
            targetCommit = await Git("rev-parse", "FETCH_HEAD");
            await VerifyLauncherCompatibilityAtCommit(git, source, targetCommit, token);
            // Move cleanly to main @ FETCH_HEAD (fast-forward if already on main with local branch; otherwise create/update main).
            var currentBranch = await runner.Run(git, ["-C", source, "symbolic-ref", "--short", "HEAD"], showOutput: false, check: false, token: token);
            if (currentBranch.ExitCode == 0 && currentBranch.Output.Trim() == "main")
            {
                await runner.Run(git, ["-C", source, "merge", "--ff-only", "--no-autostash", "--no-overwrite-ignore", targetCommit], token: token);
            }
            else
            {
                await runner.Run(git, ["-C", source, "checkout", "-B", "main", targetCommit], token: token);
            }
            log.Write($"Repository updated to Bleeding Edge main @ {targetCommit[..Math.Min(7, targetCommit.Length)]}.");
        }
        else
        {
            var tag = selection.Tag!.Trim();
            log.Write($"Fetching release tag {tag}...");
            await runner.Run(git, ["-C", source, "fetch", "--force", targetRemote, $"refs/tags/{tag}:refs/tags/{tag}"], showOutput: false, token: token);
            targetCommit = await Git("rev-parse", $"{tag}^{{commit}}");
            await VerifyLauncherCompatibilityAtCommit(git, source, targetCommit, token);
            await runner.Run(git, ["-C", source, "checkout", "--detach", tag], token: token);
            log.Write($"Repository switched to tagged release {tag} ({targetCommit[..Math.Min(7, targetCommit.Length)]}).");
        }

        return source;
    }

    private async Task VerifyLauncherCompatibilityAtCommit(string git, string source, string commit, CancellationToken token)
    {
        var launcherProj = await runner.Run(git, ["-C", source, "cat-file", "-e", commit + ":tools/manager/LibertyVRLauncher.csproj"], showOutput: false, check: false, token: token);
        var legacyProj = launcherProj.ExitCode == 0 ? launcherProj : await runner.Run(git, ["-C", source, "cat-file", "-e", commit + ":tools/manager/LibertyManager.csproj"], showOutput: false, check: false, token: token);
        var cliProj = await runner.Run(git, ["-C", source, "cat-file", "-e", commit + ":tools/cli/LibertyCli.csproj"], showOutput: false, check: false, token: token);
        if (legacyProj.ExitCode != 0 || cliProj.ExitCode != 0)
            throw new IOException("Target commit does not contain the Launcher (tools/manager) and LibertyCli (tools/cli). Update stopped to prevent rolling back the Launcher.");

        var verRes = await runner.Run(git, ["-C", source, "show", commit + ":overlay/VERSION"], showOutput: false, check: false, token: token);
        if (verRes.ExitCode == 0)
        {
            var code = Workflows.ReadVersion(verRes.Output);
            if (code < MinimumLauncherVersionCode)
                throw new IOException($"Target commit version code ({code}) is below the Launcher compatibility floor ({MinimumLauncherVersionCode}).");
        }
    }

    public async Task<string> BuildUpdatedLauncherAsync(string updatedRepo, CancellationToken token)
    {
        var project = Path.Combine(updatedRepo, "tools", "manager", "LibertyVRLauncher.csproj");
        if (!File.Exists(project))
            project = Path.Combine(updatedRepo, "tools", "manager", "LibertyManager.csproj");
        if (!File.Exists(project))
            throw new IOException("Updated repository is missing tools/manager/LibertyVRLauncher.csproj.");

        var dotnet = Paths.FindExecutable("dotnet")
            ?? throw new IOException("Install the .NET 10 SDK to rebuild the updated Launcher.");

        var currentDir = Path.GetFullPath(AppContext.BaseDirectory);
        var rid = OperatingSystem.IsWindows() ? "win-x64" : "linux-x64";
        var stageDir = Path.Combine(settings.Workplace, "launcher-updates", DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N")[..6]);
        Directory.CreateDirectory(stageDir);

        log.Write("Building updated Liberty City VR Launcher...");
        var exeName = OperatingSystem.IsWindows() ? "LibertyVRLauncher.exe" : "LibertyVRLauncher";
        var runningSelfContained = File.Exists(Path.Combine(currentDir, exeName)) &&
                                   !currentDir.Contains(Path.Combine("tools", "manager", "bin"), Paths.Comparison);

        if (runningSelfContained)
        {
            await runner.Run(dotnet, ["publish", project, "-c", "Release", "-r", rid, "--self-contained", "true", "-o", stageDir], updatedRepo, token: token);
        }
        else
        {
            await runner.Run(dotnet, ["build", project, "-c", "Release", "-o", stageDir], updatedRepo, token: token);
        }
        return stageDir;
    }

    /// <summary>
    /// Spawns a detached OS handoff script that waits for the current Launcher PID to exit
    /// and then starts the updated Launcher executable cleanly (avoiding Windows file locks).
    /// </summary>
    public static void LaunchRestartHandoff(string updatedOutputDirectory, string? extraArg = null)
    {
        var pid = Environment.ProcessId;
        var exeName = OperatingSystem.IsWindows() ? "LibertyVRLauncher.exe" : "LibertyVRLauncher";
        var targetExe = Path.Combine(updatedOutputDirectory, exeName);
        if (!File.Exists(targetExe))
            throw new IOException("Updated Launcher executable not found: " + targetExe);

        var scriptDir = Path.Combine(Path.GetTempPath(), "lcvr-restart-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(scriptDir);

        if (OperatingSystem.IsWindows())
        {
            var scriptPath = Path.Combine(scriptDir, "restart.ps1");
            var argLine = string.IsNullOrWhiteSpace(extraArg)
                ? $"Start-Process -FilePath '{targetExe.Replace("'", "''")}' -WorkingDirectory '{updatedOutputDirectory.Replace("'", "''")}'"
                : $"Start-Process -FilePath '{targetExe.Replace("'", "''")}' -ArgumentList '{extraArg.Replace("'", "''")}' -WorkingDirectory '{updatedOutputDirectory.Replace("'", "''")}'";
            var ps = $$"""
                $parentPid = {{pid}}
                for ($i = 0; $i -lt 60; $i++) {
                    if (-not (Get-Process -Id $parentPid -ErrorAction SilentlyContinue)) { break }
                    Start-Sleep -Milliseconds 250
                }
                {{argLine}}
                """;
            File.WriteAllText(scriptPath, ps, new UTF8Encoding(false));
            var shell = Paths.FindExecutable("pwsh") ?? Paths.FindExecutable("powershell") ?? "powershell.exe";
            Process.Start(new ProcessStartInfo(shell)
            {
                ArgumentList = { "-NoProfile", "-WindowStyle", "Hidden", "-ExecutionPolicy", "Bypass", "-File", scriptPath },
                UseShellExecute = false,
                CreateNoWindow = true
            });
        }
        else
        {
            var scriptPath = Path.Combine(scriptDir, "restart.sh");
            var argPart = string.IsNullOrWhiteSpace(extraArg) ? "" : $" '{extraArg.Replace("'", "'\\''")}'";
            var sh = $"""
                #!/bin/sh
                i=0
                while [ $i -lt 60 ] && kill -0 {pid} 2>/dev/null; do
                  sleep 0.25
                  i=$((i + 1))
                done
                nohup '{targetExe.Replace("'", "'\\''")}'{argPart} >/dev/null 2>&1 &
                """;
            File.WriteAllText(scriptPath, sh, new UTF8Encoding(false));
            File.SetUnixFileMode(scriptPath, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
            Process.Start(new ProcessStartInfo("/bin/sh")
            {
                ArgumentList = { scriptPath },
                UseShellExecute = false,
                CreateNoWindow = true
            });
        }
    }
}
