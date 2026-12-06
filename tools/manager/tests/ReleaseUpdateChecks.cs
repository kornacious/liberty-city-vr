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

            var defaults = new ActionOptions();
            Check(!defaults.EnableStandaloneUpdateCheck && !defaults.ForceReinstallAssets, "ActionOptions defaults opt out of internet permission and force reinstall");
            var selection = new SetupSelection(GameTarget.Quest, null, null);
            Check(!selection.EnableStandaloneUpdateCheck && !selection.ForceReinstallAssets && !selection.UpdateExistingQuestInstall, "SetupSelection defaults");
            return Task.CompletedTask;
        });
    }
}
