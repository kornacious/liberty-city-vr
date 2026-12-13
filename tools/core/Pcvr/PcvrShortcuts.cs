using System.Runtime.InteropServices;
using System.Text;

namespace LibertyManager;

public static class PcvrShortcuts
{
    public const string InstalledDisplayName = "Liberty City VR";
    public const string PcvrDisplayName = "Liberty City VR (PCVR)";
    public const string StandaloneDisplayName = "Liberty City VR (Standalone headset)";

    public static string DesktopDirectory()
    {
        if (OperatingSystem.IsWindows()) return Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory);
        var home = Environment.GetFolderPath(Environment.SpecialFolder.UserProfile);
        var config = Environment.GetEnvironmentVariable("XDG_CONFIG_HOME");
        var file = Path.Combine(string.IsNullOrWhiteSpace(config) || !Path.IsPathFullyQualified(config) ? Path.Combine(home,".config") : config,"user-dirs.dirs");
        if (File.Exists(file))
            foreach (var line in File.ReadLines(file))
                if (line.Trim().StartsWith("XDG_DESKTOP_DIR=",StringComparison.Ordinal))
                {
                    var value = line.Trim()[16..].Trim('"').Replace("$HOME",home);
                    if (Path.IsPathFullyQualified(value)) return value;
                }
        return Path.Combine(home,"Desktop");
    }

    public static string LinuxEntry(string executable, string? icon = null, string name = PcvrDisplayName)
    {
        if(executable.IndexOfAny(['\r','\n','\0'])>=0) throw new InvalidDataException("Invalid desktop executable path.");
        if(name.IndexOfAny(['\r','\n','\0'])>=0) throw new InvalidDataException("Invalid desktop entry name.");
        var quoted = executable.Replace("\\","\\\\").Replace("\"","\\\"").Replace("`","\\`").Replace("$","\\$").Replace("%","%%");
        // Desktop entry string escaping is applied before Exec argument parsing.
        quoted = quoted.Replace("\\","\\\\");
        var entry = $"[Desktop Entry]\nType=Application\nName={name}\nExec=\"{quoted}\"\nTerminal=false\nCategories=Game;\n";
        if (icon is null) return entry;
        if (icon.IndexOfAny(['\r','\n','\0']) >= 0) throw new InvalidDataException("Invalid desktop icon path.");
        return entry + "Icon=" + icon.Replace("\\","\\\\") + "\n";
    }

    public static Task Create(PcvrPaths paths, CancellationToken token, string? desktop = null) =>
        CreateForApp(Path.Combine(paths.Install, "current"), paths.Target, token, desktop);

    public static Task CreatePortable(string root, GameTarget target, CancellationToken token, string? desktop = null)
    {
        var launcherDir = Paths.Child(root, "launcher");
        var launcherExe = Path.Combine(launcherDir, target == GameTarget.LinuxPcvr ? "LibertyVRLauncher" : "LibertyVRLauncher.exe");
        if (File.Exists(launcherExe))
        {
            var icon = Path.Combine(Paths.Child(root, "app"), "libertyvr-game.png");
            return CreateShortcutForExecutable(launcherExe, PcvrDisplayName, target == GameTarget.LinuxPcvr, token, desktop, File.Exists(icon) ? icon : null);
        }
        return CreateForApp(Paths.Child(root, "app"), target, token, desktop);
    }

    public static Task CreateInstalledLauncherShortcut(string installRoot, GameTarget desktopTarget, CancellationToken token, string? desktop = null)
    {
        var linux = desktopTarget == GameTarget.LinuxPcvr;
        var launcherDir = Paths.Child(installRoot, "launcher");
        var launcherExe = Path.Combine(launcherDir, linux ? "LibertyVRLauncher" : "LibertyVRLauncher.exe");
        if (!File.Exists(launcherExe))
            throw new IOException("Liberty City VR Launcher executable was not found at " + launcherExe);
        var pcvrIcon = Path.Combine(Paths.Child(installRoot, "pcvr/app"), "libertyvr-game.png");
        return CreateShortcutForExecutable(launcherExe, InstalledDisplayName, linux, token, desktop, File.Exists(pcvrIcon) ? pcvrIcon : null);
    }

    public static Task CreateHeadsetLauncherShortcut(string headsetLauncherDir, CancellationToken token, string? desktop = null)
    {
        var linux = OperatingSystem.IsLinux();
        var launcherExe = Path.Combine(headsetLauncherDir, linux ? "LibertyVRLauncher" : "LibertyVRLauncher.exe");
        if (!File.Exists(launcherExe))
            throw new IOException("Headset Launcher executable was not found at " + launcherExe);
        return CreateShortcutForExecutable(launcherExe, StandaloneDisplayName, linux, token, desktop, null);
    }

    private static Task CreateForApp(string app, GameTarget target, CancellationToken token, string? desktop)
    {
        var executable = Path.Combine(app, target == GameTarget.LinuxPcvr ? "libertyvr-game" : "libertyvr-game.exe");
        var icon = Path.Combine(app, "libertyvr-game.png");
        return CreateShortcutForExecutable(executable, PcvrDisplayName, target == GameTarget.LinuxPcvr, token, desktop, File.Exists(icon) ? icon : null);
    }

    private static Task CreateShortcutForExecutable(string executable, string displayName, bool linux, CancellationToken token, string? desktop, string? linuxIcon)
    {
        token.ThrowIfCancellationRequested();
        desktop ??= DesktopDirectory();
        if (string.IsNullOrWhiteSpace(desktop)) throw new IOException("Desktop directory is unavailable.");
        Directory.CreateDirectory(desktop);
        if (linux)
        {
            var destination = Path.Combine(desktop, displayName + ".desktop");
            File.WriteAllText(destination, LinuxEntry(executable, linuxIcon, displayName), new UTF8Encoding(false));
            if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(destination, UnixFileMode.UserRead | UnixFileMode.UserWrite | UnixFileMode.UserExecute);
        }
        else if (OperatingSystem.IsWindows()) CreateWindows(Path.Combine(desktop, displayName + ".lnk"), executable, displayName);
        else throw new PlatformNotSupportedException("Windows shortcuts require Windows.");
        return Task.CompletedTask;
    }

    [System.Runtime.Versioning.SupportedOSPlatform("windows")]
    private static void CreateWindows(string destination, string executable, string description = "Liberty City VR")
    {
        var type = Type.GetTypeFromProgID("WScript.Shell") ?? throw new IOException("Windows shortcut service unavailable.");
        dynamic shell = Activator.CreateInstance(type)!;
        try
        {
            dynamic shortcut = shell.CreateShortcut(destination);
            try
            {
                shortcut.TargetPath = executable;
                shortcut.WorkingDirectory = Path.GetDirectoryName(executable);
                shortcut.Description = description;
                shortcut.IconLocation = executable + ",0";
                shortcut.Save();
            }
            finally { Marshal.FinalReleaseComObject(shortcut); }
        }
        finally { Marshal.FinalReleaseComObject(shell); }
    }
}
