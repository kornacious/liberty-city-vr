using System.ComponentModel;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace LibertyManager;

internal sealed record VulkanSdkLayout(string Include, string Library, string Shader, bool Portable = false);

internal sealed partial class VulkanSdkTools(ManagerSettings settings, ICommandRunner runner, PrivateLog log, GameTarget target = GameTarget.WindowsPcvr)
{
    [GeneratedRegex(@"VKAPI_ATTR\s+[^\r\n;]*?\s+VKAPI_CALL\s+(vk[A-Za-z0-9_]+)\s*\(", RegexOptions.CultureInvariant)]
    private static partial Regex VulkanExportPattern();

    internal const string Version = "1.4.363.1";
    private const string WindowsArchive = "vulkansdk-windows-X64-" + Version + ".exe";
    private const string LinuxArchive = "vulkansdk-linux-x86_64-" + Version + ".tar.xz";
    private const string WindowsUrl = "https://sdk.lunarg.com/sdk/download/" + Version + "/windows/" + WindowsArchive;
    private const string LinuxUrl = "https://sdk.lunarg.com/sdk/download/" + Version + "/linux/" + LinuxArchive;
    private const string WindowsHash = "C02932BD9A968B22D404536108ADAACAC908C081CD6B0113F5BFEFC523DD0A6A";
    private const string LinuxHash = "B7867D8CA658563813AF666F34B93DB87F1B1C7D9D69D97E924C210C7BA33EB8";

    private bool Linux => target == GameTarget.LinuxPcvr;
    private string Archive => Linux ? LinuxArchive : WindowsArchive;
    private string Url => Linux ? LinuxUrl : WindowsUrl;
    private string Hash => Linux ? LinuxHash : WindowsHash;
    internal string Cache => Paths.Child(settings.Workplace, ".tools/vulkan-sdk-" + Version);
    internal string CrossWindowsCache => Paths.Child(settings.Workplace, ".tools/vulkan-win-x64");

    internal static string[] ParseVulkanExports(string vulkanCoreHeader, string? vulkanWin32Header = null)
    {
        var exports = new SortedSet<string>(StringComparer.Ordinal);
        foreach (var header in new[] { vulkanCoreHeader, vulkanWin32Header })
        {
            if (string.IsNullOrWhiteSpace(header) || !File.Exists(header)) continue;
            foreach (Match match in VulkanExportPattern().Matches(File.ReadAllText(header)))
                exports.Add(match.Groups[1].Value);
        }
        if (!exports.Contains("vkCreateInstance") || !exports.Contains("vkGetInstanceProcAddr"))
            throw new InvalidDataException("Vulkan headers did not contain expected core API declarations: " + vulkanCoreHeader);
        return [.. exports];
    }

    internal static (string Include, string Library)? InspectWindowsHeadersAndLibrary(string? root)
    {
        if (string.IsNullOrWhiteSpace(root) || !Directory.Exists(root)) return null;
        var fullRoot = Path.GetFullPath(root);
        Paths.NoLinks(fullRoot);
        var include = Path.Combine(fullRoot, "Include");
        if (!File.Exists(Path.Combine(include, "vulkan", "vulkan.h"))) return null;
        var library = new[] { Path.Combine(fullRoot, "Lib", "vulkan-1.lib"), Path.Combine(fullRoot, "vulkan-1.lib") }
            .FirstOrDefault(File.Exists);
        return library is null ? null : (Path.GetFullPath(include), Path.GetFullPath(library));
    }

    private static string? FindSystemLinuxVulkanIncludeDir() =>
        new[] { "/usr/include", "/usr/local/include" }
            .FirstOrDefault(dir => File.Exists(Path.Combine(dir, "vulkan", "vulkan.h")) &&
                                   File.Exists(Path.Combine(dir, "vulkan", "vulkan_core.h")));

    internal static string? FindDlltool(LlvmMingwLayout? mingw)
    {
        if (mingw is not null)
        {
            foreach (var name in new[] { "llvm-dlltool", "x86_64-w64-mingw32-dlltool" })
            {
                var candidate = Path.Combine(mingw.BinDirectory, name);
                if (File.Exists(candidate)) return Path.GetFullPath(candidate);
            }
        }
        return Paths.FindExecutable("llvm-dlltool") ?? Paths.FindExecutable("x86_64-w64-mingw32-dlltool");
    }

