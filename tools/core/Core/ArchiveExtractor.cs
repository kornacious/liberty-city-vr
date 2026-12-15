using System.IO.Compression;
using System.Text.RegularExpressions;

namespace LibertyManager;

/// <summary>
/// Unified safe archive extractor for .zip (built-in), .7z (pinned 7za/7zz), and .rar (installed 7z/7zz with RAR codec).
/// Enforces path traversal protection, symlink rejection, and extraction size/entry limits.
/// </summary>
public static class ArchiveExtractor
{
    private const int MaxEntries = 20_000;
    private const long MaxUncompressedBytes = 2L * 1024 * 1024 * 1024; // 2 GiB safety ceiling

    public static bool IsSupportedArchive(string path)
    {
        if (string.IsNullOrWhiteSpace(path)) return false;
        var ext = Path.GetExtension(path);
        return ext.Equals(".zip", StringComparison.OrdinalIgnoreCase)
            || ext.Equals(".7z", StringComparison.OrdinalIgnoreCase)
            || ext.Equals(".rar", StringComparison.OrdinalIgnoreCase);
    }

    public static async Task ExtractToDirectoryAsync(
        string archivePath,
        string destinationDirectory,
        ManagerSettings settings,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        if (string.IsNullOrWhiteSpace(archivePath) || !File.Exists(archivePath))
            throw new FileNotFoundException("Archive file was not found.", archivePath);
        Paths.NoLinks(archivePath);
        if (!IsSupportedArchive(archivePath))
            throw new InvalidDataException($"Unsupported archive format '{Path.GetExtension(archivePath)}'. Use .zip, .7z, or .rar.");

        Directory.CreateDirectory(destinationDirectory);
        Paths.NoLinks(destinationDirectory);

        var ext = Path.GetExtension(archivePath).ToLowerInvariant();
        if (ext == ".zip")
        {
            ExtractZipSafely(archivePath, destinationDirectory, token);
            return;
        }

        if (ext == ".7z")
        {
            var sevenZip = ResolveSevenZip(settings);
            await runner.Run(sevenZip, ["x", "-y", "-bd", $"-o{destinationDirectory}", archivePath], showOutput: false, token: token);
            ValidateExtractedTree(destinationDirectory, token);
            return;
        }

        // .rar: reuse full 7-Zip (7z.exe / 7zz) with RAR codec check, matching Tri-Pack III.
        var rarExtractor = await ResolveRarSevenZipAsync(settings, runner, token);
        log.Write($"Extracting RAR archive using {Path.GetFileName(rarExtractor)}...");
        await runner.Run(rarExtractor, ["x", "-y", "-bd", $"-o{destinationDirectory}", archivePath], showOutput: false, token: token);
        ValidateExtractedTree(destinationDirectory, token);
    }

    private static void ExtractZipSafely(string zipPath, string destinationDirectory, CancellationToken token)
    {
        var fullRoot = Path.GetFullPath(destinationDirectory);
        using var archive = ZipFile.OpenRead(zipPath);
        if (archive.Entries.Count > MaxEntries)
            throw new InvalidDataException($"Archive contains too many entries ({archive.Entries.Count:N0} > {MaxEntries:N0}).");

        long totalBytes = 0;
        var buffer = new byte[81920];
        foreach (var entry in archive.Entries)
        {
            token.ThrowIfCancellationRequested();
            var normalized = entry.FullName.Replace('\\', '/');
            if (string.IsNullOrWhiteSpace(normalized) || normalized.EndsWith('/'))
                continue;
            if (normalized.StartsWith('/') || normalized.Contains(':'))
                throw new InvalidDataException($"Archive entry uses an unsafe absolute path: {entry.FullName}");

            // Reject Unix symlinks stored in zip external attributes (S_IFLNK = 0xA000).
            var unixMode = (entry.ExternalAttributes >> 16) & 0xF000;
            if (unixMode == 0xA000)
                throw new InvalidDataException($"Archive contains an unsupported symbolic link: {entry.FullName}");

            var target = Paths.Child(fullRoot, normalized);
            var parent = Path.GetDirectoryName(target);
            if (!string.IsNullOrEmpty(parent))
                Directory.CreateDirectory(parent);

            using var input = entry.Open();
            using var output = new FileStream(target, FileMode.Create, FileAccess.Write, FileShare.None);
            int read;
            while ((read = input.Read(buffer, 0, buffer.Length)) > 0)
            {
                token.ThrowIfCancellationRequested();
                totalBytes += read;
                if (totalBytes > MaxUncompressedBytes)
                    throw new InvalidDataException("Archive exceeds the maximum supported uncompressed size (2 GiB).");
                output.Write(buffer, 0, read);
            }
        }
    }

