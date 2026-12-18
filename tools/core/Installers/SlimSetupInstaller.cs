using System.Diagnostics;
using System.Text;

namespace LibertyManager;

public enum SlimSetupVariant
{
    Pcvr = 0,
    StandaloneHeadset = 1,
    Both = 2
}

public sealed record SlimSetupSelection(
    SlimSetupVariant Variant,
    string InstallRoot,
    bool CreateDesktopShortcut = true,
    bool LaunchAfterInstall = true,
    string? PcvrRoot = null,
    string? StandaloneRoot = null);

public sealed record SlimSetupProgress(int Percent, string Detail);

public sealed record SlimSetupResult(
    bool Succeeded,
    string Message,
    string? InstallRoot = null,
    string? LauncherDirectory = null,
    string? LauncherExecutable = null,
    bool ShortcutFailed = false);

/// <summary>
/// Slim, offline installer that deploys the Universal Installed LibertyVRLauncher
/// and essential bundled native helpers (xbox-convert, 7-Zip, licenses) to a chosen
/// directory with isolated configuration. Performs zero network or ADB checks.
/// </summary>
public static class SlimSetupInstaller
{
    public static GameTarget DesktopTarget => PcvrWorkflow.HostTarget;

    public static string DefaultInstallRoot(bool isWindows) =>
        isWindows
            ? @"C:\LibertyCityVR"
            : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "LibertyCityVR");

    public static string? ValidateDestination(string? installRoot)
    {
        if (string.IsNullOrWhiteSpace(installRoot))
            return "Choose an installation folder.";

        var trimmed = installRoot.Trim();
        if (!Path.IsPathFullyQualified(trimmed))
            return "Choose an absolute installation folder path (for example C:\\LibertyCityVR).";

        string full;
        try
        {
            full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(trimmed));
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException)
        {
            return "Choose a valid installation folder path.";
        }

        var root = Path.TrimEndingDirectorySeparator(Path.GetPathRoot(full) ?? "");
        if (string.Equals(full, root, Paths.Comparison))
            return "Choose a dedicated folder rather than a drive root.";

        if (File.Exists(full))
            return "The selected installation path is an existing file.";

        try
        {
            Paths.NoLinks(full);
        }
        catch (InvalidDataException ex)
        {
            return ex.Message;
        }

        if (!Directory.Exists(full))
            return null;

        if (!Directory.EnumerateFileSystemEntries(full).Any())
            return null;

        // Allow upgrading/reinstalling an existing unified Installed folder in place.
        var profilePath = Path.Combine(full, "launcher", LauncherProfile.FileName);
        if (File.Exists(profilePath))
        {
            var existing = LauncherProfiles.Load(Path.Combine(full, "launcher"), profilePath);
            if (existing.IsInstalled)
                return null;
            if (existing.IsPcvrPortable)
                return "This folder contains an older Portable PCVR layout. Choose a fresh folder (then use Import / Migrate in the Launcher to copy your saves, configs, and variants).";
        }

        return "Choose an empty folder or an existing Liberty City VR installation folder.";
    }

    public static string? ValidateTargetRoot(
        string? targetRoot,
        string? installRoot,
        string? otherTargetRoot,
        string label,
        string defaultSubdir,
        string otherDefaultSubdir)
    {
        if (string.IsNullOrWhiteSpace(targetRoot))
            return null;

        var trimmed = targetRoot.Trim();
        if (!Path.IsPathFullyQualified(trimmed))
            return $"Choose an absolute path for {label} (or leave blank for the default folder).";

        string full;
        try
        {
            full = Path.TrimEndingDirectorySeparator(Path.GetFullPath(trimmed));
        }
        catch (Exception ex) when (ex is ArgumentException or NotSupportedException or PathTooLongException)
        {
            return $"Choose a valid folder path for {label}.";
        }

        var driveRoot = Path.TrimEndingDirectorySeparator(Path.GetPathRoot(full) ?? "");
        if (string.Equals(full, driveRoot, Paths.Comparison))
            return $"Choose a dedicated folder for {label} rather than a drive root.";

        if (File.Exists(full))
            return $"The selected {label} path is an existing file.";

        try
        {
            Paths.NoLinks(full);
        }
        catch (InvalidDataException ex)
        {
            return ex.Message;
        }

        string? fullInstall = null;
        if (!string.IsNullOrWhiteSpace(installRoot) && Path.IsPathFullyQualified(installRoot.Trim()))
        {
            try { fullInstall = Path.TrimEndingDirectorySeparator(Path.GetFullPath(installRoot.Trim())); }
            catch (Exception) { fullInstall = null; }
        }

        if (fullInstall is not null)
        {
            if (Paths.Within(full, fullInstall))
                return $"{label} cannot be the same as or contain the Launcher install folder.";

            var launcherDir = Path.Combine(fullInstall, "launcher");
            var toolsDir = Path.Combine(fullInstall, "tools");
            if (Paths.Within(launcherDir, full) || Paths.Within(full, launcherDir) ||
                Paths.Within(toolsDir, full) || Paths.Within(full, toolsDir))
                return $"{label} cannot overlap the Launcher's launcher/ or tools/ folders.";
        }

        string? resolvedOther = null;
        if (!string.IsNullOrWhiteSpace(otherTargetRoot) && Path.IsPathFullyQualified(otherTargetRoot.Trim()))
        {
            try { resolvedOther = Path.TrimEndingDirectorySeparator(Path.GetFullPath(otherTargetRoot.Trim())); }
            catch (Exception) { resolvedOther = null; }
        }
        else if (fullInstall is not null)
        {
            resolvedOther = Path.Combine(fullInstall, otherDefaultSubdir);
        }

        if (resolvedOther is not null && (Paths.Within(full, resolvedOther) || Paths.Within(resolvedOther, full)))
            return $"PCVR and Standalone folders cannot overlap each other.";

        return null;
    }

    public static SlimSetupResult Install(
        SlimSetupSelection selection,
        string? payloadSourceDir = null,
        GameTarget? desktopTargetOverride = null,
        string? versionTagOverride = null,
        IProgress<SlimSetupProgress>? progress = null,
        string? desktopDirectoryOverride = null,
        CancellationToken token = default)
    {
        var desktopTarget = desktopTargetOverride ?? DesktopTarget;
        var validationError = ValidateDestination(selection.InstallRoot);
        if (validationError is not null)
            return new(false, validationError);

        var pcvrRootError = ValidateTargetRoot(
            selection.PcvrRoot, selection.InstallRoot, selection.StandaloneRoot,
            "PCVR files folder", "pcvr", "standalone");
        if (pcvrRootError is not null)
            return new(false, pcvrRootError);

        var standaloneRootError = ValidateTargetRoot(
            selection.StandaloneRoot, selection.InstallRoot, selection.PcvrRoot,
            "Standalone files folder", "standalone", "pcvr");
        if (standaloneRootError is not null)
            return new(false, standaloneRootError);

        var installRoot = Path.TrimEndingDirectorySeparator(Path.GetFullPath(selection.InstallRoot.Trim()));
        var storedPcvrRoot = LauncherProfiles.FormatStoredInstalledRoot(selection.PcvrRoot, installRoot, "pcvr");
        var storedStandaloneRoot = LauncherProfiles.FormatStoredInstalledRoot(selection.StandaloneRoot, installRoot, "standalone");
        var effectivePcvrRoot = storedPcvrRoot ?? Paths.Child(installRoot, "pcvr");
        var launcherDir = Paths.Child(installRoot, "launcher");
        var bundledToolsDir = Paths.Child(installRoot, "tools/bundled");
        var sharedToolsDir = Paths.Child(installRoot, "tools");
        var launcherExeName = desktopTarget == GameTarget.LinuxPcvr ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        var installedTag = string.IsNullOrWhiteSpace(versionTagOverride)
            ? LauncherProfiles.GetEmbeddedLauncherTag()
            : ReleaseUpdateChecker.FormatLauncherTag(versionTagOverride);

        try
        {
            progress?.Report(new(10, "Preparing installation folders…"));
            token.ThrowIfCancellationRequested();

            var sourceBase = Path.GetFullPath(string.IsNullOrWhiteSpace(payloadSourceDir)
                ? AppContext.BaseDirectory
                : payloadSourceDir);
            Paths.NoLinks(sourceBase);

            Directory.CreateDirectory(installRoot);
            Directory.CreateDirectory(launcherDir);
            Directory.CreateDirectory(sharedToolsDir);
            Directory.CreateDirectory(bundledToolsDir);

            progress?.Report(new(30, "Installing Liberty City VR Launcher…"));
            var deployedLauncher = DeployLauncherPayload(sourceBase, launcherDir, desktopTarget, token);
            if (!deployedLauncher)
            {
                return new(false,
                    "Could not locate the bundled LibertyVRLauncher runtime files. Re-download the official Setup release executable.");
            }

            progress?.Report(new(60, "Installing bundled helper tools and notices…"));
            CopyBundledTools(sourceBase, bundledToolsDir, desktopTarget, token);

            // Cache the bundled payload/launcher.zip (+ .sha256) in tools/cache/launcher/ for offline same-version repair.
            var payloadZip = Path.Combine(sourceBase, "payload", "launcher.zip");
            if (File.Exists(payloadZip))
            {
                try
                {
                    PcvrPortableUpdater.CacheLauncherArchive(
                        installRoot,
                        installedTag,
                        payloadZip,
                        sourceSha256Path: null,
                        cachedFileNameOverride: PcvrPortableUpdater.SetupPayloadCacheArchiveName(installedTag));
                }
                catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
                {
                    // Non-fatal: repair will still fall back to GitHub Releases if local cache is unavailable.
                }
            }

            progress?.Report(new(80, "Writing isolated Launcher profile and configuration…"));
            var initialTarget = selection.Variant switch
            {
                SlimSetupVariant.StandaloneHeadset => GameTarget.Quest,
                _ => desktopTarget
            };
            var initialTargetName = selection.Variant switch
            {
                SlimSetupVariant.StandaloneHeadset => nameof(GameTarget.Quest),
                SlimSetupVariant.Both => "Both",
                _ => desktopTarget.ToString()
            };

            var profile = new LauncherProfile
            {
                Mode = nameof(LauncherMode.Installed),
                InstallRoot = "..",
                Target = desktopTarget.ToString(),
                InitialTarget = initialTargetName,
                Workplace = "../tools",
                InstalledTag = installedTag,
                ToolsDirectory = "../tools/bundled",
                PortFilesDirectory = "port-files",
                PcvrRoot = storedPcvrRoot,
                StandaloneRoot = storedStandaloneRoot
            };
            LauncherProfiles.Write(Paths.Child(launcherDir, LauncherProfile.FileName), profile);

            PersistInitialInstalledSettings(installRoot, launcherDir, bundledToolsDir, desktopTarget, initialTarget, effectivePcvrRoot);
            LauncherProfiles.WriteParentLauncherScript(installRoot, "launcher", desktopTarget, "LAUNCHER");

            var shortcutFailed = false;
            if (selection.CreateDesktopShortcut)
            {
                progress?.Report(new(92, "Creating desktop shortcut…"));
                try
                {
                    PcvrShortcuts.CreateInstalledLauncherShortcut(installRoot, desktopTarget, token, desktopDirectoryOverride)
                        .GetAwaiter().GetResult();
                }
                catch (Exception)
                {
                    shortcutFailed = true;
                }
            }

            var launcherExePath = Paths.Child(launcherDir, launcherExeName);
            progress?.Report(new(100, "Installation complete."));
            return new(
                Succeeded: true,
                Message: shortcutFailed
                    ? "Liberty City VR Launcher is installed (desktop shortcut could not be created)."
                    : "Liberty City VR Launcher is installed and ready.",
                InstallRoot: installRoot,
                LauncherDirectory: launcherDir,
                LauncherExecutable: launcherExePath,
                ShortcutFailed: shortcutFailed);
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            return new(false, "Installation was cancelled.");
        }
        catch (Exception ex) when (ex is IOException or UnauthorizedAccessException or InvalidDataException)
        {
            return new(false, ex.Message);
        }
    }

    private static bool DeployLauncherPayload(
        string sourceBase,
        string destinationLauncherDir,
        GameTarget desktopTarget,
        CancellationToken token)
    {
        var exeName = desktopTarget == GameTarget.LinuxPcvr ? "LibertyVRLauncher" : "LibertyVRLauncher.exe";
        var payloadZip = Path.Combine(sourceBase, "payload", "launcher.zip");

        if (File.Exists(payloadZip))
        {
            Paths.NoLinks(payloadZip);
            Toolchain.ExtractZip(payloadZip, destinationLauncherDir, token);
            var exePath = Paths.Child(destinationLauncherDir, exeName);
            if (desktopTarget == GameTarget.LinuxPcvr && !OperatingSystem.IsWindows() && File.Exists(exePath))
            {
                File.SetUnixFileMode(exePath,
                    UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute |
                    UnixFileMode.GroupRead | UnixFileMode.GroupExecute |
                    UnixFileMode.OtherRead | UnixFileMode.OtherExecute);
            }
            return File.Exists(exePath);
        }

        var payloadLauncherDir = Path.Combine(sourceBase, "payload", "launcher");
        if (Directory.Exists(payloadLauncherDir))
        {
            CopyRuntimeFilesFiltered(sourceBase, destinationLauncherDir, desktopTarget, token);
            CopyRuntimeFilesFiltered(payloadLauncherDir, destinationLauncherDir, desktopTarget, token);
            return File.Exists(Paths.Child(destinationLauncherDir, exeName));
        }

        if (File.Exists(Path.Combine(sourceBase, exeName)))
        {
            CopyRuntimeFilesFiltered(sourceBase, destinationLauncherDir, desktopTarget, token);
            return File.Exists(Paths.Child(destinationLauncherDir, exeName));
        }

        // Development fallback when running Setup via `dotnet run` inside a source checkout.
        var repo = ManagerSettings.FindRepository();
        var fallbackRuntime = LauncherProfiles.FindLauncherRuntimeDirectory(repo, desktopTarget);
        if (fallbackRuntime is not null && File.Exists(Path.Combine(fallbackRuntime, exeName)))
        {
            CopyRuntimeFilesFiltered(fallbackRuntime, destinationLauncherDir, desktopTarget, token);
            return File.Exists(Paths.Child(destinationLauncherDir, exeName));
        }

        return false;
    }

    private static void CopyRuntimeFilesFiltered(
        string sourceDir,
        string destinationDir,
        GameTarget desktopTarget,
        CancellationToken token)
    {
        Paths.NoLinks(sourceDir);
        Paths.NoLinks(destinationDir);
        Directory.CreateDirectory(destinationDir);
        foreach (var file in Directory.EnumerateFiles(sourceDir, "*", SearchOption.TopDirectoryOnly))
        {
            token.ThrowIfCancellationRequested();
            var name = Path.GetFileName(file);
            if (name.StartsWith("LibertySetup", StringComparison.OrdinalIgnoreCase) ||
                name.Equals(LauncherProfile.FileName, StringComparison.OrdinalIgnoreCase) ||
                name.EndsWith(".pdb", StringComparison.OrdinalIgnoreCase))
            {
                continue;
            }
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

    private static void CopyBundledTools(
        string sourceBase,
        string destinationBundledToolsDir,
        GameTarget desktopTarget,
        CancellationToken token)
    {
        var rid = ReleaseInstallers.Rid(desktopTarget);
        var candidates = new[]
        {
            Path.Combine(sourceBase, "payload", "tools"),
            Path.Combine(sourceBase, "tools", rid),
            Path.Combine(sourceBase, "tools")
        };

        var sourceTools = candidates.FirstOrDefault(Directory.Exists);
        if (sourceTools is null)
        {
            var repo = ManagerSettings.FindRepository();
            var repoTools = Path.Combine(repo, "Setup", "tools", rid);
            if (Directory.Exists(repoTools))
                sourceTools = repoTools;
        }

        if (sourceTools is null)
            return;

        Paths.NoLinks(sourceTools);
        Directory.CreateDirectory(destinationBundledToolsDir);
        foreach (var file in Directory.EnumerateFiles(sourceTools, "*", SearchOption.TopDirectoryOnly))
        {
            token.ThrowIfCancellationRequested();
            var name = Path.GetFileName(file);
            if (name.EndsWith("-src.tar.xz", StringComparison.OrdinalIgnoreCase)) continue;
            var dest = Paths.Child(destinationBundledToolsDir, name);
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

    private static void PersistInitialInstalledSettings(
        string installRoot,
        string launcherDir,
        string bundledToolsDir,
        GameTarget desktopTarget,
        GameTarget initialTarget,
        string? pcvrRootOverride = null)
    {
        var configDir = Paths.Child(launcherDir, "config");
        var store = new SettingsStore(configDir);
        ManagerSettings isolated;
        try
        {
            isolated = store.Load();
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or System.Text.Json.JsonException)
        {
            isolated = new ManagerSettings();
        }

        isolated.Workplace = Paths.Child(installRoot, "tools");
        isolated.Repository = "";
        isolated.LauncherTarget = initialTarget;

        var pcvrRoot = string.IsNullOrWhiteSpace(pcvrRootOverride)
            ? Paths.Child(installRoot, "pcvr")
            : Path.TrimEndingDirectorySeparator(Path.GetFullPath(pcvrRootOverride));
        var pcvrApp = Paths.Child(pcvrRoot, "app");
        var pcvrData = Paths.Child(pcvrRoot, "data");
        var pcvrUser = Paths.Child(pcvrRoot, "user");
        if (desktopTarget == GameTarget.LinuxPcvr)
        {
            isolated.LinuxPcvrInstallDirectory = pcvrApp;
            isolated.LinuxPcvrDataDirectory = pcvrData;
            isolated.LinuxPcvrUserDirectory = pcvrUser;
        }
        else
        {
            isolated.PcvrInstallDirectory = pcvrApp;
            isolated.PcvrDataDirectory = pcvrData;
            isolated.PcvrUserDirectory = pcvrUser;
        }

        var bundledWin7za = Path.Combine(bundledToolsDir, "7za.exe");
        if (!string.IsNullOrWhiteSpace(isolated.SevenZip) &&
            string.Equals(Path.GetFullPath(isolated.SevenZip), Path.GetFullPath(bundledWin7za), Paths.Comparison))
        {
            // Leave SevenZip auto-managed so RAR-capable full 7z.exe is detected for Tri-Pack III
            // while CuratedMods still falls back to tools/bundled/7za.exe for .7z archives.
            isolated.SevenZip = "";
        }

        store.Save(isolated, requireRepository: false);
    }

    public static void LaunchInstalledLauncher(string launcherExecutable)
    {
        if (string.IsNullOrWhiteSpace(launcherExecutable) || !File.Exists(launcherExecutable))
            throw new IOException("Installed LibertyVRLauncher executable was not found.");

        Process.Start(new ProcessStartInfo(launcherExecutable)
        {
            WorkingDirectory = Path.GetDirectoryName(launcherExecutable) ?? "",
            UseShellExecute = OperatingSystem.IsWindows()
        })?.Dispose();
    }

    /// <summary>
    /// Returns true strictly when baseDirectory is a temporary single-file extraction folder
    /// inside Path.GetTempPath() (such as %TEMP%\.net\LibertySetup\<hash> or %TEMP%\lcvr-setup-*).
    /// Prevents accidental deletion during local development runs.
    /// </summary>
    public static bool IsTempExtractionDirectory(string? baseDirectory, string? tempRootOverride = null)
    {
        if (string.IsNullOrWhiteSpace(baseDirectory))
            return false;

        string fullBase;
        string fullTemp;
        try
        {
            fullBase = Path.TrimEndingDirectorySeparator(Path.GetFullPath(baseDirectory));
            fullTemp = Path.TrimEndingDirectorySeparator(Path.GetFullPath(
                string.IsNullOrWhiteSpace(tempRootOverride) ? Path.GetTempPath() : tempRootOverride));
        }
        catch (Exception)
        {
            return false;
        }

        if (string.Equals(fullBase, fullTemp, Paths.Comparison) || !Paths.Within(fullTemp, fullBase))
            return false;

        var relative = Path.GetRelativePath(fullTemp, fullBase);
        var segments = relative.Split([Path.DirectorySeparatorChar, Path.AltDirectorySeparatorChar], StringSplitOptions.RemoveEmptyEntries);
        if (segments.Length == 0)
            return false;

        if (segments[0].Equals(".net", StringComparison.OrdinalIgnoreCase) &&
            segments.Length >= 3 &&
            segments[1].StartsWith("LibertySetup", StringComparison.OrdinalIgnoreCase))
        {
            return true;
        }

        return segments[0].StartsWith("lcvr-setup-", StringComparison.OrdinalIgnoreCase);
    }

    /// <summary>
    /// Spawns a detached OS helper script that waits for the current LibertySetup process
    /// to exit, deletes its temporary extraction directory, and removes itself.
    /// Safe no-op when running outside a temporary single-file extraction folder.
    /// </summary>
    public static bool ScheduleTempCleanupOnExit(string? baseDirectory = null)
    {
        var targetDir = string.IsNullOrWhiteSpace(baseDirectory) ? AppContext.BaseDirectory : baseDirectory;
        if (!IsTempExtractionDirectory(targetDir))
            return false;

        var fullTarget = Path.TrimEndingDirectorySeparator(Path.GetFullPath(targetDir));
        var parentDir = Path.GetDirectoryName(fullTarget);
        var pid = Environment.ProcessId;

        try
        {
            if (OperatingSystem.IsWindows())
            {
                var scriptPath = Path.Combine(Path.GetTempPath(), $"lcvr-setup-cleanup-{Guid.NewGuid():N}.cmd");
                var safeTarget = fullTarget.Replace("\"", "");
                var safeParent = parentDir?.Replace("\"", "") ?? "";
                var script = new StringBuilder();
                script.AppendLine("@echo off");
                script.AppendLine("setlocal");
                script.AppendLine(":wait");
                script.AppendLine($"tasklist /FI \"PID eq {pid}\" 2>NUL | find /I \"{pid}\" >NUL");
                script.AppendLine("if not errorlevel 1 (");
                script.AppendLine("  timeout /t 1 /nobreak >NUL");
                script.AppendLine("  goto wait");
                script.AppendLine(")");
                script.AppendLine("timeout /t 1 /nobreak >NUL");
                script.AppendLine($"rmdir /S /Q \"{safeTarget}\" 2>NUL");
                if (!string.IsNullOrWhiteSpace(safeParent) &&
                    Path.GetFileName(safeParent).StartsWith("LibertySetup", StringComparison.OrdinalIgnoreCase))
                {
                    script.AppendLine($"rmdir \"{safeParent}\" 2>NUL");
                }
                script.AppendLine("del \"%~f0\" 2>NUL");
                File.WriteAllText(scriptPath, script.ToString(), Encoding.ASCII);
                Process.Start(new ProcessStartInfo("cmd.exe", $"/c \"{scriptPath}\"")
                {
                    CreateNoWindow = true,
                    UseShellExecute = false
                })?.Dispose();
                return true;
            }
            else
            {
                var scriptPath = Path.Combine(Path.GetTempPath(), $"lcvr-setup-cleanup-{Guid.NewGuid():N}.sh");
                var sh = new StringBuilder();
                sh.AppendLine("#!/bin/sh");
                sh.AppendLine($"while kill -0 {pid} 2>/dev/null; do sleep 0.5; done");
                sh.AppendLine("sleep 0.5");
                sh.AppendLine($"rm -rf {QuestDevice.Quote(fullTarget)}");
                if (!string.IsNullOrWhiteSpace(parentDir) &&
                    Path.GetFileName(parentDir).StartsWith("LibertySetup", StringComparison.OrdinalIgnoreCase))
                {
                    sh.AppendLine($"rmdir {QuestDevice.Quote(parentDir)} 2>/dev/null || true");
                }
                sh.AppendLine("rm -f \"$0\"");
                File.WriteAllText(scriptPath, sh.ToString(), new UTF8Encoding(false));
                File.SetUnixFileMode(scriptPath, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
                Process.Start(new ProcessStartInfo("/bin/sh", scriptPath)
                {
                    UseShellExecute = false,
                    CreateNoWindow = true
                })?.Dispose();
                return true;
            }
        }
        catch (Exception)
        {
            return false;
        }
    }
}
