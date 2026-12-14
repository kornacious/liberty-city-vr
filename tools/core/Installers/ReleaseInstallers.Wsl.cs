using System.ComponentModel;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed partial class ReleaseInstallers
{
    internal async Task<ReleaseInstallerResult> BuildLinuxViaWsl(string git, string tag, string revision,
        string outputDirectory, ActionOptions options, CancellationToken token, string? wslExecutable = null)
    {
        var wsl = wslExecutable ?? FindWslExecutable()
            ?? throw new IOException("WSL (wsl.exe) was not found. Install WSL with an x86_64 Linux distribution, or run Manager on a Linux x64 host to create the Linux installer.");
        var distro = string.IsNullOrWhiteSpace(options.ReleaseWslDistro) ? null : options.ReleaseWslDistro.Trim();
        if (distro is not null) ValidateWslDistro(distro);

        Task<CommandResult> Wsl(string command, IEnumerable<string> args, bool showOutput = true, bool check = true, string? input = null) =>
            runner.Run(wsl, BuildWslArgs(distro, command, args), showOutput: showOutput, check: check, token: token, input: input);

        log.Write("Checking WSL x86_64 environment for Linux installer creation...");
        var arch = await Wsl("uname", ["-m"], showOutput: false, check: false);
        if (arch.ExitCode != 0)
            throw new IOException("Could not start WSL" + (distro is null ? "" : $" distribution '{distro}'") + ". Verify WSL is installed and initialized, then retry.");
        if (arch.StandardOutput.Trim() != "x86_64")
            throw new PlatformNotSupportedException($"WSL Linux installer requires an x86_64 distribution (found: {arch.StandardOutput.Trim()}).");

        var rawWslWork = string.IsNullOrWhiteSpace(options.ReleaseWslWorkplace) ? "~/LCVRBuild" : options.ReleaseWslWorkplace.Trim();
        var resolvedWork = (await Wsl("bash", ["-c", "case \"$1\" in \"~\") printf '%s' \"$HOME\";; \"~/\"*) printf '%s/%s' \"$HOME\" \"${1#~/}\";; *) printf '%s' \"$1\";; esac", "_", rawWslWork], showOutput: false)).StandardOutput.Trim();
        if (!resolvedWork.StartsWith('/') || resolvedWork == "/")
            throw new InvalidDataException("Choose a valid Linux workplace path inside WSL (for example ~/LCVRBuild).");

        var probe = await Wsl("bash", ["-c",
            "missing=''; for t in git tar xz cmake ninja c++ chmod; do command -v \"$t\" >/dev/null 2>&1 || missing=\"$missing $t\"; done; " +
            "sdk=''; if command -v dotnet >/dev/null 2>&1; then sdk=$(dotnet --list-sdks 2>/dev/null | grep -E '^10\\.' | head -n1 || true); fi; " +
            "printf 'MISSING=%s\\nSDK=%s\\n' \"$missing\" \"$sdk\""], showOutput: false);
        var missingTools = "";
        var hasSdk10 = false;
        foreach (var line in probe.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            if (line.StartsWith("MISSING=", StringComparison.Ordinal)) missingTools = line[8..].Trim();
            else if (line.StartsWith("SDK=", StringComparison.Ordinal)) hasSdk10 = line[4..].Trim().Length > 0;
        }
        var problems = new List<string>();
        if (!hasSdk10) problems.Add(".NET 10 SDK (dotnet)");
        if (missingTools.Length > 0) problems.Add(missingTools);
        if (problems.Count > 0)
            throw new IOException("Install these Linux tools inside WSL before creating the Linux installer: " + string.Join(", ", problems) + ".");

        async Task<string?> ToWslPath(string? value)
        {
            if (string.IsNullOrWhiteSpace(value)) return null;
            var trimmed = value.Trim();
            if (IsLinuxPath(trimmed)) return trimmed;
            var converted = await Wsl("wslpath", ["-u", Path.GetFullPath(trimmed)], showOutput: false);
            return converted.StandardOutput.Trim();
        }

        var localStage = Paths.Child(settings.Workplace, $"release-installers/wsl-handoff-{tag}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(localStage);
        var localTrackedTar = Paths.Child(localStage, "source.tar");
        string? wslRunDir = null;
        try
        {
            Directory.CreateDirectory(outputDirectory);
            await runner.Run(git, ["-C", settings.Repository, "archive", "--format=tar", "--output=" + localTrackedTar, revision], token: token);
            var wslTrackedTar = await ToWslPath(localTrackedTar) ?? throw new IOException("Could not map tracked source archive into WSL.");
            var wslOutputDir = await ToWslPath(outputDirectory) ?? throw new IOException("Could not map output directory into WSL.");

            var runId = $"{tag}-linux-x64-{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N")[..6]}";
            wslRunDir = $"{resolvedWork.TrimEnd('/')}-handoff/{runId}";
            var wslSourceDir = $"{wslRunDir}/source";
            var wslRequestPath = $"{wslRunDir}/request.json";
            var wslDepsCache = $"{resolvedWork.TrimEnd('/')}/desktop-deps";

            await Wsl("bash", ["-c", "mkdir -p \"$1\" \"$2\" && tar -xf \"$3\" -C \"$1\"", "_", wslSourceDir, wslDepsCache, wslTrackedTar], showOutput: false);

            // Reuse locally cached SDL3/FFmpeg source tarballs if present on Windows.
            foreach (var archive in LinuxDesktopDepArchives)
            {
                var localArchive = Path.Combine(settings.Repository, ".cache", "desktop-deps", archive);
                if (!File.Exists(localArchive)) continue;
                var wslArchive = await ToWslPath(localArchive);
                if (wslArchive is not null)
                    await Wsl("bash", ["-c", "if [ ! -f \"$2\" ]; then cp -- \"$1\" \"$2\"; fi", "_", wslArchive, $"{wslDepsCache}/{archive}"], showOutput: false);
            }

            var wslRequest = new ReleaseInstallerRequest(
                ReleaseTag: tag,
                Revision: revision,
                Repository: wslSourceDir,
                Workplace: resolvedWork,
                OutputDirectory: wslOutputDir,
                TrackedArchive: wslTrackedTar,
                AllowToolDownloads: settings.AllowToolDownloads,
                SevenZip: await ToWslPath(options.ReleaseLinuxSevenZip),
                SevenZipLicense: await ToWslPath(options.ReleaseSevenZipLicense),
                SevenZipSource: await ToWslPath(options.ReleaseSevenZipSource),
                LinuxPcvrDependencyPrefix: !string.IsNullOrWhiteSpace(settings.LinuxPcvrDependencyPrefix) && IsLinuxPath(settings.LinuxPcvrDependencyPrefix.Trim())
                    ? settings.LinuxPcvrDependencyPrefix.Trim() : "",
                LinuxPcvrOpenXrSource: !string.IsNullOrWhiteSpace(settings.LinuxPcvrOpenXrSource) && IsLinuxPath(settings.LinuxPcvrOpenXrSource.Trim())
                    ? settings.LinuxPcvrOpenXrSource.Trim() : "",
                UsePersistentDesktopDeps: true,
                IncludeUpdateArchive: options.ReleaseIncludeUpdateArchive,
                UpdateOnly: options.ReleaseUpdateOnly,
                LauncherOnly: options.ReleaseLauncherOnly);
            var requestJson = JsonSerializer.Serialize(wslRequest, new JsonSerializerOptions { WriteIndented = true });
            await Wsl("bash", ["-c", "cat > \"$1\"", "_", wslRequestPath], showOutput: false, input: requestJson);

            log.Write("Running Linux x64 release installer build inside WSL...");
            var wslProject = $"{wslSourceDir}/tools/cli/LibertyCli.csproj";
            await Wsl("dotnet", ["run", "--project", wslProject, "-c", "Release", "--",
                "--build-release-installer", wslRequestPath], showOutput: true);

            if (options.ReleaseLauncherOnly)
            {
                var launcherPath = Path.Combine(outputDirectory, LauncherArchiveName(tag, GameTarget.LinuxPcvr));
                var launcherSha = launcherPath + ".sha256";
                VerifySha256File(launcherPath, launcherSha);
                var launcherHash = Digests.Sha256(launcherPath).ToLowerInvariant();

                var lSetupExe = Path.Combine(outputDirectory, SetupExecutableName(tag, GameTarget.LinuxPcvr));
                var lSetupSha = lSetupExe + ".sha256";
                VerifySha256File(lSetupExe, lSetupSha);
                var lSetupHash = Digests.Sha256(lSetupExe).ToLowerInvariant();

                return new(GameTarget.LinuxPcvr, launcherPath, launcherSha, launcherHash,
                    SetupExecutablePath: lSetupExe, SetupSha256Path: lSetupSha, SetupSha256: lSetupHash,
                    LauncherArchivePath: launcherPath, LauncherSha256Path: launcherSha, LauncherSha256: launcherHash);
            }

            var archivePath = Path.Combine(outputDirectory, ArchiveName(tag, GameTarget.LinuxPcvr));
            var shaPath = archivePath + ".sha256";
            VerifySha256File(archivePath, shaPath);
            var hash = Digests.Sha256(archivePath).ToLowerInvariant();

            string? setupExe = null, setupSha = null, setupHash = null;
            if (!options.ReleaseUpdateOnly)
            {
                setupExe = Path.Combine(outputDirectory, SetupExecutableName(tag, GameTarget.LinuxPcvr));
                setupSha = setupExe + ".sha256";
                VerifySha256File(setupExe, setupSha);
                setupHash = Digests.Sha256(setupExe).ToLowerInvariant();
            }

            return new(GameTarget.LinuxPcvr, archivePath, shaPath, hash,
                SetupExecutablePath: setupExe, SetupSha256Path: setupSha, SetupSha256: setupHash);
        }
        finally
        {
            if (Directory.Exists(localStage))
            {
                try { Directory.Delete(localStage, recursive: true); } catch (IOException) { }
            }
            if (wslRunDir is not null)
            {
                try { await runner.Run(wsl, BuildWslArgs(distro, "bash", ["-c", "rm -rf -- \"$1\" && rmdir -- \"$(dirname \"$1\")\" 2>/dev/null || true", "_", wslRunDir]), showOutput: false, check: false, token: CancellationToken.None); }
                catch (Exception) { }
            }
        }
    }

    private async Task<string> EnsurePersistentLinuxDependencies(ManagerSettings effectiveSettings, CancellationToken token)
    {
        var cache = Paths.Child(effectiveSettings.Workplace, "desktop-deps");
        var prefix = Paths.Child(cache, "linux");
        if (PcvrWorkflow.HasDependencies(prefix, linux: true))
        {
            log.Write("Reusing cached Linux desktop dependencies at " + prefix);
            return prefix;
        }
        if (!effectiveSettings.AllowToolDownloads && LinuxDesktopDepArchives.Any(name => !File.Exists(Path.Combine(cache, name))))
            throw new IOException("Linux desktop dependency source archives are missing and pinned build-tool downloads are disabled in Settings.");
        var missing = LinuxDependencyBuildTools.Where(tool => Paths.FindExecutable(tool) is null).ToArray();
        if (missing.Length > 0)
            throw new IOException("Install these Linux build tools to prepare SDL3 and FFmpeg: " + string.Join(", ", missing) + ".");
        var script = Paths.Child(effectiveSettings.Repository, "tools/desktop/build-deps.sh");
        log.Write("Building pinned Linux SDL3 and FFmpeg dependencies into " + prefix + "...");
        await runner.Run(Paths.FindExecutable("bash")!, [script, cache, prefix, "linux"], effectiveSettings.Repository, token: token);
        if (!PcvrWorkflow.HasDependencies(prefix, linux: true))
            throw new IOException("Linux desktop dependency build did not produce a complete prefix at " + prefix + ".");
        return prefix;
    }

    private async Task<string> RequireCleanRepository(string git, string repository, CancellationToken token)
    {
        var status = await runner.Run(git, ["-C", repository, "status", "--short", "--untracked-files=normal"], showOutput: false, token: token);
        if (!string.IsNullOrWhiteSpace(status.StandardOutput))
            throw new IOException("Start from a clean release checkout. Commit, stash or remove uncommitted changes before creating release installers.");
        var head = await runner.Run(git, ["-C", repository, "rev-parse", "HEAD"], showOutput: false, token: token);
        var revision = head.StandardOutput.Trim();
        if (revision.Length < 7 || !revision.All(char.IsAsciiHexDigit))
            throw new IOException("Could not determine the repository Git revision.");
        return revision;
    }

    private async Task<string> RequireDotnetSdk10(CancellationToken token)
    {
        var dotnet = Paths.FindExecutable("dotnet")
            ?? throw new IOException("Install the .NET 10 SDK to publish Setup and Manager release binaries.");
        var sdks = await runner.Run(dotnet, ["--list-sdks"], showOutput: false, check: false, token: token);
        var hasSdk10 = sdks.ExitCode == 0 && sdks.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries)
            .Any(line => line.TrimStart().StartsWith("10.", StringComparison.Ordinal));
        if (!hasSdk10)
            throw new IOException("Install the .NET 10 SDK to publish Setup and Manager release binaries.");
        return dotnet;
    }

    private async Task ExtractTar(string archivePath, string destination, CancellationToken token)
    {
        Directory.CreateDirectory(destination);
        if (OperatingSystem.IsLinux())
        {
            var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to unpack the tracked source archive.");
            await runner.Run(tar, ["-xf", archivePath, "-C", destination], showOutput: false, token: token);
            return;
        }
        var systemTar = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "tar.exe");
        var windowsTar = File.Exists(systemTar) ? systemTar : Paths.FindExecutable("tar");
        if (windowsTar is not null)
        {
            await runner.Run(windowsTar, ["-xf", archivePath, "-C", destination], showOutput: false, token: token);
            return;
        }
        await System.Formats.Tar.TarFile.ExtractToDirectoryAsync(archivePath, destination, overwriteFiles: true, token);
    }
}
