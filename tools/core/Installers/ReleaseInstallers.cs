using System.ComponentModel;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed record ReleaseInstallerResult(
    GameTarget Target,
    string ArchivePath,
    string Sha256Path,
    string Sha256,
    string? UpdateArchivePath = null,
    string? UpdateSha256Path = null,
    string? UpdateSha256 = null,
    string? SetupExecutablePath = null,
    string? SetupSha256Path = null,
    string? SetupSha256 = null);

internal sealed record ReleaseInstallerRequest(
    string ReleaseTag,
    string Revision,
    string Repository,
    string Workplace,
    string OutputDirectory,
    string? TrackedArchive = null,
    bool AllowToolDownloads = true,
    string? SevenZip = null,
    string? SevenZipLicense = null,
    string? SevenZipSource = null,
    string? LinuxPcvrDependencyPrefix = null,
    string? LinuxPcvrOpenXrSource = null,
    string? VulkanSdk = null,
    string? PcvrShaderCompiler = null,
    string? CMake = null,
    bool UsePersistentDesktopDeps = false,
    GameTarget? Target = null,
    string? PcvrDependencyPrefix = null,
    string? PcvrOpenXrSource = null,
    bool IncludeUpdateArchive = true,
    bool UpdateOnly = false);

public sealed partial class ReleaseInstallers(ManagerSettings settings, ICommandRunner runner, PrivateLog log)
{
    public const string KitFolderName = "Liberty City VR Setup";
    private static readonly string[] LinuxDesktopDepArchives = ["SDL3-3.4.16.tar.gz", "ffmpeg-9.0.2.tar.xz"];
    private static readonly string[] LinuxDependencyBuildTools = ["bash", "curl", "sha256sum", "make", "pkg-config", "nasm"];

    [GeneratedRegex(@"^[A-Za-z0-9.-]+$", RegexOptions.CultureInvariant)]
    private static partial Regex ReleaseTagPattern();

    [GeneratedRegex(@"#define\s+LIBERTYVR_VERSION_TEXT\s+""([A-Za-z0-9.-]+)""", RegexOptions.CultureInvariant)]
    private static partial Regex VersionDefinePattern();

    [GeneratedRegex(@"(?m)^\s*VERSION_NAME\s*=\s*([A-Za-z0-9.-]+)\s*$", RegexOptions.CultureInvariant)]
    private static partial Regex VersionFilePattern();

    public static string DefaultReleaseTag(string repository)
    {
        try
        {
            var versionFile = Path.Combine(repository, "overlay", "VERSION");
            if (File.Exists(versionFile))
            {
                var match = VersionFilePattern().Match(File.ReadAllText(versionFile));
                if (match.Success) return "v" + match.Groups[1].Value;
            }
            var header = Path.Combine(repository, "overlay", "src", "vr", "OculusVR.h");
            if (File.Exists(header))
            {
                var match = VersionDefinePattern().Match(File.ReadAllText(header));
                if (match.Success) return "v" + match.Groups[1].Value;
            }
        }
        catch (Exception error) when (error is IOException or UnauthorizedAccessException or ArgumentException) { }
        return "v0.9.13";
    }

    public static string ValidateTag(string? raw, string repository)
    {
        var tag = string.IsNullOrWhiteSpace(raw) ? DefaultReleaseTag(repository) : raw.Trim();
        if (!ReleaseTagPattern().IsMatch(tag) || tag is "." or ".." || tag.StartsWith('.') || tag.StartsWith('-'))
            throw new InvalidDataException("Release tag must use only letters, digits, dots and hyphens (for example v0.9.13).");
        return tag;
    }

    public static string Rid(GameTarget target) => target switch
    {
        GameTarget.WindowsPcvr => "win-x64",
        GameTarget.LinuxPcvr => "linux-x64",
        _ => throw new InvalidDataException("Select Windows PCVR or Linux PCVR for release installers.")
    };

    internal static string[] BuildDotnetPublishArgs(string project, string rid, string destination, bool crossPublish) =>
        ["publish", project, "-c", "Release", "-r", rid, "--self-contained", "true",
            "-p:RestoreLockedMode=true",
            $"-p:PublishReadyToRun={(crossPublish ? "false" : "true")}",
            "-o", destination];

    internal static string[] BuildSlimSetupPublishArgs(string project, string rid, string destination, string payloadDir, bool crossPublish) =>
        ["publish", project, "-c", "Release", "-r", rid, "--self-contained", "true",
            "--no-restore",
            "-p:PublishSingleFile=true",
            "-p:IncludeAllContentForSelfExtract=true",
            "-p:EnableCompressionInSingleFile=true",
            "-p:PublishReadyToRun=false",
            $"-p:SetupPayloadDir={payloadDir}",
            "-o", destination];