    private static void CopyHeaderSubtree(string sourceDir, string destinationDir, CancellationToken token)
    {
        Directory.CreateDirectory(destinationDir);
        foreach (var entry in Directory.EnumerateFileSystemEntries(sourceDir))
        {
            token.ThrowIfCancellationRequested();
            var targetPath = Path.Combine(destinationDir, Path.GetFileName(entry));
            if (Directory.Exists(entry))
                CopyHeaderSubtree(entry, targetPath, token);
            else
                File.Copy(entry, targetPath, overwrite: true);
        }
    }

    private static string ComputeHeadersHash(string coreHeader, string? win32Header)
    {
        using var hash = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        foreach (var path in new[] { coreHeader, win32Header })
        {
            if (string.IsNullOrWhiteSpace(path) || !File.Exists(path)) continue;
            hash.AppendData(Encoding.UTF8.GetBytes(Path.GetFileName(path) + "\n"));
            hash.AppendData(File.ReadAllBytes(path));
        }
        return Convert.ToHexString(hash.GetHashAndReset());
    }

    internal async Task<VulkanSdkLayout> ResolveForCrossWindows(LlvmMingwLayout mingw, CancellationToken token, bool checkEnvironment = true)
    {
        token.ThrowIfCancellationRequested();
        var shaderOverride = ResolveShaderOverride();

        // Allow an explicit Windows Vulkan SDK directory when paired with a working Linux host glslc.
        if (!string.IsNullOrWhiteSpace(settings.VulkanSdk) && InspectWindowsHeadersAndLibrary(settings.VulkanSdk) is { } explicitWin)
        {
            var hostShader = shaderOverride ?? Paths.FindExecutable("glslc");
            if (hostShader is null || !await Works(hostShader, token))
            {
                var linuxSdk = await new VulkanSdkTools(settings with { VulkanSdk = "" }, runner, log, GameTarget.LinuxPcvr)
                    .Resolve(token, checkEnvironment);
                hostShader = linuxSdk.Shader;
            }
            return new(explicitWin.Include, explicitWin.Library, Path.GetFullPath(hostShader), Portable: false);
        }

        string sourceInclude;
        string shader;
        bool portable;

        if (!string.IsNullOrWhiteSpace(settings.VulkanSdk))
        {
            var configured = InspectDirectory(settings.VulkanSdk, shaderOverride, linux: true);
            if (configured is null || !await Works(configured.Shader, token))
                throw new IOException("Configured Vulkan SDK is missing Vulkan headers, loader library or glslc. Fix Vulkan SDK in Settings or clear it to use the portable Vulkan SDK.");
            sourceInclude = configured.Include;
            shader = configured.Shader;
            portable = false;
        }
        else if (checkEnvironment && Environment.GetEnvironmentVariable("VULKAN_SDK") is { Length: > 0 } envSdk &&
                 InspectDirectory(envSdk, shaderOverride, linux: true) is { } fromEnv &&
                 await Works(fromEnv.Shader, token))
        {
            sourceInclude = fromEnv.Include;
            shader = fromEnv.Shader;
            portable = false;
        }
        else if (checkEnvironment && FindSystemLinuxVulkanIncludeDir() is { } sysInclude &&
                 (shaderOverride ?? Paths.FindExecutable("glslc")) is { } sysShader &&
                 await Works(sysShader, token))
        {
            sourceInclude = sysInclude;
            shader = Path.GetFullPath(sysShader);
            portable = false;
        }
        else
        {
            var linuxTools = new VulkanSdkTools(settings, runner, log, GameTarget.LinuxPcvr);
            var linuxSdk = await linuxTools.Resolve(token, checkEnvironment);
            sourceInclude = string.IsNullOrWhiteSpace(linuxSdk.Include)
                ? FindSystemLinuxVulkanIncludeDir() ?? throw new IOException("Could not locate Vulkan headers for Windows cross-compilation.")
                : linuxSdk.Include;
            shader = linuxSdk.Shader;
            portable = linuxSdk.Portable;
        }

        var coreHeader = Path.Combine(sourceInclude, "vulkan", "vulkan_core.h");
        if (!File.Exists(coreHeader))
            throw new IOException("Vulkan core header was not found: " + coreHeader);
        var win32Header = Path.Combine(sourceInclude, "vulkan", "vulkan_win32.h");
        if (!File.Exists(win32Header)) win32Header = null;

        var sourceHash = ComputeHeadersHash(coreHeader, win32Header);
        var stagedInclude = Path.Combine(CrossWindowsCache, "include");
        var stagedLib = Path.Combine(CrossWindowsCache, "lib", "libvulkan-1.dll.a");
        var stampPath = Path.Combine(CrossWindowsCache, ".source-hash");
        if (File.Exists(Path.Combine(stagedInclude, "vulkan", "vulkan.h")) &&
            File.Exists(stagedLib) &&
            File.Exists(stampPath) &&
            File.ReadAllText(stampPath).Trim().Equals(sourceHash, StringComparison.OrdinalIgnoreCase))
        {
            log.Write($"Using cached cross-build Windows Vulkan import library at {CrossWindowsCache}.");
            return new(Path.GetFullPath(stagedInclude), Path.GetFullPath(stagedLib), shader, portable);
        }

        var dlltool = FindDlltool(mingw)
            ?? throw new IOException("llvm-dlltool was not found in llvm-mingw or PATH to generate libvulkan-1.dll.a for Windows cross-compilation.");

        var stage = Paths.Child(settings.Workplace, ".tools/.vulkan-win-x64-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        try
        {
            var stageInclude = Path.Combine(stage, "include");
            CopyHeaderSubtree(Path.Combine(sourceInclude, "vulkan"), Path.Combine(stageInclude, "vulkan"), token);
            var vkVideo = Path.Combine(sourceInclude, "vk_video");
            if (Directory.Exists(vkVideo))
                CopyHeaderSubtree(vkVideo, Path.Combine(stageInclude, "vk_video"), token);

            var exports = ParseVulkanExports(coreHeader, win32Header);
            var defPath = Path.Combine(stage, "vulkan-1.def");
            File.WriteAllText(defPath, "LIBRARY vulkan-1.dll\nEXPORTS\n" + string.Join('\n', exports) + "\n", Encoding.ASCII);

            var stageLibDir = Path.Combine(stage, "lib");
            Directory.CreateDirectory(stageLibDir);
            var stageLib = Path.Combine(stageLibDir, "libvulkan-1.dll.a");
            log.Write($"Generating Windows x64 Vulkan import library ({exports.Length} exports) with {Path.GetFileName(dlltool)}...");
            await runner.Run(dlltool, ["-m", "i386:x86-64", "-d", defPath, "-l", stageLib], showOutput: false, token: token);
            if (!File.Exists(stageLib) || new FileInfo(stageLib).Length == 0)
                throw new IOException("Failed to generate Windows x64 libvulkan-1.dll.a import library.");

            File.WriteAllText(Path.Combine(stage, ".source-hash"), sourceHash + "\n", Encoding.ASCII);

            token.ThrowIfCancellationRequested();
            var previous = Paths.Child(settings.Workplace, ".tools/.vulkan-win-x64-prev-" + Guid.NewGuid().ToString("N"));
            if (Directory.Exists(CrossWindowsCache)) Directory.Move(CrossWindowsCache, previous);
            try
            {
                Directory.Move(stage, CrossWindowsCache);
                if (Directory.Exists(previous)) Directory.Delete(previous, recursive: true);
            }
            catch
            {
                if (Directory.Exists(previous) && !Directory.Exists(CrossWindowsCache)) Directory.Move(previous, CrossWindowsCache);
                throw;
            }
        }
        finally
        {
            if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true);
        }

        log.Write($"Prepared cross-build Windows Vulkan headers and libvulkan-1.dll.a at {CrossWindowsCache}.");
        return new(Path.GetFullPath(stagedInclude), Path.GetFullPath(stagedLib), shader, portable);
    }

