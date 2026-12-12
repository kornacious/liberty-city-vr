using System.ComponentModel;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.Json;
using System.Text.RegularExpressions;

namespace LibertyManager;

internal sealed record SevenZipBundle(string Executable, string License, string SourceArchive, bool Portable = false);

public sealed record ReleaseInstallerResult(
    GameTarget Target,
    string ArchivePath,
    string Sha256Path,
    string Sha256,
    string? UpdateArchivePath = null,
    string? UpdateSha256Path = null,
    string? UpdateSha256 = null);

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

internal sealed class SevenZipReleaseTools(ManagerSettings settings, ICommandRunner runner, PrivateLog log, GameTarget target)
{
    internal const string Version = "26.06";
    internal const string TagCode = "2606";
    private const string BaseUrl = "https://github.com/ip7z/7zip/releases/download/" + Version + "/";
    internal const string WindowsExtraArchive = "7z" + TagCode + "-extra.7z";
    internal const string WindowsExtractor = "7zr.exe";
    internal const string LinuxArchive = "7z" + TagCode + "-linux-x64.tar.xz";
    internal const string SourceArchive = "7z" + TagCode + "-src.tar.xz";
    private const string WindowsExtraHash = "396c180f12d2247c24b0b1fcd482c6fc2a2700f61211ffede1061dd971f5e104";
    private const string WindowsExtractorHash = "e80db2dad715a6c5adabe292d31ed54e11f4e9b99ca349827b50573b175891bc";
    private const string LinuxArchiveHash = "2b539cf067b2ad48e1baa5093dbaa8818b73542d1222a0ffde9dc5f2922ea62e";
    private const string SourceArchiveHash = "a4e374c8f864f51df48c2cfd0e1413ec3b2ea030deae852d6a655402ebb61ac4";

    private bool Linux => target == GameTarget.LinuxPcvr;
    private bool CrossWindows => !Linux && OperatingSystem.IsLinux();
    private string Rid => Linux ? "linux-x64" : "win-x64";
    internal string CacheDirectory => Paths.Child(settings.Workplace, $".tools/7zip-{Version}-{Rid}");

    internal static void ValidateSourceArchiveName(string path)
    {
        var name = Path.GetFileName(path);
        if (!Regex.IsMatch(name, @"^7z[0-9]+-src\.tar\.xz$", RegexOptions.CultureInvariant))
            throw new InvalidDataException("Provide the matching upstream 7-Zip source archive (7zNNNN-src.tar.xz).");
    }

    internal async Task<SevenZipBundle> Resolve(string? executable, string? license, string? sourceArchive, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var hasAny = !string.IsNullOrWhiteSpace(executable) || !string.IsNullOrWhiteSpace(license) || !string.IsNullOrWhiteSpace(sourceArchive);
        if (hasAny)
        {
            if (string.IsNullOrWhiteSpace(executable) || string.IsNullOrWhiteSpace(license) || string.IsNullOrWhiteSpace(sourceArchive))
                throw new InvalidDataException("Provide the standalone 7-Zip executable, its License.txt, and its matching 7zNNNN-src.tar.xz together, or leave all three blank to use pinned 7-Zip " + Version + ".");
            var exePath = Path.GetFullPath(executable.Trim());
            var licPath = Path.GetFullPath(license.Trim());
            var srcPath = Path.GetFullPath(sourceArchive.Trim());
            foreach (var file in new[] { exePath, licPath, srcPath })
            {
                Paths.NoLinks(file);
                if (!File.Exists(file)) throw new IOException("Required 7-Zip release input was not found: " + file);
            }
            ValidateSourceArchiveName(srcPath);
            await VerifyStandalone(exePath, token);
            return new(exePath, licPath, srcPath, Portable: false);
        }

        var tools = new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log);
        var source = await tools.Download(BaseUrl + SourceArchive, SourceArchive, SourceArchiveHash, token);
        var cachedExe = FindExtractedExecutable(CacheDirectory, Linux);
        var cachedLicense = FindLicenseFile(CacheDirectory);
        if (cachedExe is not null && cachedLicense is not null)
        {
            await VerifyStandalone(cachedExe, token);
            log.Write($"Using cached pinned 7-Zip {Version} ({Rid}) at {CacheDirectory}.");
            return new(cachedExe, cachedLicense, source, Portable: true);
        }

