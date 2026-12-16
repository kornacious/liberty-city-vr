using System.Diagnostics;
using System.Text;
using System.Text.RegularExpressions;
using LibertyManager;

namespace LibertyCli;

public sealed record TestRunOptions(
    string Suite,
    string? Filter = null,
    bool Verbose = false,
    bool NoBuild = false,
    bool Reconfigure = false,
    string? Re3Directory = null,
    string? Workplace = null,
    int Jobs = 4);

public sealed record CleanWorkplaceOptions(
    string Workplace,
    int Keep = 3,
    bool DryRun = false);

public sealed record CleanupCandidate(
    string Group,
    string Path,
    long Bytes);

public sealed record WorkplaceCleanupPlan(
    IReadOnlyList<CleanupCandidate> Keep,
    IReadOnlyList<CleanupCandidate> Remove)
{
    public long BytesToFree => Remove.Sum(c => c.Bytes);
}

public sealed record PatchMatch(
    string PatchFile,
    string FilePath,
    string RawText,
    int LineCount);

public static class CliMaintenance
{
    private static readonly Regex TimestampedPcvrBuildRe = new(@"^\d{8}-\d{6}-[0-9a-fA-F]+$", RegexOptions.Compiled);
    private static readonly Regex TimestampedQuestBuildRe = new(@"^liberty-city-vr-build-\d{8}-\d{6}-[0-9a-fA-F]+$", RegexOptions.Compiled);
    private static readonly Regex Hex32Re = new(@"^[0-9a-fA-F]{32}$", RegexOptions.Compiled);
    private static readonly Regex EditorRuntimeRe = new(@"^editor-manager-runtime-[0-9a-fA-F]{32}$", RegexOptions.Compiled);
    private static readonly Regex CTestSummaryRe = new(@"(\d+)% tests passed,\s*(\d+) tests failed out of\s*(\d+)", RegexOptions.Compiled);
    private static readonly Regex CTestListEntryRe = new(@"^\s*Test\s+#\d+:\s+(\S+)\s*$", RegexOptions.Compiled | RegexOptions.Multiline);
    private static readonly Regex DotnetSummaryRe = new(@"(Passed|Failed)!\s*-\s*Failed:\s*(\d+),\s*Passed:\s*(\d+),\s*Skipped:\s*(\d+),\s*Total:\s*(\d+)", RegexOptions.Compiled);

    public static readonly string[] ValidTestSuites =
    [
        "fast", "host", "manager", "fuzz", "modelsets", "vehicle-editor", "java", "patches"
    ];

    public static TestRunOptions ParseTestArgs(string[] args)
    {
        if (args.Length == 0 || args[0] is "--help" or "-h" or "help")
            throw new ArgumentException("Show help");

        var suite = args[0].ToLowerInvariant();
        if (!ValidTestSuites.Contains(suite, StringComparer.Ordinal))
            throw new ArgumentException($"Unknown test suite '{args[0]}'. Expected one of: {string.Join(", ", ValidTestSuites)}");

        string? filter = null;
        var verbose = false;
        var noBuild = false;
        var reconfigure = false;
        string? re3Dir = null;
        string? workplace = null;
        var jobs = Math.Clamp(Environment.ProcessorCount, 2, 16);

        for (var i = 1; i < args.Length; i++)
        {
            var arg = args[i];
            string Next(string flag) => i + 1 < args.Length
                ? args[++i]
                : throw new ArgumentException($"Missing value for {flag}.");

            switch (arg)
            {
                case "-f" or "--filter":
                    filter = Next(arg);
                    break;
                case "-v" or "--verbose":
                    verbose = true;
                    break;
                case "--quiet" or "-q":
                    verbose = false;
                    break;
                case "--no-build":
                    noBuild = true;
                    break;
                case "--reconfigure":
                    reconfigure = true;
                    break;
                case "--re3":
                    re3Dir = Next(arg);
                    break;
                case "--workplace":
                    workplace = Next(arg);
                    break;
                case "-j" or "--jobs":
                    var rawJobs = Next(arg);
                    if (!int.TryParse(rawJobs, out jobs) || jobs < 1)
                        throw new ArgumentException("Invalid --jobs value: " + rawJobs);
                    break;
                default:
                    throw new ArgumentException("Unknown test option: " + arg);
            }
        }

        return new TestRunOptions(suite, filter, verbose, noBuild, reconfigure, re3Dir, workplace, jobs);
    }

    public static CleanWorkplaceOptions ParseCleanWorkplaceArgs(string[] args, ManagerSettings baseSettings)
    {
        var workplace = string.IsNullOrWhiteSpace(baseSettings.Workplace)
            ? ManagerSettings.DefaultWorkplace(OperatingSystem.IsWindows())
            : baseSettings.Workplace;
        var keep = 3;
        var dryRun = false;

        for (var i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            string Next(string flag) => i + 1 < args.Length
                ? args[++i]
                : throw new ArgumentException($"Missing value for {flag}.");

            switch (arg)
            {
                case "--workplace":
                    workplace = Next(arg);
                    break;
                case "--keep":
                    var rawKeep = Next(arg);
                    if (!int.TryParse(rawKeep, out keep) || keep < 0)
                        throw new ArgumentException("Invalid --keep value (expected >= 0): " + rawKeep);
                    break;
                case "--dry-run":
                    dryRun = true;
                    break;
                default:
                    throw new ArgumentException("Unknown clean-workplace option: " + arg);
            }
        }

        return new CleanWorkplaceOptions(Path.GetFullPath(workplace), keep, dryRun);
    }