    internal static VulkanSdkLayout? InspectDirectory(string root, string? shaderOverride, bool linux, bool verifyInternalLinks = false)
    {
        if (string.IsNullOrWhiteSpace(root) || !Directory.Exists(root)) return null;
        var fullRoot = Path.GetFullPath(root);
        Paths.NoLinks(fullRoot);
        IEnumerable<string> candidates = linux
            ? [fullRoot, Path.Combine(fullRoot, "x86_64"), Path.Combine(fullRoot, Version, "x86_64")]
            : [fullRoot];
        foreach (var candidate in candidates)
        {
            if (!Directory.Exists(candidate)) continue;
            var include = Path.Combine(candidate, linux ? "include" : "Include");
            if (!File.Exists(Path.Combine(include, "vulkan", "vulkan.h"))) continue;
            var library = linux
                ? new[] { Path.Combine(candidate, "lib", "libvulkan.so"), Path.Combine(candidate, "lib", "libvulkan.so.1") }.FirstOrDefault(File.Exists)
                : new[] { Path.Combine(candidate, "Lib", "vulkan-1.lib"), Path.Combine(candidate, "vulkan-1.lib") }.FirstOrDefault(File.Exists);
            if (library is null) continue;
            if (verifyInternalLinks)
            {
                var info = new FileInfo(library);
                var resolved = info.ResolveLinkTarget(true)?.FullName ?? info.FullName;
                if (!Paths.Within(candidate, resolved)) throw new InvalidDataException("Portable Vulkan SDK library link escapes its directory.");
                Paths.NoLinks(resolved);
            }
            var shader = string.IsNullOrWhiteSpace(shaderOverride)
                ? Path.Combine(candidate, linux ? "bin" : "Bin", linux ? "glslc" : "glslc.exe")
                : shaderOverride;
            if (!File.Exists(shader)) continue;
            return new(Path.GetFullPath(include), Path.GetFullPath(library), Path.GetFullPath(shader));
        }
        return null;
    }

