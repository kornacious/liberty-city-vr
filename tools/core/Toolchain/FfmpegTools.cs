using System.ComponentModel;

namespace LibertyManager;

internal sealed class FfmpegTools(ManagerSettings settings, ICommandRunner runner, PrivateLog log)
{
    // Use an end-of-month FFmpeg-Builds release (retained long-term); mid-month daily autobuilds expire after 14 days.
    private const string Build = "ffmpeg-n9.1-7-gb19b76de55";
    private const string Release = "https://github.com/FFmpeg-Builds/FFmpeg-Builds/releases/download/autobuild-2026-11-30-12-45/";
    private static bool Windows => OperatingSystem.IsWindows();
    private static string Package => Build + (Windows ? "-win64-lgpl-9.1" : "-linux64-lgpl-9.1");
    private static string Archive => Package + (Windows ? ".zip" : ".tar.xz");
    private static string Hash => Windows
        ? "b6542fbb6d391bab3c52f77210e2403b3804b90241c3099f8497d8f4ca772536"
        : "bf268ec74d429d326b1aabcce78012d463f383ada0a2d1c438f9343a753cb1d6";
    private string Cache => Paths.Child(settings.Workplace, ".tools/" + Package);
    private static string Executable(string name) => name + (Windows ? ".exe" : "");
    private string CachedTool(string name) => Paths.Child(Cache, "bin/" + Executable(name));

    internal static string? FindCachedTool(string workplace, string name)
    {
        if (string.IsNullOrWhiteSpace(workplace)) return null;
        var toolsDir = Path.Combine(workplace, ".tools");
        if (!Directory.Exists(toolsDir)) return null;
        var exe = Executable(name);
        var exact = Path.Combine(toolsDir, Package, "bin", exe);
        if (File.Exists(exact)) return exact;
        foreach (var dir in Directory.EnumerateDirectories(toolsDir, "ffmpeg-*").OrderDescending(StringComparer.OrdinalIgnoreCase))
        {
            var candidate = Path.Combine(dir, "bin", exe);
            if (File.Exists(candidate)) return candidate;
        }
        return null;
    }

    internal static async Task<ManagerSettings> ResolveIfNeededAsync(
        ManagerSettings settings,
        ICommandRunner runner,
        PrivateLog log,
        CancellationToken token)
    {
        if (runner is not CommandRunner &&
            !string.IsNullOrWhiteSpace(settings.Ffmpeg) &&
            !string.IsNullOrWhiteSpace(settings.Ffprobe))
        {
            return settings;
        }

        if (!string.IsNullOrWhiteSpace(settings.Ffmpeg) &&
            !string.IsNullOrWhiteSpace(settings.Ffprobe) &&
            Paths.FindExecutable(settings.Ffmpeg) is { } resolvedFfmpeg &&
            Paths.FindExecutable(settings.Ffprobe) is { } resolvedFfprobe)
        {
            return settings with { Ffmpeg = resolvedFfmpeg, Ffprobe = resolvedFfprobe };
        }

        return await new FfmpegTools(settings, runner, log).Resolve(token);
    }

    private async Task<bool> Works(string executable, CancellationToken token)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromSeconds(10));
        try
        {
            return (await runner.Run(executable, ["-version"], showOutput: false, check: false, token: timeout.Token)).ExitCode == 0;
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested) { return false; }
        catch (Exception error) when (error is IOException or Win32Exception or UnauthorizedAccessException) { return false; }
    }

    private async Task<string?> Find(string? configured, string name, CancellationToken token)
    {
        token.ThrowIfCancellationRequested();
        var preferred = string.IsNullOrWhiteSpace(configured) ? null : Paths.FindExecutable(configured);
        var candidates = new List<string?> { preferred, Paths.FindExecutable(name), CachedTool(name) };
        var toolsDir = Path.Combine(settings.Workplace, ".tools");
        if (Directory.Exists(toolsDir))
        {
            foreach (var dir in Directory.EnumerateDirectories(toolsDir, "ffmpeg-*").OrderDescending(StringComparer.OrdinalIgnoreCase))
                candidates.Add(Path.Combine(dir, "bin", Executable(name)));
        }
        foreach (var candidate in candidates.Distinct(StringComparer.OrdinalIgnoreCase))
            if (candidate is not null && File.Exists(candidate) && await Works(candidate, token)) return candidate;
        return null;
    }

    private void RequirePackage()
    {
        if (!settings.AllowToolDownloads && !File.Exists(Paths.Child(settings.Workplace, ".downloads/" + Archive)))
            throw new IOException("Select working FFmpeg and ffprobe executables or allow verified tool downloads in Setup help.");
        if (!Windows && Paths.FindExecutable("tar") is null)
            throw new IOException("Install tar to unpack the verified FFmpeg tools, or select working executables in Setup help.");
    }

    public async Task<bool> Check(CancellationToken token)
    {
        var ffmpeg = await Find(settings.Ffmpeg, "ffmpeg", token);
        var ffprobe = await Find(settings.Ffprobe, "ffprobe", token);
        if (ffmpeg is not null && ffprobe is not null) return true;
        RequirePackage();
        return false;
    }

    public async Task<ManagerSettings> Resolve(CancellationToken token)
    {
        var ffmpeg = await Find(settings.Ffmpeg, "ffmpeg", token);
        var ffprobe = await Find(settings.Ffprobe, "ffprobe", token);
        if (ffmpeg is not null && ffprobe is not null) return settings with { Ffmpeg = ffmpeg, Ffprobe = ffprobe };

        RequirePackage();
        var archive = await new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log)
            .Download(Release + Archive, Archive, Hash, token);
        var stage = Paths.Child(settings.Workplace, ".tools/.ffmpeg-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        try
        {
            if (Windows) Toolchain.ExtractZip(archive, stage, token);
            else await runner.Run(Paths.FindExecutable("tar")!, ["-xJf", archive, "-C", stage], token: token);
            var unpacked = Paths.Child(stage, Package);
            foreach (var name in new[] { "ffmpeg", "ffprobe" })
            {
                var path = Paths.Child(unpacked, "bin/" + Executable(name));
                if (!File.Exists(path) || !await Works(path, token))
                    throw new IOException($"The downloaded {name} could not start on this computer.");
            }
            var previous = Paths.Child(stage, "previous");
            if (Directory.Exists(Cache)) Directory.Move(Cache, previous);
            try { Directory.Move(unpacked, Cache); }
            catch
            {
                if (Directory.Exists(previous)) Directory.Move(previous, Cache);
                throw;
            }
        }
        finally { Directory.Delete(stage, recursive: true); }
        return settings with { Ffmpeg = ffmpeg ?? CachedTool("ffmpeg"), Ffprobe = ffprobe ?? CachedTool("ffprobe") };
    }
}