    public static WorkplaceCleanupPlan PlanWorkplaceCleanup(string workplace, int keep, bool measureSizes = true)
    {
        var keepList = new List<CleanupCandidate>();
        var removeList = new List<CleanupCandidate>();
        if (string.IsNullOrWhiteSpace(workplace) || !Directory.Exists(workplace))
            return new WorkplaceCleanupPlan(keepList, removeList);

        var fullWorkplace = Path.GetFullPath(workplace);
        Paths.NoLinks(fullWorkplace);

        void CollectGroup(string groupName, string parentDir, Func<string, bool> namePredicate, bool orderByNameDesc)
        {
            if (!Directory.Exists(parentDir)) return;
            var entries = Directory.EnumerateDirectories(parentDir)
                .Where(d => !IsReparsePoint(d) && namePredicate(Path.GetFileName(d)))
                .Select(d => new DirectoryInfo(d));

            var ordered = orderByNameDesc
                ? entries.OrderByDescending(d => d.Name, StringComparer.OrdinalIgnoreCase).ToList()
                : entries.OrderByDescending(d => d.LastWriteTimeUtc).ThenByDescending(d => d.Name, StringComparer.OrdinalIgnoreCase).ToList();

            for (var i = 0; i < ordered.Count; i++)
            {
                var dir = ordered[i];
                var bytes = (measureSizes && i >= keep) ? SafeDirectorySize(dir.FullName) : 0L;
                var candidate = new CleanupCandidate(groupName, dir.FullName, bytes);
                if (i < keep) keepList.Add(candidate);
                else removeList.Add(candidate);
            }
        }

        CollectGroup("windows-pcvr-builds", Path.Combine(fullWorkplace, "windows-pcvr-builds"), n => TimestampedPcvrBuildRe.IsMatch(n), orderByNameDesc: true);
        CollectGroup("linux-pcvr-builds", Path.Combine(fullWorkplace, "linux-pcvr-builds"), n => TimestampedPcvrBuildRe.IsMatch(n), orderByNameDesc: true);
        CollectGroup("quest-builds", fullWorkplace, n => TimestampedQuestBuildRe.IsMatch(n), orderByNameDesc: true);
        CollectGroup("auxiliary", Path.Combine(fullWorkplace, "auxiliary"), n => Hex32Re.IsMatch(n), orderByNameDesc: false);
        CollectGroup("editor-runtime", fullWorkplace, n => EditorRuntimeRe.IsMatch(n), orderByNameDesc: false);

        return new WorkplaceCleanupPlan(keepList, removeList);
    }

    public static int RunCleanWorkplace(string[] args, ManagerSettings settings)
    {
        if (args is ["--help"] or ["-h"])
        {
            PrintCleanWorkplaceHelp();
            return 0;
        }

        CleanWorkplaceOptions options;
        try { options = ParseCleanWorkplaceArgs(args, settings); }
        catch (ArgumentException error)
        {
            Console.Error.WriteLine(error.Message);
            return 2;
        }

        if (!Directory.Exists(options.Workplace))
        {
            Console.WriteLine($"Workplace directory does not exist: {options.Workplace}");
            return 0;
        }

        var plan = PlanWorkplaceCleanup(options.Workplace, options.Keep, measureSizes: true);
        if (plan.Remove.Count == 0)
        {
            Console.WriteLine($"Workplace is clean ({plan.Keep.Count} recent disposable dir(s) kept; keep={options.Keep}).");
            return 0;
        }

        foreach (var group in plan.Remove.GroupBy(c => c.Group))
        {
            var groupBytes = group.Sum(c => c.Bytes);
            Console.WriteLine($"  {group.Key,-22} {group.Count(),3} to remove  ({FormatSize(groupBytes)})");
        }

        if (options.DryRun)
        {
            Console.WriteLine($"Dry run: would remove {plan.Remove.Count} dir(s), freeing ~{FormatSize(plan.BytesToFree)} (keeping {plan.Keep.Count} newest).");
            return 0;
        }

        var removed = 0;
        long freed = 0;
        var failed = 0;
        foreach (var item in plan.Remove)
        {
            try
            {
                Paths.NoLinks(item.Path);
                DeleteDirectorySafe(item.Path);
                removed++;
                freed += item.Bytes;
            }
            catch (Exception error)
            {
                failed++;
                Console.Error.WriteLine($"  [WARN] Could not remove {Path.GetFileName(item.Path)}: {error.Message}");
            }
        }

        Console.WriteLine($"Removed {removed}/{plan.Remove.Count} dir(s), freed ~{FormatSize(freed)} (kept {plan.Keep.Count} newest).");
        return failed == 0 ? 0 : 1;
    }

