using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;

namespace LibertyManager;

public sealed record LauncherStartupOptions(
    string? SettingsDirectory,
    string? InitialPage,
    bool PostUpdateBuild,
    string? ProfilePath = null,
    string? ModeOverride = null,
    string? InstallRootOverride = null);

internal static class Program
{
    public static LauncherStartupOptions Startup { get; private set; } = new(null, null, false);

    [STAThread]
    public static int Main(string[] args)
    {
        try
        {
            Startup = ParseArgs(args);
            return AppBuilder.Configure<LauncherApp>()
                .UsePlatformDetect()
                .With(new X11PlatformOptions { WmClass = "liberty-city-vr-launcher" })
                .StartWithClassicDesktopLifetime(args);
        }
        catch (DllNotFoundException error) when (OperatingSystem.IsLinux())
        {
            Console.Error.WriteLine("Liberty City VR Launcher needs the X11 desktop libraries (libx11, libice, libsm, fontconfig).");
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }

    public static LauncherStartupOptions ParseArgs(string[] args)
    {
        string? settingsDir = null;
        string? page = null;
        string? profilePath = null;
        string? modeOverride = null;
        string? installRootOverride = null;
        var postUpdateBuild = false;
        for (var i = 0; i < args.Length; i++)
        {
            if (args[i] == "--settings" && i + 1 < args.Length) settingsDir = args[++i];
            else if (args[i] == "--page" && i + 1 < args.Length) page = args[++i];
            else if (args[i] == "--post-update-build") postUpdateBuild = true;
            else if (args[i] == "--profile" && i + 1 < args.Length) profilePath = args[++i];
            else if (args[i] == "--mode" && i + 1 < args.Length) modeOverride = args[++i];
            else if (args[i] == "--install-root" && i + 1 < args.Length) installRootOverride = args[++i];
        }
        return new(settingsDir, page, postUpdateBuild, profilePath, modeOverride, installRootOverride);
    }
}

public sealed class LauncherApp : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
            desktop.MainWindow = new LauncherWindow(Program.Startup);
        base.OnFrameworkInitializationCompleted();
    }
}
