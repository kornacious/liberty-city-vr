using Avalonia;
using Avalonia.Controls.ApplicationLifetimes;
using Avalonia.Markup.Xaml;
using LibertyManager;

namespace LibertySetup;

internal static class Program
{
    internal static string? PendingLauncherExecutable { get; set; }

    [STAThread]
    public static int Main(string[] args)
    {
        try
        {
            if (OperatingSystem.IsLinux() && args is ["--add-to-app-menu"])
            {
                SetupDesktopEntry.Register();
                Console.WriteLine("Liberty City VR Setup was added to your app menu.");
                return 0;
            }
            return AppBuilder.Configure<SetupApp>()
                .UsePlatformDetect()
                .With(new X11PlatformOptions { WmClass = SetupDesktopEntry.AppId })
                .StartWithClassicDesktopLifetime(args);
        }
        catch (DllNotFoundException error) when (OperatingSystem.IsLinux())
        {
            Console.Error.WriteLine("Setup needs the X11 desktop libraries. See tools/setup/README.md for Linux packages.");
            Console.Error.WriteLine(error.Message);
            return 1;
        }
        finally
        {
            if (!string.IsNullOrWhiteSpace(PendingLauncherExecutable))
            {
                try
                {
                    SlimSetupInstaller.LaunchInstalledLauncher(PendingLauncherExecutable);
                }
                catch (Exception) { }
            }
            SlimSetupInstaller.ScheduleTempCleanupOnExit(AppContext.BaseDirectory);
        }
    }
}

public sealed class SetupApp : Application
{
    public override void Initialize() => AvaloniaXamlLoader.Load(this);

    public override void OnFrameworkInitializationCompleted()
    {
        if (ApplicationLifetime is IClassicDesktopStyleApplicationLifetime desktop)
            desktop.MainWindow = new SetupWindow();
        base.OnFrameworkInitializationCompleted();
    }
}
