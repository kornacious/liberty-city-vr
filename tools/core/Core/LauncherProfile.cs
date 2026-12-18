using System.Reflection;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public enum LauncherMode
{
    Full = 0,
    PcvrPortable = 1,
    StandaloneHeadset = 2,
    Installed = 3
}

public sealed record LauncherProfile
{
    public const string FileName = "launcher-profile.json";

    public string Mode { get; init; } = nameof(LauncherMode.Full);
    public string? InstallRoot { get; init; }
    public string? Target { get; init; }
    public string? InitialTarget { get; init; }
    public string? Workplace { get; init; }
    public string? Repository { get; init; }
    public string? InstalledTag { get; init; }
    public string? ToolsDirectory { get; init; }
    public string? PortFilesDirectory { get; init; }
    public string? PcvrRoot { get; init; }
    public string? StandaloneRoot { get; init; }
}

public sealed record StandaloneWorkspacePaths(
    string Root,
    string Re3Directory,
    string SourceDirectory,
    string BuildDirectory,
    string ApksDirectory,
    string StagingDirectory)
{
    public static StandaloneWorkspacePaths FromRoot(string standaloneRoot)
    {
        var root = Path.GetFullPath(standaloneRoot);
        return new(
            Root: root,
            Re3Directory: Paths.Child(root, "re3"),
            SourceDirectory: Paths.Child(root, "source"),
            BuildDirectory: Paths.Child(root, "build"),
            ApksDirectory: Paths.Child(root, "apks"),
            StagingDirectory: Paths.Child(root, "staging"));
    }
}

