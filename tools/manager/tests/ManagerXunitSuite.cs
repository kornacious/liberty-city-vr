using LibertyManager;
using Xunit;

namespace LibertyManager.Tests;

/// <summary>
/// Standard xUnit entrypoints for `dotnet test`, wrapping the modular Manager check suites
/// while preserving the CLI runner in Program.cs (`dotnet run`, `--desktop`, `--ui`, subprocess helpers).
/// </summary>
public sealed class ManagerXunitSuite
{
    private static async Task RunSuite(string suiteName, Func<string, Func<string, Func<Task>, Task>, Task> suite)
    {
        var root = Path.Combine(
            ManagerSettings.FindRepository(),
            ".cache",
            $"manager-xunit-{suiteName}-{Guid.NewGuid():N}");
        Directory.CreateDirectory(root);
        var syntheticRepo = Path.Combine(root, "source");
        Directory.CreateDirectory(Path.Combine(syntheticRepo, "patches"));
        Directory.CreateDirectory(Path.Combine(syntheticRepo, "overlay/android/app"));
        File.WriteAllText(Path.Combine(syntheticRepo, "overlay/android/app/build.gradle.kts"), "versionCode = 600\n");
        var failures = new List<string>();
        try
        {
            await suite(root, async (name, body) =>
            {
                try { await body(); }
                catch (Exception ex) { failures.Add($"{name}: {ex.GetType().Name} / {ex.Message}"); }
            });
        }
        finally
        {
            TestCleanup.DeleteDirectory(root);
        }
        if (failures.Count > 0)
            Xunit.Assert.Fail($"{suiteName} failed ({failures.Count}):\n" + string.Join("\n", failures));
    }

    private static void Check(bool condition, string message = "Assertion failed")
    {
        if (!condition) throw new Exception(message);
    }

    [Fact]
    public Task SettingsAndPaths() => RunSuite("settings-and-paths", CoreWorkflowChecks.RunSettingsAndPaths);

    [Fact]
    public Task PrivacyAndDevices() => RunSuite("privacy-and-devices", CoreWorkflowChecks.RunPrivacyAndDevices);

    [Fact]
    public Task MusicAndModernModels() => RunSuite("music-and-modern-models", CoreWorkflowChecks.RunMusicAndModernModels);

    [Fact]
    public Task WorkflowsAndRunner() => RunSuite("workflows-and-runner", CoreWorkflowChecks.RunWorkflowsAndRunner);

    [Fact]
    public Task Setup() => RunSuite("setup", SetupChecks.Run);

    [Fact]
    public Task ReleaseInstallers() => RunSuite("release-installers", ReleaseInstallerChecks.Run);

    [Fact]
    public Task Music() => RunSuite("music", MusicChecks.Run);

    [Fact]
    public Task Radio() => RunSuite("radio", RadioChecks.Run);

    [Fact]
    public Task SaveTransfer() => RunSuite("save-transfer", SaveTransferChecks.Run);

    [Fact]
    public Task Mods() => RunSuite("mods", ModChecks.Run);

    [Fact]
    public Task PcvrMods() => RunSuite("pcvr-mods", PcvrModChecks.Run);

    [Fact]
    public Task ModPackages() => RunSuite("mod-packages", ModPackageChecks.Run);

    [Fact]
    public Task Bc7TextureCache() => RunSuite("bc7-texture-cache", Bc7TextureCacheChecks.Run);

    [Fact]
    public Task Pcvr() => RunSuite("pcvr", PcvrChecks.Run);

    [Fact]
    public Task PcvrBuilds() => RunSuite("pcvr-builds", PcvrBuildChecks.Run);

    [Fact]
    public Task Benchmarks() => RunSuite("benchmarks", BenchmarkChecks.Run);

    [Fact]
    public Task BenchmarkAssets() => RunSuite("benchmark-assets", BenchmarkAssetChecks.Run);

    [Fact]
    public Task Xbox() => RunSuite("xbox", (root, test) => XboxChecks.Run(test, Check, root));

    [Fact]
    public Task XboxAudio() => RunSuite("xbox-audio", (root, test) => XboxAudioChecks.Run(test, Check, root));

    [Fact]
    public Task XboxEffects() => RunSuite("xbox-effects", (_, test) => XboxEffectChecks.Run(test, Check));

    [Fact]
    public Task Variants() => RunSuite("variants", (root, test) => VariantChecks.Run(test, ok => Check(ok), root));

    [Fact]
    public Task ReleaseUpdates() => RunSuite("release-updates", (_, test) => ReleaseUpdateChecks.Run(test));

    [Fact]
    public Task LauncherAndCli() => RunSuite("launcher-and-cli", LauncherAndCliChecks.Run);

    [Fact]
    public Task CoreServices() => RunSuite("core-services", CoreServicesChecks.Run);

    [Fact]
    public void PatchSeries() => PatchSeriesChecks.Run();

    [Fact]
    public void HrirTool() => HrirToolChecks.Run();

    [Fact]
    public void VisualRegression() => VisualRegressionChecks.Run();

    [Fact]
    public Task ParserFuzzing() => RunSuite("parser-fuzzing", ParserFuzzChecks.Run);
}