        var stage = Paths.Child(settings.Workplace, $".tools/.7zip-{Version}-{Rid}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(stage);
        try
        {
            if (Linux)
            {
                var tar = Paths.FindExecutable("tar") ?? throw new IOException("Install tar to extract pinned 7-Zip.");
                if (Paths.FindExecutable("xz") is null) throw new IOException("Install xz to extract pinned 7-Zip.");
                var archive = await tools.Download(BaseUrl + LinuxArchive, LinuxArchive, LinuxArchiveHash, token);
                log.Write($"Extracting pinned 7-Zip {Version} ({Rid})...");
                await runner.Run(tar, ["-xJf", archive, "-C", stage], token: token);
            }
            else if (CrossWindows)
            {
                var extractor = await ResolveLinuxSevenZipExtractor(token);
                var archive = await tools.Download(BaseUrl + WindowsExtraArchive, WindowsExtraArchive, WindowsExtraHash, token);
                log.Write($"Extracting pinned 7-Zip {Version} ({Rid}) using {Path.GetFileName(extractor)}...");
                await runner.Run(extractor, ["x", "-y", "-o" + stage, archive], showOutput: false, token: token);
            }
            else
            {
                var extractor = await tools.Download(BaseUrl + WindowsExtractor, WindowsExtractor, WindowsExtractorHash, token);
                var archive = await tools.Download(BaseUrl + WindowsExtraArchive, WindowsExtraArchive, WindowsExtraHash, token);
                log.Write($"Extracting pinned 7-Zip {Version} ({Rid})...");
                await runner.Run(extractor, ["x", "-y", "-o" + stage, archive], showOutput: false, token: token);
            }

            var stagedExe = FindExtractedExecutable(stage, Linux)
                ?? throw new InvalidDataException($"Pinned 7-Zip {Version} archive did not contain the expected standalone binary.");
            var stagedLicense = FindLicenseFile(stage)
                ?? throw new InvalidDataException($"Pinned 7-Zip {Version} archive did not contain License.txt.");
            if (Linux)
                await runner.Run(Paths.FindExecutable("chmod") ?? "chmod", ["+x", "--", stagedExe], showOutput: false, token: token);
            await VerifyStandalone(stagedExe, token);

            token.ThrowIfCancellationRequested();
            var previous = Paths.Child(settings.Workplace, $".tools/.7zip-prev-{Guid.NewGuid():N}");
            if (Directory.Exists(CacheDirectory)) Directory.Move(CacheDirectory, previous);
            try
            {
                Directory.Move(stage, CacheDirectory);
                if (Directory.Exists(previous)) Directory.Delete(previous, recursive: true);
            }
            catch
            {
                if (Directory.Exists(previous) && !Directory.Exists(CacheDirectory)) Directory.Move(previous, CacheDirectory);
                throw;
            }
        }
        finally
        {
            if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true);
        }