    public static async Task<int> RunTestCommandAsync(string[] args, ManagerSettings settings, CancellationToken token)
    {
        if (args.Length == 0 || args is ["--help"] or ["-h"] or ["help"])
        {
            PrintTestHelp();
            return 0;
        }

        TestRunOptions options;
        try { options = ParseTestArgs(args); }
        catch (ArgumentException error)
        {
            Console.Error.WriteLine(error.Message);
            return 2;
        }

        var repo = string.IsNullOrWhiteSpace(settings.Repository)
            ? ManagerSettings.FindRepository()
            : Path.GetFullPath(settings.Repository);

        var effectiveSettings = string.IsNullOrWhiteSpace(options.Workplace)
            ? settings
            : settings with { Workplace = Path.GetFullPath(options.Workplace) };

        if (options.Suite == "fast")
        {
            var suites = new[] { "patches", "manager", "host", "fuzz" };
            var overallExit = 0;
            foreach (var suite in suites)
            {
                var subOpts = options with { Suite = suite, Filter = null };
                var rc = await RunSingleSuiteAsync(repo, effectiveSettings, subOpts, token);
                if (rc != 0) overallExit = rc;
            }
            return overallExit;
        }

        return await RunSingleSuiteAsync(repo, effectiveSettings, options, token);
    }

    private static async Task<int> RunSingleSuiteAsync(string repo, ManagerSettings settings, TestRunOptions options, CancellationToken token)
    {
        var sw = Stopwatch.StartNew();
        var logDir = Path.Combine(repo, "out", "test-logs");
        Directory.CreateDirectory(logDir);
        var logPath = Path.Combine(logDir, $"{options.Suite}-{DateTime.Now:yyyyMMdd-HHmmss}.log");
        var relLog = Path.GetRelativePath(repo, logPath).Replace('\\', '/');

        using var log = new PrivateLog(logPath);
        if (options.Verbose) log.Line += Console.WriteLine;
        var runner = new CommandRunner(log);

        try
        {
            return options.Suite switch
            {
                "patches" => await RunPatchesSuiteAsync(repo, settings, options, runner, log, sw, relLog, token),
                "manager" => await RunManagerSuiteAsync(repo, options, runner, log, sw, relLog, token),
                "host" => await RunCMakeSuiteAsync(repo, settings, options, "tools/tests", "out/host-tests", [], runner, log, sw, relLog, token),
                "fuzz" => await RunCMakeSuiteAsync(repo, settings, options, "tools/fuzz", "out/fuzz-tests", [], runner, log, sw, relLog, token),
                "modelsets" => await RunCMakeSuiteAsync(repo, settings, options, "tools/modelsets", "out/modelsets-tests", [], runner, log, sw, relLog, token),
                "vehicle-editor" => await RunCMakeSuiteAsync(repo, settings, options, "tools/vehicle-editor", "out/vehicle-editor-tests", ["-DVEHICLE_EDITOR_HEADLESS=ON"], runner, log, sw, relLog, token),
                "java" => await RunJavaSuiteAsync(repo, settings, options, runner, log, sw, relLog, token),
                _ => 2
            };
        }
        catch (OperationCanceledException)
        {
            Console.Error.WriteLine($"[CANCELLED] {options.Suite} ({sw.Elapsed.TotalSeconds:F1}s)");
            return 130;
        }
        catch (Exception error)
        {
            Console.Error.WriteLine($"[FAIL] {options.Suite} ({sw.Elapsed.TotalSeconds:F1}s) — {log.Sanitize(error.Message)}");
            Console.Error.WriteLine($"       log: {relLog}");
            return 1;
        }
    }

    private static async Task<int> RunPatchesSuiteAsync(
        string repo, ManagerSettings settings, TestRunOptions options,
        CommandRunner runner, PrivateLog log, Stopwatch sw, string relLog, CancellationToken token)
    {
        var report = PatchSeriesTool.AnalyzePatchDirectory(Path.Combine(repo, "patches"));
        if (report.BaseSeriesOverlaps.Count > 0)
        {
            Console.Error.WriteLine($"[FAIL] patches ({sw.Elapsed.TotalSeconds:F1}s) — overlaps: {string.Join("; ", report.BaseSeriesOverlaps)}");
            return 1;
        }

        var re3Dir = options.Re3Directory;
        if (string.IsNullOrWhiteSpace(re3Dir) && !string.IsNullOrWhiteSpace(settings.Workplace))
        {
            var candidate = Path.Combine(settings.Workplace, "re3-public-b050e1c");
            if (File.Exists(Path.Combine(candidate, "src", "core", "main.cpp")))
                re3Dir = candidate;
        }

        if (!string.IsNullOrWhiteSpace(re3Dir))
        {
            await PatchSeriesTool.CheckPatchSeriesAsync(repo, Path.GetFullPath(re3Dir), "git", runner, log, token);
            Console.WriteLine($"[PASS] patches ({report.Patches.Count} patches, {report.Patches.Sum(p => p.FileCount)} diffs, clean apply, {sw.Elapsed.TotalSeconds:F1}s)");
            return 0;
        }

        Console.WriteLine($"[PASS] patches ({report.Patches.Count} patches, {report.Patches.Sum(p => p.FileCount)} diffs, 0 overlaps; pass --re3 DIR for git apply check, {sw.Elapsed.TotalSeconds:F1}s)");
        return 0;
    }

