using System.Text;
using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed record PatchFileSection(string FilePath, string RawText);

public sealed record PatchSummary(
    string FileName,
    long ByteSize,
    int FileCount,
    IReadOnlyList<string> Files);

public sealed record PatchDirectoryReport(
    IReadOnlyList<PatchSummary> Patches,
    IReadOnlyList<string> BaseSeriesOverlaps,
    IReadOnlyList<string> LayeredOverlayFiles);

public sealed record DoctorCheckResult(string Name, bool Ok, string Detail);

/// <summary>
/// Maintainer developer tooling for managing the subsystem-split re3 patch
/// series (01..04 + layered 05-render-debug-world / 06-multiplayer-world) and checking local build tools.
/// </summary>
public static partial class PatchSeriesTool
{
    public const string CorePlatformPatch = "01-re3-core-platform.patch";
    public const string RenderingRwPatch = "02-re3-rendering-rw.patch";
    public const string GameplayVrPatch = "03-re3-gameplay-vr.patch";
    public const string AudioPatch = "04-re3-audio.patch";
    public const string RenderDebugWorldPatch = "05-render-debug-world.patch";
    public const string MultiplayerWorldPatch = "06-multiplayer-world.patch";

    public static readonly string[] CanonicalBasePatches =
    [
        CorePlatformPatch,
        RenderingRwPatch,
        GameplayVrPatch,
        AudioPatch,
    ];

    // Intentional layered patches applied on top of 01..04 (may touch files
    // already patched in 01..04; tracked separately from base-series overlaps).
    public static readonly string[] LayeredOverlayPatches =
    [
        RenderDebugWorldPatch,
        MultiplayerWorldPatch,
    ];

    private static readonly UTF8Encoding Utf8NoBom = new(false);

    [GeneratedRegex(@"^diff --git a/(.+?) b/(.+?)$", RegexOptions.Compiled)]
    private static partial Regex DiffHeaderRegex();

    [GeneratedRegex(@"^--- (?:a/)?(.+?)(?:\t.*)?$", RegexOptions.Compiled)]
    private static partial Regex UnifiedDiffHeaderRegex();

