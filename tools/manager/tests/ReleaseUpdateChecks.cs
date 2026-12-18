using LibertyManager;

internal static class ReleaseUpdateChecks
{
    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception("Release update assertion failed: " + message);
    }

    public static Task Run(Func<string, Func<Task>, Task> test)
    {
        return test("GitHub release update parser, semver comparison, and standalone toggle defaults", () =>
        {
            Check(ReleaseUpdateChecker.TryParseSemVer("v0.9.10", out var v) && v is { Major: 0, Minor: 9, Patch: 10, IsPreRelease: false }, "parse v0.9.10");
            Check(ReleaseUpdateChecker.TryParseSemVer("1.2.3-rc1", out var rc) && rc is { Major: 1, Minor: 2, Patch: 3, IsPreRelease: true }, "parse prerelease");
            Check(!ReleaseUpdateChecker.TryParseSemVer("0.9", out _), "reject short version");
            Check(!ReleaseUpdateChecker.TryParseSemVer("0.9.10.1", out _), "reject four-part version");

            Check(ReleaseUpdateChecker.IsNewer("v0.9.11", "0.9.10"), "patch bump is newer");
            Check(ReleaseUpdateChecker.IsNewer("v1.0.0", "v0.9.10"), "major bump is newer");
            Check(ReleaseUpdateChecker.IsNewer("v0.9.10", "0.9.10-rc1"), "stable beats prerelease");
            Check(!ReleaseUpdateChecker.IsNewer("v0.9.10", "0.9.10"), "equal version is not newer");
            Check(!ReleaseUpdateChecker.IsNewer("v0.9.9", "0.9.10"), "older version is not newer");
            Check(!ReleaseUpdateChecker.IsNewer("v0.9.10-rc1", "0.9.10"), "prerelease does not beat stable");

            Check(ReleaseUpdateChecker.ParseTagFromLocation(new Uri("https://github.com/kornacious/liberty-city-vr/releases/tag/v0.9.11")) == "v0.9.11", "parse absolute GitHub redirect");
            Check(ReleaseUpdateChecker.ParseTagFromLocation(new Uri("/kornacious/liberty-city-vr/releases/tag/v1.0.0", UriKind.Relative)) == "v1.0.0", "parse relative GitHub redirect");
            Check(ReleaseUpdateChecker.ParseTagFromLocation(new Uri("https://example.com/kornacious/liberty-city-vr/releases/tag/v1.0.0")) is null, "reject non-GitHub host");
            Check(ReleaseUpdateChecker.ParseTagFromLocation(new Uri("https://github.com/kornacious/liberty-city-vr/releases/latest")) is null, "reject non-tag redirect");

            // Decoupled game (v0.9.14+) vs Launcher (launcher-v1.0.0+) tag tracks
            Check(!ReleaseUpdateChecker.IsGameReleaseTag("v0.9.13"), "v0.9.13 below v0.9.14 game floor");
            Check(!ReleaseUpdateChecker.IsGameReleaseTag("launcher-v1.0.0"), "launcher-v* is not a game tag");
            Check(ReleaseUpdateChecker.IsGameReleaseTag("v0.9.14"), "v0.9.14 meets game floor");
            Check(ReleaseUpdateChecker.IsGameReleaseTag("v1.0.0"), "v1.0.0 meets game floor");

            Check(!ReleaseUpdateChecker.IsLauncherReleaseTag("v0.9.14"), "game tag is not a launcher tag");
            Check(!ReleaseUpdateChecker.IsLauncherReleaseTag("launcher-v0.9.9"), "launcher-v0.9.9 below v1.0.0 floor");
            Check(ReleaseUpdateChecker.IsLauncherReleaseTag("launcher-v1.0.0"), "launcher-v1.0.0 meets launcher floor");
            Check(ReleaseUpdateChecker.IsLauncherReleaseTag("launcher-v1.2.3"), "launcher-v1.2.3 meets launcher floor");
            Check(ReleaseUpdateChecker.IsLauncherNewer("launcher-v1.0.1", "launcher-v1.0.0"), "launcher patch bump is newer");
            Check(!ReleaseUpdateChecker.IsLauncherNewer("launcher-v1.0.0", "launcher-v1.0.0"), "equal launcher version is not newer");
            Check(ReleaseUpdateChecker.IsLauncherOlder("launcher-v1.0.0", "launcher-v1.0.1"), "older launcher detected");
            Check(!ReleaseUpdateChecker.IsLauncherOlder("launcher-v1.0.1", "launcher-v1.0.1"), "equal launcher is not older");
            Check(ReleaseUpdateChecker.IsLauncherSameVersion("launcher-v1.0.1", "launcher-v1.0.1"), "same launcher version detected");
            Check(!ReleaseUpdateChecker.IsLauncherSameVersion("launcher-v1.0.0", "launcher-v1.0.1"), "different launcher versions are not same");
            Check(ReleaseUpdateChecker.CanInstallLauncherVersion("launcher-v1.0.2", "launcher-v1.0.1"), "upgrade launcher allowed");
            Check(ReleaseUpdateChecker.CanInstallLauncherVersion("launcher-v1.0.1", "launcher-v1.0.1"), "same-version reinstall allowed");
            Check(!ReleaseUpdateChecker.CanInstallLauncherVersion("launcher-v1.0.0", "launcher-v1.0.1"), "launcher rollback blocked");
            Check(ReleaseUpdateChecker.FormatLauncherTag("1.0.0") == "launcher-v1.0.0", "format launcher tag");
            Check(ReleaseUpdateChecker.FormatLauncherDisplayVersion("launcher-v1.0.0") == "v1.0.0", "format launcher display version");

            Check(ReleaseUpdateChecker.ParseMinLauncherVersion("VERSION_NAME=0.9.14\nMIN_LAUNCHER_VERSION=1.2.0\n") == "1.2.0", "parse MIN_LAUNCHER_VERSION");
            Check(ReleaseUpdateChecker.MeetsMinLauncherVersion("launcher-v1.2.0", "1.2.0"), "exact MIN_LAUNCHER_VERSION passes");
            Check(ReleaseUpdateChecker.MeetsMinLauncherVersion("launcher-v1.3.0", "1.2.0"), "newer launcher passes MIN_LAUNCHER_VERSION");
            Check(!ReleaseUpdateChecker.MeetsMinLauncherVersion("launcher-v1.0.0", "1.2.0"), "older launcher fails MIN_LAUNCHER_VERSION");

            var defaults = new ActionOptions();
            Check(!defaults.ForceReinstallAssets, "ActionOptions defaults opt out of force reinstall");
            var selection = new SetupSelection(GameTarget.Quest, null, null);
            Check(!selection.ForceReinstallAssets && !selection.UpdateExistingQuestInstall, "SetupSelection defaults");
            return Task.CompletedTask;
        });
    }
}