    private static async Task<int> RunManagerSuiteAsync(
        string repo, TestRunOptions options, CommandRunner runner,
        PrivateLog log, Stopwatch sw, string relLog, CancellationToken token)
    {
        var dotnet = Paths.FindExecutable("dotnet") ?? throw new IOException("dotnet SDK was not found on PATH.");

        if (!options.NoBuild)
        {
            var buildRes = await runner.Run(
                dotnet,
                ["build", "tools/LibertyTools.slnx", "-c", "Release", "--no-restore", "-tl:off", "-v", "minimal"],
                workingDirectory: repo, showOutput: true, check: false, token: token);
            if (buildRes.ExitCode != 0)
            {
                // Retry once with restore in case lockfile/packages changed.
                buildRes = await runner.Run(
                    dotnet,
                    ["build", "tools/LibertyTools.slnx", "-c", "Release", "-p:RestoreLockedMode=true", "-tl:off", "-v", "minimal"],
                    workingDirectory: repo, showOutput: true, check: false, token: token);
            }
            if (buildRes.ExitCode != 0)
            {
                PrintFailureSummary("manager (build)", buildRes.ExitCode, sw, relLog, buildRes.Output, log);
                return buildRes.ExitCode;
            }
        }

        var testArgs = new List<string>
        {
            "test", "tools/manager/tests", "-c", "Release", "--no-build", "-tl:off", "--verbosity", "minimal"
        };
        if (!string.IsNullOrWhiteSpace(options.Filter))
        {
            testArgs.Add("--filter");
            testArgs.Add(options.Filter);
        }

        var testRes = await runner.Run(dotnet, testArgs, workingDirectory: repo, showOutput: true, check: false, token: token);
        if (testRes.ExitCode != 0)
        {
            PrintFailureSummary("manager", testRes.ExitCode, sw, relLog, testRes.Output, log);
            return testRes.ExitCode;
        }

        var summary = ExtractDotnetSummary(testRes.Output);
        Console.WriteLine($"[PASS] manager ({summary}, {sw.Elapsed.TotalSeconds:F1}s)");
        return 0;
    }

    private static async Task<int> RunCMakeSuiteAsync(
        string repo, ManagerSettings settings, TestRunOptions options,
        string sourceRel, string buildRel, string[] extraConfigureArgs,
        CommandRunner runner, PrivateLog log, Stopwatch sw, string relLog, CancellationToken token)
    {
        var tools = new Toolchain(settings, runner, log);
        var cmake = ResolveCMake(tools)
            ?? throw new IOException("CMake 3.22+ was not found (checked Settings, PATH, Visual Studio, Android SDK, and workplace/.tools).");
        var ninja = tools.FindNinja(cmake)
            ?? throw new IOException("Ninja was not found (checked PATH, CMake/Visual Studio sibling, and workplace/.tools).");
        var ctest = ResolveCTest(cmake)
            ?? throw new IOException("CTest was not found alongside CMake or on PATH.");

        var sourceDir = Path.Combine(repo, sourceRel);
        var buildDir = Path.Combine(repo, buildRel);
        var cacheFile = Path.Combine(buildDir, "CMakeCache.txt");
        var compilerCacheMode = await ResolveCompilerCacheModeAsync(runner, token);

        var buildNinja = Path.Combine(buildDir, "build.ninja");
        var needsReconfigure = options.Reconfigure || !File.Exists(buildNinja);
        if (!needsReconfigure && File.Exists(cacheFile) && compilerCacheMode == "OFF")
        {
            var cacheText = File.ReadAllText(cacheFile);
            if (cacheText.Contains("sccache", StringComparison.OrdinalIgnoreCase))
                needsReconfigure = true;
        }

        if (needsReconfigure && File.Exists(cacheFile))
            File.Delete(cacheFile);

        if (!File.Exists(cacheFile))
        {
            var cfgArgs = new List<string>
            {
                "-S", sourceDir,
                "-B", buildDir,
                "-G", "Ninja",
                "-DCMAKE_MAKE_PROGRAM=" + ninja.Replace('\\', '/'),
                "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
                "-DLIBERTYVR_THIN_LTO=OFF",
                "-DLIBERTYVR_COMPILER_CACHE=" + compilerCacheMode
            };

            if (OperatingSystem.IsWindows())
            {
                var mingw = FindLlvmMingw(settings);
                if (mingw is not null)
                    cfgArgs.AddRange(LlvmMingwTools.CMakeArguments(repo, mingw));
            }

            cfgArgs.AddRange(extraConfigureArgs);

            var cfgRes = await runner.Run(cmake, cfgArgs, workingDirectory: repo, showOutput: true, check: false, token: token);
            if (cfgRes.ExitCode != 0)
            {
                PrintFailureSummary($"{options.Suite} (configure)", cfgRes.ExitCode, sw, relLog, cfgRes.Output, log);
                return cfgRes.ExitCode;
            }
        }

        if (!options.NoBuild)
        {
            var buildArgs = new List<string> { "--build", buildDir, "--parallel", options.Jobs.ToString() };
            if (!string.IsNullOrWhiteSpace(options.Filter))
            {
                var targets = await ResolveFilteredTargetsAsync(runner, ctest, ninja, buildDir, options.Filter, token);
                if (targets.Count > 0)
                {
                    buildArgs.Add("--target");
                    buildArgs.AddRange(targets);
                }
            }
            var buildRes = await runner.Run(cmake, buildArgs, workingDirectory: repo, showOutput: true, check: false, token: token);
            if (buildRes.ExitCode != 0)
            {
                PrintFailureSummary($"{options.Suite} (build)", buildRes.ExitCode, sw, relLog, buildRes.Output, log);
                return buildRes.ExitCode;
            }
        }

        var ctestArgs = new List<string>
        {
            "--test-dir", buildDir,
            "--output-on-failure",
            "--parallel", options.Jobs.ToString()
        };
        if (!string.IsNullOrWhiteSpace(options.Filter))
        {
            ctestArgs.Add("-R");
            ctestArgs.Add(options.Filter);
        }

        var testRes = await runner.Run(ctest, ctestArgs, workingDirectory: repo, showOutput: true, check: false, token: token);
        if (testRes.ExitCode != 0)
        {
            PrintFailureSummary(options.Suite, testRes.ExitCode, sw, relLog, testRes.Output, log);
            return testRes.ExitCode;
        }

        var summary = ExtractCTestSummary(testRes.Output);
        Console.WriteLine($"[PASS] {options.Suite} ({summary}, {sw.Elapsed.TotalSeconds:F1}s)");
        return 0;
    }