    public static string ClassifySubsystem(string filePath)
    {
        var normalized = filePath.Replace('\\', '/').TrimStart('/');
        if (normalized.StartsWith("src/audio/", StringComparison.OrdinalIgnoreCase))
            return AudioPatch;
        if (normalized.StartsWith("src/renderer/", StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith("src/rw/", StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith("src/fakerw/", StringComparison.OrdinalIgnoreCase))
            return RenderingRwPatch;
        if (normalized.StartsWith("src/control/", StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith("src/peds/", StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith("src/vehicles/", StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith("src/weapons/", StringComparison.OrdinalIgnoreCase) ||
            normalized.StartsWith("src/animation/", StringComparison.OrdinalIgnoreCase))
            return GameplayVrPatch;
        return CorePlatformPatch;
    }

    public static List<PatchFileSection> ParsePatchSections(string patchContent)
    {
        var sections = new List<PatchFileSection>();
        if (string.IsNullOrEmpty(patchContent))
            return sections;

        // Preserve exact LF line endings within each file diff section.
        var normalized = patchContent.Replace("\r\n", "\n");
        var starts = new List<int>();
        var useUnifiedFallback = false;
        var idx = 0;
        while (idx < normalized.Length)
        {
            if (normalized.AsSpan(idx).StartsWith("diff --git ", StringComparison.Ordinal) &&
                (idx == 0 || normalized[idx - 1] == '\n'))
            {
                starts.Add(idx);
            }
            var nextNewline = normalized.IndexOf('\n', idx);
            if (nextNewline < 0)
                break;
            idx = nextNewline + 1;
        }

        if (starts.Count == 0)
        {
            useUnifiedFallback = true;
            idx = 0;
            while (idx < normalized.Length)
            {
                if (normalized.AsSpan(idx).StartsWith("--- ", StringComparison.Ordinal) &&
                    (idx == 0 || normalized[idx - 1] == '\n'))
                {
                    starts.Add(idx);
                }
                var nextNewline = normalized.IndexOf('\n', idx);
                if (nextNewline < 0)
                    break;
                idx = nextNewline + 1;
            }
        }

        for (var i = 0; i < starts.Count; i++)
        {
            var start = starts[i];
            var end = i + 1 < starts.Count ? starts[i + 1] : normalized.Length;
            var raw = normalized[start..end];
            var firstLineEnd = raw.IndexOf('\n');
            var firstLine = firstLineEnd >= 0 ? raw[..firstLineEnd] : raw;
            var match = useUnifiedFallback ? UnifiedDiffHeaderRegex().Match(firstLine) : DiffHeaderRegex().Match(firstLine);
            if (!match.Success)
                throw new InvalidDataException("Unrecognized git diff header: " + firstLine);
            var filePath = match.Groups[1].Value;
            sections.Add(new PatchFileSection(filePath, raw));
        }

        return sections;
    }

    public static Dictionary<string, List<PatchFileSection>> SplitMonolithicPatch(string patchContent)
    {
        var buckets = CanonicalBasePatches.ToDictionary(
            name => name,
            _ => new List<PatchFileSection>(),
            StringComparer.Ordinal);

        foreach (var section in ParsePatchSections(patchContent))
        {
            var target = ClassifySubsystem(section.FilePath);
            buckets[target].Add(section);
        }

        return buckets;
    }

    public static void WriteSplitPatches(string patchesDirectory, Dictionary<string, List<PatchFileSection>> buckets)
    {
        Directory.CreateDirectory(patchesDirectory);
        foreach (var patchName in CanonicalBasePatches)
        {
            var path = Path.Combine(patchesDirectory, patchName);
            if (!buckets.TryGetValue(patchName, out var sections) || sections.Count == 0)
            {
                if (File.Exists(path))
                    File.Delete(path);
                continue;
            }
            var sb = new StringBuilder();
            foreach (var section in sections)
            {
                sb.Append(section.RawText);
                if (!section.RawText.EndsWith('\n'))
                    sb.Append('\n');
            }
            File.WriteAllText(path, sb.ToString(), Utf8NoBom);
        }
    }

    public static PatchDirectoryReport AnalyzePatchDirectory(string patchesDirectory)
    {
        if (!Directory.Exists(patchesDirectory))
            throw new DirectoryNotFoundException("Patches directory not found: " + patchesDirectory);

        var summaries = new List<PatchSummary>();
        var baseSeen = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        var overlaps = new List<string>();
        var layeredOverlays = new List<string>();
        var canonicalSet = CanonicalBasePatches.ToHashSet(StringComparer.Ordinal);
        var layeredSet = LayeredOverlayPatches.ToHashSet(StringComparer.Ordinal);

        foreach (var patchPath in Directory.GetFiles(patchesDirectory, "*.patch").Order(StringComparer.Ordinal))
        {
            var name = Path.GetFileName(patchPath);
            var content = File.ReadAllText(patchPath, Utf8NoBom);
            var sections = ParsePatchSections(content);
            var files = sections.Select(s => s.FilePath).ToList();
            summaries.Add(new PatchSummary(name, new FileInfo(patchPath).Length, files.Count, files));

            if (canonicalSet.Contains(name))
            {
                foreach (var file in files)
                {
                    if (baseSeen.TryGetValue(file, out var previousPatch))
                        overlaps.Add($"{file} ({previousPatch} and {name})");
                    else
                        baseSeen[file] = name;
                }
            }
            else if (layeredSet.Contains(name))
            {
                foreach (var file in files)
                {
                    if (baseSeen.TryGetValue(file, out var basePatch))
                        layeredOverlays.Add($"{file} ({name} layered over {basePatch})");
                }
            }
        }

        return new PatchDirectoryReport(summaries, overlaps, layeredOverlays);
    }

    public static async Task CheckPatchSeriesAsync(
        string repository, string re3Directory, string git,
        ICommandRunner runner, PrivateLog log, CancellationToken token)
    {
        Paths.RequireRepository(repository);
        if (!File.Exists(Path.Combine(re3Directory, "src/core/main.cpp")))
            throw new IOException("The selected source is not a valid re3 tree: " + re3Directory);

        var patchesDir = Path.Combine(repository, "patches");
        var report = AnalyzePatchDirectory(patchesDir);
        if (report.BaseSeriesOverlaps.Count > 0)
            throw new InvalidDataException("Overlapping files across base subsystem patches: " + string.Join(", ", report.BaseSeriesOverlaps));

        var scratch = Path.Combine(Path.GetTempPath(), "lcvr-patch-check-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            Paths.CopyTree(re3Directory, scratch, token);
            foreach (var patch in Directory.GetFiles(patchesDir, "*.patch").Order(StringComparer.Ordinal))
            {
                var name = Path.GetFileName(patch);
                log.Write($"Checking {name}...");
                await runner.Run(git, ["apply", "--no-index", "--whitespace=nowarn", Path.GetFullPath(patch)], scratch, token: token);
            }
            log.Write($"All {report.Patches.Count} patch(es) applied cleanly ({report.Patches.Sum(p => p.FileCount)} total file diffs).");
        }
        finally
        {
            if (Directory.Exists(scratch))
            {
                try { Directory.Delete(scratch, true); }
                catch { /* best-effort scratch cleanup */ }
            }
        }
    }

    public static List<DoctorCheckResult> RunDoctor(string repository)
    {
        var results = new List<DoctorCheckResult>();

        var hasRepo = Directory.Exists(Path.Combine(repository, "overlay")) &&
                      Directory.Exists(Path.Combine(repository, "patches")) &&
                      Directory.Exists(Path.Combine(repository, "librw"));
        results.Add(new DoctorCheckResult("Repository layout", hasRepo, hasRepo ? repository : "Missing overlay/, patches/, or librw/"));

        var versionPath = Path.Combine(repository, "overlay", "VERSION");
        var version = File.Exists(versionPath)
            ? string.Join(", ", File.ReadAllLines(versionPath).Select(l => l.Trim()).Where(l => l.Length > 0))
            : "";
        results.Add(new DoctorCheckResult("overlay/VERSION", !string.IsNullOrEmpty(version), !string.IsNullOrEmpty(version) ? version : "Missing"));

        if (Directory.Exists(Path.Combine(repository, "patches")))
        {
            var report = AnalyzePatchDirectory(Path.Combine(repository, "patches"));
            var ok = report.Patches.Count > 0 && report.BaseSeriesOverlaps.Count == 0;
            var detail = $"{report.Patches.Count} patches, {report.Patches.Sum(p => p.FileCount)} file diffs" +
                         (report.BaseSeriesOverlaps.Count > 0 ? $", {report.BaseSeriesOverlaps.Count} overlaps" : ", 0 base overlaps") +
                         (report.LayeredOverlayFiles.Count > 0 ? $", {report.LayeredOverlayFiles.Count} tracked layered overlay diffs" : "");
            results.Add(new DoctorCheckResult("Patch series", ok, detail));
        }

        foreach (var (label, exe) in new[]
        {
            ("Git", "git"),
            (".NET SDK", "dotnet"),
            ("CMake", "cmake"),
            ("Ninja", "ninja"),
            ("CTest", "ctest"),
            ("Clang++", "clang++"),
            ("glslc", "glslc"),
            ("ADB", "adb"),
        })
        {
            var found = FindOnPath(exe);
            results.Add(new DoctorCheckResult(label, found != null, found ?? "not on PATH"));
        }

        var llvmMingwRoot = Environment.GetEnvironmentVariable("LLVM_MINGW_ROOT");
        var llvmMingwClang = !string.IsNullOrWhiteSpace(llvmMingwRoot)
            ? Path.Combine(llvmMingwRoot, "bin", OperatingSystem.IsWindows() ? "x86_64-w64-mingw32-clang++.exe" : "x86_64-w64-mingw32-clang++")
            : null;
        var resolvedMingw = (llvmMingwClang != null && File.Exists(llvmMingwClang))
            ? llvmMingwClang
            : FindOnPath("x86_64-w64-mingw32-clang++");
        results.Add(new DoctorCheckResult("llvm-mingw", resolvedMingw != null, resolvedMingw ?? "set LLVM_MINGW_ROOT or install portable toolchain"));

        var javaHome = Environment.GetEnvironmentVariable("JAVA_HOME");
        var javaHomeBin = !string.IsNullOrWhiteSpace(javaHome)
            ? Path.Combine(javaHome, "bin", OperatingSystem.IsWindows() ? "java.exe" : "java")
            : null;
        var resolvedJava = (javaHomeBin != null && File.Exists(javaHomeBin)) ? javaHomeBin : FindOnPath("java");
        results.Add(new DoctorCheckResult("JDK", resolvedJava != null, resolvedJava ?? "set JAVA_HOME or install JDK 21 (for Quest APK)"));

        var vulkanSdk = Environment.GetEnvironmentVariable("VULKAN_SDK");
        var resolvedVulkan = (!string.IsNullOrWhiteSpace(vulkanSdk) && Directory.Exists(vulkanSdk))
            ? vulkanSdk
            : FindOnPath("glslc");
        results.Add(new DoctorCheckResult("Vulkan SDK", resolvedVulkan != null, resolvedVulkan ?? "set VULKAN_SDK or use portable Vulkan SDK"));

        var python = FindOnPath("python3") ?? FindOnPath("python");
        results.Add(new DoctorCheckResult("Python 3", python != null, python ?? "not on PATH (optional, used by helper scripts)"));

        var cache = FindOnPath("sccache") ?? FindOnPath("ccache");
        results.Add(new DoctorCheckResult("Compiler cache", cache != null, cache ?? "not on PATH (optional: sccache or ccache)"));

        return results;
    }

    private static string? FindOnPath(string command)
    {
        var pathVar = Environment.GetEnvironmentVariable("PATH");
        if (string.IsNullOrEmpty(pathVar))
            return null;
        var exts = OperatingSystem.IsWindows() ? new[] { ".exe", ".cmd", ".bat", "" } : new[] { "" };
        foreach (var dir in pathVar.Split(Path.PathSeparator, StringSplitOptions.RemoveEmptyEntries))
        {
            foreach (var ext in exts)
            {
                var candidate = Path.Combine(dir.Trim(), command + ext);
                if (File.Exists(candidate))
                    return candidate;
            }
        }
        return null;
    }
}
