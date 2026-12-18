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
    public const string AllReleasesUrl = "https://github.com/kornacious/liberty-city-vr/releases";
    public const string DisplayReleaseUrl = "github.com/kornacious/liberty-city-vr/releases/latest";
    private const string TagPathPrefix = "/kornacious/liberty-city-vr/releases/tag/";

    // Game release floor (v0.9.14+): pre-v0.9.14 releases used the legacy PCVR layout and lacked
    // decoupled launcher compatibility and Pico 4 startup fixes.
    public static readonly SemVer MinimumGameVersion = new(0, 9, 14, false);
    public const string MinimumGameTag = "v0.9.14";
    public static readonly SemVer MinimumLauncherVersion = MinimumGameVersion;
    public const string MinimumLauncherTag = MinimumGameTag;

    // Decoupled Setup & Launcher release track (launcher-v1.0.0+).
    public const string LauncherTagPrefix = "launcher-v";
    public static readonly SemVer MinimumLauncherReleaseVersion = new(1, 0, 0, false);
    public const string MinimumLauncherReleaseTag = "launcher-v1.0.0";

    [GeneratedRegex(@"^[vV]?(\d+)\.(\d+)\.(\d+)(?:[-+].*)?$", RegexOptions.CultureInvariant)]
    private static partial Regex SemVerPattern();

    [GeneratedRegex(@"^(?:launcher-)?[vV]?(\d+)\.(\d+)\.(\d+)(?:[-+].*)?$", RegexOptions.CultureInvariant | RegexOptions.IgnoreCase)]
    private static partial Regex LauncherSemVerPattern();

    [GeneratedRegex(@"(?m)^\s*MIN_LAUNCHER_VERSION\s*=\s*([A-Za-z0-9.-]+)\s*$", RegexOptions.CultureInvariant)]
    private static partial Regex MinLauncherVersionPattern();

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
    /// Enforces the v0.9.14 minimum game tag floor so the Launcher never offers or rolls back
    /// to pre-v0.9.14 game releases (and never treats decoupled launcher-v* tags as game releases).
    /// </summary>
    public static bool IsGameReleaseTag(string? tag) =>
        !string.IsNullOrWhiteSpace(tag) &&
        !tag.Trim().StartsWith(LauncherTagPrefix, StringComparison.OrdinalIgnoreCase) &&
        TryParseSemVer(tag, out var parsed) &&
        parsed.CompareTo(MinimumGameVersion) >= 0;

    public static bool IsLauncherEligibleTag(string? tag) => IsGameReleaseTag(tag);

    public static bool TryParseLauncherSemVer(string? text, out SemVer version)
    {
        version = default;
        if (string.IsNullOrWhiteSpace(text)) return false;
        var trimmed = text.Trim();
        var match = LauncherSemVerPattern().Match(trimmed);
        if (!match.Success) return false;
        if (!int.TryParse(match.Groups[1].Value, out var major) ||
            !int.TryParse(match.Groups[2].Value, out var minor) ||
            !int.TryParse(match.Groups[3].Value, out var patch))
            return false;
        var versionPart = trimmed.StartsWith(LauncherTagPrefix, StringComparison.OrdinalIgnoreCase)
            ? trimmed[LauncherTagPrefix.Length..]
            : trimmed;
        var hasPreRelease = versionPart.Contains('-', StringComparison.Ordinal);
        version = new(major, minor, patch, hasPreRelease);
        return true;
    }

    /// <summary>
    /// Enforces the launcher-v1.0.0 minimum tag floor for decoupled Setup &amp; Launcher releases.
    /// </summary>
    public static bool IsLauncherReleaseTag(string? tag) =>
        !string.IsNullOrWhiteSpace(tag) &&
        tag.Trim().StartsWith(LauncherTagPrefix, StringComparison.OrdinalIgnoreCase) &&
        TryParseLauncherSemVer(tag, out var parsed) &&
        parsed.CompareTo(MinimumLauncherReleaseVersion) >= 0;

    public static bool IsLauncherNewer(string? candidateTag, string? currentVersion)
    {
        if (!TryParseLauncherSemVer(candidateTag, out var candidate) || !TryParseLauncherSemVer(currentVersion, out var current))
            return false;
        return candidate.CompareTo(current) > 0;
    }

    public static bool IsLauncherOlder(string? candidateTag, string? currentVersion)
    {
        if (!TryParseLauncherSemVer(candidateTag, out var candidate) || !TryParseLauncherSemVer(currentVersion, out var current))
            return false;
        return candidate.CompareTo(current) < 0;
    }

    public static bool IsLauncherSameVersion(string? candidateTag, string? currentVersion)
    {
        if (!TryParseLauncherSemVer(candidateTag, out var candidate) || !TryParseLauncherSemVer(currentVersion, out var current))
            return false;
        return candidate.CompareTo(current) == 0;
    }

    public static bool CanInstallLauncherVersion(string? candidateTag, string? currentVersion) =>
        IsLauncherReleaseTag(candidateTag) && !IsLauncherOlder(candidateTag, currentVersion);

    public static string FormatLauncherTag(string? versionOrTag)
    {
        var raw = string.IsNullOrWhiteSpace(versionOrTag) ? "1.0.0" : versionOrTag.Trim();
        if (raw.StartsWith(LauncherTagPrefix, StringComparison.OrdinalIgnoreCase))
            return LauncherTagPrefix + raw[LauncherTagPrefix.Length..];
        if (raw.StartsWith("launcher-", StringComparison.OrdinalIgnoreCase))
            raw = raw["launcher-".Length..];
        raw = raw.TrimStart('v', 'V');
        return LauncherTagPrefix + raw;
    }

    public static string FormatLauncherDisplayVersion(string? versionOrTag)
    {
        var raw = string.IsNullOrWhiteSpace(versionOrTag) ? "1.0.0" : versionOrTag.Trim();
        if (raw.StartsWith(LauncherTagPrefix, StringComparison.OrdinalIgnoreCase))
            return "v" + raw[LauncherTagPrefix.Length..];
        if (raw.StartsWith("launcher-", StringComparison.OrdinalIgnoreCase))
            raw = raw["launcher-".Length..];
        return raw.StartsWith('v') || raw.StartsWith('V') ? "v" + raw[1..] : "v" + raw;
    }

    public static string? ParseMinLauncherVersion(string? versionFileContent)
    {
        if (string.IsNullOrWhiteSpace(versionFileContent)) return null;
        var match = MinLauncherVersionPattern().Match(versionFileContent);
        return match.Success ? match.Groups[1].Value.Trim() : null;
    }

    public static bool MeetsMinLauncherVersion(string? currentLauncherVersion, string? minLauncherVersion)
    {
        if (string.IsNullOrWhiteSpace(minLauncherVersion)) return true;
        if (!TryParseLauncherSemVer(minLauncherVersion, out var required)) return true;
        if (!TryParseLauncherSemVer(currentLauncherVersion, out var current)) return false;
        return current.CompareTo(required) >= 0;
    }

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
