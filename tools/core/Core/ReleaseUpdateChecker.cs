using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed record ReleaseUpdateStatus(
    string CurrentTag,
    string LatestTag,
    bool IsUpdateAvailable,
    string ReleaseUrl);

public static partial class ReleaseUpdateChecker
{
    public const string LatestReleaseUrl = "https://github.com/kornacious/liberty-city-vr/releases/latest";
    public const string DisplayReleaseUrl = "github.com/kornacious/liberty-city-vr/releases/latest";
    private const string TagPathPrefix = "/kornacious/liberty-city-vr/releases/tag/";
    public static readonly SemVer MinimumLauncherVersion = new(0, 9, 13, false);
    public const string MinimumLauncherTag = "v0.9.13";

    [GeneratedRegex(@"^[vV]?(\d+)\.(\d+)\.(\d+)(?:[-+].*)?$", RegexOptions.CultureInvariant)]
    private static partial Regex SemVerPattern();

    public readonly record struct SemVer(int Major, int Minor, int Patch, bool IsPreRelease) : IComparable<SemVer>
    {
        public int CompareTo(SemVer other)
        {
            var c = Major.CompareTo(other.Major);
            if (c != 0) return c;
            c = Minor.CompareTo(other.Minor);
            if (c != 0) return c;
            c = Patch.CompareTo(other.Patch);
            if (c != 0) return c;
            return (IsPreRelease ? 0 : 1).CompareTo(other.IsPreRelease ? 0 : 1);
        }
    }

    public static bool TryParseSemVer(string? text, out SemVer version)
    {
        version = default;
        if (string.IsNullOrWhiteSpace(text)) return false;
        var trimmed = text.Trim();
        var match = SemVerPattern().Match(trimmed);
        if (!match.Success) return false;
        if (!int.TryParse(match.Groups[1].Value, out var major) ||
            !int.TryParse(match.Groups[2].Value, out var minor) ||
            !int.TryParse(match.Groups[3].Value, out var patch))
            return false;
        var hasPreRelease = trimmed.Contains('-', StringComparison.Ordinal);
        version = new(major, minor, patch, hasPreRelease);
        return true;
    }

    public static bool IsNewer(string? candidateTag, string? currentVersion)
    {
        if (!TryParseSemVer(candidateTag, out var candidate) || !TryParseSemVer(currentVersion, out var current))
            return false;
        return candidate.CompareTo(current) > 0;
    }

    /// <summary>
    /// Enforces the v0.9.13 minimum tag floor so the Launcher never offers or rolls back
    /// to pre-v0.9.13 releases (v0.9.11 lacked the portable PCVR Lite launcher and v0.9.12
    /// required a source repository to launch PCVR Lite).
    /// </summary>
    public static bool IsLauncherEligibleTag(string? tag) =>
        TryParseSemVer(tag, out var parsed) && parsed.CompareTo(MinimumLauncherVersion) >= 0;

    public static string? ParseTagFromLocation(Uri? location)
    {
        if (location is null) return null;
        var resolved = location.IsAbsoluteUri
            ? location
            : new Uri(new Uri("https://github.com"), location);
        if (!resolved.Scheme.Equals(Uri.UriSchemeHttps, StringComparison.OrdinalIgnoreCase) ||
            !resolved.Host.Equals("github.com", StringComparison.OrdinalIgnoreCase))
            return null;
        if (!resolved.AbsolutePath.StartsWith(TagPathPrefix, StringComparison.Ordinal))
            return null;
        var tag = resolved.AbsolutePath[TagPathPrefix.Length..].Trim('/');
        if (tag.Length == 0 || tag.Contains('/', StringComparison.Ordinal))
            return null;
        return TryParseSemVer(tag, out _) ? tag : null;
    }

    public static async Task<ReleaseUpdateStatus?> CheckAsync(string currentVersion, CancellationToken token = default)
    {
        var normalizedCurrent = currentVersion.Trim();
        if (!normalizedCurrent.StartsWith('v') && !normalizedCurrent.StartsWith('V'))
            normalizedCurrent = "v" + normalizedCurrent;
        try
        {
            using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
            timeout.CancelAfter(TimeSpan.FromSeconds(4));
            using var handler = new HttpClientHandler { AllowAutoRedirect = false };
            using var client = new HttpClient(handler);
            using var request = new HttpRequestMessage(HttpMethod.Head, LatestReleaseUrl);
            using var response = await client.SendAsync(request, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
            var tag = ParseTagFromLocation(response.Headers.Location);
            if (tag is null) return null;
            return new(normalizedCurrent, tag, IsNewer(tag, normalizedCurrent), LatestReleaseUrl);
        }
        catch (Exception ex) when (ex is HttpRequestException or TaskCanceledException or OperationCanceledException or UriFormatException)
        {
            return null;
        }
    }
}