public sealed record ResolvedLauncherProfile(
    LauncherMode Mode,
    string? ProfilePath,
    string BaseDirectory,
    string? InstallRoot,
    GameTarget DesktopTarget,
    string? Workplace,
    string? Repository,
    string? InstalledTag,
    string? ToolsDirectory,
    string? PortFilesDirectory,
    string? InitialTarget = null,
    string? PcvrRoot = null,
    string? StandaloneRoot = null)
{
    public bool IsFull => Mode == LauncherMode.Full;
    public bool IsPcvrPortable => Mode == LauncherMode.PcvrPortable;
    public bool IsStandaloneHeadset => Mode == LauncherMode.StandaloneHeadset;
    public bool IsInstalled => Mode == LauncherMode.Installed;
    public bool IsReleaseManaged => Mode is LauncherMode.Installed or LauncherMode.PcvrPortable or LauncherMode.StandaloneHeadset;

    public string? EffectivePcvrRoot => Mode switch
    {
        LauncherMode.Installed when !string.IsNullOrWhiteSpace(PcvrRoot) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(PcvrRoot)),
        LauncherMode.Installed when !string.IsNullOrWhiteSpace(InstallRoot) => Paths.Child(InstallRoot, "pcvr"),
        LauncherMode.PcvrPortable when !string.IsNullOrWhiteSpace(InstallRoot) => Path.TrimEndingDirectorySeparator(Path.GetFullPath(InstallRoot)),
        _ => null
    };

    public string? EffectiveStandaloneRoot =>
        IsInstalled && !string.IsNullOrWhiteSpace(StandaloneRoot)
            ? Path.TrimEndingDirectorySeparator(Path.GetFullPath(StandaloneRoot))
            : IsInstalled && !string.IsNullOrWhiteSpace(InstallRoot)
                ? Paths.Child(InstallRoot, "standalone")
                : null;

    public PcvrPaths? PortablePcvrPaths => Mode switch
    {
        LauncherMode.PcvrPortable when !string.IsNullOrWhiteSpace(InstallRoot)
            => new PcvrPaths(
                Paths.Child(InstallRoot, "app"),
                Paths.Child(InstallRoot, "data"),
                Paths.Child(InstallRoot, "user"),
                DesktopTarget),
        LauncherMode.Installed when EffectivePcvrRoot is { } pcvrRoot
            => new PcvrPaths(
                Paths.Child(pcvrRoot, "app"),
                Paths.Child(pcvrRoot, "data"),
                Paths.Child(pcvrRoot, "user"),
                DesktopTarget),
        _ => null
    };

    public StandaloneWorkspacePaths? StandalonePaths =>
        EffectiveStandaloneRoot is { } standaloneRoot
            ? StandaloneWorkspacePaths.FromRoot(standaloneRoot)
            : null;

    public string? IsolatedSettingsDirectory => Mode switch
    {
        LauncherMode.Installed when !string.IsNullOrWhiteSpace(BaseDirectory)
            => Paths.Child(BaseDirectory, "config"),
        LauncherMode.PcvrPortable when !string.IsNullOrWhiteSpace(InstallRoot)
            => Paths.Child(InstallRoot, "user/configs/launcher"),
        LauncherMode.StandaloneHeadset when !string.IsNullOrWhiteSpace(BaseDirectory)
            => Paths.Child(BaseDirectory, "config"),
        _ => null
    };

    public string? IsolatedLogsDirectory => Mode switch
    {
        LauncherMode.Installed when !string.IsNullOrWhiteSpace(BaseDirectory)
            => Paths.Child(BaseDirectory, "logs"),
        LauncherMode.PcvrPortable when !string.IsNullOrWhiteSpace(InstallRoot)
            => Paths.Child(InstallRoot, "user/logs/launcher"),
        LauncherMode.StandaloneHeadset when !string.IsNullOrWhiteSpace(BaseDirectory)
            => Paths.Child(BaseDirectory, "logs"),
        _ => null
    };

    public GameTarget PreferredInitialTarget =>
        InitialTarget?.Trim().ToLowerInvariant() switch
        {
            "quest" or "standalone" or "standaloneheadset" => GameTarget.Quest,
            "windowspcvr" or "windows" or "linuxpcvr" or "linux" or "pcvr" => DesktopTarget,
            _ => DesktopTarget
        };

    public string? FindBundledTool(string fileName)
    {
        if (string.IsNullOrWhiteSpace(ToolsDirectory) || !Directory.Exists(ToolsDirectory))
            return null;
        var candidate = Paths.Child(ToolsDirectory, fileName);
        return File.Exists(candidate) ? candidate : null;
    }

    public string? FindBundledXboxConverter() =>
        FindBundledTool(DesktopTarget == GameTarget.LinuxPcvr ? "xbox-convert" : "xbox-convert.exe");

    public string? FindBundledSevenZip() =>
        FindBundledTool(DesktopTarget == GameTarget.LinuxPcvr ? "7zz" : "7za.exe");
}

public static class LauncherProfiles
{
    private static readonly JsonSerializerOptions JsonOptions = new()
    {
        WriteIndented = true,
        PropertyNameCaseInsensitive = true
    };

    public static string GetEmbeddedBuildVersion()
    {
        var raw = typeof(LauncherProfiles).Assembly
            .GetCustomAttributes<AssemblyMetadataAttribute>()
            .FirstOrDefault(a => string.Equals(a.Key, "LibertyVersion", StringComparison.OrdinalIgnoreCase))
            ?.Value;
        var clean = string.IsNullOrWhiteSpace(raw) ? "0.9.15" : raw.Trim();
        return clean.StartsWith('v') || clean.StartsWith('V') ? clean : "v" + clean;
    }

    public static string GetEmbeddedLauncherVersion()
    {
        var raw = typeof(LauncherProfiles).Assembly
            .GetCustomAttributes<AssemblyMetadataAttribute>()
            .FirstOrDefault(a => string.Equals(a.Key, "LauncherVersion", StringComparison.OrdinalIgnoreCase))
            ?.Value;
        return ReleaseUpdateChecker.FormatLauncherDisplayVersion(string.IsNullOrWhiteSpace(raw) ? "1.2.0" : raw);
    }

