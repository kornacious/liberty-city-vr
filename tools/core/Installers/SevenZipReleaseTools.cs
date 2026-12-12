using System.ComponentModel;
using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text.RegularExpressions;

namespace LibertyManager;

internal sealed record SevenZipBundle(string Executable, string License, string SourceArchive, bool Portable = false);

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
