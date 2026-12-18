using System.Diagnostics;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.Versioning;

namespace LibertyManager;

public sealed record ExternalCommandSpec(string Executable, IReadOnlyList<string> Arguments);

/// <summary>
/// Cross-platform (Windows &amp; Linux) audio cues and OS-level system notifications
/// for Liberty City VR Launcher build/install completion events.
/// </summary>
public sealed class BuildCompletionFeedback : IDisposable
{
    public const string SuccessSoundResourceName = "LibertyManager.Assets.Sounds.build-success.wav";
    public const string FailureSoundResourceName = "LibertyManager.Assets.Sounds.build-failure.wav";
    public const string AppDisplayName = "Liberty City VR Launcher";

    private static readonly Lazy<byte[]> PinnedSuccessWav = new(() => LoadPinnedWav(succeeded: true));
    private static readonly Lazy<byte[]> PinnedFailureWav = new(() => LoadPinnedWav(succeeded: false));

    private readonly object windowsTrayLock = new();
    private nint activeWindowsTrayHwnd;
    private int windowsTrayGeneration;
    private bool disposed;

    /// <summary>
    /// Fires the configured audio cue and/or OS-level system notification without blocking the UI thread.
    /// </summary>
    public void NotifyBuildOrInstallResult(
        ManagerSettings settings,
        string operationTitle,
        bool succeeded,
        string? detail = null,
        nint windowHandle = 0)
    {
        if (disposed) return;

        var playSound = settings.PlaySoundOnBuildComplete;
        var showNotification = settings.NotifyOnBuildComplete;
        if (!playSound && !showNotification) return;

        var (notifTitle, notifBody) = FormatNotification(operationTitle, succeeded, detail);

        if (playSound)
            _ = Task.Run(() => TryPlaySound(succeeded));

        if (showNotification)
            _ = Task.Run(() => TryShowSystemNotification(notifTitle, notifBody, succeeded, windowHandle));
    }

    public static byte[] LoadEmbeddedWav(bool succeeded)
    {
        var resourceName = succeeded ? SuccessSoundResourceName : FailureSoundResourceName;
        using var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream(resourceName)
            ?? throw new FileNotFoundException($"Embedded sound resource '{resourceName}' was not found.");
        using var ms = new MemoryStream();
        stream.CopyTo(ms);
        return ms.ToArray();
    }

    public static (string Title, string Body) FormatNotification(string operationTitle, bool succeeded, string? detail = null)
    {
        var cleanOp = SanitizeSingleLine(operationTitle, fallback: "Build & Install", maxLength: 60);
        var title = succeeded ? $"{cleanOp} — Succeeded" : $"{cleanOp} — Failed";
        var body = string.IsNullOrWhiteSpace(detail)
            ? (succeeded ? "Completed successfully." : "The operation did not complete. Check the Activity Log for details.")
            : SanitizeSingleLine(detail, fallback: succeeded ? "Completed successfully." : "Operation failed.", maxLength: 220);
        return (title, body);
    }

    internal static ExternalCommandSpec? ResolveLinuxAudioPlayerCommand(
        Func<string, string?> findExecutable,
        string wavPath)
    {
        if (findExecutable("pw-play") is { Length: > 0 } pwPlay)
            return new ExternalCommandSpec(pwPlay, [wavPath]);
        if (findExecutable("paplay") is { Length: > 0 } paPlay)
            return new ExternalCommandSpec(paPlay, [wavPath]);
        if (findExecutable("aplay") is { Length: > 0 } aPlay)
            return new ExternalCommandSpec(aPlay, ["-q", wavPath]);
        if (findExecutable("ffplay") is { Length: > 0 } ffPlay)
            return new ExternalCommandSpec(ffPlay, ["-nodisp", "-autoexit", "-loglevel", "quiet", wavPath]);
        return null;
    }

    internal static ExternalCommandSpec? ResolveLinuxNotificationCommand(
        Func<string, string?> findExecutable,
        string title,
        string body,
        bool succeeded)
    {
        var icon = succeeded ? "dialog-information" : "dialog-error";
        if (findExecutable("notify-send") is { Length: > 0 } notifySend)
        {
            return new ExternalCommandSpec(notifySend, [
                $"--app-name={AppDisplayName}",
                "--urgency=normal",
                $"--icon={icon}",
                title,
                body
            ]);
        }

        if (findExecutable("gdbus") is { Length: > 0 } gdbus)
        {
            return new ExternalCommandSpec(gdbus, [
                "call",
                "--session",
                "--dest", "org.freedesktop.Notifications",
                "--object-path", "/org/freedesktop/Notifications",
                "--method", "org.freedesktop.Notifications.Notify",
                AppDisplayName,
                "0",
                icon,
                title,
                body,
                "[]",
                "{}",
                "6000"
            ]);
        }

        if (findExecutable("kdialog") is { Length: > 0 } kdialog)
        {
            return new ExternalCommandSpec(kdialog, [
                "--passivepopup",
                body,
                "6",
                "--title",
                title
            ]);
        }

        return null;
    }

