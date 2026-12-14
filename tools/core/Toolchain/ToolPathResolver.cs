using System.Runtime.InteropServices;

namespace LibertyManager;

public enum ToolPathSource { Custom, AutoManaged, Detected, Unavailable }

public sealed record ResolvedToolPath(string DisplayPath, ToolPathSource Source, bool Exists, string Badge);

/// <summary>
/// Read-only inspection of effective tool and PCVR paths so Settings can display
/// grayed-out auto-managed or detected locations instead of blank text fields.
/// Never triggers downloads, builds, or ADB device discovery.
/// </summary>
public static class ToolPathResolver
{
    private static string Exe => OperatingSystem.IsWindows() ? ".exe" : "";

    public static ResolvedToolPath AndroidSdk(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.AndroidSdk))
        {
            var custom = SafeFullPath(settings.AndroidSdk);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        var managed = Path.Combine(SafeWorkplace(settings), ".android-sdk");
        var exists = Directory.Exists(managed);
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-download");
    }

    public static ResolvedToolPath JavaHome(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.JavaHome))
        {
            var custom = SafeFullPath(settings.JavaHome);
            return new(custom, ToolPathSource.Custom, File.Exists(Path.Combine(custom, "bin", "java" + Exe)), "Custom");
        }
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", "jdk-21.0.11+10");
        var exists = File.Exists(Path.Combine(managed, "bin", "java" + Exe));
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-download");
    }

    public static ResolvedToolPath Adb(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.Adb))
        {
            var resolved = Paths.FindExecutable(settings.Adb) ?? settings.Adb;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        var sdk = string.IsNullOrWhiteSpace(settings.AndroidSdk)
            ? Path.Combine(SafeWorkplace(settings), ".android-sdk")
            : SafeFullPath(settings.AndroidSdk);
        var sdkAdb = Path.Combine(sdk, "platform-tools", "adb" + Exe);
        if (File.Exists(sdkAdb))
            return new($"Auto-detected: {sdkAdb}", ToolPathSource.Detected, true, "Detected");
        foreach (var candidate in new[]
        {
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Android", "Sdk", "platform-tools", "adb" + Exe),
            Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "Android", "Sdk", "platform-tools", "adb" + Exe)
        })
        {
            if (File.Exists(candidate))
                return new($"Auto-detected: {candidate}", ToolPathSource.Detected, true, "Detected");
        }
        if (Paths.FindExecutable("adb") is { } pathAdb)
            return new($"Auto-detected: {pathAdb}", ToolPathSource.Detected, true, "Detected");
        return new($"Auto-managed: {sdkAdb}", ToolPathSource.AutoManaged, false, "Auto-managed");
    }

    public static ResolvedToolPath AstcEncoder(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.AstcEncoder))
        {
            var resolved = Paths.FindExecutable(settings.AstcEncoder) ?? settings.AstcEncoder;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        if (AstcTextureCache.FindEncoder(settings) is { } found)
            return new($"Auto-detected: {found}", ToolPathSource.Detected, true, "Detected");
        var os = OperatingSystem.IsWindows() ? "windows" : "linux";
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", $"astcenc-5.7.1-{os}-x64", "bin", "astcenc-sse2" + Exe);
        var exists = File.Exists(managed);
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-download");
    }

    public static ResolvedToolPath VulkanSdk(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.VulkanSdk))
        {
            var custom = SafeFullPath(settings.VulkanSdk);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        if (Environment.GetEnvironmentVariable("VULKAN_SDK") is { Length: > 0 } envSdk && Directory.Exists(envSdk))
            return new($"Auto-detected: {envSdk}", ToolPathSource.Detected, true, "Detected");
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", "vulkan-sdk-" + VulkanSdkTools.Version);
        var exists = Directory.Exists(managed);
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-download");
    }

    public static ResolvedToolPath Glslc(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.PcvrShaderCompiler))
        {
            var resolved = Paths.FindExecutable(settings.PcvrShaderCompiler) ?? settings.PcvrShaderCompiler;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        var sdk = !string.IsNullOrWhiteSpace(settings.VulkanSdk)
            ? SafeFullPath(settings.VulkanSdk)
            : Environment.GetEnvironmentVariable("VULKAN_SDK") is { Length: > 0 } envSdk && Directory.Exists(envSdk)
                ? envSdk
                : Path.Combine(SafeWorkplace(settings), ".tools", "vulkan-sdk-" + VulkanSdkTools.Version);
        var sdkGlslc = Path.Combine(sdk, OperatingSystem.IsWindows() ? "Bin" : "bin", "glslc" + Exe);
        if (File.Exists(sdkGlslc))
            return new($"Auto-detected: {sdkGlslc}", ToolPathSource.Detected, true, "Detected");
        if (Paths.FindExecutable("glslc") is { } pathGlslc)
            return new($"Auto-detected: {pathGlslc}", ToolPathSource.Detected, true, "Detected");
        return new($"Auto-managed: {sdkGlslc}", ToolPathSource.AutoManaged, false, "Auto-managed");
    }

    public static ResolvedToolPath OpenXrSource(ManagerSettings settings, GameTarget target)
    {
        var configured = target == GameTarget.LinuxPcvr ? settings.LinuxPcvrOpenXrSource : settings.PcvrOpenXrSource;
        if (!string.IsNullOrWhiteSpace(configured))
        {
            var custom = SafeFullPath(configured);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        var cacheZip = Path.Combine(SafeWorkplace(settings), ".downloads", "OpenXR-SDK-1.1.58.zip");
        var exists = File.Exists(cacheZip);
        return new($"Auto-managed: pinned OpenXR 1.1.58 cache ({Path.Combine(SafeWorkplace(settings), ".downloads")})",
            ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-download");
    }

    public static ResolvedToolPath PcvrInstallDirectory(ManagerSettings settings, GameTarget target)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var configured = linux ? settings.LinuxPcvrInstallDirectory : settings.PcvrInstallDirectory;
        if (!string.IsNullOrWhiteSpace(configured))
        {
            var custom = SafeFullPath(configured);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        var managed = Path.Combine(SafeWorkplace(settings), linux ? "linux-pcvr" : "windows-pcvr", "app");
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, Directory.Exists(managed), "Auto-managed");
    }

    public static ResolvedToolPath PcvrDataDirectory(ManagerSettings settings, GameTarget target)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var configured = linux ? settings.LinuxPcvrDataDirectory : settings.PcvrDataDirectory;
        if (!string.IsNullOrWhiteSpace(configured))
        {
            var custom = SafeFullPath(configured);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        var managed = Path.Combine(SafeWorkplace(settings), linux ? "linux-pcvr" : "windows-pcvr", "data");
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, Directory.Exists(managed), "Auto-managed");
    }

    public static ResolvedToolPath PcvrUserDirectory(ManagerSettings settings, GameTarget target)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var configured = linux ? settings.LinuxPcvrUserDirectory : settings.PcvrUserDirectory;
        if (!string.IsNullOrWhiteSpace(configured))
        {
            var custom = SafeFullPath(configured);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        var managed = Path.Combine(SafeWorkplace(settings), linux ? "linux-pcvr" : "windows-pcvr", "user");
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, Directory.Exists(managed), "Auto-managed");
    }

    public static ResolvedToolPath DesktopDependencyPrefix(ManagerSettings settings, GameTarget target)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var configured = linux ? settings.LinuxPcvrDependencyPrefix : settings.PcvrDependencyPrefix;
        if (!string.IsNullOrWhiteSpace(configured))
        {
            var custom = SafeFullPath(configured);
            return new(custom, ToolPathSource.Custom, Directory.Exists(custom), "Custom");
        }
        var repo = string.IsNullOrWhiteSpace(settings.Repository) ? ManagerSettings.FindRepository() : SafeFullPath(settings.Repository);
        var managed = Path.Combine(repo, ".cache", "desktop-deps", linux ? "linux" : "windows");
        var exists = Directory.Exists(managed);
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-built");
    }

    public static ResolvedToolPath CMake(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.CMake))
        {
            var resolved = Paths.FindExecutable(settings.CMake) ?? settings.CMake;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        if (Paths.FindExecutable("cmake") is { } pathCmake)
            return new($"Auto-detected: {pathCmake}", ToolPathSource.Detected, true, "Detected");
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", "cmake-" + Toolchain.PortableCMakeVersion, "bin", "cmake" + Exe);
        var exists = File.Exists(managed);
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, exists, exists ? "Auto-managed" : "Auto-download");
    }

    public static ResolvedToolPath Ffmpeg(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.Ffmpeg) && !settings.Ffmpeg.Equals("ffmpeg", StringComparison.OrdinalIgnoreCase))
        {
            var resolved = Paths.FindExecutable(settings.Ffmpeg) ?? settings.Ffmpeg;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        if (Paths.FindExecutable("ffmpeg") is { } found)
            return new($"Auto-detected: {found}", ToolPathSource.Detected, true, "Detected");
        if (FfmpegTools.FindCachedTool(SafeWorkplace(settings), "ffmpeg") is { } cached)
            return new($"Auto-managed: {cached}", ToolPathSource.AutoManaged, true, "Auto-managed");
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", "ffmpeg-n9.1", "bin", "ffmpeg" + Exe);
        return new($"Auto-managed: PATH or {managed}", ToolPathSource.AutoManaged, false, "Auto-download");
    }

    public static ResolvedToolPath Ffprobe(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.Ffprobe) && !settings.Ffprobe.Equals("ffprobe", StringComparison.OrdinalIgnoreCase))
        {
            var resolved = Paths.FindExecutable(settings.Ffprobe) ?? settings.Ffprobe;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        if (Paths.FindExecutable("ffprobe") is { } found)
            return new($"Auto-detected: {found}", ToolPathSource.Detected, true, "Detected");
        if (FfmpegTools.FindCachedTool(SafeWorkplace(settings), "ffprobe") is { } cached)
            return new($"Auto-managed: {cached}", ToolPathSource.AutoManaged, true, "Auto-managed");
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", "ffmpeg-n9.1", "bin", "ffprobe" + Exe);
        return new($"Auto-managed: PATH or {managed}", ToolPathSource.AutoManaged, false, "Auto-download");
    }

    public static ResolvedToolPath SevenZip(ManagerSettings settings)
    {
        if (!string.IsNullOrWhiteSpace(settings.SevenZip))
        {
            var resolved = Paths.FindExecutable(settings.SevenZip) ?? settings.SevenZip;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        if (OperatingSystem.IsWindows())
        {
            var programFiles = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "7-Zip", "7z.exe");
            if (File.Exists(programFiles))
                return new($"Auto-detected: {programFiles}", ToolPathSource.Detected, true, "Detected");
        }
        foreach (var name in OperatingSystem.IsWindows() ? new[] { "7z", "7zz", "7za" } : new[] { "7zz", "7z" })
        {
            if (Paths.FindExecutable(name) is { } found)
                return new($"Auto-detected: {found}", ToolPathSource.Detected, true, "Detected");
        }
        var bundled7z = Path.Combine(SafeWorkplace(settings), "bundled", OperatingSystem.IsWindows() ? "7za.exe" : "7zz");
        if (File.Exists(bundled7z))
            return new($"Bundled: {bundled7z}", ToolPathSource.AutoManaged, true, "Bundled");
        var rid = OperatingSystem.IsWindows() ? "win-x64" : "linux-x64";
        var managed = Path.Combine(SafeWorkplace(settings), ".tools", $"7zip-{SevenZipReleaseTools.Version}-{rid}");
        return new($"Auto-managed: {managed}", ToolPathSource.AutoManaged, Directory.Exists(managed), "Auto-managed");
    }

    public static ResolvedToolPath AuxiliaryRuntime(string configured, string[] defaultNames, string friendlyName)
    {
        if (!string.IsNullOrWhiteSpace(configured))
        {
            var resolved = Paths.FindExecutable(configured) ?? configured;
            return new(resolved, ToolPathSource.Custom, File.Exists(resolved), "Custom");
        }
        foreach (var name in defaultNames)
        {
            if (Paths.FindExecutable(name) is { } found)
                return new($"Auto-detected: {found}", ToolPathSource.Detected, true, "Detected");
        }
        return new($"Auto-detect {friendlyName} on PATH (optional)", ToolPathSource.Unavailable, false, "Optional");
    }

    private static string SafeWorkplace(ManagerSettings settings)
    {
        if (string.IsNullOrWhiteSpace(settings.Workplace))
            return ManagerSettings.DefaultWorkplace(OperatingSystem.IsWindows());
        return SafeFullPath(settings.Workplace);
    }

    private static string SafeFullPath(string path)
    {
        try { return Path.GetFullPath(path.Trim()); }
        catch { return path.Trim(); }
    }
}
