using System.IO.Compression;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed record DiagnosticsBundleResult(string OutputPath, int EntryCount, long ByteSize);

/// <summary>
/// Exports a privacy-filtered ZIP bundle (summary, recent logs, sanitized settings, and variant status)
/// for bug reports and headset/PCVR bring-up triage. Never includes game assets, saves, or device serials.
/// </summary>
public static partial class DiagnosticsBundle
{
    private const int MaxLogFiles = 10;
    private const int MaxLogBytes = 256 * 1024;
    private const int MaxConfigBytes = 128 * 1024;

    [GeneratedRegex(@"\b[A-Za-z0-9.-]+\.ts\.net\b", RegexOptions.IgnoreCase | RegexOptions.CultureInvariant)]
    private static partial Regex TailnetHostPattern();

    [GeneratedRegex(@"(?i)(?:[A-Z]:\\{1,2}Users\\{1,2}|/(?:home|Users)/)([^\\/\r\n""'\s]+)", RegexOptions.CultureInvariant)]
    private static partial Regex UserHomePathPattern();

    [GeneratedRegex(@"(?m)^([A-Za-z0-9._-]{6,64})\s+(?:device|offline|unauthorized)\b.*$", RegexOptions.CultureInvariant)]
    private static partial Regex AdbDeviceLinePattern();

    public static string DefaultOutputPath(string? directory = null)
    {
        var baseDir = string.IsNullOrWhiteSpace(directory)
            ? Path.Combine(new SettingsStore().DirectoryPath, "diagnostics")
            : Path.GetFullPath(directory);
        return Path.Combine(baseDir, $"liberty-city-vr-diagnostics-{DateTime.UtcNow:yyyyMMdd-HHmmss}.zip");
    }

    public static string SanitizeText(string text, IReadOnlyCollection<string>? extraPrivateValues = null)
    {
        if (string.IsNullOrEmpty(text)) return string.Empty;

        using var log = new PrivateLog();
        if (extraPrivateValues is not null)
            foreach (var secret in extraPrivateValues)
                log.Remember(secret, "<REDACTED>");

        var result = log.Sanitize(text);
        result = PrivacyGuard.DevicePattern.Replace(result, "<REDACTED_DEVICE>");
        result = TailnetHostPattern().Replace(result, "<REDACTED_HOST>");
        result = AdbDeviceLinePattern().Replace(result, "<REDACTED_ADB_DEVICE_LINE>");
        result = UserHomePathPattern().Replace(result, m => m.Value.Replace(m.Groups[1].Value, "<USER>", StringComparison.Ordinal));

        var userProfile = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        if (!string.IsNullOrWhiteSpace(userProfile) && userProfile.Length >= 4)
        {
            result = result.Replace(userProfile, "<USER_HOME>", StringComparison.OrdinalIgnoreCase);
            result = result.Replace(userProfile.Replace('\\', '/'), "<USER_HOME>", StringComparison.OrdinalIgnoreCase);
        }

        var userName = Environment.UserName;
        if (!string.IsNullOrWhiteSpace(userName) && userName.Length >= 3)
        {
            result = Regex.Replace(
                result,
                $@"(?<=[\\/]|\\){Regex.Escape(userName)}(?=[\\/]|$|\s|"")",
                "<USER>",
                RegexOptions.IgnoreCase | RegexOptions.CultureInvariant);
        }

        return result;
    }