    internal static string EnsureCachedWavFile(bool succeeded, string? cacheDirectory = null)
    {
        var dir = cacheDirectory ?? Path.Combine(Path.GetTempPath(), "liberty-city-vr-sounds");
        Directory.CreateDirectory(dir);
        var fileName = succeeded ? "build-success.wav" : "build-failure.wav";
        var target = Path.Combine(dir, fileName);
        var bytes = LoadEmbeddedWav(succeeded);

        try
        {
            if (File.Exists(target) && File.ReadAllBytes(target).AsSpan().SequenceEqual(bytes))
                return target;
        }
        catch (IOException) { }

        var temp = Path.Combine(dir, $".{fileName}.{Guid.NewGuid():N}.tmp");
        try
        {
            File.WriteAllBytes(temp, bytes);
            File.Move(temp, target, overwrite: true);
        }
        catch (IOException)
        {
            if (!File.Exists(target)) throw;
        }
        finally
        {
            try { if (File.Exists(temp)) File.Delete(temp); } catch { }
        }
        return target;
    }

    private static byte[] LoadPinnedWav(bool succeeded)
    {
        var raw = LoadEmbeddedWav(succeeded);
        var pinned = GC.AllocateArray<byte>(raw.Length, pinned: true);
        raw.CopyTo(pinned, 0);
        return pinned;
    }

    private static string SanitizeSingleLine(string? value, string fallback, int maxLength)
    {
        if (string.IsNullOrWhiteSpace(value)) return fallback;
        var collapsed = string.Join(" ", value
            .Replace('\r', ' ')
            .Replace('\n', ' ')
            .Split(' ', StringSplitOptions.RemoveEmptyEntries));
        if (collapsed.Length == 0) return fallback;
        return collapsed.Length <= maxLength ? collapsed : collapsed[..(maxLength - 1)].TrimEnd() + "…";
    }

    private static void TryPlaySound(bool succeeded)
    {
        try
        {
            if (OperatingSystem.IsWindows())
            {
                PlayWindowsSound(succeeded);
            }
            else if (OperatingSystem.IsLinux())
            {
                var wavPath = EnsureCachedWavFile(succeeded);
                var cmd = ResolveLinuxAudioPlayerCommand(Paths.FindExecutable, wavPath);
                if (cmd is not null)
                    RunFireAndForget(cmd, timeoutMs: 8000);
            }
        }
        catch
        {
            // Audio playback is best-effort and must never interrupt the Launcher.
        }
    }

    private void TryShowSystemNotification(string title, string body, bool succeeded, nint windowHandle)
    {
        try
        {
            if (OperatingSystem.IsWindows())
            {
                ShowWindowsBalloonNotification(title, body, succeeded, windowHandle);
            }
            else if (OperatingSystem.IsLinux())
            {
                var cmd = ResolveLinuxNotificationCommand(Paths.FindExecutable, title, body, succeeded);
                if (cmd is not null)
                    RunFireAndForget(cmd, timeoutMs: 5000);
            }
        }
        catch
        {
            // System notifications are best-effort and must never interrupt the Launcher.
        }
    }

    private static void RunFireAndForget(ExternalCommandSpec spec, int timeoutMs)
    {
        var psi = new ProcessStartInfo(spec.Executable)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true
        };
        foreach (var arg in spec.Arguments)
            psi.ArgumentList.Add(arg);

