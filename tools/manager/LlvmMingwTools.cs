using System.Runtime.InteropServices;

namespace LibertyManager;

internal sealed record LlvmMingwLayout(string Root, bool Portable = false)
{
    public string BinDirectory => Path.Combine(Root, "bin");
}

internal sealed class LlvmMingwTools(ManagerSettings settings, ICommandRunner runner, PrivateLog log)
{
    internal const string Version = "20261202";
    internal const string WindowsArchive = "llvm-mingw-" + Version + "-ucrt-x86_64.zip";
    internal const string LinuxArchive = "llvm-mingw-" + Version + "-ucrt-ubuntu-22.04-x86_64.tar.xz";
    private const string BaseUrl = "https://github.com/mstorsjo/llvm-mingw/releases/download/" + Version + "/";
    private const string WindowsUrl = BaseUrl + WindowsArchive;
    private const string LinuxUrl = BaseUrl + LinuxArchive;
    private const string WindowsHash = "89853CEEAE5863C9E69B13576D0DA910B586AFF5B250A3A4C2951CD71B497158";
    private const string LinuxHash = "A6E2251B0E80035795726AFE6B8F5BE7C095826FF28434188CE18C4B82F0802B";

    private static bool HostLinux => OperatingSystem.IsLinux();
    private static string Exe => HostLinux ? "" : ".exe";
    private static string Archive => HostLinux ? LinuxArchive : WindowsArchive;
    private static string Url => HostLinux ? LinuxUrl : WindowsUrl;
    private static string Hash => HostLinux ? LinuxHash : WindowsHash;

    private static readonly string[] RequiredBinaries =
    [
        "x86_64-w64-mingw32-clang",
        "x86_64-w64-mingw32-clang++",
        "x86_64-w64-mingw32-windres",
        "llvm-ar",
        "ld.lld"
    ];

    internal string Cache => Paths.Child(settings.Workplace, ".tools/llvm-mingw-" + Version);

    internal static LlvmMingwLayout? InspectDirectory(string? root, bool portable = false)
    {
        if (string.IsNullOrWhiteSpace(root) || !Directory.Exists(root)) return null;
        var fullRoot = Path.GetFullPath(root);
        Paths.NoLinks(fullRoot);
        var bin = Path.Combine(fullRoot, "bin");
        if (!Directory.Exists(bin)) return null;
        if (!RequiredBinaries.All(tool => File.Exists(Path.Combine(bin, tool + Exe)))) return null;
        return new(fullRoot, portable);
    }

    internal static string[] CMakeArguments(string overlayRoot, LlvmMingwLayout layout)
    {
        var toolchain = Path.Combine(overlayRoot, "cmake", "llvm-mingw-x64.cmake");
        if (!File.Exists(toolchain))
            toolchain = Path.Combine(overlayRoot, "overlay", "cmake", "llvm-mingw-x64.cmake");
        if (!File.Exists(toolchain))
            throw new IOException("Missing llvm-mingw CMake toolchain file: " + toolchain);
        return
        [
            "-DCMAKE_TOOLCHAIN_FILE=" + toolchain.Replace('\\', '/'),
            "-DLLVM_MINGW_ROOT=" + layout.Root.Replace('\\', '/')
        ];
    }

    private LlvmMingwLayout? FindExisting(bool checkEnvironment)
    {
        if (checkEnvironment && Environment.GetEnvironmentVariable("LLVM_MINGW_ROOT") is { Length: > 0 } envRoot)
        {
            if (InspectDirectory(envRoot) is { } fromEnv) return fromEnv;
            throw new IOException("LLVM_MINGW_ROOT does not contain a complete llvm-mingw x64 UCRT toolchain. Fix or unset LLVM_MINGW_ROOT.");
        }
        if (InspectDirectory(Cache, portable: true) is { } cached)
            return cached;
        if (checkEnvironment && Paths.FindExecutable("x86_64-w64-mingw32-clang++") is { } onPath)
        {
            var bin = Path.GetDirectoryName(Path.GetFullPath(onPath));
            var parent = bin is null ? null : Directory.GetParent(bin)?.FullName;
            if (InspectDirectory(parent) is { } fromPath) return fromPath;
        }
        return null;
    }

    private void RequirePackage()
    {
        if (RuntimeInformation.ProcessArchitecture != Architecture.X64 || (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux()))
            throw new PlatformNotSupportedException("Automatic portable llvm-mingw downloads support Windows and Linux x64.");
        var cachedArchive = Paths.Child(settings.Workplace, ".downloads/" + Archive);
        if (!settings.AllowToolDownloads && !File.Exists(cachedArchive))
            throw new IOException("An llvm-mingw x64 UCRT toolchain is required (set LLVM_MINGW_ROOT, add it to PATH, or enable pinned build-tool downloads in Settings).");
        if (HostLinux && (Paths.FindExecutable("tar") is null || Paths.FindExecutable("xz") is null))
            throw new IOException("Install tar and xz to unpack the portable llvm-mingw toolchain.");
    }

    public bool Check(bool checkEnvironment = true)
    {
        if (FindExisting(checkEnvironment) is not null) return true;
        RequirePackage();
        return false;
    }

    public async Task<LlvmMingwLayout> Resolve(CancellationToken token, bool checkEnvironment = true)
    {
        token.ThrowIfCancellationRequested();
        if (FindExisting(checkEnvironment) is { } existing)
        {
            if (existing.Portable) log.Write($"Using cached portable llvm-mingw {Version} at {Cache}.");
            return existing;
        }
        RequirePackage();
        var archive = await new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log)
            .Download(Url, Archive, Hash, token);
        var stage = Paths.Child(settings.Workplace, ".tools/.llvm-mingw-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        try
        {
            log.Write($"Extracting portable llvm-mingw {Version} (UCRT x64)...");
            if (HostLinux)
                await runner.Run(Paths.FindExecutable("tar")!, ["-xJf", archive, "-C", stage], token: token);
            else
                Toolchain.ExtractZip(archive, stage, token);
            var unpacked = Directory.EnumerateDirectories(stage).SingleOrDefault(d => InspectDirectory(d) is not null)
                ?? (InspectDirectory(stage) is not null ? stage : null)
                ?? throw new InvalidDataException("The downloaded portable llvm-mingw archive is incomplete.");
            token.ThrowIfCancellationRequested();
            var previous = Paths.Child(settings.Workplace, ".tools/.llvm-mingw-prev-" + Guid.NewGuid().ToString("N"));
            if (Directory.Exists(Cache)) Directory.Move(Cache, previous);
            try
            {
                Directory.Move(unpacked, Cache);
                if (Directory.Exists(previous)) Directory.Delete(previous, recursive: true);
            }
            catch
            {
                if (Directory.Exists(previous) && !Directory.Exists(Cache)) Directory.Move(previous, Cache);
                throw;
            }
        }
        finally
        {
            if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true);
        }
        var installed = InspectDirectory(Cache, portable: true)
            ?? throw new IOException("Portable llvm-mingw installation could not be verified.");
        log.Write($"Using portable llvm-mingw {Version} at {Cache}.");
        return installed;
    }
}