        var finalExe = FindExtractedExecutable(CacheDirectory, Linux)
            ?? throw new InvalidDataException("Cached pinned 7-Zip executable could not be located.");
        var finalLicense = FindLicenseFile(CacheDirectory)
            ?? throw new InvalidDataException("Cached pinned 7-Zip license could not be located.");
        log.Write($"Using pinned 7-Zip {Version} ({Rid}) at {CacheDirectory}.");
        return new(finalExe, finalLicense, source, Portable: true);
    }

    internal static string? FindExtractedExecutable(string directory, bool linux)
    {
        if (!Directory.Exists(directory)) return null;
        if (linux)
        {
            var candidate = Path.Combine(directory, "7zz");
            return File.Exists(candidate) ? Path.GetFullPath(candidate) : null;
        }
        foreach (var relative in new[] { Path.Combine("x64", "7za.exe"), "7za.exe" })
        {
            var candidate = Path.Combine(directory, relative);
            if (File.Exists(candidate)) return Path.GetFullPath(candidate);
        }
        return null;
    }

    internal static string? FindLicenseFile(string directory)
    {
        if (!Directory.Exists(directory)) return null;
        foreach (var file in Directory.EnumerateFiles(directory, "*", SearchOption.AllDirectories)
            .OrderBy(p => p.Count(c => c is '/' or '\\'))
            .ThenBy(p => p, StringComparer.OrdinalIgnoreCase))
        {
            if (Path.GetFileName(file).Equals("License.txt", StringComparison.OrdinalIgnoreCase))
                return Path.GetFullPath(file);
        }
        return null;
    }

    private async Task<string> ResolveLinuxSevenZipExtractor(CancellationToken token)
    {
        if (!string.IsNullOrWhiteSpace(settings.SevenZip) && Paths.FindExecutable(settings.SevenZip) is { } configured)
            return configured;
        if ((Paths.FindExecutable("7zz") ?? Paths.FindExecutable("7z") ?? Paths.FindExecutable("7za")) is { } onPath)
            return onPath;
        var linuxBundle = await new SevenZipReleaseTools(settings, runner, log, GameTarget.LinuxPcvr)
            .Resolve(null, null, null, token);
        return linuxBundle.Executable;
    }

    internal async Task VerifyStandalone(string executable, CancellationToken token)
    {
        if (CrossWindows)
        {
            WindowsPeValidator.ValidateStandaloneExecutable(executable, "7-Zip");
            return;
        }
        CommandResult result;
        try { result = await runner.Run(executable, ["i"], showOutput: false, check: false, token: token); }
        catch (Exception error) when (error is IOException or Win32Exception or UnauthorizedAccessException)
        {
            throw new IOException("Use a standalone 7-Zip console binary that runs without companion DLLs: " + executable);
        }
        if (result.ExitCode != 0)
            throw new IOException("Use a standalone 7-Zip console binary that runs without companion DLLs: " + executable);
    }
}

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
        return "v0.9.12";
    }

    public static string ValidateTag(string? raw, string repository)
    {
        var tag = string.IsNullOrWhiteSpace(raw) ? DefaultReleaseTag(repository) : raw.Trim();
        if (!ReleaseTagPattern().IsMatch(tag) || tag is "." or ".." || tag.StartsWith('.') || tag.StartsWith('-'))
            throw new InvalidDataException("Release tag must use only letters, digits, dots and hyphens (for example v0.9.12).");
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
                var archivePath = Path.Combine(outputDirectory, ArchiveName(tag, target));
                if (File.Exists(archivePath) || File.Exists(archivePath + ".sha256"))
                    throw new IOException("Release output already exists; choose a fresh output folder or remove the previous archive: " + archivePath);
            }
            if (options.ReleaseIncludeUpdateArchive || options.ReleaseUpdateOnly)
            {
                var updatePath = Path.Combine(outputDirectory, PcvrPortableUpdater.UpdateArchiveName(tag, target));
                if (File.Exists(updatePath) || File.Exists(updatePath + ".sha256"))
                    throw new IOException("Release update output already exists; choose a fresh output folder or remove the previous archive: " + updatePath);
            }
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
            if (!string.IsNullOrWhiteSpace(result.ArchivePath))
                log.Write($"Ready ({Rid(result.Target)}): {result.ArchivePath}  SHA256={result.Sha256}");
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
        if (!request.UpdateOnly && (File.Exists(finalArchive) || File.Exists(finalSha256)))
            throw new IOException("Release output already exists: " + finalArchive);
        var wantUpdate = request.IncludeUpdateArchive || request.UpdateOnly;
        var finalUpdateArchive = Path.Combine(outputDir, PcvrPortableUpdater.UpdateArchiveName(tag, target));
        if (wantUpdate && (File.Exists(finalUpdateArchive) || File.Exists(finalUpdateArchive + ".sha256")))
            throw new IOException("Release update output already exists: " + finalUpdateArchive);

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

        var setupOutput = Paths.Child(kit, "Setup");
        var launcherOutput = Paths.Child(staging, "launcher");
        var setupProject = Paths.Child(publishSource, "tools/setup/LibertySetup.csproj");
        var launcherProject = Paths.Child(publishSource, "tools/manager/LibertyVRLauncher.csproj");
        log.Write(crossWindows
            ? $"Publishing self-contained LibertySetup and LibertyVRLauncher ({rid}, cross-OS publish without ReadyToRun)..."
            : $"Publishing self-contained LibertySetup and LibertyVRLauncher ({rid}, ReadyToRun)...");
        foreach (var (project, destination) in new[] { (setupProject, setupOutput), (launcherProject, launcherOutput) })
            await runner.Run(dotnet, BuildDotnetPublishArgs(project, rid, destination, crossWindows), token: token);
        foreach (var file in Directory.EnumerateFiles(launcherOutput, "*", SearchOption.TopDirectoryOnly))
        {
            var name = Path.GetFileName(file);
            var dest = Paths.Child(setupOutput, name);
            if (name.StartsWith("LibertyVRLauncher", StringComparison.OrdinalIgnoreCase) || !File.Exists(dest))
                File.Copy(file, dest, overwrite: true);
        }

        await StageTools(kit, target, converter, sevenZip, effectiveSettings.Repository, token);

        if (linux)
        {
            var chmod = Paths.FindExecutable("chmod") ?? "chmod";
            var chmodTargets = new List<string>
            {
                "+x",
                Paths.Child(kit, "SETUP.sh"),
                Paths.Child(kit, "LAUNCHER.sh"),
                Paths.Child(setupOutput, "LibertySetup"),
                Paths.Child(setupOutput, "LibertyVRLauncher")
            };
            var cliSh = Paths.Child(kit, "CLI.sh");
            if (File.Exists(cliSh)) chmodTargets.Add(cliSh);
            await runner.Run(chmod, chmodTargets, showOutput: false, token: token);
        }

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

        File.WriteAllText(Paths.Child(kit, "SOURCE-REVISION.txt"), request.Revision + "\n", Encoding.ASCII);
        File.WriteAllText(Paths.Child(kit, "PACKAGE-BUILD.txt"), $"Release {tag}, {rid}, source {request.Revision}\n", Encoding.ASCII);

        ReleaseInstallerResult? updateResult = null;
        if (wantUpdate)
        {
            updateResult = await PcvrPortableUpdater.PackageUpdateArchive(
                stagedAppDir: app,
                stagedLauncherRuntimeDir: setupOutput,
                stagedToolsDir: Paths.Child(kit, $"Setup/tools/{rid}"),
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
        }

        if (request.UpdateOnly && updateResult is not null)
        {
            return new ReleaseInstallerResult(
                target,
                ArchivePath: "",
                Sha256Path: "",
                Sha256: "",
                UpdateArchivePath: updateResult.ArchivePath,
                UpdateSha256Path: updateResult.Sha256Path,
                UpdateSha256: updateResult.Sha256);
        }

        var kitResult = await PackageAndVerifyKit(kitParent, kit, target, outputDir, finalArchive, staging, token);
        return kitResult with
        {
            UpdateArchivePath = updateResult?.ArchivePath,
            UpdateSha256Path = updateResult?.Sha256Path,
            UpdateSha256 = updateResult?.Sha256
        };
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
                UpdateOnly: options.ReleaseUpdateOnly);
            var requestJson = JsonSerializer.Serialize(wslRequest, new JsonSerializerOptions { WriteIndented = true });
            await Wsl("bash", ["-c", "cat > \"$1\"", "_", wslRequestPath], showOutput: false, input: requestJson);

            log.Write("Running Linux x64 release installer build inside WSL...");
            var wslProject = $"{wslSourceDir}/tools/cli/LibertyCli.csproj";
            await Wsl("dotnet", ["run", "--project", wslProject, "-c", "Release", "--",
                "--build-release-installer", wslRequestPath], showOutput: true);

            string archivePath = "", shaPath = "", hash = "";
            if (!options.ReleaseUpdateOnly)
            {
                archivePath = Path.Combine(outputDirectory, ArchiveName(tag, GameTarget.LinuxPcvr));
                shaPath = archivePath + ".sha256";
                VerifySha256File(archivePath, shaPath);
                hash = Digests.Sha256(archivePath).ToLowerInvariant();
            }

            string? updateArchive = null, updateSha = null, updateHash = null;
            if (options.ReleaseIncludeUpdateArchive || options.ReleaseUpdateOnly)
            {
                updateArchive = Path.Combine(outputDirectory, PcvrPortableUpdater.UpdateArchiveName(tag, GameTarget.LinuxPcvr));
                updateSha = updateArchive + ".sha256";
                VerifySha256File(updateArchive, updateSha);
                updateHash = Digests.Sha256(updateArchive).ToLowerInvariant();
            }

            return new(GameTarget.LinuxPcvr, archivePath, shaPath, hash, updateArchive, updateSha, updateHash);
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