        using var proc = Process.Start(psi);
        if (proc is null) return;
        proc.WaitForExit(timeoutMs);
    }

    [SupportedOSPlatform("windows")]
    private static void PlayWindowsSound(bool succeeded)
    {
        var pinned = succeeded ? PinnedSuccessWav.Value : PinnedFailureWav.Value;
        var ptr = Marshal.UnsafeAddrOfPinnedArrayElement(pinned, 0);
        // SND_ASYNC (0x0001) | SND_NODEFAULT (0x0002) | SND_MEMORY (0x0004)
        Win32Native.PlaySoundW(ptr, nint.Zero, 0x0001u | 0x0002u | 0x0004u);
    }

    [SupportedOSPlatform("windows")]
    private void ShowWindowsBalloonNotification(string title, string body, bool succeeded, nint windowHandle)
    {
        var hwnd = windowHandle != 0 ? windowHandle : Process.GetCurrentProcess().MainWindowHandle;
        if (hwnd == 0) return;

        var data = new Win32Native.NOTIFYICONDATAW
        {
            cbSize = Marshal.SizeOf<Win32Native.NOTIFYICONDATAW>(),
            hWnd = hwnd,
            uID = 0x4C565201u,
            uFlags = Win32Native.NIF_ICON | Win32Native.NIF_TIP | Win32Native.NIF_INFO,
            hIcon = Win32Native.LoadIconW(nint.Zero, Win32Native.IDI_APPLICATION),
            szTip = Truncate(AppDisplayName, 127),
            szInfoTitle = Truncate(title, 63),
            szInfo = Truncate(body, 255),
            dwInfoFlags = (succeeded ? Win32Native.NIIF_INFO : Win32Native.NIIF_ERROR) | Win32Native.NIIF_NOSOUND
        };

        int generation;
        lock (windowsTrayLock)
        {
            if (disposed) return;
            if (activeWindowsTrayHwnd != 0 && activeWindowsTrayHwnd != hwnd)
                RemoveWindowsTrayIconLocked();

            var ok = activeWindowsTrayHwnd == hwnd
                ? Win32Native.Shell_NotifyIconW(Win32Native.NIM_MODIFY, ref data)
                : Win32Native.Shell_NotifyIconW(Win32Native.NIM_ADD, ref data);
            if (!ok)
                Win32Native.Shell_NotifyIconW(Win32Native.NIM_ADD, ref data);

            activeWindowsTrayHwnd = hwnd;
            generation = ++windowsTrayGeneration;
        }

        _ = Task.Run(async () =>
        {
            await Task.Delay(8000).ConfigureAwait(false);
            lock (windowsTrayLock)
            {
                if (windowsTrayGeneration == generation && activeWindowsTrayHwnd != 0)
                    RemoveWindowsTrayIconLocked();
            }
        });
    }

    [SupportedOSPlatform("windows")]
    private void RemoveWindowsTrayIconLocked()
    {
        if (activeWindowsTrayHwnd == 0) return;
        try
        {
            var data = new Win32Native.NOTIFYICONDATAW
            {
                cbSize = Marshal.SizeOf<Win32Native.NOTIFYICONDATAW>(),
                hWnd = activeWindowsTrayHwnd,
                uID = 0x4C565201u
            };
            Win32Native.Shell_NotifyIconW(Win32Native.NIM_DELETE, ref data);
        }
        catch { }
        activeWindowsTrayHwnd = 0;
    }

    private static string Truncate(string value, int maxLen) =>
        value.Length <= maxLen ? value : value[..(maxLen - 1)] + "…";

    public void Dispose()
    {
        if (disposed) return;
        disposed = true;
        if (OperatingSystem.IsWindows())
        {
            lock (windowsTrayLock)
                RemoveWindowsTrayIconLocked();
        }
    }

    private static class Win32Native
    {
        internal const uint NIM_ADD = 0x00000000;
        internal const uint NIM_MODIFY = 0x00000001;
        internal const uint NIM_DELETE = 0x00000002;

        internal const uint NIF_ICON = 0x00000002;
        internal const uint NIF_TIP = 0x00000004;
        internal const uint NIF_INFO = 0x00000010;

        internal const uint NIIF_INFO = 0x00000001;
        internal const uint NIIF_ERROR = 0x00000003;
        internal const uint NIIF_NOSOUND = 0x00000010;

        internal static readonly nint IDI_APPLICATION = 32512;

        [DllImport("winmm.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        internal static extern bool PlaySoundW(nint pszSound, nint hmod, uint fdwSound);

        [DllImport("user32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        internal static extern nint LoadIconW(nint hInstance, nint lpIconName);

        [DllImport("shell32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        [return: MarshalAs(UnmanagedType.Bool)]
        internal static extern bool Shell_NotifyIconW(uint dwMessage, ref NOTIFYICONDATAW lpData);

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        internal struct NOTIFYICONDATAW
        {
            public int cbSize;
            public nint hWnd;
            public uint uID;
            public uint uFlags;
            public uint uCallbackMessage;
            public nint hIcon;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)]
            public string szTip;
            public uint dwState;
            public uint dwStateMask;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 256)]
            public string szInfo;
            public uint uTimeoutOrVersion;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 64)]
            public string szInfoTitle;
            public uint dwInfoFlags;
            public Guid guidItem;
            public nint hBalloonIcon;
        }
    }
}