    public static string GetEmbeddedLauncherTag()
    {
        var raw = typeof(LauncherProfiles).Assembly
            .GetCustomAttributes<AssemblyMetadataAttribute>()
            .FirstOrDefault(a => string.Equals(a.Key, "LauncherVersion", StringComparison.OrdinalIgnoreCase))
            ?.Value;
        return ReleaseUpdateChecker.FormatLauncherTag(string.IsNullOrWhiteSpace(raw) ? "1.2.0" : raw);
    }

    public static LauncherMode ParseMode(string? text)
    {
        if (string.IsNullOrWhiteSpace(text)) return LauncherMode.Full;
        return text.Trim().ToLowerInvariant() switch
        {
            "installed" or "universal" or "release" => LauncherMode.Installed,
            "pcvrportable" or "pcvr-portable" or "pcvr-lite" or "pcvr" => LauncherMode.PcvrPortable,
            "standaloneheadset" or "standalone-headset" or "standalone" or "headset" => LauncherMode.StandaloneHeadset,
            "full" or "repo" or "dev" => LauncherMode.Full,
            _ => LauncherMode.Full
        };
    }

    public static ResolvedLauncherProfile Load(
        string? baseDirectory = null,
        string? explicitProfilePath = null,
        string? modeOverride = null,
        string? installRootOverride = null)
    {
        var baseDir = Path.GetFullPath(string.IsNullOrWhiteSpace(baseDirectory) ? AppContext.BaseDirectory : baseDirectory);
        var profilePath = !string.IsNullOrWhiteSpace(explicitProfilePath)
            ? Path.GetFullPath(explicitProfilePath)
            : Path.Combine(baseDir, LauncherProfile.FileName);

        LauncherProfile? raw = null;
        string? resolvedProfilePath = null;
        if (File.Exists(profilePath))
        {
            try
            {
                Paths.NoLinks(profilePath);
                raw = JsonSerializer.Deserialize<LauncherProfile>(File.ReadAllText(profilePath), JsonOptions);
                resolvedProfilePath = profilePath;
            }
            catch (Exception ex) when (ex is IOException or JsonException or InvalidDataException or UnauthorizedAccessException)
            {
                raw = null;
            }
        }

        var profileDir = resolvedProfilePath is not null ? (Path.GetDirectoryName(resolvedProfilePath) ?? baseDir) : baseDir;
        var mode = !string.IsNullOrWhiteSpace(modeOverride)
            ? ParseMode(modeOverride)
            : ParseMode(raw?.Mode);

        var desktopTarget = raw?.Target?.Trim().ToLowerInvariant() switch
        {
            "windowspcvr" or "windows" => GameTarget.WindowsPcvr,
            "linuxpcvr" or "linux" => GameTarget.LinuxPcvr,
            _ => PcvrWorkflow.HostTarget
        };

        string? ResolveOptional(string? value)
        {
            if (string.IsNullOrWhiteSpace(value)) return null;
            return Path.GetFullPath(value.Trim(), profileDir);
        }

        var installRoot = !string.IsNullOrWhiteSpace(installRootOverride)
            ? Path.GetFullPath(installRootOverride.Trim())
            : ResolveOptional(raw?.InstallRoot);
        if (mode == LauncherMode.PcvrPortable && string.IsNullOrWhiteSpace(installRoot))
        {
            // Fall back to parent folder if launcher sits in <InstallRoot>/launcher
            var parent = Directory.GetParent(profileDir)?.FullName;
            if (parent is not null && Directory.Exists(Path.Combine(parent, "app")))
                installRoot = parent;
        }
        if (mode == LauncherMode.Installed && string.IsNullOrWhiteSpace(installRoot))
        {
            installRoot = Directory.GetParent(profileDir)?.FullName ?? profileDir;
        }

        var workplace = ResolveOptional(raw?.Workplace);
        if (mode is LauncherMode.PcvrPortable or LauncherMode.Installed &&
            string.IsNullOrWhiteSpace(workplace) && !string.IsNullOrWhiteSpace(installRoot))
            workplace = Paths.Child(installRoot, "tools");
        if (mode == LauncherMode.StandaloneHeadset && string.IsNullOrWhiteSpace(workplace))
            workplace = Directory.GetParent(profileDir)?.FullName ?? profileDir;

        var repository = ResolveOptional(raw?.Repository);
        var defaultToolsDir = mode == LauncherMode.Installed && !string.IsNullOrWhiteSpace(installRoot)
            ? Paths.Child(installRoot, "tools/bundled")
            : Path.Combine(profileDir, "tools");
        var toolsDir = ResolveOptional(raw?.ToolsDirectory) ?? defaultToolsDir;
        var portFilesDir = ResolveOptional(raw?.PortFilesDirectory) ?? Path.Combine(profileDir, "port-files");
        var pcvrRoot = mode == LauncherMode.Installed
            ? (ResolveOptional(raw?.PcvrRoot) ?? (installRoot is not null ? Paths.Child(installRoot, "pcvr") : null))
            : null;
        var standaloneRoot = mode == LauncherMode.Installed
            ? (ResolveOptional(raw?.StandaloneRoot) ?? (installRoot is not null ? Paths.Child(installRoot, "standalone") : null))
            : null;

        return new ResolvedLauncherProfile(
            Mode: mode,
            ProfilePath: resolvedProfilePath,
            BaseDirectory: profileDir,
            InstallRoot: installRoot,
            DesktopTarget: desktopTarget,
            Workplace: workplace,
            Repository: repository,
            InstalledTag: string.IsNullOrWhiteSpace(raw?.InstalledTag) ? null : raw.InstalledTag.Trim(),
            ToolsDirectory: Directory.Exists(toolsDir) ? toolsDir : null,
            PortFilesDirectory: Directory.Exists(portFilesDir) ? portFilesDir : null,
            InitialTarget: string.IsNullOrWhiteSpace(raw?.InitialTarget) ? null : raw.InitialTarget.Trim(),
            PcvrRoot: pcvrRoot,
            StandaloneRoot: standaloneRoot);
    }

