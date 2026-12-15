using LibertyManager;
using LibertyManager.Tests;

if (args is ["--probe-noise"])
{
    Console.Error.WriteLine("[mp3 @ synthetic] probe diagnostic");
    Console.WriteLine("{");
    Console.Error.WriteLine("[mp3 @ synthetic] another diagnostic");
    Console.WriteLine("\"format\": {\"duration\": \"10\"}}");
    return 0;
}

if (args is ["--child"])
{
    Console.WriteLine("child ready");
    await Task.Delay(TimeSpan.FromMinutes(2));
    return 0;
}

var root = Path.Combine(ManagerSettings.FindRepository(), ".cache/manager-tests-" + Guid.NewGuid().ToString("N"));
Directory.CreateDirectory(root);
var failures = 0;
var total = 0;

async Task Test(string name, Func<Task> body)
{
    total++;
    try { await body(); Console.WriteLine("PASS " + name); }
    catch (Exception error) { failures++; Console.WriteLine("FAIL " + name + ": " + error.GetType().Name + " / " + error.Message); }
}

void Assert(bool condition, string message = "Assertion failed")
{
    if (!condition) throw new Exception(message);
}

try
{
    if (args is ["--desktop"])
    {
        await PcvrChecks.Run(root, Test);
        await PcvrBuildChecks.Run(root, Test);
        await PcvrModChecks.Run(root, Test);
        await ModPackageChecks.Run(root, Test);
        await Bc7TextureCacheChecks.Run(root, Test);
        await ReleaseInstallerChecks.Run(root, Test);
        await BenchmarkChecks.Run(root, Test);
        await BenchmarkAssetChecks.Run(root, Test);
        Console.WriteLine($"{total - failures}/{total} desktop checks passed.");
        return failures == 0 ? 0 : 1;
    }

    await SetupChecks.Run(root, Test);
    await ReleaseInstallerChecks.Run(root, Test);
    await CoreWorkflowChecks.RunAll(root, Test);
    await XboxChecks.Run(Test, Assert, root);
    await XboxAudioChecks.Run(Test, Assert, root);
    await XboxEffectChecks.Run(Test, Assert);
    await VariantChecks.Run(Test, value => Assert(value), root);
    await MusicChecks.Run(root, Test);
    await RadioChecks.Run(root, Test);
    await SaveTransferChecks.Run(root, Test);
    await ModChecks.Run(root, Test);
    await PcvrModChecks.Run(root, Test);
    await ModPackageChecks.Run(root, Test);
    await Bc7TextureCacheChecks.Run(root, Test);
    await PcvrChecks.Run(root, Test);
    await PcvrBuildChecks.Run(root, Test);
    await BenchmarkChecks.Run(root, Test);
    await BenchmarkAssetChecks.Run(root, Test);
    await ReleaseUpdateChecks.Run(Test);
    await LauncherAndCliChecks.Run(root, Test);
    Console.WriteLine($"{total - failures}/{total} manager checks passed.");
    return failures == 0 ? 0 : 1;
}
finally
{
    TestCleanup.DeleteDirectory(root);
}