    public static string SetupExecutableName(string releaseTag, GameTarget target) => target switch
    {
        GameTarget.WindowsPcvr => $"Liberty-City-VR-Setup-{releaseTag}-win-x64.exe",
        GameTarget.LinuxPcvr => $"Liberty-City-VR-Setup-{releaseTag}-linux-x64",
        _ => throw new InvalidDataException("Select Windows PCVR or Linux PCVR for release installers.")
    };

    public static string ArchiveName(string releaseTag, GameTarget target) => target switch
    {
        GameTarget.WindowsPcvr => $"Liberty-City-VR-{releaseTag}-Windows-PCVR-x64.zip",
        GameTarget.LinuxPcvr => $"Liberty-City-VR-{releaseTag}-Linux-PCVR-x64-experimental.tar.gz",
        _ => throw new InvalidDataException("Select Windows PCVR or Linux PCVR for release installers.")
    };

    public static string DefaultOutputDirectory(ManagerSettings settings, string releaseTag) =>
        Path.GetFullPath(Path.Combine(settings.Workplace, "releases", releaseTag));

    public static string FormatSha256Line(string sha256Hex, string fileName) =>
        $"{sha256Hex.ToLowerInvariant()}  {fileName}\n";

    public static void VerifySha256File(string archivePath, string sha256Path)
    {
        Paths.NoLinks(archivePath);
        Paths.NoLinks(sha256Path);
        if (!File.Exists(archivePath)) throw new IOException("Release archive is missing: " + archivePath);
        if (!File.Exists(sha256Path)) throw new IOException("Release SHA-256 checksum file is missing: " + sha256Path);
        var line = File.ReadAllText(sha256Path, Encoding.ASCII).Trim();
        var parts = line.Split("  ", 2, StringSplitOptions.None);
        var expectedName = Path.GetFileName(archivePath);
        if (parts.Length != 2 || parts[0].Length != 64 || !parts[0].All(char.IsAsciiHexDigit) || parts[1] != expectedName)
            throw new InvalidDataException("Malformed release SHA-256 checksum file: " + sha256Path);
        var actual = Digests.Sha256(archivePath).ToLowerInvariant();
        if (!actual.Equals(parts[0], StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("Release archive failed SHA-256 verification: " + expectedName);
    }

    internal static void ValidateOutputDirectory(string output, string repository)
    {
        if (!Path.IsPathFullyQualified(output) || Path.TrimEndingDirectorySeparator(output) == Path.TrimEndingDirectorySeparator(Path.GetPathRoot(output) ?? ""))
            throw new InvalidDataException("Choose a dedicated absolute output folder for release installers.");
        Paths.NoLinks(output);
        if (File.Exists(output)) throw new IOException("Release output path is an existing file.");
        if (Paths.Within(repository, output) || Paths.Within(output, repository))
            throw new InvalidDataException("Keep release installer outputs separate from the source repository.");
    }

    internal static void ValidateWslDistro(string distro)
    {
        var trimmed = distro.Trim();
        if (trimmed.Length == 0) return;
        if (trimmed.Any(c => char.IsControl(c) || char.IsWhiteSpace(c)) || trimmed.StartsWith('-'))
            throw new InvalidDataException("Invalid WSL distribution name.");
    }

    internal static string[] BuildWslArgs(string? distro, string command, IEnumerable<string> arguments)
    {
        var list = new List<string>();
        if (!string.IsNullOrWhiteSpace(distro))
        {
            ValidateWslDistro(distro);
            list.Add("-d");
            list.Add(distro.Trim());
        }
        list.Add("--exec");
        list.Add("bash");
        list.Add("-lc");
        list.Add("export PATH=\"$HOME/.dotnet:$HOME/.local/bin:$PATH\"; exec \"$@\"");
        list.Add("_");
        list.Add(command);
        list.AddRange(arguments);
        return [.. list];
    }

    internal static bool IsLinuxPath(string path) =>
        path.StartsWith('/') || path == "~" || path.StartsWith("~/", StringComparison.Ordinal);

    internal static string ExpandHome(string path)
    {
        if (path == "~") return Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (path.StartsWith("~/", StringComparison.Ordinal))
            return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), path[2..]);
        return path;
    }