    public static string? FormatStoredInstalledRoot(string? customRoot, string installRoot, string defaultSubdir)
    {
        if (string.IsNullOrWhiteSpace(customRoot))
            return null;
        var full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(customRoot.Trim()));
        var defaultPath = Path.TrimEndingDirectorySeparator(Paths.Child(installRoot, defaultSubdir));
        return string.Equals(full, defaultPath, Paths.Comparison) ? null : full;
    }

    public static void Write(string profilePath, LauncherProfile profile)
    {
        Paths.NoLinks(profilePath);
        var dir = Path.GetDirectoryName(profilePath);
        if (!string.IsNullOrWhiteSpace(dir)) Directory.CreateDirectory(dir);
        var temp = profilePath + ".tmp-" + Guid.NewGuid().ToString("N");
        try
        {
            File.WriteAllText(temp, JsonSerializer.Serialize(profile, JsonOptions) + "\n", new UTF8Encoding(false));
            File.Move(temp, profilePath, overwrite: true);
        }
        finally
        {
            if (File.Exists(temp))
            {
                try { File.Delete(temp); } catch (IOException) { }
            }
        }
    }

    public static string? FindLauncherRuntimeDirectory(string repository, GameTarget desktopTarget)
    {
        var exeName = desktopTarget == GameTarget.LinuxPcvr ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        var candidates = new[]
        {
            AppContext.BaseDirectory,
            Path.Combine(repository, "Setup"),
            Path.Combine(repository, "out", desktopTarget == GameTarget.LinuxPcvr ? "launcher-linux" : "launcher-windows")
        };
        foreach (var dir in candidates)
        {
            if (string.IsNullOrWhiteSpace(dir) || !Directory.Exists(dir)) continue;
            if (File.Exists(Path.Combine(dir, exeName)))
                return Path.GetFullPath(dir);
        }
        return null;
    }

    /// <summary>
    /// Deploys a self-contained specialized LibertyVRLauncher instance (PcvrPortable or StandaloneHeadset)
    /// into destinationLauncherDir along with its launcher-profile.json and helper tools.
    /// Returns true if the launcher binary was deployed; false if running from a source checkout without published binaries.
    /// </summary>
    public static bool Deploy(
        string repository,
        GameTarget desktopTarget,
        string destinationLauncherDir,
        LauncherProfile profile,
        CancellationToken token,
        string? explicitRuntimeDir = null,
        bool includePortFiles = false)
    {
        Paths.NoLinks(destinationLauncherDir);
        Directory.CreateDirectory(destinationLauncherDir);

        var runtimeDir = !string.IsNullOrWhiteSpace(explicitRuntimeDir) && Directory.Exists(explicitRuntimeDir)
            ? Path.GetFullPath(explicitRuntimeDir)
            : FindLauncherRuntimeDirectory(repository, desktopTarget);

        var deployedBinary = false;
        if (runtimeDir is not null)
        {
            CopyLauncherRuntime(runtimeDir, destinationLauncherDir, desktopTarget, token);
            var exeName = desktopTarget == GameTarget.LinuxPcvr ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
            deployedBinary = File.Exists(Paths.Child(destinationLauncherDir, exeName));
        }

        // Copy bundled helper tools (xbox-convert, 7za/7zz, licenses) if present in the Setup kit.
        var rid = ReleaseInstallers.Rid(desktopTarget);
        var kitTools = Paths.Child(repository, $"Setup/tools/{rid}");
        if (Directory.Exists(kitTools))
        {
            var destTools = Paths.Child(destinationLauncherDir, "tools");
            Directory.CreateDirectory(destTools);
            foreach (var file in Directory.EnumerateFiles(kitTools, "*", SearchOption.TopDirectoryOnly))
            {
                token.ThrowIfCancellationRequested();
                var name = Path.GetFileName(file);
                // Keep helpers lightweight — skip huge 7-Zip source tarball if present, keep binaries + licenses + checksums.
                if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
                var dest = Paths.Child(destTools, name);
                File.Copy(file, dest, overwrite: true);
                if (desktopTarget == GameTarget.LinuxPcvr && !OperatingSystem.IsWindows() &&
                    name is "xbox-convert" or "7zz")
                {
                    File.SetUnixFileMode(dest,
                        UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute |
                        UnixFileMode.GroupRead | UnixFileMode.GroupExecute |
                        UnixFileMode.OtherRead | UnixFileMode.OtherExecute);
                }
            }
        }

        if (includePortFiles)
        {
            var destPort = Paths.Child(destinationLauncherDir, "port-files");
            var overlayGamefiles = Paths.Child(repository, "overlay/gamefiles");
            if (Directory.Exists(overlayGamefiles))
            {
                Paths.CopyTree(overlayGamefiles, Paths.Child(destPort, "overlay/gamefiles"), token);
            }
            var vehicleBaseline = Paths.Child(repository, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
            if (File.Exists(vehicleBaseline))
            {
                var destBaseline = Paths.Child(destPort, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
                Directory.CreateDirectory(Path.GetDirectoryName(destBaseline)!);
                File.Copy(vehicleBaseline, destBaseline, overwrite: true);
            }
            var manifest = Paths.Child(repository, $"PCVR/{rid}/{PortablePortAssets.Manifest}");
            if (File.Exists(manifest))
            {
                Directory.CreateDirectory(destPort);
                File.Copy(manifest, Paths.Child(destPort, PortablePortAssets.Manifest), overwrite: true);
            }
        }

        Write(Paths.Child(destinationLauncherDir, LauncherProfile.FileName), profile);
        return deployedBinary;
    }

    /// <summary>
    /// Writes a platform-appropriate .bat (Windows) or .sh (Linux) convenience launcher script
    /// one folder above the deployed launcher or HeadsetLauncher directory.
    /// </summary>
    public static string WriteParentLauncherScript(
        string parentDirectory,
        string launcherFolderName,
        GameTarget desktopTarget,
        string? scriptBaseName = null)
    {
        if (string.IsNullOrWhiteSpace(parentDirectory))
            throw new InvalidDataException("Parent directory for launcher script is required.");
        if (string.IsNullOrWhiteSpace(launcherFolderName) ||
            launcherFolderName.IndexOfAny(['/', '\\', '\r', '\n', '\0']) >= 0)
            throw new InvalidDataException("Invalid launcher folder name: " + launcherFolderName);

        var baseName = string.IsNullOrWhiteSpace(scriptBaseName)
            ? (launcherFolderName.Equals("HeadsetLauncher", StringComparison.OrdinalIgnoreCase)
                ? "HEADSET-LAUNCHER"
                : "LAUNCHER")
            : scriptBaseName.Trim();

        Paths.NoLinks(parentDirectory);
        Directory.CreateDirectory(parentDirectory);

        if (desktopTarget == GameTarget.LinuxPcvr)
        {
            var scriptPath = Paths.Child(parentDirectory, baseName + ".sh");
            var content =
                "#!/bin/sh\n" +
                "set -eu\n\n" +
                "root=$(CDPATH= cd -- \"$(dirname -- \"$0\")\" && pwd)\n" +
                $"exec \"$root/{launcherFolderName}/LibertyVRLauncher\" \"$@\"\n";
            File.WriteAllText(scriptPath, content, new UTF8Encoding(false));
            if (!OperatingSystem.IsWindows())
            {
                File.SetUnixFileMode(scriptPath,
                    UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute |
                    UnixFileMode.GroupRead | UnixFileMode.GroupExecute |
                    UnixFileMode.OtherRead | UnixFileMode.OtherExecute);
            }
            return scriptPath;
        }
        else
        {
            var scriptPath = Paths.Child(parentDirectory, baseName + ".bat");
            var content =
                "@echo off\r\n" +
                "setlocal\r\n" +
                "set \"ROOT=%~dp0\"\r\n" +
                $"if exist \"%ROOT%{launcherFolderName}\\LibertyVRLauncher.exe\" (\r\n" +
                $"  start \"\" \"%ROOT%{launcherFolderName}\\LibertyVRLauncher.exe\" %*\r\n" +
                "  exit /b 0\r\n" +
                ")\r\n" +
                $"echo Liberty City VR Launcher was not found in \"%ROOT%{launcherFolderName}\".\r\n" +
                "pause\r\n" +
                "exit /b 1\r\n";
            File.WriteAllText(scriptPath, content, new UTF8Encoding(false));
            return scriptPath;
        }
    }

    internal static void CopyLauncherRuntime(string sourceDir, string destinationDir, GameTarget desktopTarget, CancellationToken token)
    {
        Paths.NoLinks(sourceDir);
        Paths.NoLinks(destinationDir);
        Directory.CreateDirectory(destinationDir);
        foreach (var file in Directory.EnumerateFiles(sourceDir, "*", SearchOption.TopDirectoryOnly))
        {
            token.ThrowIfCancellationRequested();
            var name = Path.GetFileName(file);
            // Never copy LibertySetup binaries or profile markers from a Setup directory into an installed launcher folder.
            if (name.StartsWith("LibertySetup", StringComparison.OrdinalIgnoreCase) ||
                name.Equals(LauncherProfile.FileName, StringComparison.OrdinalIgnoreCase))
                continue;
            var dest = Paths.Child(destinationDir, name);
            File.Copy(file, dest, overwrite: true);
            if (desktopTarget == GameTarget.LinuxPcvr && !OperatingSystem.IsWindows() &&
                name.Equals("LibertyVRLauncher", StringComparison.Ordinal))
            {
                File.SetUnixFileMode(dest,
                    UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute |
                    UnixFileMode.GroupRead | UnixFileMode.GroupExecute |
                    UnixFileMode.OtherRead | UnixFileMode.OtherExecute);
            }
        }
    }
}