    private static async Task<int> RunJavaSuiteAsync(
        string repo, ManagerSettings settings, TestRunOptions options,
        CommandRunner runner, PrivateLog log, Stopwatch sw, string relLog, CancellationToken token)
    {
        var python = Paths.FindExecutable("python3") ?? Paths.FindExecutable("python")
            ?? throw new IOException("Python 3 was not found on PATH.");

        var resolvedJava = ToolPathResolver.JavaHome(settings);
        if (resolvedJava.Exists)
        {
            var jdkRoot = resolvedJava.DisplayPath.Contains(": ", StringComparison.Ordinal)
                ? resolvedJava.DisplayPath[(resolvedJava.DisplayPath.IndexOf(": ", StringComparison.Ordinal) + 2)..]
                : resolvedJava.DisplayPath;
            if (Directory.Exists(jdkRoot))
            {
                runner.EnvironmentOverrides["JAVA_HOME"] = jdkRoot;
                var currentPath = Environment.GetEnvironmentVariable("PATH") ?? "";
                runner.EnvironmentOverrides["PATH"] = Path.Combine(jdkRoot, "bin") + Path.PathSeparator + currentPath;
            }
        }

        var res = await runner.Run(python, ["tools/tests/run_java_tests.py"], workingDirectory: repo, showOutput: true, check: false, token: token);
        if (res.ExitCode != 0)
        {
            PrintFailureSummary("java", res.ExitCode, sw, relLog, res.Output, log);
            return res.ExitCode;
        }

        Console.WriteLine($"[PASS] java (Java unit tests passed, {sw.Elapsed.TotalSeconds:F1}s)");
        return 0;
    }