    public static DiagnosticsBundleResult Export(
        ManagerSettings settings,
        string outputZipPath,
        string? logsDirectory = null,
        string? settingsDirectory = null,
        IReadOnlyCollection<string>? extraPrivateValues = null)
    {
        ArgumentNullException.ThrowIfNull(settings);
        if (string.IsNullOrWhiteSpace(outputZipPath))
            throw new ArgumentException("Output ZIP path is required.", nameof(outputZipPath));

        var fullOutput = Path.GetFullPath(outputZipPath);
        var outputDir = Path.GetDirectoryName(fullOutput)
            ?? throw new InvalidDataException("Invalid diagnostics output path.");
        Directory.CreateDirectory(outputDir);
        Paths.NoLinks(outputDir);
        if (File.Exists(fullOutput))
            Paths.NoLinks(fullOutput);

        var store = string.IsNullOrWhiteSpace(settingsDirectory)
            ? new SettingsStore()
            : new SettingsStore(settingsDirectory);
        var resolvedLogsDir = string.IsNullOrWhiteSpace(logsDirectory)
            ? Path.Combine(store.DirectoryPath, "logs")
            : Path.GetFullPath(logsDirectory);

        var tempZip = Path.Combine(outputDir, $".diagnostics-{Guid.NewGuid():N}.tmp.zip");
        var entryCount = 0;

        try
        {
            using (var stream = new FileStream(tempZip, FileMode.CreateNew, FileAccess.ReadWrite, FileShare.None))
            using (var archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: false, Encoding.UTF8))
            {
                void WriteEntry(string entryName, string rawText)
                {
                    var sanitized = SanitizeText(rawText, extraPrivateValues);
                    if (PrivacyGuard.DevicePattern.IsMatch(sanitized) || TailnetHostPattern().IsMatch(sanitized))
                        throw new InvalidDataException("Diagnostics bundle failed fail-closed privacy verification.");
                    var entry = archive.CreateEntry(entryName, CompressionLevel.Optimal);
                    using var writer = new StreamWriter(entry.Open(), new UTF8Encoding(false));
                    writer.Write(sanitized);
                    entryCount++;
                }

                // 1. Summary
                WriteEntry("summary.txt", BuildSummary(settings));

                // 2. Sanitized manager settings.json (if present)
                var settingsFile = Path.Combine(store.DirectoryPath, "settings.json");
                if (File.Exists(settingsFile) && new FileInfo(settingsFile).Length <= MaxConfigBytes)
                {
                    WriteEntry("settings/manager-settings.json", File.ReadAllText(settingsFile));
                }

                // 3. Recent logs (up to MaxLogFiles, newest first)
                if (Directory.Exists(resolvedLogsDir))
                {
                    var logFiles = new DirectoryInfo(resolvedLogsDir)
                        .EnumerateFiles()
                        .Where(f => f.Extension.Equals(".log", StringComparison.OrdinalIgnoreCase) ||
                                    f.Extension.Equals(".txt", StringComparison.OrdinalIgnoreCase))
                        .OrderByDescending(f => f.LastWriteTimeUtc)
                        .Take(MaxLogFiles);

                    foreach (var file in logFiles)
                    {
                        var text = ReadTailUtf8(file.FullName, MaxLogBytes);
                        WriteEntry("logs/" + SanitizeEntryFileName(file.Name), text);
                    }
                }

                // 4. PCVR user configs & variant status (never includes saves or game assets)
                CollectPcvrDiagnostics(settings, WriteEntry);
            }

            File.Move(tempZip, fullOutput, overwrite: true);
            var size = new FileInfo(fullOutput).Length;
            return new DiagnosticsBundleResult(fullOutput, entryCount, size);
        }
        finally
        {
            if (File.Exists(tempZip))
                try { File.Delete(tempZip); } catch (IOException) { }
        }
    }

    private static string BuildSummary(ManagerSettings settings)
    {
        var sb = new StringBuilder();
        sb.AppendLine("Liberty City VR Diagnostics Summary");
        sb.AppendLine("===================================");
        sb.AppendLine($"Generated (UTC): {DateTime.UtcNow:yyyy-MM-dd HH:mm:ss}Z");
        sb.AppendLine($"Version Tag:     {ReleaseInstallers.DefaultReleaseTag(settings.Repository)}");
        sb.AppendLine($"OS:              {RuntimeInformation.OSDescription}");
        sb.AppendLine($"Architecture:    {RuntimeInformation.OSArchitecture} (Process: {RuntimeInformation.ProcessArchitecture})");
        sb.AppendLine($"Runtime:         {RuntimeInformation.FrameworkDescription}");
        sb.AppendLine($"Allow Downloads: {settings.AllowToolDownloads}");
        sb.AppendLine();

        var xrRuntimeEnv = Environment.GetEnvironmentVariable("XR_RUNTIME_JSON");
        sb.AppendLine($"XR_RUNTIME_JSON: {(string.IsNullOrWhiteSpace(xrRuntimeEnv) ? "(unset)" : xrRuntimeEnv)}");
        sb.AppendLine();

        sb.AppendLine("Configured Targets & Paths (redacted):");
        sb.AppendLine($"  Repository:    {(string.IsNullOrWhiteSpace(settings.Repository) ? "(unset)" : settings.Repository)}");
        sb.AppendLine($"  Workplace:     {(string.IsNullOrWhiteSpace(settings.Workplace) ? "(unset)" : settings.Workplace)}");
        sb.AppendLine($"  PCVR Install:  {(string.IsNullOrWhiteSpace(settings.PcvrInstallDirectory) ? "(default)" : settings.PcvrInstallDirectory)}");
        return sb.ToString();
    }

    private static void CollectPcvrDiagnostics(ManagerSettings settings, Action<string, string> writeEntry)
    {
        if (string.IsNullOrWhiteSpace(settings.Workplace)) return;

        var target = OperatingSystem.IsWindows() ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
        PcvrPaths paths;
        try
        {
            using var log = new PrivateLog();
            paths = new PcvrWorkflow(settings, new CommandRunner(log), log, target).Layout();
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException)
        {
            return;
        }

        var variantSummary = new StringBuilder();
        variantSummary.AppendLine($"Target: {target}");
        try
        {
            var builds = PcvrBuilds.Discover(paths);
            variantSummary.AppendLine($"Discovered PCVR builds: {builds.Count}");
            foreach (var build in builds)
                variantSummary.AppendLine($"  - {build.Label}: {(build.Error is null ? "OK" : "ERROR: " + build.Error)}");
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            variantSummary.AppendLine($"Build discovery error: {ex.Message}");
        }

        if (Directory.Exists(paths.Data))
        {
            foreach (var variantId in new[] { "pc", "xbox" })
            {
                var dir = Path.Combine(paths.Data, "variants", variantId);
                var manifest = Path.Combine(dir, "variant-manifest.txt");
                variantSummary.AppendLine($"Variant '{variantId}': exists={Directory.Exists(dir)}, manifest={File.Exists(manifest)}");
            }
            foreach (var modId in new[] { "upstate-liberty", "tri-pack-iii" })
            {
                var dir = Path.Combine(paths.Data, "mods", modId);
                variantSummary.AppendLine($"Mod '{modId}': exists={Directory.Exists(dir)}");
            }
        }
        writeEntry("variants/pcvr-status.txt", variantSummary.ToString());

        if (Directory.Exists(paths.User))
        {
            foreach (var iniName in new[] { "vr_settings.ini", "radio_board.ini", "vr_input_profiles.ini" })
            {
                var iniPath = Path.Combine(paths.User, iniName);
                if (File.Exists(iniPath) && new FileInfo(iniPath).Length <= MaxConfigBytes)
                {
                    writeEntry("settings/" + iniName, File.ReadAllText(iniPath));
                }
            }
        }
    }

    private static string ReadTailUtf8(string path, int maxBytes)
    {
        using var fs = new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.ReadWrite);
        if (fs.Length <= maxBytes)
        {
            using var reader = new StreamReader(fs, Encoding.UTF8, detectEncodingFromByteOrderMarks: true);
            return reader.ReadToEnd();
        }
        fs.Seek(-maxBytes, SeekOrigin.End);
        using var tailReader = new StreamReader(fs, Encoding.UTF8, detectEncodingFromByteOrderMarks: false);
        return "[... truncated to last 256 KiB ...]\n" + tailReader.ReadToEnd();
    }

    private static string SanitizeEntryFileName(string name)
    {
        var sb = new StringBuilder(name.Length);
        foreach (var ch in name)
            sb.Append(char.IsAsciiLetterOrDigit(ch) || ch is '.' or '-' or '_' ? ch : '_');
        return sb.Length == 0 ? "log.txt" : sb.ToString();
    }
}
