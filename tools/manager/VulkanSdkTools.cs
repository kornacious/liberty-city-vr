using System.ComponentModel;
using System.Runtime.InteropServices;

namespace LibertyManager;

internal sealed record VulkanSdkLayout(string Include, string Library, string Shader, bool Portable = false);

internal sealed class VulkanSdkTools(ManagerSettings settings, ICommandRunner runner, PrivateLog log, GameTarget target = GameTarget.WindowsPcvr)
{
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