    private static string ResolveSevenZip(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.SevenZip) && File.Exists(settings.SevenZip))
            return settings.SevenZip;

        var bundledName = OperatingSystem.IsWindows() ? "7za.exe" : "7zz";
        var bundled = Path.Combine(AppContext.BaseDirectory, bundledName);
        if (File.Exists(bundled)) return bundled;

        if (!string.IsNullOrWhiteSpace(settings.Workplace))
        {
            var rid = OperatingSystem.IsLinux() ? "linux-x64" : "win-x64";
            var cacheDir = Paths.Child(settings.Workplace, $".tools/7zip-{SevenZipReleaseTools.Version}-{rid}");
            var cached = SevenZipReleaseTools.FindExtractedExecutable(cacheDir, OperatingSystem.IsLinux());
            if (cached is not null) return cached;
        }

        foreach (var candidate in new[]
        {
            "7zz", "7z", "7za",
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "7-Zip", "7z.exe"),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "7-Zip", "7z.exe")
        })
        {
            if (Paths.FindExecutable(candidate) is { } found)
                return found;
        }
        throw new IOException("Install 7-Zip (7zz/7z/7za) or select its executable in Settings to import .7z mod archives.");
    }

    internal static async Task<string> ResolveRarSevenZipAsync(ManagerSettings settings, ICommandRunner runner, CancellationToken token)
    {
        var isBundled7za = !string.IsNullOrWhiteSpace(settings.SevenZip)
            && Path.GetFileName(settings.SevenZip).Equals("7za.exe", StringComparison.OrdinalIgnoreCase)
            && !File.Exists(Path.Combine(Path.GetDirectoryName(settings.SevenZip) ?? "", "7z.dll"));

        var candidates = new List<string>();
        if (!string.IsNullOrWhiteSpace(settings.SevenZip) && !isBundled7za)
            candidates.Add(settings.SevenZip);
        if (OperatingSystem.IsWindows())
        {
            candidates.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "7-Zip", "7z.exe"));
            candidates.Add(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "7-Zip", "7z.exe"));
        }
        candidates.Add("7z");
        candidates.Add("7zz");

        string? sevenZip = null;
        foreach (var candidate in candidates)
        {
            if (Paths.FindExecutable(candidate) is { } found)
            {
                sevenZip = found;
                break;
            }
        }
        if (sevenZip is null)
            throw new IOException("Install full 7-Zip with RAR support (7z.exe / 7zz) or select its executable in Settings to import .rar archives.");

        var formats = await runner.Run(sevenZip, ["i"], showOutput: false, token: token);
        if (!Regex.IsMatch(formats.StandardOutput, @"(?m)^\s*\d+ +\S+ +Rar +rar\b"))
            throw new IOException("The selected 7-Zip cannot open RAR archives (7za.exe lacks RAR support). Select full 7z.exe / 7zz in Settings.");
        return sevenZip;
    }

    private static void ValidateExtractedTree(string root, CancellationToken token)
    {
        var fullRoot = Path.GetFullPath(root);
        int count = 0;
        long bytes = 0;
        foreach (var entry in Directory.EnumerateFileSystemEntries(fullRoot, "*", SearchOption.AllDirectories))
        {
            token.ThrowIfCancellationRequested();
            if (++count > MaxEntries)
                throw new InvalidDataException($"Extracted archive exceeds maximum entry count ({MaxEntries:N0}).");
            var info = new FileInfo(entry);
            if (info.LinkTarget is not null || (info.Attributes & FileAttributes.ReparsePoint) != 0)
                throw new InvalidDataException($"Extracted archive contains an unsupported symbolic link: {Path.GetRelativePath(fullRoot, entry)}");
            if (!Paths.Within(fullRoot, entry))
                throw new InvalidDataException("Extracted archive escaped its target directory.");
            if (File.Exists(entry))
            {
                bytes += info.Length;
                if (bytes > MaxUncompressedBytes)
                    throw new InvalidDataException("Extracted archive exceeds maximum supported size (2 GiB).");
            }
        }
    }
}
