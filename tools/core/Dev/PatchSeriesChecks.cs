namespace LibertyManager;

public static class PatchSeriesChecks
{
    public static void Run()
    {
        CheckSubsystemClassification();
        CheckSplitAndRoundTrip();
        CheckDirectoryAnalysisAndOverlapDetection();
    }

    private static void CheckSubsystemClassification()
    {
        Require(PatchSeriesTool.ClassifySubsystem("src/core/main.cpp") == PatchSeriesTool.CorePlatformPatch, "src/core -> 01");
        Require(PatchSeriesTool.ClassifySubsystem("src/skel/crossplatform.h") == PatchSeriesTool.CorePlatformPatch, "src/skel -> 01");
        Require(PatchSeriesTool.ClassifySubsystem("src/save/GenericGameStorage.cpp") == PatchSeriesTool.CorePlatformPatch, "src/save -> 01");
        Require(PatchSeriesTool.ClassifySubsystem("src/renderer/Renderer.cpp") == PatchSeriesTool.RenderingRwPatch, "src/renderer -> 02");
        Require(PatchSeriesTool.ClassifySubsystem("src/rw/VisibilityPlugins.cpp") == PatchSeriesTool.RenderingRwPatch, "src/rw -> 02");
        Require(PatchSeriesTool.ClassifySubsystem("src/fakerw/rpanim.cpp") == PatchSeriesTool.RenderingRwPatch, "src/fakerw -> 02");
        Require(PatchSeriesTool.ClassifySubsystem("src/control/GameLogic.cpp") == PatchSeriesTool.GameplayVrPatch, "src/control -> 03");
        Require(PatchSeriesTool.ClassifySubsystem("src/peds/PlayerPed.cpp") == PatchSeriesTool.GameplayVrPatch, "src/peds -> 03");
        Require(PatchSeriesTool.ClassifySubsystem("src/vehicles/Automobile.cpp") == PatchSeriesTool.GameplayVrPatch, "src/vehicles -> 03");
        Require(PatchSeriesTool.ClassifySubsystem("src/weapons/Weapon.cpp") == PatchSeriesTool.GameplayVrPatch, "src/weapons -> 03");
        Require(PatchSeriesTool.ClassifySubsystem("src/animation/CutsceneMgr.cpp") == PatchSeriesTool.GameplayVrPatch, "src/animation -> 03");
        Require(PatchSeriesTool.ClassifySubsystem("src/audio/DMAudio.cpp") == PatchSeriesTool.AudioPatch, "src/audio -> 04");
    }

    private static void CheckSplitAndRoundTrip()
    {
        var sample =
            "diff --git a/src/core/main.cpp b/src/core/main.cpp\n" +
            "--- a/src/core/main.cpp\n" +
            "+++ b/src/core/main.cpp\n" +
            "@@ -1 +1 @@\n" +
            "-old\n" +
            "+new\n" +
            "diff --git a/src/renderer/Renderer.cpp b/src/renderer/Renderer.cpp\n" +
            "--- a/src/renderer/Renderer.cpp\n" +
            "+++ b/src/renderer/Renderer.cpp\n" +
            "@@ -1 +1 @@\n" +
            "-a\n" +
            "+b\n" +
            "diff --git a/src/vehicles/Automobile.cpp b/src/vehicles/Automobile.cpp\n" +
            "--- a/src/vehicles/Automobile.cpp\n" +
            "+++ b/src/vehicles/Automobile.cpp\n" +
            "@@ -1 +1 @@\n" +
            "-c\n" +
            "+d\n" +
            "diff --git a/src/audio/DMAudio.cpp b/src/audio/DMAudio.cpp\n" +
            "--- a/src/audio/DMAudio.cpp\n" +
            "+++ b/src/audio/DMAudio.cpp\n" +
            "@@ -1 +1 @@\n" +
            "-e\n" +
            "+f\n";

        var buckets = PatchSeriesTool.SplitMonolithicPatch(sample);
        Require(buckets[PatchSeriesTool.CorePlatformPatch].Count == 1, "1 core file");
        Require(buckets[PatchSeriesTool.RenderingRwPatch].Count == 1, "1 renderer file");
        Require(buckets[PatchSeriesTool.GameplayVrPatch].Count == 1, "1 gameplay file");
        Require(buckets[PatchSeriesTool.AudioPatch].Count == 1, "1 audio file");

        var rebuilt = string.Concat(PatchSeriesTool.CanonicalBasePatches.SelectMany(p => buckets[p]).Select(s => s.RawText));
        Require(rebuilt == sample, "Exact byte-for-byte LF round-trip");
    }

    private static void CheckDirectoryAnalysisAndOverlapDetection()
    {
        var temp = Path.Combine(Path.GetTempPath(), "lcvr-patch-test-" + Guid.NewGuid().ToString("N")[..8]);
        try
        {
            Directory.CreateDirectory(temp);
            var coreDiff = "diff --git a/src/core/main.cpp b/src/core/main.cpp\n--- a/src/core/main.cpp\n+++ b/src/core/main.cpp\n@@ -1 +1 @@\n-a\n+b\n";
            File.WriteAllText(Path.Combine(temp, PatchSeriesTool.CorePlatformPatch), coreDiff);
            File.WriteAllText(Path.Combine(temp, PatchSeriesTool.AudioPatch), coreDiff);

            var report = PatchSeriesTool.AnalyzePatchDirectory(temp);
            Require(report.Patches.Count == 2, "Found 2 patches");
            Require(report.BaseSeriesOverlaps.Count == 1, "Detected duplicate file across base patches");
        }
        finally
        {
            if (Directory.Exists(temp))
                Directory.Delete(temp, true);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
            throw new InvalidOperationException("PatchSeriesChecks failed: " + message);
    }
}