    private async Task<bool> Works(string shader, CancellationToken token)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(15));
        try
        {
            return (await runner.Run(shader, ["--version"], showOutput: false, check: false, token: timeout.Token)).ExitCode == 0;
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested) { return false; }
        catch (Exception error) when (error is IOException or Win32Exception or UnauthorizedAccessException) { return false; }
    }

    private string? ResolveShaderOverride()
    {
        if (string.IsNullOrWhiteSpace(settings.PcvrShaderCompiler)) return null;
        return Paths.FindExecutable(settings.PcvrShaderCompiler)
            ?? throw new IOException("Configured PCVR glslc executable was not found. Fix it in Settings or clear it to use the Vulkan SDK.");
    }

    private async Task<bool> HasSystemLinuxVulkan(CancellationToken token)
    {
        if (Paths.FindExecutable("pkg-config") is { } pkgConfig)
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(10));
            try
            {
                if ((await runner.Run(pkgConfig, ["--exists", "vulkan"], showOutput: false, check: false, token: timeout.Token)).ExitCode == 0)
                    return true;
            }
            catch (OperationCanceledException) when (!token.IsCancellationRequested) { }
            catch (Exception error) when (error is IOException or Win32Exception or UnauthorizedAccessException) { }
        }
        var hasHeaders = new[] { "/usr/include/vulkan/vulkan.h", "/usr/local/include/vulkan/vulkan.h" }.Any(File.Exists);
        var hasLibrary = new[]
        {
            "/usr/lib/libvulkan.so", "/usr/lib64/libvulkan.so",
            "/usr/lib/x86_64-linux-gnu/libvulkan.so", "/usr/local/lib/libvulkan.so", "/usr/local/lib64/libvulkan.so"
        }.Any(File.Exists);
        return hasHeaders && hasLibrary;
    }

    private async Task<VulkanSdkLayout?> FindExisting(CancellationToken token, bool checkEnvironment = true)
    {
        token.ThrowIfCancellationRequested();
        var shaderOverride = ResolveShaderOverride();
        if (!string.IsNullOrWhiteSpace(settings.VulkanSdk))
        {
            var configured = InspectDirectory(settings.VulkanSdk, shaderOverride, Linux);
            if (configured is not null && await Works(configured.Shader, token))
                return configured;
            throw new IOException(
                "Configured Vulkan SDK is missing Vulkan headers, loader library or glslc. Fix Vulkan SDK in Settings or clear it to use the portable Vulkan SDK.");
        }
        if (checkEnvironment && Environment.GetEnvironmentVariable("VULKAN_SDK") is { Length: > 0 } envSdk)
        {
            var fromEnv = InspectDirectory(envSdk, shaderOverride, Linux);
            if (fromEnv is not null && await Works(fromEnv.Shader, token))
                return fromEnv;
        }
        if (Linux)
        {
            var systemShader = shaderOverride ?? Paths.FindExecutable("glslc");
            if (systemShader is not null && await HasSystemLinuxVulkan(token) && await Works(systemShader, token))
                return new("", "", Path.GetFullPath(systemShader));
        }
        var cached = InspectDirectory(Cache, shaderOverride, Linux, verifyInternalLinks: true);
        if (cached is not null && await Works(cached.Shader, token))
            return cached with { Portable = true };
        return null;
    }

    private void RequirePackage()
    {
        if (RuntimeInformation.ProcessArchitecture != Architecture.X64)
            throw new PlatformNotSupportedException("Automatic portable Vulkan SDK downloads support x64. Install a native Vulkan SDK and configure its directory in Settings.");
        var cachedArchive = Paths.Child(settings.Workplace, ".downloads/" + Archive);
        if (!settings.AllowToolDownloads && !File.Exists(cachedArchive))
            throw new IOException("Install a Vulkan SDK and select its directory in Settings (or set VULKAN_SDK), or enable pinned build-tool downloads in Settings.");
        if (Linux && (Paths.FindExecutable("tar") is null || Paths.FindExecutable("xz") is null))
            throw new IOException("Install tar and xz to unpack the portable Vulkan SDK, or install your distribution's Vulkan headers, loader and glslc packages.");
    }

    public async Task<bool> Check(CancellationToken token, bool checkEnvironment = true)
    {
        if (await FindExisting(token, checkEnvironment) is not null) return true;
        RequirePackage();
        return false;
    }

    public async Task<VulkanSdkLayout> Resolve(CancellationToken token, bool checkEnvironment = true)
    {
        if (await FindExisting(token, checkEnvironment) is { } existing)
        {
            if (existing.Portable) log.Write($"Using cached portable Vulkan SDK {Version} at {Cache}.");
            return existing;
        }
        RequirePackage();
        var archive = await new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log)
            .Download(Url, Archive, Hash, token);
        var stage = Paths.Child(settings.Workplace, ".tools/.vulkan-sdk-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        try
        {
            string unpacked;
            if (Linux)
            {
                log.Write($"Extracting portable Vulkan SDK {Version}...");
                await runner.Run(Paths.FindExecutable("tar")!, ["-xJf", archive, "-C", stage], token: token);
                unpacked = Paths.Child(stage, Version + "/x86_64");
            }
            else
            {
                unpacked = Paths.Child(stage, "sdk");
                log.Write($"Extracting portable Vulkan SDK {Version} (core headers, library and glslc)...");
                await runner.Run(archive,
                    ["--root", unpacked, "--accept-licenses", "--default-answer", "--confirm-command", "install", "com.lunarg.vulkan.core", "copy_only=1"],
                    showOutput: false, token: token);
            }
            var shaderOverride = ResolveShaderOverride();
            var staged = InspectDirectory(unpacked, shaderOverride, Linux, verifyInternalLinks: true);
            if (staged is null || !await Works(staged.Shader, token))
                throw new IOException("The downloaded portable Vulkan SDK is incomplete or its glslc could not start on this computer.");
            token.ThrowIfCancellationRequested();
            var previous = Paths.Child(stage, "previous");
            if (Directory.Exists(Cache)) Directory.Move(Cache, previous);
            try { Directory.Move(unpacked, Cache); }
            catch
            {
                if (Directory.Exists(previous)) Directory.Move(previous, Cache);
                throw;
            }
        }
        finally
        {
            if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true);
        }
        var installed = InspectDirectory(Cache, ResolveShaderOverride(), Linux, verifyInternalLinks: true)
            ?? throw new IOException("Portable Vulkan SDK installation could not be verified.");
        log.Write($"Using portable Vulkan SDK {Version} at {Cache}.");
        return installed with { Portable = true };
    }
}