    private static string? ResolveCMake(Toolchain tools)
    {
        if (tools.TryFindCMake() is { } existing)
            return existing;

        if (OperatingSystem.IsWindows())
        {
            foreach (var programFiles in new[]
            {
                Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),
                Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86)
            }.Where(d => !string.IsNullOrWhiteSpace(d)))
            {
                var vsRoot = Path.Combine(programFiles, "Microsoft Visual Studio");
                if (!Directory.Exists(vsRoot)) continue;
                foreach (var yearDir in Directory.EnumerateDirectories(vsRoot).OrderByDescending(d => d, StringComparer.OrdinalIgnoreCase))
                {
                    foreach (var edition in new[] { "Enterprise", "Professional", "Community", "BuildTools" })
                    {
                        var candidate = Path.Combine(yearDir, edition, "Common7", "IDE", "CommonExtensions", "Microsoft", "CMake", "CMake", "bin", "cmake.exe");
                        if (File.Exists(candidate)) return candidate;
                    }
                }
            }
        }

        return null;
    }

    private static string? ResolveCTest(string cmakePath)
    {
        var exe = OperatingSystem.IsWindows() ? "ctest.exe" : "ctest";
        var sibling = Path.Combine(Path.GetDirectoryName(cmakePath)!, exe);
        if (File.Exists(sibling)) return sibling;
        return Paths.FindExecutable("ctest");
    }

    private static async Task<string> ResolveCompilerCacheModeAsync(CommandRunner runner, CancellationToken token)
    {
        if (Paths.FindExecutable("sccache") is { } sccache)
        {
            try
            {
                var probe = await runner.Run(sccache, ["--show-stats"], showOutput: false, check: false, token: token);
                if (probe.ExitCode == 0) return "AUTO";
            }
            catch { /* fall through to ccache / OFF */ }
        }
        if (Paths.FindExecutable("ccache") is { } ccache)
            return ccache;
        return "OFF";
    }

    private static LlvmMingwLayout? FindLlvmMingw(ManagerSettings settings)
    {
        if (Environment.GetEnvironmentVariable("LLVM_MINGW_ROOT") is { Length: > 0 } envRoot &&
            LlvmMingwTools.InspectDirectory(envRoot) is { } fromEnv)
            return fromEnv;

        foreach (var candidateWorkplace in new[]
        {
            settings.Workplace,
            Environment.GetEnvironmentVariable("SCCACHE_DIR") is { Length: > 0 } sccDir ? Path.GetDirectoryName(Path.GetFullPath(sccDir)) : null
        }.Where(w => !string.IsNullOrWhiteSpace(w)))
        {
            var cached = Path.Combine(candidateWorkplace!, ".tools", "llvm-mingw-" + LlvmMingwTools.Version);
            if (LlvmMingwTools.InspectDirectory(cached, portable: true) is { } fromCache)
                return fromCache;
        }

        if (Paths.FindExecutable("x86_64-w64-mingw32-clang++") is { } onPath)
        {
            var parent = Directory.GetParent(Path.GetDirectoryName(Path.GetFullPath(onPath))!)?.FullName;
            if (LlvmMingwTools.InspectDirectory(parent) is { } fromPath)
                return fromPath;
        }

        return null;
    }

    public static List<string> ParseCTestNames(string output)
    {
        var names = new List<string>();
        foreach (Match match in CTestListEntryRe.Matches(output.Replace("\r\n", "\n")))
            names.Add(match.Groups[1].Value);
        return names;
    }

    public static HashSet<string> ParseNinjaTargets(string output)
    {
        var targets = new HashSet<string>(StringComparer.Ordinal);
        foreach (var rawLine in output.Replace("\r\n", "\n").Split('\n'))
        {
            var colon = rawLine.IndexOf(':');
            if (colon <= 0) continue;
            var name = rawLine[..colon].Trim();
            if (name.Length > 0) targets.Add(name);
        }
        return targets;
    }

    private static async Task<List<string>> ResolveFilteredTargetsAsync(
        CommandRunner runner, string ctest, string ninja, string buildDir, string filter, CancellationToken token)
    {
        try
        {
            var listRes = await runner.Run(ctest, ["--test-dir", buildDir, "-N", "-R", filter], showOutput: false, check: false, token: token);
            if (listRes.ExitCode != 0) return [];
            var matchedTests = ParseCTestNames(listRes.Output);
            if (matchedTests.Count == 0) return [];

            var targetsRes = await runner.Run(ninja, ["-C", buildDir, "-t", "targets", "all"], showOutput: false, check: false, token: token);
            if (targetsRes.ExitCode != 0) return [];
            var validTargets = ParseNinjaTargets(targetsRes.Output);

            return matchedTests.All(validTargets.Contains) ? matchedTests : [];
        }
        catch
        {
            return [];
        }
    }

    public static List<PatchMatch> FindPatchMatches(string patchesDirectory, string pattern)
    {
        if (!Directory.Exists(patchesDirectory))
            throw new DirectoryNotFoundException("Patches directory not found: " + patchesDirectory);

        var normPattern = pattern.Replace('\\', '/').Trim();
        if (normPattern.StartsWith("a/", StringComparison.Ordinal) || normPattern.StartsWith("b/", StringComparison.Ordinal))
            normPattern = normPattern[2..];
        normPattern = normPattern.TrimStart('/');
        if (normPattern.Length == 0)
            throw new ArgumentException("Patch file pattern cannot be empty.");

        var exactMatches = new List<PatchMatch>();
        var substringMatches = new List<PatchMatch>();

        foreach (var patchPath in Directory.GetFiles(patchesDirectory, "*.patch").Order(StringComparer.Ordinal))
        {
            var patchName = Path.GetFileName(patchPath);
            var content = File.ReadAllText(patchPath, new UTF8Encoding(false));
            foreach (var section in PatchSeriesTool.ParsePatchSections(content))
            {
                var fp = section.FilePath.Replace('\\', '/');
                var isExactOrSuffix = fp.Equals(normPattern, StringComparison.OrdinalIgnoreCase)
                    || fp.EndsWith("/" + normPattern, StringComparison.OrdinalIgnoreCase);
                var isSubstring = !isExactOrSuffix && fp.Contains(normPattern, StringComparison.OrdinalIgnoreCase);
                if (!isExactOrSuffix && !isSubstring) continue;

                var lineCount = section.RawText.Count(c => c == '\n') + (section.RawText.EndsWith('\n') ? 0 : 1);
                var match = new PatchMatch(patchName, fp, section.RawText, lineCount);
                if (isExactOrSuffix) exactMatches.Add(match);
                else substringMatches.Add(match);
            }
        }

        return exactMatches.Count > 0 ? exactMatches : substringMatches;
    }

    public static int RunPatchShow(string[] args, string repo)
    {
        if (args.Length == 0 || args is ["--help"] or ["-h"])
        {
            PrintPatchShowHelp();
            return 0;
        }

        string? pattern = null;
        var listOnly = false;
        var showAll = false;
        int? maxLines = null;

        for (var i = 0; i < args.Length; i++)
        {
            var arg = args[i];
            switch (arg)
            {
                case "-l" or "--list":
                    listOnly = true;
                    break;
                case "--all":
                    showAll = true;
                    break;
                case "--max-lines":
                    if (i + 1 >= args.Length || !int.TryParse(args[++i], out var parsed) || parsed < 1)
                    {
                        Console.Error.WriteLine("Invalid --max-lines value (expected >= 1).");
                        return 2;
                    }
                    maxLines = parsed;
                    break;
                default:
                    if (arg.StartsWith('-'))
                    {
                        Console.Error.WriteLine("Unknown patch-show option: " + arg);
                        return 2;
                    }
                    pattern = arg;
                    break;
            }
        }

        if (string.IsNullOrWhiteSpace(pattern))
        {
            Console.Error.WriteLine("Usage: dev patch-show <file-pattern> [--list] [--all] [--max-lines N]");
            return 2;
        }

        var matches = FindPatchMatches(Path.Combine(repo, "patches"), pattern);
        if (matches.Count == 0)
        {
            Console.Error.WriteLine($"No patch section matched '{pattern}'.");
            return 1;
        }

        if (listOnly || (!showAll && maxLines is null && matches.Count > 5))
        {
            foreach (var m in matches)
                Console.WriteLine($"  {m.PatchFile,-34} {m.FilePath} ({m.LineCount} lines)");
            if (!listOnly)
                Console.WriteLine($"Matched {matches.Count} sections; narrow the pattern or pass --all / --max-lines N to print diffs.");
            return 0;
        }

        var printed = 0;
        foreach (var m in matches)
        {
            Console.WriteLine($"=== {m.PatchFile} :: {m.FilePath} ({m.LineCount} lines) ===");
            var lines = m.RawText.Replace("\r\n", "\n").Split('\n');
            foreach (var line in lines)
            {
                if (maxLines is { } limit && printed >= limit)
                {
                    Console.WriteLine($"... truncated at {limit} lines (use --max-lines N or narrow pattern) ...");
                    return 0;
                }
                Console.WriteLine(line);
                printed++;
            }
        }
        return 0;
    }

    public static (bool Quiet, string[] RemainingArgs) ExtractQuietFlag(string[] args)
    {
        var quiet = false;
        var remaining = new List<string>(args.Length);
        foreach (var arg in args)
        {
            if (arg is "--quiet" or "-q") quiet = true;
            else remaining.Add(arg);
        }
        return (quiet, remaining.ToArray());
    }

    public static async Task<int> RunWithOptionalQuietLogAsync(
        string repo, string label, bool quiet, Func<PrivateLog, Task> action)
    {
        if (!quiet)
        {
            using var liveLog = new PrivateLog();
            liveLog.Line += Console.WriteLine;
            try
            {
                await action(liveLog);
                return 0;
            }
            catch (OperationCanceledException) { Console.Error.WriteLine("Action cancelled."); return 130; }
            catch (Exception error) { Console.Error.WriteLine(liveLog.Sanitize(error.Message)); return 1; }
        }

        var sw = Stopwatch.StartNew();
        var logDir = Path.Combine(repo, "out", "build-logs");
        Directory.CreateDirectory(logDir);
        var logPath = Path.Combine(logDir, $"{label}-{DateTime.Now:yyyyMMdd-HHmmss}.log");
        var relLog = Path.GetRelativePath(repo, logPath).Replace('\\', '/');
        var recentLines = new Queue<string>(45);
        var errorLines = new List<string>(25);

        using var log = new PrivateLog(logPath);
        log.Line += line =>
        {
            lock (recentLines)
            {
                if (recentLines.Count >= 40) recentLines.Dequeue();
                recentLines.Enqueue(line);
                if (errorLines.Count < 25 &&
                    (line.Contains("error:", StringComparison.OrdinalIgnoreCase) ||
                     line.Contains("FAILED", StringComparison.OrdinalIgnoreCase) ||
                     line.Contains("fatal:", StringComparison.OrdinalIgnoreCase)))
                {
                    errorLines.Add(line);
                }
            }
        };

        try
        {
            await action(log);
            Console.WriteLine($"[PASS] {label} ({sw.Elapsed.TotalSeconds:F1}s) — log: {relLog}");
            return 0;
        }
        catch (OperationCanceledException)
        {
            Console.Error.WriteLine($"[CANCELLED] {label} ({sw.Elapsed.TotalSeconds:F1}s) — log: {relLog}");
            return 130;
        }
        catch (Exception error)
        {
            Console.Error.WriteLine($"[FAIL] {label} ({sw.Elapsed.TotalSeconds:F1}s) — {log.Sanitize(error.Message)}");
            Console.Error.WriteLine($"       log: {relLog}");
            List<string> excerpt;
            lock (recentLines)
                excerpt = errorLines.Count >= 2 ? errorLines : recentLines.TakeLast(25).ToList();
            foreach (var line in excerpt)
                Console.Error.WriteLine("  " + line);
            return 1;
        }
    }

    private static string ExtractCTestSummary(string output)
    {
        var match = CTestSummaryRe.Match(output);
        if (match.Success)
        {
            var failed = int.Parse(match.Groups[2].Value);
            var total = int.Parse(match.Groups[3].Value);
            return $"{total - failed}/{total} tests";
        }
        return "CTest passed";
    }

    private static string ExtractDotnetSummary(string output)
    {
        var matches = DotnetSummaryRe.Matches(output);
        if (matches.Count > 0)
        {
            var last = matches[^1];
            return $"{last.Groups[3].Value}/{last.Groups[5].Value} tests";
        }
        return "xUnit passed";
    }

    private static void PrintFailureSummary(string label, int exitCode, Stopwatch sw, string relLog, string output, PrivateLog log)
    {
        Console.Error.WriteLine($"[FAIL] {label} (exit {exitCode}, {sw.Elapsed.TotalSeconds:F1}s) — log: {relLog}");
        var lines = output.Replace("\r\n", "\n").Split('\n')
            .Select(l => log.Sanitize(l).TrimEnd())
            .Where(l => l.Length > 0)
            .ToList();

        var interesting = lines
            .Where(l => l.Contains("FAILED", StringComparison.OrdinalIgnoreCase)
                     || l.Contains("error:", StringComparison.OrdinalIgnoreCase)
                     || l.Contains("error CS", StringComparison.Ordinal)
                     || l.Contains("Assertion", StringComparison.OrdinalIgnoreCase))
            .Take(25)
            .ToList();

        var excerpt = interesting.Count >= 3 ? interesting : lines.TakeLast(30).ToList();
        foreach (var line in excerpt)
            Console.Error.WriteLine("  " + line);
    }

    private static bool IsReparsePoint(string path) =>
        (File.GetAttributes(path) & FileAttributes.ReparsePoint) != 0;

    private static long SafeDirectorySize(string path)
    {
        long total = 0;
        var stack = new Stack<string>();
        stack.Push(path);
        while (stack.Count > 0)
        {
            var dir = stack.Pop();
            try
            {
                if (IsReparsePoint(dir)) continue;
                foreach (var file in Directory.EnumerateFiles(dir))
                {
                    try { total += new FileInfo(file).Length; }
                    catch { /* ignore transient file read issues */ }
                }
                foreach (var sub in Directory.EnumerateDirectories(dir))
                    stack.Push(sub);
            }
            catch { /* ignore inaccessible subdirectories */ }
        }
        return total;
    }

    private static void DeleteDirectorySafe(string path)
    {
        foreach (var entry in Directory.EnumerateFileSystemEntries(path, "*", SearchOption.AllDirectories))
        {
            try
            {
                var attrs = File.GetAttributes(entry);
                if ((attrs & FileAttributes.ReadOnly) != 0)
                    File.SetAttributes(entry, attrs & ~FileAttributes.ReadOnly);
            }
            catch { /* best effort */ }
        }
        Directory.Delete(path, recursive: true);
    }

    private static string FormatSize(long bytes)
    {
        if (bytes >= 1024L * 1024 * 1024) return $"{bytes / (1024.0 * 1024 * 1024):F2} GB";
        if (bytes >= 1024L * 1024) return $"{bytes / (1024.0 * 1024):F1} MB";
        if (bytes >= 1024L) return $"{bytes / 1024.0:F1} KB";
        return $"{bytes} B";
    }

    public static void PrintTestHelp()
    {
        Console.WriteLine("""
            LibertyCli test — Quiet, token-efficient test runner

            Usage:
              LibertyCli test SUITE [OPTIONS]

            Suites:
              fast             Run patches (status), manager, host, and fuzz suites
              host             Run standalone C++17 host CTest suite (out/host-tests)
              manager          Run .NET xUnit suite (tools/manager/tests)
              fuzz             Run C++ parser fuzz smoke harnesses (out/fuzz-tests)
              modelsets        Run xbox-convert self-tests (out/modelsets-tests)
              vehicle-editor   Run headless vehicle-editor tests (out/vehicle-editor-tests)
              java             Run standalone Java provider/variant checks
              patches          Run patch-status (+ git apply check if --re3 is available)

            Options:
              -f, --filter P   CTest regex (host/fuzz/...) or dotnet --filter (manager)
              -v, --verbose    Stream full compiler/test output instead of quiet summary
              --no-build       Skip compile step before running tests
              --reconfigure    Delete CMakeCache.txt and reconfigure CMake before building
              --re3 DIR        Upstream re3 checkout for patch-check
              --workplace DIR  Override workplace directory for cached toolchains
              -j, --jobs N     Parallel build/CTest jobs (default: CPU count clamped 2..16)
            """);
    }

    public static void PrintPatchShowHelp()
    {
        Console.WriteLine("""
            LibertyCli dev patch-show — Extract diff hunk(s) for a single re3 file from patches/*.patch

            Usage:
              LibertyCli dev patch-show <file-pattern> [--list] [--all] [--max-lines N]

            Examples:
              LibertyCli dev patch-show PlayerPed.cpp
              LibertyCli dev patch-show src/renderer/Hud.cpp --list
              LibertyCli dev patch-show Pad --list
            """);
    }

    public static void PrintCleanWorkplaceHelp()
    {
        Console.WriteLine("""
            LibertyCli dev clean-workplace — Prune old timestamped build/snapshot directories

            Usage:
              LibertyCli dev clean-workplace [--workplace DIR] [--keep N] [--dry-run]

            Removes only old timestamped build trees (windows-pcvr-builds/*,
            linux-pcvr-builds/*, liberty-city-vr-build-<timestamp>), auxiliary/<32-hex> snapshots, and
            editor-manager-runtime-<32-hex> dirs, keeping the newest N per group (default: 3).
            Never touches re3-public-*, .tools, .android-sdk, .sccache, saves, or installed apps.
            """);
    }
}