    internal static string? FindWslExecutable()
    {
        if (!OperatingSystem.IsWindows()) return null;
        var systemWsl = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "wsl.exe");
        return File.Exists(systemWsl) ? systemWsl : Paths.FindExecutable("wsl");
    }

    internal static bool IsWslAvailable() => FindWslExecutable() is not null;

    internal async Task<List<ReleaseInstallerResult>> Create(ActionOptions options, CancellationToken token)
    {
        settings.Validate();
        if (RuntimeInformation.ProcessArchitecture != Architecture.X64 || (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux()))
            throw new PlatformNotSupportedException("Create release installers on a Windows x64 or Linux x64 host.");
        if (!options.ReleaseBuildWindows && !options.ReleaseBuildLinux)
            throw new InvalidDataException("Select Windows x64, Linux x64, or both installers to create.");

        var tag = ValidateTag(options.ReleaseTag, settings.Repository);
        var outputDirectory = string.IsNullOrWhiteSpace(options.ReleaseOutputDirectory)
            ? DefaultOutputDirectory(settings, tag)
            : Path.GetFullPath(options.ReleaseOutputDirectory.Trim());
        ValidateOutputDirectory(outputDirectory, settings.Repository);

        var targets = new List<GameTarget>();
        if (options.ReleaseBuildWindows) targets.Add(GameTarget.WindowsPcvr);
        if (options.ReleaseBuildLinux) targets.Add(GameTarget.LinuxPcvr);
        foreach (var target in targets)
        {
            if (!options.ReleaseUpdateOnly)
            {
                var setupPath = Path.Combine(outputDirectory, SetupExecutableName(tag, target));
                if (File.Exists(setupPath) || File.Exists(setupPath + ".sha256"))
                    throw new IOException("Release setup executable already exists; choose a fresh output folder or remove the previous file: " + setupPath);
            }
            var archivePath = Path.Combine(outputDirectory, ArchiveName(tag, target));
            if (File.Exists(archivePath) || File.Exists(archivePath + ".sha256"))
                throw new IOException("Release PCVR archive already exists; choose a fresh output folder or remove the previous archive: " + archivePath);
        }

        var git = await new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log).Git(token);
        var revision = await RequireCleanRepository(git, settings.Repository, token);
        log.Write($"Creating release installer(s) for {tag} from clean revision {revision[..Math.Min(12, revision.Length)]}.");

        Directory.CreateDirectory(outputDirectory);
        var results = new List<ReleaseInstallerResult>();
        if (options.ReleaseBuildWindows)
        {
            var request = new ReleaseInstallerRequest(
                ReleaseTag: tag,
                Revision: revision,
                Repository: settings.Repository,
                Workplace: settings.Workplace,
                OutputDirectory: outputDirectory,
                AllowToolDownloads: settings.AllowToolDownloads,
                SevenZip: options.ReleaseWindowsSevenZip,
                SevenZipLicense: options.ReleaseSevenZipLicense,
                SevenZipSource: options.ReleaseSevenZipSource,
                VulkanSdk: settings.VulkanSdk,
                PcvrShaderCompiler: settings.PcvrShaderCompiler,
                CMake: settings.CMake,
                Target: GameTarget.WindowsPcvr,
                PcvrDependencyPrefix: settings.PcvrDependencyPrefix,
                PcvrOpenXrSource: settings.PcvrOpenXrSource,
                IncludeUpdateArchive: options.ReleaseIncludeUpdateArchive,
                UpdateOnly: options.ReleaseUpdateOnly);
            results.Add(await BuildNative(GameTarget.WindowsPcvr, request, token));
        }
        if (options.ReleaseBuildLinux)
        {
            if (OperatingSystem.IsLinux())
            {
                var request = new ReleaseInstallerRequest(
                    ReleaseTag: tag,
                    Revision: revision,
                    Repository: settings.Repository,
                    Workplace: settings.Workplace,
                    OutputDirectory: outputDirectory,
                    AllowToolDownloads: settings.AllowToolDownloads,
                    SevenZip: options.ReleaseLinuxSevenZip,
                    SevenZipLicense: options.ReleaseSevenZipLicense,
                    SevenZipSource: options.ReleaseSevenZipSource,
                    LinuxPcvrDependencyPrefix: settings.LinuxPcvrDependencyPrefix,
                    LinuxPcvrOpenXrSource: settings.LinuxPcvrOpenXrSource,
                    VulkanSdk: settings.VulkanSdk,
                    PcvrShaderCompiler: settings.PcvrShaderCompiler,
                    CMake: settings.CMake,
                    IncludeUpdateArchive: options.ReleaseIncludeUpdateArchive,
                    UpdateOnly: options.ReleaseUpdateOnly);
                results.Add(await BuildNative(GameTarget.LinuxPcvr, request, token));
            }
            else
            {
                results.Add(await BuildLinuxViaWsl(git, tag, revision, outputDirectory, options, token));
            }
        }

        var finalRevision = await RequireCleanRepository(git, settings.Repository, token);
        if (!finalRevision.Equals(revision, StringComparison.OrdinalIgnoreCase))
            throw new IOException("The source checkout changed during the release build.");

        foreach (var result in results)
        {
            if (!string.IsNullOrWhiteSpace(result.SetupExecutablePath))
                log.Write($"Ready ({Rid(result.Target)} setup): {result.SetupExecutablePath}  SHA256={result.SetupSha256}");
            if (!string.IsNullOrWhiteSpace(result.ArchivePath))
                log.Write($"Ready ({Rid(result.Target)} PCVR): {result.ArchivePath}  SHA256={result.Sha256}");
            if (!string.IsNullOrWhiteSpace(result.UpdateArchivePath))
                log.Write($"Ready ({Rid(result.Target)} update): {result.UpdateArchivePath}  SHA256={result.UpdateSha256}");
        }
        return results;
    }

    internal async Task<ReleaseInstallerResult> BuildFromRequest(ReleaseInstallerRequest request, CancellationToken token)
    {
        var target = request.Target ?? (OperatingSystem.IsLinux() ? GameTarget.LinuxPcvr : GameTarget.WindowsPcvr);
        var expandedWorkplace = ExpandHome(request.Workplace);
        var expandedOutput = ExpandHome(request.OutputDirectory);
        var expandedRepo = ExpandHome(request.Repository);
        var normalized = request with
        {
            Repository = Path.GetFullPath(expandedRepo),
            Workplace = Path.GetFullPath(expandedWorkplace),
            OutputDirectory = Path.GetFullPath(expandedOutput),
            TrackedArchive = string.IsNullOrWhiteSpace(request.TrackedArchive) ? null : Path.GetFullPath(ExpandHome(request.TrackedArchive)),
            SevenZip = string.IsNullOrWhiteSpace(request.SevenZip) ? null : Path.GetFullPath(ExpandHome(request.SevenZip)),
            SevenZipLicense = string.IsNullOrWhiteSpace(request.SevenZipLicense) ? null : Path.GetFullPath(ExpandHome(request.SevenZipLicense)),
            SevenZipSource = string.IsNullOrWhiteSpace(request.SevenZipSource) ? null : Path.GetFullPath(ExpandHome(request.SevenZipSource)),
            LinuxPcvrDependencyPrefix = string.IsNullOrWhiteSpace(request.LinuxPcvrDependencyPrefix) ? "" : Path.GetFullPath(ExpandHome(request.LinuxPcvrDependencyPrefix)),
            LinuxPcvrOpenXrSource = string.IsNullOrWhiteSpace(request.LinuxPcvrOpenXrSource) ? "" : Path.GetFullPath(ExpandHome(request.LinuxPcvrOpenXrSource)),
            PcvrDependencyPrefix = string.IsNullOrWhiteSpace(request.PcvrDependencyPrefix) ? "" : Path.GetFullPath(ExpandHome(request.PcvrDependencyPrefix)),
            PcvrOpenXrSource = string.IsNullOrWhiteSpace(request.PcvrOpenXrSource) ? "" : Path.GetFullPath(ExpandHome(request.PcvrOpenXrSource)),
            VulkanSdk = string.IsNullOrWhiteSpace(request.VulkanSdk) ? "" : Path.GetFullPath(ExpandHome(request.VulkanSdk)),
            PcvrShaderCompiler = string.IsNullOrWhiteSpace(request.PcvrShaderCompiler) ? "" : Path.GetFullPath(ExpandHome(request.PcvrShaderCompiler)),
            CMake = string.IsNullOrWhiteSpace(request.CMake) ? "" : Path.GetFullPath(ExpandHome(request.CMake))
        };
        return await BuildNative(target, normalized, token);
    }

    internal async Task<ReleaseInstallerResult> BuildNative(GameTarget target, ReleaseInstallerRequest request, CancellationToken token)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var crossWindows = !linux && OperatingSystem.IsLinux();
        if (RuntimeInformation.ProcessArchitecture != Architecture.X64 ||
            (linux ? !OperatingSystem.IsLinux() : (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux())))
            throw new PlatformNotSupportedException("Build release installers on a Windows x64 or Linux x64 host.");

        var tag = ValidateTag(request.ReleaseTag, request.Repository);
        if (string.IsNullOrWhiteSpace(request.Revision) || request.Revision.Length < 7 || !request.Revision.All(char.IsAsciiHexDigit))
            throw new InvalidDataException("Release build requires a valid Git commit SHA.");

        var rid = Rid(target);
        var outputDir = Path.GetFullPath(request.OutputDirectory);
        ValidateOutputDirectory(outputDir, request.Repository);
        var finalArchive = Path.Combine(outputDir, ArchiveName(tag, target));
        var finalSha256 = finalArchive + ".sha256";
        if (File.Exists(finalArchive) || File.Exists(finalSha256))
            throw new IOException("Release PCVR archive already exists: " + finalArchive);
        var finalSetupExe = Path.Combine(outputDir, SetupExecutableName(tag, target));
        if (!request.UpdateOnly && (File.Exists(finalSetupExe) || File.Exists(finalSetupExe + ".sha256")))
            throw new IOException("Release setup executable already exists: " + finalSetupExe);

        var dotnet = await RequireDotnetSdk10(token);
        var effectiveSettings = settings with
        {
            Repository = request.Repository,
            Workplace = request.Workplace,
            AllowToolDownloads = request.AllowToolDownloads,
            LinuxPcvrDependencyPrefix = request.LinuxPcvrDependencyPrefix ?? settings.LinuxPcvrDependencyPrefix,
            LinuxPcvrOpenXrSource = request.LinuxPcvrOpenXrSource ?? settings.LinuxPcvrOpenXrSource,
            PcvrDependencyPrefix = request.PcvrDependencyPrefix ?? settings.PcvrDependencyPrefix,
            PcvrOpenXrSource = request.PcvrOpenXrSource ?? settings.PcvrOpenXrSource,
            VulkanSdk = request.VulkanSdk ?? settings.VulkanSdk,
            PcvrShaderCompiler = request.PcvrShaderCompiler ?? settings.PcvrShaderCompiler,
            CMake = request.CMake ?? settings.CMake
        };
        effectiveSettings.Validate();
        Paths.NoLinks(effectiveSettings.Workplace);
        Directory.CreateDirectory(effectiveSettings.Workplace);

        // Pre-resolve and validate 7-Zip inputs before expensive native compilation.
        var sevenZip = await new SevenZipReleaseTools(effectiveSettings, runner, log, target)
            .Resolve(request.SevenZip, request.SevenZipLicense, request.SevenZipSource, token);

        var runId = $"{tag}-{rid}-{DateTime.UtcNow:yyyyMMdd-HHmmss}-{Guid.NewGuid().ToString("N")[..6]}";
        var staging = Paths.Child(effectiveSettings.Workplace, "release-installers/" + runId);
        var kitParent = Paths.Child(staging, "kit");
        var kit = Paths.Child(kitParent, KitFolderName);
        var publishSource = Paths.Child(staging, "publish-source");
        var buildWork = Paths.Child(staging, "build");
        Directory.CreateDirectory(kit);
        Directory.CreateDirectory(publishSource);
        Directory.CreateDirectory(buildWork);

        var trackedTar = request.TrackedArchive;
        if (string.IsNullOrWhiteSpace(trackedTar))
        {
            var git = await new Toolchain(effectiveSettings, runner as CommandRunner ?? new CommandRunner(log), log).Git(token);
            trackedTar = Paths.Child(staging, "source.tar");
            await runner.Run(git, ["-C", effectiveSettings.Repository, "archive", "--format=tar", "--output=" + trackedTar, request.Revision], token: token);
        }
        else if (!File.Exists(trackedTar))
        {
            throw new IOException("Tracked source archive was not found: " + trackedTar);
        }

        await ExtractTar(trackedTar, kit, token);
        await ExtractTar(trackedTar, publishSource, token);

        if (linux && request.UsePersistentDesktopDeps && string.IsNullOrWhiteSpace(effectiveSettings.LinuxPcvrDependencyPrefix))
        {
            var persistentPrefix = await EnsurePersistentLinuxDependencies(effectiveSettings, token);
            effectiveSettings = effectiveSettings with { LinuxPcvrDependencyPrefix = persistentPrefix };
        }

        var bundle = Paths.Child(kit, $"PCVR/{rid}");
        var app = Paths.Child(bundle, "app");
        Directory.CreateDirectory(bundle);
        log.Write(crossWindows
            ? $"Cross-building portable {rid} PCVR package on Linux with llvm-mingw (native Windows CTest skipped)..."
            : $"Building portable {rid} PCVR package and running CTest...");
        var cmdRunner = runner as CommandRunner ?? new CommandRunner(log);
        var portAssets = await new PcvrWorkflow(effectiveSettings, cmdRunner, log, target)
            .BuildPortablePackage(app, token, runChecks: true, buildRoot: buildWork);
        PortablePcvrSetup.ValidateApp(app, target);
        PortablePortAssets.Write(effectiveSettings.Repository, portAssets, Paths.Child(bundle, PortablePortAssets.Manifest));

        log.Write(crossWindows
            ? $"Cross-compiling {rid} Original Xbox converter with llvm-mingw..."
            : $"Building and testing {rid} Original Xbox converter...");
        var converter = await new OriginalXboxModels(effectiveSettings, cmdRunner, log).Converter(token, buildRoot: buildWork, target: target);

        var launcherOutput = Paths.Child(staging, "launcher");
        var setupProject = Paths.Child(publishSource, "tools/setup/LibertySetup.csproj");
        var launcherProject = Paths.Child(publishSource, "tools/manager/LibertyVRLauncher.csproj");
        log.Write(crossWindows
            ? $"Publishing self-contained LibertyVRLauncher ({rid}, cross-OS publish without ReadyToRun)..."
            : $"Publishing self-contained LibertyVRLauncher ({rid}, ReadyToRun)...");
        await runner.Run(dotnet, BuildDotnetPublishArgs(launcherProject, rid, launcherOutput, crossWindows), token: token);

        await StageTools(kit, target, converter, sevenZip, effectiveSettings.Repository, token);
        var stagedToolsDir = Paths.Child(kit, $"Setup/tools/{rid}");

        var engineName = linux ? "libertyvr-game" : "libertyvr-game.exe";
        if (crossWindows)
        {
            log.Write($"Verifying cross-compiled {rid} PE binaries and DLL imports...");
            WindowsPeValidator.ValidatePortableAppDirectory(app);
            log.Write("Cross-compiled Windows x64 PE validation passed (native Windows --help check skipped on Linux).");
        }
        else
        {
            log.Write($"Verifying packaged {engineName} --help...");
            await runner.Run(Paths.Child(app, engineName), ["--help"], showOutput: false, token: token);
        }

        // 1. Package unified PCVR Release archive (app + launcher + tools + port-files) — used for BOTH first-time PCVR install and updates.
        var pcvrRelease = await PcvrPortableUpdater.PackagePcvrReleaseArchive(
            stagedAppDir: app,
            stagedLauncherRuntimeDir: launcherOutput,
            stagedToolsDir: stagedToolsDir,
            repository: effectiveSettings.Repository,
            portAssetsManifestPath: Paths.Child(bundle, PortablePortAssets.Manifest),
            tag: tag,
            revision: request.Revision,
            target: target,
            outputDir: outputDir,
            stagingDir: staging,
            runner: runner,
            log: log,
            token: token);

        // 2. Build slim offline single-file LibertySetup executable embedding full self-contained launcher.zip + bundled tools.
        string? setupExePath = null;
        string? setupShaPath = null;
        string? setupHash = null;
        if (!request.UpdateOnly)
        {
            var payloadDir = Paths.Child(staging, "setup-payload");
            var payloadLauncherStage = Paths.Child(staging, "setup-payload-launcher-stage");
            var payloadTools = Paths.Child(payloadDir, "tools");
            Directory.CreateDirectory(payloadLauncherStage);
            Directory.CreateDirectory(payloadTools);

            // Package the COMPLETE self-contained LibertyVRLauncher runtime (including hostfxr, coreclr,
            // framework DLLs, Avalonia, and notices) into payload/launcher.zip so the installed Launcher
            // never requires a system .NET runtime.
            foreach (var file in Directory.EnumerateFiles(launcherOutput, "*", SearchOption.TopDirectoryOnly))
            {
                var name = Path.GetFileName(file);
                if (name.StartsWith("LibertySetup", StringComparison.OrdinalIgnoreCase) ||
                    name.Equals(LauncherProfile.FileName, StringComparison.OrdinalIgnoreCase) ||
                    name.EndsWith(".pdb", StringComparison.OrdinalIgnoreCase))
                    continue;
                File.Copy(file, Paths.Child(payloadLauncherStage, name), overwrite: true);
            }
            foreach (var notice in new[] { "LICENSE", "NOTICE.md" })
            {
                var src = Paths.Child(effectiveSettings.Repository, notice);
                if (File.Exists(src) && !File.Exists(Paths.Child(payloadLauncherStage, notice)))
                    File.Copy(src, Paths.Child(payloadLauncherStage, notice), overwrite: true);
            }
            var payloadLauncherZip = Paths.Child(payloadDir, "launcher.zip");
            ZipFile.CreateFromDirectory(payloadLauncherStage, payloadLauncherZip, CompressionLevel.Optimal, includeBaseDirectory: false);

            foreach (var file in Directory.EnumerateFiles(stagedToolsDir, "*", SearchOption.TopDirectoryOnly))
            {
                var name = Path.GetFileName(file);
                if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
                File.Copy(file, Paths.Child(payloadTools, name), overwrite: true);
            }

            var setupSingleOut = Paths.Child(staging, "setup-singlefile");
            log.Write($"Publishing slim offline single-file LibertySetup ({rid})...");
            await runner.Run(dotnet, ["restore", setupProject, "-p:RestoreLockedMode=true"], token: token);
            await runner.Run(dotnet, BuildSlimSetupPublishArgs(setupProject, rid, setupSingleOut, payloadDir, crossWindows), token: token);

            var builtSetupExe = Paths.Child(setupSingleOut, linux ? "LibertySetup" : "LibertySetup.exe");
            if (!File.Exists(builtSetupExe))
                throw new IOException("Single-file LibertySetup executable was not produced: " + builtSetupExe);
            if (linux && !OperatingSystem.IsWindows())
                await runner.Run(Paths.FindExecutable("chmod") ?? "chmod", ["+x", builtSetupExe], showOutput: false, token: token);

            var setupName = SetupExecutableName(tag, target);
            var stageSetupHash = Digests.Sha256(builtSetupExe).ToLowerInvariant();
            var tempSetup = Path.Combine(outputDir, $".{setupName}.{Guid.NewGuid():N}.tmp");
            var tempSetupSha = Path.Combine(outputDir, $".{setupName}.sha256.{Guid.NewGuid():N}.tmp");
            try
            {
                File.Copy(builtSetupExe, tempSetup, overwrite: true);
                if (linux && !OperatingSystem.IsWindows())
                    await runner.Run(Paths.FindExecutable("chmod") ?? "chmod", ["+x", tempSetup], showOutput: false, token: token);
                File.WriteAllText(tempSetupSha, FormatSha256Line(stageSetupHash, setupName), Encoding.ASCII);
                File.Move(tempSetup, finalSetupExe, overwrite: false);
                File.Move(tempSetupSha, finalSetupExe + ".sha256", overwrite: false);
            }
            finally
            {
                if (File.Exists(tempSetup)) File.Delete(tempSetup);
                if (File.Exists(tempSetupSha)) File.Delete(tempSetupSha);
            }
            VerifySha256File(finalSetupExe, finalSetupExe + ".sha256");
            setupExePath = finalSetupExe;
            setupShaPath = finalSetupExe + ".sha256";
            setupHash = stageSetupHash;
        }

        return new ReleaseInstallerResult(
            Target: target,
            ArchivePath: pcvrRelease.ArchivePath,
            Sha256Path: pcvrRelease.Sha256Path,
            Sha256: pcvrRelease.Sha256,
            SetupExecutablePath: setupExePath,
            SetupSha256Path: setupShaPath,
            SetupSha256: setupHash);
    }

    internal async Task StageTools(string kit, GameTarget target, string xboxConverter, SevenZipBundle sevenZip,
        string repository, CancellationToken token)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var crossWindows = !linux && OperatingSystem.IsLinux();
        var rid = Rid(target);
        var destination = Paths.Child(kit, $"Setup/tools/{rid}");
        Directory.CreateDirectory(destination);

        if (crossWindows)
            WindowsPeValidator.ValidateStandaloneExecutable(xboxConverter, "Xbox converter");
        else
            await SetupKitTools.TestXboxConverter(runner, xboxConverter, token);

        async Task CopyTool(string source, string name)
        {
            var targetFile = Paths.Child(destination, name);
            File.Copy(source, targetFile, overwrite: true);
            if (linux)
                await runner.Run(Paths.FindExecutable("chmod") ?? "chmod", ["+x", "--", targetFile], showOutput: false, token: token);
            File.WriteAllText(targetFile + ".sha256", Digests.Sha256(targetFile) + "\n", Encoding.ASCII);
        }

        var converterName = linux ? "xbox-convert" : "xbox-convert.exe";
        var sevenZipName = linux ? "7zz" : "7za.exe";
        await CopyTool(xboxConverter, converterName);
        await CopyTool(sevenZip.Executable, sevenZipName);

        var stagedSevenZip = Paths.Child(destination, sevenZipName);
        if (crossWindows)
            WindowsPeValidator.ValidateStandaloneExecutable(stagedSevenZip, "7-Zip");
        else if ((await runner.Run(stagedSevenZip, ["i"], showOutput: false, check: false, token: token)).ExitCode != 0)
            throw new IOException("Use a standalone 7-Zip console binary that runs without companion DLLs.");

        File.Copy(sevenZip.License, Paths.Child(destination, "7-Zip-LICENSE.txt"), overwrite: true);
        File.Copy(sevenZip.SourceArchive, Paths.Child(destination, Path.GetFileName(sevenZip.SourceArchive)), overwrite: true);
        var lzokay = Paths.Child(repository, "tools/modelsets/vendor/lzokay/LICENSE");
        if (!File.Exists(lzokay)) throw new IOException("Bundled lzokay license is missing: " + lzokay);
        File.Copy(lzokay, Paths.Child(destination, "LZOKAY_LICENSE.txt"), overwrite: true);
    }

    internal async Task<ReleaseInstallerResult> PackageAndVerifyKit(string kitParent, string kit, GameTarget target,
        string outputDir, string finalArchive, string staging, CancellationToken token)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var rid = Rid(target);
        var engineName = linux ? "libertyvr-game" : "libertyvr-game.exe";
        var setupExe = linux ? "LibertySetup" : "LibertySetup.exe";
        var launcherExe = linux ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        var converterExe = linux ? "xbox-convert" : "xbox-convert.exe";
        var sevenZipExe = linux ? "7zz" : "7za.exe";
        string[] requiredEntries =
        [
            $"{KitFolderName}/PCVR/{rid}/app/{engineName}",
            $"{KitFolderName}/PCVR/{rid}/{PortablePortAssets.Manifest}",
            $"{KitFolderName}/Setup/{setupExe}",
            $"{KitFolderName}/Setup/{launcherExe}",
            $"{KitFolderName}/Setup/tools/{rid}/{converterExe}",
            $"{KitFolderName}/Setup/tools/{rid}/{sevenZipExe}",
            $"{KitFolderName}/SOURCE-REVISION.txt",
            $"{KitFolderName}/PACKAGE-BUILD.txt"
        ];

        Directory.CreateDirectory(outputDir);
        var stageArchive = Paths.Child(staging, Path.GetFileName(finalArchive));
        log.Write($"Creating release archive {Path.GetFileName(finalArchive)}...");
        if (linux)
        {
            var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to create the Linux .tar.gz release archive.");
            await runner.Run(tar, ["-czf", stageArchive, "-C", kitParent, KitFolderName], token: token);
            var listing = await runner.Run(tar, ["-tf", stageArchive], showOutput: false, token: token);
            var entries = listing.StandardOutput.Split('\n', StringSplitOptions.RemoveEmptyEntries)
                .Select(line => line.Trim().TrimEnd('\r').TrimStart('.', '/'))
                .ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The release archive is missing an expected entry: " + required);
        }
        else
        {
            ZipFile.CreateFromDirectory(kit, stageArchive, CompressionLevel.Optimal, includeBaseDirectory: true);
            using var zip = ZipFile.OpenRead(stageArchive);
            var entries = zip.Entries.Select(e => e.FullName.Replace('\\', '/')).ToHashSet(StringComparer.Ordinal);
            foreach (var required in requiredEntries)
                if (!entries.Contains(required))
                    throw new InvalidDataException("The release archive is missing an expected entry: " + required);
        }

        var sha256 = Digests.Sha256(stageArchive).ToLowerInvariant();
        var finalSha256 = finalArchive + ".sha256";
        var tempArchive = Path.Combine(outputDir, $".{Path.GetFileName(finalArchive)}.{Guid.NewGuid():N}.tmp");
        var tempSha256 = Path.Combine(outputDir, $".{Path.GetFileName(finalSha256)}.{Guid.NewGuid():N}.tmp");
        try
        {
            File.Copy(stageArchive, tempArchive, overwrite: true);
            if (!Digests.Sha256(tempArchive).ToLowerInvariant().Equals(sha256, StringComparison.Ordinal))
                throw new IOException("Release archive checksum changed while copying to the output folder.");
            File.WriteAllText(tempSha256, FormatSha256Line(sha256, Path.GetFileName(finalArchive)), Encoding.ASCII);
            File.Move(tempArchive, finalArchive, overwrite: false);
            File.Move(tempSha256, finalSha256, overwrite: false);
        }
        finally
        {
            if (File.Exists(tempArchive)) File.Delete(tempArchive);
            if (File.Exists(tempSha256)) File.Delete(tempSha256);
        }

        VerifySha256File(finalArchive, finalSha256);
        return new(target, finalArchive, finalSha256, sha256);
    }

}
