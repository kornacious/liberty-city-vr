using System.Buffers.Binary;
using System.IO.Compression;
using LibertyCli;
using LibertyManager;

internal static class LauncherAndCliChecks
{
    private static void Require(bool condition, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(condition))] string? expr = null)
    {
        if (!condition) throw new Exception("Launcher/CLI check failed: " + expr);
    }

    private static byte[] MakeValidSave(byte marker)
    {
        // Build a minimal valid GTA III/re3 COMPATIBLE_SAVES payload passing LibertySave.Validate.
        // 20 blocks totaling LibertySave.PayloadBytes (201728) bytes + 4-byte checksum.
        using var ms = new MemoryStream();
        void WriteU32(uint v)
        {
            Span<byte> b = stackalloc byte[4];
            BinaryPrimitives.WriteUInt32LittleEndian(b, v);
            ms.Write(b);
        }

        // Block 0: 192 header + 16 script bytes = 208 bytes
        var b0 = new byte[208];
        BinaryPrimitives.WriteUInt32LittleEndian(b0.AsSpan(64, 4), 201729);
        BinaryPrimitives.WriteUInt32LittleEndian(b0.AsSpan(188, 4), 16);
        b0[0] = marker;
        WriteU32((uint)b0.Length);
        ms.Write(b0);

        var remaining = LibertySave.PayloadBytes - b0.Length;
        for (var i = 1; i < 20; i++)
        {
            int innerSize;
            if (i == 2) innerSize = 5484; // Garages must be 5484
            else if (i < 19) innerSize = 10888; // 4 + 10888 = 10892 (4-byte aligned, <= 55000)
            else innerSize = remaining - 4;

            var blockSize = 4 + innerSize;
            var block = new byte[blockSize];
            BinaryPrimitives.WriteUInt32LittleEndian(block.AsSpan(0, 4), (uint)innerSize);
            block[4] = marker;
            WriteU32((uint)blockSize);
            ms.Write(block);
            remaining -= blockSize;
        }
        Require(remaining == 0);

        var body = ms.ToArray();
        uint sum = 0;
        foreach (var v in body) sum += v;
        WriteU32(sum);
        var full = ms.ToArray();
        LibertySave.Validate(full);
        return full;
    }

    private static byte[] MakeValidUpstateSave(byte marker)
    {
        // Build a minimal valid Upstate Liberty COMPATIBLE_SAVES payload (identity 806916, payload 806912, garages 7480).
        using var ms = new MemoryStream();
        void WriteU32(uint v)
        {
            Span<byte> b = stackalloc byte[4];
            BinaryPrimitives.WriteUInt32LittleEndian(b, v);
            ms.Write(b);
        }

        var b0 = new byte[208];
        BinaryPrimitives.WriteUInt32LittleEndian(b0.AsSpan(64, 4), 806916);
        BinaryPrimitives.WriteUInt32LittleEndian(b0.AsSpan(188, 4), 16);
        b0[0] = marker;
        WriteU32((uint)b0.Length);
        ms.Write(b0);

        var remaining = LibertySave.UpstatePayloadBytes - b0.Length;
        for (var i = 1; i < 20; i++)
        {
            int innerSize;
            if (i == 2) innerSize = 7480; // Upstate garages must be 7480
            else if (i < 19) innerSize = 43000;
            else innerSize = remaining - 4;

            var blockSize = 4 + innerSize;
            var block = new byte[blockSize];
            BinaryPrimitives.WriteUInt32LittleEndian(block.AsSpan(0, 4), (uint)innerSize);
            block[4] = marker;
            WriteU32((uint)blockSize);
            ms.Write(block);
            remaining -= blockSize;
        }
        Require(remaining == 0);

        var body = ms.ToArray();
        uint sum = 0;
        foreach (var v in body) sum += v;
        WriteU32(sum);
        var full = ms.ToArray();
        Require(LibertySave.InspectProfile(full) == SaveProfile.Upstate);
        return full;
    }

    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        await test("ToolPathResolver displays auto-managed grayed-out paths and respects custom overrides", () =>
        {
            var work = Path.Combine(root, "tool-resolver-work");
            var repo = Path.Combine(root, "tool-resolver-repo");
            var s = new ManagerSettings
            {
                Repository = repo,
                Workplace = work,
                AndroidSdk = "",
                JavaHome = "",
                Adb = "",
                VulkanSdk = "",
                PcvrInstallDirectory = "",
                PcvrDataDirectory = "",
                PcvrUserDirectory = "",
                PcvrDependencyPrefix = ""
            };

            var sdk = ToolPathResolver.AndroidSdk(s);
            Require(sdk.Source == ToolPathSource.AutoManaged && sdk.DisplayPath.Contains(".android-sdk"));
            var jdk = ToolPathResolver.JavaHome(s);
            Require(jdk.Source == ToolPathSource.AutoManaged && jdk.DisplayPath.Contains("jdk-21.0.11+10"));
            var pcvrApp = ToolPathResolver.PcvrInstallDirectory(s, GameTarget.WindowsPcvr);
            Require(pcvrApp.Source == ToolPathSource.AutoManaged && pcvrApp.DisplayPath.Contains("windows-pcvr"));
            var deps = ToolPathResolver.DesktopDependencyPrefix(s, GameTarget.WindowsPcvr);
            Require(deps.Source == ToolPathSource.AutoManaged && deps.DisplayPath.Contains("desktop-deps"));

            var customJdk = Path.Combine(root, "custom-jdk");
            s.JavaHome = customJdk;
            var resolvedCustom = ToolPathResolver.JavaHome(s);
            Require(resolvedCustom.Source == ToolPathSource.Custom && resolvedCustom.Badge == "Custom");
            return Task.CompletedTask;
        });

        await test("GameAssetValidator reports per-variant missing and invalid paths for Settings redirect", () =>
        {
            var validPc = Path.Combine(root, "valid-pc-gta3");
            foreach (var d in new[] { "data", "TEXT", "anim", "models", "movies", "Audio" })
                Directory.CreateDirectory(Path.Combine(validPc, d));
            File.WriteAllText(Path.Combine(validPc, "Audio", "sfx.RAW"), "raw");
            File.WriteAllText(Path.Combine(validPc, "Audio", "sfx.SDT"), "sdt");

            var badPc = Path.Combine(root, "bad-pc-gta3");
            Directory.CreateDirectory(badPc);
            var badIso = Path.Combine(root, "bad-xbox.iso");
            File.WriteAllText(badIso, "not an xdvdfs iso");

            var s = new ManagerSettings { Workplace = Path.Combine(root, "gav-work"), GameDirectory = "", XboxIsoPath = "" };

            // Both enabled & missing -> both flagged
            var bothMissing = GameAssetValidator.ValidateForBuild(s, new ActionOptions { Target = GameTarget.WindowsPcvr, InstallPcVariant = true, InstallXboxVariant = true });
            Require(!bothMissing.IsValid && bothMissing.PcError is not null && bothMissing.XboxError is not null);

            // PC enabled & invalid, Xbox unchecked -> only PC flagged
            var pcInvalid = GameAssetValidator.ValidateForBuild(s with { GameDirectory = badPc }, new ActionOptions { Target = GameTarget.WindowsPcvr, InstallPcVariant = true, InstallXboxVariant = false });
            Require(!pcInvalid.IsValid && pcInvalid.PcError is not null && pcInvalid.XboxError is null);

            // PC valid, Xbox enabled & invalid -> only Xbox flagged
            var xboxInvalid = GameAssetValidator.ValidateForBuild(s with { GameDirectory = validPc, XboxIsoPath = badIso }, new ActionOptions { Target = GameTarget.WindowsPcvr, InstallPcVariant = true, InstallXboxVariant = true });
            Require(!xboxInvalid.IsValid && xboxInvalid.PcError is null && xboxInvalid.XboxError is not null);

            // PC valid, Xbox unchecked -> valid!
            var ok = GameAssetValidator.ValidateForBuild(s with { GameDirectory = validPc }, new ActionOptions { Target = GameTarget.WindowsPcvr, InstallPcVariant = true, InstallXboxVariant = false });
            Require(ok.IsValid);

            // BuildOnly bypasses retail asset checks
            var buildOnly = GameAssetValidator.ValidateForBuild(s, new ActionOptions { Target = GameTarget.WindowsPcvr, PcvrBuildOnly = true, InstallPcVariant = true });
            Require(buildOnly.IsValid);
            return Task.CompletedTask;
        });

        await test("ReleaseUpdateChecker and RepoUpdater enforce v0.9.14 minimum tag floor and safe git switching", async () =>
        {
            Require(!ReleaseUpdateChecker.IsLauncherEligibleTag("v0.9.13"));
            Require(!ReleaseUpdateChecker.IsLauncherEligibleTag("v0.9.12"));
            Require(!ReleaseUpdateChecker.IsLauncherEligibleTag("v0.9.11"));
            Require(!ReleaseUpdateChecker.IsLauncherEligibleTag("v0.9.10"));
            Require(!ReleaseUpdateChecker.IsLauncherEligibleTag("0.9.0"));
            Require(!ReleaseUpdateChecker.IsLauncherEligibleTag("launcher-v1.0.0"));
            Require(ReleaseUpdateChecker.IsLauncherEligibleTag("v0.9.14"));
            Require(ReleaseUpdateChecker.IsLauncherEligibleTag("v0.9.15"));
            Require(ReleaseUpdateChecker.IsLauncherEligibleTag("v1.0.0"));

            const string lsRemote = """
                1111111111111111111111111111111111111111	refs/tags/v0.9.11
                2222222222222222222222222222222222222222	refs/tags/v0.9.13
                3333333333333333333333333333333333333333	refs/tags/v0.9.14
                4444444444444444444444444444444444444444	refs/tags/v0.9.15
                5555555555555555555555555555555555555555	refs/tags/launcher-v1.0.0
                """;
            var parsed = RepoUpdater.ParseEligibleLsRemoteTags(lsRemote);
            Require(parsed.Count == 2);
            Require(parsed[0].Tag == "v0.9.15");
            Require(parsed[1].Tag == "v0.9.14");

            // End-to-end local bare Git repository test for tag checkout + bleeding edge HEAD + floor guard.
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            var bare = Path.Combine(root, "remote-bare.git");
            var seed = Path.Combine(root, "remote-seed");
            var client = Path.Combine(root, "client-checkout");
            Directory.CreateDirectory(bare);
            Directory.CreateDirectory(seed);

            await runner.Run("git", ["init", "--bare", "-q", bare], showOutput: false);
            await runner.Run("git", ["init", "-q", "--initial-branch=main", seed], showOutput: false);
            async Task SeedGit(params string[] a) => await runner.Run("git", new[] { "-C", seed }.Concat(a), showOutput: false);
            async Task CommitSeed(string msg) => await SeedGit("-c", "user.name=Test", "-c", "user.email=test@example.invalid", "-c", "core.hooksPath=/dev/null", "commit", "-q", "-m", msg);

            // Commit 1: v0.9.13 (below v0.9.14 minimum floor)
            Directory.CreateDirectory(Path.Combine(seed, "overlay/android/app"));
            Directory.CreateDirectory(Path.Combine(seed, "patches"));
            Directory.CreateDirectory(Path.Combine(seed, "tools/manager"));
            Directory.CreateDirectory(Path.Combine(seed, "tools/cli"));
            File.WriteAllText(Path.Combine(seed, "overlay/VERSION"), "VERSION_CODE=913\nVERSION_NAME=0.9.13\n");
            File.WriteAllText(Path.Combine(seed, "overlay/android/app/build.gradle.kts"), "versionCode = 913\n");
            File.WriteAllText(Path.Combine(seed, "tools/cli/LibertyCli.csproj"), "<Project />");
            File.WriteAllText(Path.Combine(seed, "tools/manager/LibertyVRLauncher.csproj"), "<Project />");
            await SeedGit("add", ".");
            await CommitSeed("v0.9.13");
            await SeedGit("tag", "v0.9.13");

            // Commit 2: v0.9.14 (minimum eligible release)
            File.WriteAllText(Path.Combine(seed, "overlay/VERSION"), "VERSION_CODE=914\nVERSION_NAME=0.9.14\n");
            File.WriteAllText(Path.Combine(seed, "overlay/android/app/build.gradle.kts"), "versionCode = 914\n");
            await SeedGit("add", ".");
            await CommitSeed("v0.9.14");
            await SeedGit("tag", "v0.9.14");

            // Commit 3: main HEAD (bleeding edge)
            File.WriteAllText(Path.Combine(seed, "overlay/VERSION"), "VERSION_CODE=915\nVERSION_NAME=0.9.15\n");
            File.WriteAllText(Path.Combine(seed, "overlay/android/app/build.gradle.kts"), "versionCode = 915\n");
            await SeedGit("add", ".");
            await CommitSeed("bleeding edge");
            await SeedGit("push", "-q", bare, "main", "--tags");

            await runner.Run("git", ["clone", "-q", "--branch", "main", bare, client], showOutput: false);
            var settings = new ManagerSettings { Repository = client, Workplace = Path.Combine(root, "updater-work"), AllowToolDownloads = true };
            var updater = new RepoUpdater(settings, runner, log);

            var overview = await updater.FetchOverviewAsync(default, queryRemote: true, remoteUrl: bare);
            Require(overview.EligibleTags.Count == 1 && overview.EligibleTags[0].Tag == "v0.9.14");
            Require(overview.BleedingEdge is not null);

            // Reject pre-v0.9.14 rollback
            var rejectedOld = false;
            try { await updater.UpdateRepositoryAsync(new(false, "v0.9.13"), default, remoteUrl: bare); }
            catch (InvalidDataException) { rejectedOld = true; }
            Require(rejectedOld);

            // Switch to v0.9.14 tag (detached)
            await updater.UpdateRepositoryAsync(new(false, "v0.9.14"), default, remoteUrl: bare);
            var tagVer = File.ReadAllText(Path.Combine(client, "overlay/VERSION"));
            Require(tagVer.Contains("914"));

            // Switch back to Bleeding Edge (main HEAD)
            await updater.UpdateRepositoryAsync(new(true, null), default, remoteUrl: bare);
            var headVer = File.ReadAllText(Path.Combine(client, "overlay/VERSION"));
            Require(headVer.Contains("915"));
        });

        await test("SaveArchive exports/imports partial and full ZIP sets and detects occupied slot conflicts", () =>
        {
            var srcDir = Path.Combine(root, "save-src");
            var emptyDest = Path.Combine(root, "save-empty-dest");
            var occupiedDest = Path.Combine(root, "save-occ-dest");
            var backups = Path.Combine(root, "save-backups");
            Directory.CreateDirectory(srcDir);
            Directory.CreateDirectory(occupiedDest);

            var slot1 = MakeValidSave(1);
            var slot2 = MakeValidSave(2);
            var upstateSlot3 = MakeValidUpstateSave(3);
            var autosave = MakeValidSave(9);
            var existingSlot1 = MakeValidSave(77);

            File.WriteAllBytes(Path.Combine(srcDir, "GTA3sf1.b"), slot1);
            File.WriteAllBytes(Path.Combine(srcDir, "GTA3sf2.b"), slot2);
            File.WriteAllBytes(Path.Combine(srcDir, "GTA3sf3.b"), upstateSlot3);
            File.WriteAllBytes(Path.Combine(srcDir, "GTA3sfautosave.b"), autosave);
            File.WriteAllBytes(Path.Combine(occupiedDest, "GTA3sf1.b"), existingSlot1);

            var inspected = SaveArchive.InspectDirectory(srcDir);
            Require(inspected[0].Occupied && inspected[0].IsValid && inspected[0].DetectedProfile == SaveProfile.Classic);
            Require(inspected[1].Occupied && inspected[1].IsValid && inspected[1].DetectedProfile == SaveProfile.Classic);
            Require(inspected[2].Occupied && inspected[2].IsValid && inspected[2].DetectedProfile == SaveProfile.Upstate);
            Require(!inspected[3].Occupied);
            Require(inspected[8].Occupied && inspected[8].IsValid);

            // Partial export (Slot 1 & Autosave)
            var partialZip = Path.Combine(root, "partial-saves.zip");
            var exportedPartial = SaveArchive.ExportZip(srcDir, [1, 9], partialZip, SaveProfile.Classic);
            Require(exportedPartial.Slots.SequenceEqual([1, 9]));

            // Full export (all occupied including Upstate slot 3)
            var fullZip = Path.Combine(root, "full-saves.zip");
            var exportedFull = SaveArchive.ExportZip(srcDir, null, fullZip, SaveProfile.Upstate);
            Require(exportedFull.Slots.SequenceEqual([1, 2, 3, 9]));

            // Inspect against empty destination -> 0 conflicts (proceed without warning!)
            var emptyCheck = SaveArchive.InspectZip(fullZip, emptyDest);
            Require(emptyCheck.ContainedSlots.SequenceEqual([1, 2, 3, 9]));
            Require(emptyCheck.OccupiedDestinationSlots.Length == 0);
            Require(emptyCheck.ArchiveProfile == SaveProfile.Upstate);

            var emptyImport = SaveArchive.ImportZip(fullZip, emptyDest, backups);
            Require(emptyImport.Slots.SequenceEqual([1, 2, 3, 9]) && emptyImport.BackedUpCount == 0);
            Require(File.ReadAllBytes(Path.Combine(emptyDest, "GTA3sf1.b")).SequenceEqual(slot1));
            Require(File.ReadAllBytes(Path.Combine(emptyDest, "GTA3sf3.b")).SequenceEqual(upstateSlot3));

            // Inspect against occupied destination -> Slot 1 conflict detected!
            var conflictCheck = SaveArchive.InspectZip(partialZip, occupiedDest);
            Require(conflictCheck.OccupiedDestinationSlots.SequenceEqual([1]));

            var overwriteImport = SaveArchive.ImportZip(partialZip, occupiedDest, backups);
            Require(overwriteImport.Slots.SequenceEqual([1, 9]) && overwriteImport.BackedUpCount == 1);
            Require(File.ReadAllBytes(Path.Combine(occupiedDest, "GTA3sf1.b")).SequenceEqual(slot1));
            Require(Directory.GetFiles(Path.Combine(backups, "backups"), "*.zip-import.bak", SearchOption.AllDirectories).Length == 1);

            // Active PCVR save directory resolution (Classic vs Upstate)
            var s = new ManagerSettings { Workplace = Path.Combine(root, "save-resolve-work") };
            var classicDir = SaveTransfer.ResolvePcvrSaveDirectory(s, GameTarget.WindowsPcvr, SaveProfile.Classic);
            var upstateDir = SaveTransfer.ResolvePcvrSaveDirectory(s, GameTarget.WindowsPcvr, SaveProfile.Upstate);
            Require(classicDir.EndsWith(Path.Combine("user", "userfiles"), Paths.Comparison));
            Require(upstateDir.EndsWith(Path.Combine("user", "userfiles", "upstate-liberty-1.1.2"), Paths.Comparison));
            return Task.CompletedTask;
        });

        await test("AuxiliaryBuildDetector accurately detects built vs unbuilt Vehicle Editor", () =>
        {
            var work = Path.Combine(root, "aux-detect-work");
            var s = new ManagerSettings { Workplace = work };
            var unbuilt = AuxiliaryBuildDetector.DetectVehicleEditor(s);
            Require(!unbuilt.IsBuilt);

            var editorDir = Directory.CreateDirectory(Path.Combine(work, "vehicle-editor")).FullName;
            var exe = Path.Combine(editorDir, OperatingSystem.IsWindows() ? "liberty-vehicle-editor.exe" : "liberty-vehicle-editor");
            File.WriteAllText(exe, "fixture");
            var built = AuxiliaryBuildDetector.DetectVehicleEditor(s);
            Require(built.IsBuilt && built.ExecutablePath == Path.GetFullPath(exe));
            return Task.CompletedTask;
        });

        await test("LibertyCli parses out-of-the-box create-installers and build-pcvr flags cleanly", async () =>
        {
            var baseSettings = new ManagerSettings { Repository = ManagerSettings.FindRepository(), Workplace = Path.Combine(root, "cli-work") };

            // Zero-argument create-installers defaults to host OS
            var (winDefault, _) = CliRunner.ParseCreateInstallersArgs([], baseSettings, isWindowsOverride: true, isLinuxOverride: false);
            Require(winDefault.ReleaseBuildWindows && !winDefault.ReleaseBuildLinux);

            var (linuxDefault, _) = CliRunner.ParseCreateInstallersArgs([], baseSettings, isWindowsOverride: false, isLinuxOverride: true);
            Require(!linuxDefault.ReleaseBuildWindows && linuxDefault.ReleaseBuildLinux);

            var (allOpts, allSettings) = CliRunner.ParseCreateInstallersArgs(["--all", "--tag", "v0.9.11", "--output", Path.Combine(root, "rel"), "--no-downloads"], baseSettings);
            Require(allOpts.ReleaseBuildWindows && allOpts.ReleaseBuildLinux);
            Require(allOpts.ReleaseTag == "v0.9.11");
            Require(!allSettings.AllowToolDownloads);

            var (pcvrOpts, pcvrSettings) = CliRunner.ParseBuildPcvrArgs(
                ["--windows", "--gpu-tests", "--audio-tests", "--render-debug", "--build-only", "--workplace", Path.Combine(root, "pcvr-work"), "--repo", baseSettings.Repository],
                baseSettings);
            Require(pcvrOpts.Target == GameTarget.WindowsPcvr && pcvrOpts.PcvrGpuTests && pcvrOpts.PcvrAudioTests && pcvrOpts.PcvrBuildRenderDebug && pcvrOpts.PcvrBuildOnly);
            Require(pcvrSettings.Workplace == Path.Combine(root, "pcvr-work") && pcvrSettings.Repository == baseSettings.Repository);

            var helpCode = await CliRunner.ExecuteAsync(["--help"], default);
            Require(helpCode == 0);
            var listCode = await CliRunner.ExecuteAsync(["tool", "--list"], default);
            Require(listCode == 0);
        });

        await test("QuestDevice parses installed APK version and Workflows prevents Android APK downgrades", () =>
        {
            const string sampleDumpsys = """
                Packages:
                  Package [com.libertyvr.quest] (1234abcd):
                    versionCode=911 minSdk=29 targetSdk=34
                    versionName=0.9.11
                """;
            var parsed = QuestDevice.ParseDumpsysPackageVersion(sampleDumpsys);
            Require(parsed is { VersionCode: 911, VersionName: "0.9.11" });
            Require(QuestDevice.ParseDumpsysPackageVersion("Unable to find package: com.libertyvr.quest") is null);

            // Same version or upgrade or fresh install -> allowed
            Workflows.EnsureNoDowngrade(911, "0.9.11", parsed, "Quest 3");
            Workflows.EnsureNoDowngrade(912, "0.9.12", parsed, "Quest 3");
            Workflows.EnsureNoDowngrade(910, "0.9.10", null, "Quest 3");

            // Downgrade (910 over 911) -> blocked before build!
            var blocked = false;
            try { Workflows.EnsureNoDowngrade(910, "0.9.10", parsed, "Quest 3"); }
            catch (IOException ex) { blocked = ex.Message.Contains("0.9.11") && ex.Message.Contains("personal Quest 3 device"); }
            Require(blocked);
            return Task.CompletedTask;
        });

        await test("LibertySetup removes Tools & Utilities from SetupWindow UI", () =>
        {
            var repo = ManagerSettings.FindRepository();
            var axaml = File.ReadAllText(Path.Combine(repo, "tools", "setup", "SetupWindow.axaml"));
            var cs = File.ReadAllText(Path.Combine(repo, "tools", "setup", "SetupWindow.axaml.cs"));
            Require(!axaml.Contains("ToolsButton", StringComparison.Ordinal));
            Require(!cs.Contains("RenderTools(", StringComparison.Ordinal));
            Require(cs.Contains("Open Liberty City VR Launcher", StringComparison.Ordinal));
            return Task.CompletedTask;
        });

        await test("PreLaunchAssets detects PC/Xbox variants, preserves vr_settings.ini, and saves all Tri-Pack III options", () =>
        {
            var work = Path.Combine(root, "prelaunch-pcvr-work");
            var settings = new ManagerSettings { Workplace = work };
            var paths = PcvrPaths.From(settings, GameTarget.WindowsPcvr);
            Directory.CreateDirectory(paths.Data);
            Directory.CreateDirectory(paths.User);
            File.WriteAllText(Path.Combine(paths.Data, ".libertyvr-pcvr-data"), "pcvr\n");

            static void SeedVariant(string dataRoot, string id)
            {
                var dir = Path.Combine(dataRoot, "variants", id);
                Directory.CreateDirectory(dir);
                foreach (var rel in VariantInstaller.Required)
                {
                    var full = Path.Combine(dir, rel.Replace('/', Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(full)!);
                    File.WriteAllText(full, id + ":" + rel);
                }
                VariantInstaller.Seal(dir, id);
            }

            // 1. Xbox-only detection before vr_settings.ini exists
            SeedVariant(paths.Data, "xbox");
            var xboxOnly = PreLaunchAssets.InspectPcvr(settings, GameTarget.WindowsPcvr);
            Require(!xboxOnly.Variants.PcInstalled && xboxOnly.Variants.XboxInstalled);
            Require(xboxOnly.Variants.ActiveVariant == "xbox");
            Require(!xboxOnly.TriPack.Installed);

            var rejectedMissingPc = false;
            try { PreLaunchAssets.SetPcvrVariant(paths, "pc"); }
            catch (IOException) { rejectedMissingPc = true; }
            Require(rejectedMissingPc);

            // 2. Both PC & Xbox + Tri-Pack III v16 with .install-defaults + existing vr_settings.ini
            SeedVariant(paths.Data, "pc");
            var triDir = Path.Combine(paths.Data, "mods", PcvrTriPack.Id);
            Directory.CreateDirectory(triDir);
            File.WriteAllText(Path.Combine(triDir, "inventory.txt"), "LCVR_TRI_PACK_PC_16\n");
            File.WriteAllText(Path.Combine(triDir, ".install-defaults"), "1\n");

            var iniPath = PreLaunchAssets.ResolvePcvrSettingsPath(paths);
            Require(iniPath == Path.Combine(paths.Data, "vr_settings.ini"));
            File.WriteAllText(iniPath, "; user comment\n[Audio]\nVolume=80\n\n[VR]\nDynamicLights=2\nTurnMode=1\n");

            var both = PreLaunchAssets.InspectPcvr(settings, GameTarget.WindowsPcvr);
            Require(both.Variants.PcInstalled && both.Variants.XboxInstalled && both.Variants.ActiveVariant == "pc");
            Require(both.TriPack.Installed && both.TriPack.Batch == 16 && both.TriPack.InstallDefaultsMarker);
            Require(both.TriPack.Vehicles && both.TriPack.HudRadar && both.TriPack.Weapons && both.TriPack.Fonts && both.TriPack.Particles && both.TriPack.Claude);
            Require(!both.TriPack.PoliceBeta && both.TriPack.PatriotLivery == 0 && both.TriPack.CubanLivery == 0 && both.TriPack.VehicleData == 0);

            // Switch to Original Xbox and verify unrelated keys/comments survive
            PreLaunchAssets.SetPcvrVariant(paths, "xbox");
            var afterXbox = PreLaunchAssets.InspectPcvr(settings, GameTarget.WindowsPcvr);
            Require(afterXbox.Variants.ActiveVariant == "xbox");
            var iniAfterXbox = File.ReadAllText(iniPath);
            Require(iniAfterXbox.Contains("; user comment") && iniAfterXbox.Contains("[Audio]") && iniAfterXbox.Contains("Volume=80"));
            Require(iniAfterXbox.Contains("DynamicLights=2") && iniAfterXbox.Contains("TurnMode=1") && iniAfterXbox.Contains("ModelSet=1"));

            // Save custom Tri-Pack III options (all 10 keys)
            var customTri = afterXbox.TriPack with
            {
                Vehicles = true,
                PoliceBeta = true,
                PatriotLivery = 4,
                CubanLivery = 1,
                VehicleData = 1,
                HudRadar = false,
                Weapons = true,
                Fonts = true,
                Particles = false,
                Claude = true
            };
            PreLaunchAssets.SavePcvrTriPack(paths, customTri);
            var afterTri = PreLaunchAssets.InspectPcvr(settings, GameTarget.WindowsPcvr);
            Require(afterTri.Variants.ActiveVariant == "xbox");
            Require(afterTri.TriPack.Vehicles && afterTri.TriPack.PoliceBeta);
            Require(afterTri.TriPack.PatriotLivery == 4 && afterTri.TriPack.CubanLivery == 1 && afterTri.TriPack.VehicleData == 1);
            Require(!afterTri.TriPack.HudRadar && afterTri.TriPack.Weapons && afterTri.TriPack.Fonts && !afterTri.TriPack.Particles && afterTri.TriPack.Claude);
            Require(afterTri.TriPack.ActivePackCount == 4);

            // 3. Portable PCVR settings path resolves under <user>/configs/vr_settings.ini
            Directory.CreateDirectory(paths.Install);
            File.WriteAllText(Path.Combine(paths.Install, ".portable-pcvr"), "WindowsPcvr\n");
            var portableIni = PreLaunchAssets.ResolvePcvrSettingsPath(paths);
            Require(portableIni == Path.Combine(paths.User, "configs", "vr_settings.ini"));
            return Task.CompletedTask;
        });

        await test("PreLaunchAssets and PcvrTriPack support Linux PCVR Tri-Pack III inspection, settings, and target validation", () =>
        {
            var work = Path.Combine(root, "prelaunch-linux-tripack-work");
            var settings = new ManagerSettings { Workplace = work };
            var linuxPaths = PcvrPaths.From(settings, GameTarget.LinuxPcvr);
            Directory.CreateDirectory(linuxPaths.Install);
            Directory.CreateDirectory(linuxPaths.Data);
            Directory.CreateDirectory(linuxPaths.User);
            File.WriteAllText(Path.Combine(linuxPaths.Data, ".libertyvr-pcvr-data"), "pcvr\n");
            File.WriteAllText(Path.Combine(linuxPaths.Install, ".portable-pcvr"), "LinuxPcvr\n");
            File.WriteAllText(Path.Combine(linuxPaths.Install, PcvrMods.Capabilities), "upstate-liberty/1\ntri-pack-iii/1\nportable-engine/1\n");

            PcvrTriPack.RequireEngineAt(linuxPaths.Install);
            PcvrTriPack.RequireTarget(PcvrWorkflow.HostTarget);

            var questRejected = false;
            try { PcvrTriPack.RequireTarget(GameTarget.Quest); }
            catch (PlatformNotSupportedException) { questRejected = true; }
            Require(questRejected);

            var triDir = Path.Combine(linuxPaths.Data, "mods", PcvrTriPack.Id);
            Directory.CreateDirectory(triDir);
            File.WriteAllText(Path.Combine(triDir, "inventory.txt"), "LCVR_TRI_PACK_PC_16\n");
            File.WriteAllText(Path.Combine(triDir, ".install-defaults"), "1\n");

            var initial = PreLaunchAssets.InspectPcvr(settings, GameTarget.LinuxPcvr);
            Require(initial.TriPack.Installed && initial.TriPack.EngineSupported && initial.TriPack.Batch == 16);
            Require(initial.TriPack.Vehicles && initial.TriPack.HudRadar && initial.TriPack.Weapons && initial.TriPack.Fonts && initial.TriPack.Particles && initial.TriPack.Claude);

            var updated = initial.TriPack with
            {
                Vehicles = true,
                PoliceBeta = true,
                PatriotLivery = 3,
                CubanLivery = 1,
                VehicleData = 1,
                HudRadar = false,
                Weapons = true,
                Fonts = false,
                Particles = true,
                Claude = false
            };
            PreLaunchAssets.SavePcvrTriPack(linuxPaths, updated);
            var reloaded = PreLaunchAssets.InspectPcvr(settings, GameTarget.LinuxPcvr);
            Require(reloaded.TriPack.EngineSupported);
            Require(reloaded.TriPack.Vehicles && reloaded.TriPack.PoliceBeta);
            Require(reloaded.TriPack.PatriotLivery == 3 && reloaded.TriPack.CubanLivery == 1 && reloaded.TriPack.VehicleData == 1);
            Require(!reloaded.TriPack.HudRadar && reloaded.TriPack.Weapons && !reloaded.TriPack.Fonts && reloaded.TriPack.Particles && !reloaded.TriPack.Claude);
            Require(reloaded.TriPack.ActivePackCount == 3);

            var questSaveRejected = false;
            try { PreLaunchAssets.SavePcvrTriPack(linuxPaths with { Target = GameTarget.Quest }, updated); }
            catch (PlatformNotSupportedException) { questSaveRejected = true; }
            Require(questSaveRejected);
            return Task.CompletedTask;
        });

        await test("PreLaunchAssets inspects and updates standalone headset variants, ASTC, and Upstate Liberty", async () =>
        {
            var pushedIni = "";
            var forceStopped = false;
            var runner = new FakeHeadsetRunner(
                onPushedIni: text => pushedIni = text,
                onForceStop: () => forceStopped = true);
            using var log = new PrivateLog(Path.Combine(root, "headset-prelaunch.log"));
            var device = new QuestDevice(runner, log, "adb", "TEST_SYNTHETIC_HEADSET");
            var settings = new ManagerSettings { Workplace = Path.Combine(root, "hs-work") };

            var state = await PreLaunchAssets.InspectHeadsetAsync(device, settings, runner, log, default);
            Require(state.InstalledApk is { VersionCode: 911, VersionName: "0.9.11" });
            Require(state.Variants.PcInstalled && state.Variants.XboxInstalled && state.Variants.ActiveVariant == "xbox");
            Require(state.Upstate.Installed && state.Upstate.Enabled && state.Upstate.Supported);
            Require(state.PcAstcAvailable && state.XboxAstcAvailable && state.AstcRequested && state.AstcAvailableForActive);

            await PreLaunchAssets.SetHeadsetVariantAsync(device, "pc", default);
            Require(forceStopped);
            Require(pushedIni.Contains("ModelSet=0") && pushedIni.Contains("AstcTextures=1") && pushedIni.Contains("DynamicLights=2"));

            // When AstcTextures is omitted in vr_settings.ini, default to enabled (matching runtime default)
            var defaultRunner = new FakeHeadsetRunner(_ => { }, () => { }, iniContent: "[VR]\nModelSet=1\n");
            var defaultDevice = new QuestDevice(defaultRunner, log, "adb", "TEST_SYNTHETIC_HEADSET");
            var defaultState = await PreLaunchAssets.InspectHeadsetAsync(defaultDevice, settings, defaultRunner, log, default);
            Require(defaultState.AstcRequested && defaultState.AstcAvailableForActive);

            // Explicit AstcTextures=0 disables ASTC
            var disabledRunner = new FakeHeadsetRunner(_ => { }, () => { }, iniContent: "[VR]\nModelSet=1\nAstcTextures=0\n");
            var disabledDevice = new QuestDevice(disabledRunner, log, "adb", "TEST_SYNTHETIC_HEADSET");
            var disabledState = await PreLaunchAssets.InspectHeadsetAsync(disabledDevice, settings, disabledRunner, log, default);
            Require(!disabledState.AstcRequested && disabledState.AstcAvailableForActive);
        });

        await test("LauncherProfiles resolves Full, PcvrPortable (movable), and StandaloneHeadset modes cleanly", () =>
        {
            var emptyDir = Directory.CreateDirectory(Path.Combine(root, "profile-full")).FullName;
            var full = LauncherProfiles.Load(emptyDir);
            Require(full.IsFull && !full.IsPcvrPortable && !full.IsStandaloneHeadset && full.IsolatedSettingsDirectory is null);

            // Simulate a portable PCVR install at rootA, then move it to rootB to prove full portability
            var rootA = Directory.CreateDirectory(Path.Combine(root, "portable-a")).FullName;
            var launcherA = Directory.CreateDirectory(Path.Combine(rootA, "launcher")).FullName;
            var toolsA = Directory.CreateDirectory(Path.Combine(launcherA, "tools")).FullName;
            var convName = OperatingSystem.IsLinux() ? "xbox-convert" : "xbox-convert.exe";
            File.WriteAllText(Path.Combine(toolsA, convName), "tool");
            LauncherProfiles.Write(Path.Combine(launcherA, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.PcvrPortable),
                InstallRoot = "..",
                Target = PcvrWorkflow.HostTarget.ToString(),
                InstalledTag = "v0.9.12",
                ToolsDirectory = "tools"
            });

            var rootB = Path.Combine(root, "portable-b");
            Directory.Move(rootA, rootB);
            var loaded = LauncherProfiles.Load(Path.Combine(rootB, "launcher"));
            Require(loaded.IsPcvrPortable);
            Require(string.Equals(loaded.InstallRoot, Path.GetFullPath(rootB), Paths.Comparison));
            Require(loaded.PortablePcvrPaths is { } pp && string.Equals(pp.Data, Path.Combine(rootB, "data"), Paths.Comparison));
            Require(loaded.IsolatedSettingsDirectory is not null && loaded.IsolatedSettingsDirectory.StartsWith(Path.Combine(rootB, "user"), Paths.Comparison));
            Require(loaded.FindBundledXboxConverter() is not null);
            Require(loaded.InstalledTag == "v0.9.12");

            // StandaloneHeadset profile
            var hsWork = Directory.CreateDirectory(Path.Combine(root, "hs-workplace")).FullName;
            var hsDir = Directory.CreateDirectory(Path.Combine(hsWork, "HeadsetLauncher")).FullName;
            LauncherProfiles.Write(Path.Combine(hsDir, LauncherProfile.FileName), new LauncherProfile
            {
                Mode = nameof(LauncherMode.StandaloneHeadset),
                Workplace = "..",
                InstalledTag = "v0.9.12"
            });
            var hsLoaded = LauncherProfiles.Load(hsDir);
            Require(hsLoaded.IsStandaloneHeadset);
            Require(string.Equals(hsLoaded.Workplace, Path.GetFullPath(hsWork), Paths.Comparison));

            // Parent launcher scripts (.bat for Windows, .sh for Linux) one folder above launcher / HeadsetLauncher
            var winPcvrScript = LauncherProfiles.WriteParentLauncherScript(rootB, "launcher", GameTarget.WindowsPcvr);
            Require(Path.GetFileName(winPcvrScript) == "LAUNCHER.bat" && File.ReadAllText(winPcvrScript).Contains(@"launcher\LibertyVRLauncher.exe", StringComparison.Ordinal));
            var linuxPcvrScript = LauncherProfiles.WriteParentLauncherScript(rootB, "launcher", GameTarget.LinuxPcvr);
            Require(Path.GetFileName(linuxPcvrScript) == "LAUNCHER.sh" && File.ReadAllText(linuxPcvrScript).Contains("launcher/LibertyVRLauncher", StringComparison.Ordinal));
            var winHsScript = LauncherProfiles.WriteParentLauncherScript(hsWork, "HeadsetLauncher", GameTarget.WindowsPcvr);
            Require(Path.GetFileName(winHsScript) == "HEADSET-LAUNCHER.bat" && File.ReadAllText(winHsScript).Contains(@"HeadsetLauncher\LibertyVRLauncher.exe", StringComparison.Ordinal));
            var linuxHsScript = LauncherProfiles.WriteParentLauncherScript(hsWork, "HeadsetLauncher", GameTarget.LinuxPcvr);
            Require(Path.GetFileName(linuxHsScript) == "HEADSET-LAUNCHER.sh" && File.ReadAllText(linuxHsScript).Contains("HeadsetLauncher/LibertyVRLauncher", StringComparison.Ordinal));
            return Task.CompletedTask;
        });

        await test("PcvrPortableUpdater packages app+launcher only (no data/user) and applies atomic updates preserving saves", async () =>
        {
            var target = GameTarget.WindowsPcvr;
            var repo = Directory.CreateDirectory(Path.Combine(root, "upd-repo")).FullName;
            File.WriteAllText(Path.Combine(repo, "LICENSE"), "MIT\n");
            File.WriteAllText(Path.Combine(repo, "NOTICE.md"), "Notices\n");

            static void SeedPortableApp(string appDir, string markerContent)
            {
                Directory.CreateDirectory(Path.Combine(appDir, "openxr-notices"));
                File.WriteAllText(Path.Combine(appDir, "libertyvr-game.exe"), markerContent);
                File.WriteAllText(Path.Combine(appDir, "openxr_loader.dll"), "oxr");
                File.WriteAllText(Path.Combine(appDir, "openxr-notices", "LICENSE"), "lic");
                File.WriteAllText(Path.Combine(appDir, "openxr-notices", "JsonCpp-LICENSE"), "lic");
                File.WriteAllText(Path.Combine(appDir, "IMGUI_LICENSE.txt"), "lic");
                File.WriteAllText(Path.Combine(appDir, "LIBRW_LICENSE.txt"), "lic");
                File.WriteAllText(Path.Combine(appDir, "libertyvr-engine-classic.dll"), "classic-" + markerContent);
                File.WriteAllText(Path.Combine(appDir, "libertyvr-engine-upstate.dll"), "upstate-" + markerContent);
                File.WriteAllText(Path.Combine(appDir, PcvrMods.Capabilities), "portable-engine/1\nupstate-liberty/1\n");
                File.WriteAllText(Path.Combine(appDir, ".portable-pcvr"), "WindowsPcvr\n");
            }

            // Build staged v0.9.12 update archive
            var stagedApp = Path.Combine(root, "upd-staged-app");
            SeedPortableApp(stagedApp, "v0.9.12-engine");
            var stagedRuntime = Directory.CreateDirectory(Path.Combine(root, "upd-staged-runtime")).FullName;
            File.WriteAllText(Path.Combine(stagedRuntime, "LibertyVRLauncher.exe"), "v0.9.12-launcher");
            File.WriteAllText(Path.Combine(stagedRuntime, "LibertySetup.exe"), "must-be-excluded");
            var outDir = Directory.CreateDirectory(Path.Combine(root, "upd-out")).FullName;
            var staging = Directory.CreateDirectory(Path.Combine(root, "upd-stage")).FullName;

            using var log = new PrivateLog(Path.Combine(root, "upd.log"));
            var runner = new CommandRunner(log);
            var pkg = await PcvrPortableUpdater.PackageUpdateArchive(
                stagedApp, stagedRuntime, null, repo, null,
                "v0.9.12", "0123456789abcdef", target, outDir, staging, runner, log, default);
            Require(File.Exists(pkg.ArchivePath) && File.Exists(pkg.Sha256Path));
            Require(Path.GetFileName(pkg.ArchivePath) == "Liberty-City-VR-v0.9.12-Windows-PCVR-x64-update.zip");

            using (var zip = System.IO.Compression.ZipFile.OpenRead(pkg.ArchivePath))
            {
                var names = zip.Entries.Select(e => e.FullName.Replace('\\', '/')).ToArray();
                Require(names.Any(n => n.EndsWith("/app/libertyvr-game.exe", StringComparison.Ordinal)));
                Require(names.Any(n => n.EndsWith("/launcher/LibertyVRLauncher.exe", StringComparison.Ordinal)));
                Require(names.Any(n => n.EndsWith("/LAUNCHER.bat", StringComparison.Ordinal)));
                Require(!names.Any(n => n.EndsWith("/LAUNCHER.sh", StringComparison.Ordinal)));
                Require(!names.Any(n => n.Contains("LibertySetup", StringComparison.OrdinalIgnoreCase)));
                Require(!names.Any(n => n.Contains("/data/", StringComparison.OrdinalIgnoreCase)));
                Require(!names.Any(n => n.Contains("/user/", StringComparison.OrdinalIgnoreCase)));
            }

            // Prepare existing portable PCVR install with user save + config + data
            var install = Directory.CreateDirectory(Path.Combine(root, "upd-live-install")).FullName;
            SeedPortableApp(Path.Combine(install, "app"), "v0.9.11-engine");
            var dataFile = Path.Combine(install, "data", "variants", "pc", "models", "gta3.img");
            Directory.CreateDirectory(Path.GetDirectoryName(dataFile)!);
            File.WriteAllText(dataFile, "MY_LOCAL_GTA3_DATA");
            var saveFile = Path.Combine(install, "user", "userfiles", "GTA3sf1.b");
            Directory.CreateDirectory(Path.GetDirectoryName(saveFile)!);
            File.WriteAllText(saveFile, "MY_PERSONAL_SAVE");
            var cfgFile = Path.Combine(install, "user", "configs", "vr_settings.ini");
            Directory.CreateDirectory(Path.GetDirectoryName(cfgFile)!);
            File.WriteAllText(cfgFile, "[VR]\nModelSet=1\n");

            var applied = await PcvrPortableUpdater.ApplyUpdateFromArchiveAsync(
                install, target, pkg.ArchivePath, pkg.Sha256Path, "v0.9.12",
                runner, log, default, applyLauncherImmediately: true);
            Require(applied.AppUpdated && applied.Tag == "v0.9.12");
            Require(File.ReadAllText(Path.Combine(install, "app", "libertyvr-game.exe")) == "v0.9.12-engine");
            Require(File.ReadAllText(Path.Combine(install, "launcher", "LibertyVRLauncher.exe")) == "v0.9.12-launcher");
            Require(File.Exists(Path.Combine(install, "LAUNCHER.bat")));
            Require(LauncherProfiles.Load(Path.Combine(install, "launcher")).InstalledTag == "v0.9.12");
            // Data and user saves/configs MUST be untouched!
            Require(File.ReadAllText(dataFile) == "MY_LOCAL_GTA3_DATA");
            Require(File.ReadAllText(saveFile) == "MY_PERSONAL_SAVE");
            Require(File.ReadAllText(cfgFile) == "[VR]\nModelSet=1\n");

            // CLI create-installers update-archive flags
            var baseSettings = new ManagerSettings { Repository = ManagerSettings.FindRepository(), Workplace = Path.Combine(root, "cli-upd-work") };
            var (updOnly, _) = CliRunner.ParseCreateInstallersArgs(["--windows", "--update-only"], baseSettings);
            Require(updOnly.ReleaseUpdateOnly && updOnly.ReleaseIncludeUpdateArchive && !updOnly.ReleaseLauncherOnly);
            var (pcvrOnly, _) = CliRunner.ParseCreateInstallersArgs(["--windows", "--pcvr", "--tag", "v0.9.14"], baseSettings);
            Require(pcvrOnly.ReleaseUpdateOnly && !pcvrOnly.ReleaseLauncherOnly && pcvrOnly.ReleaseTag == "v0.9.14");
            var (launcherOnly, _) = CliRunner.ParseCreateInstallersArgs(["--windows", "--launcher", "--tag", "launcher-v1.0.0"], baseSettings);
            Require(launcherOnly.ReleaseLauncherOnly && !launcherOnly.ReleaseUpdateOnly && launcherOnly.ReleaseTag == "launcher-v1.0.0");
            var (noUpd, _) = CliRunner.ParseCreateInstallersArgs(["--windows", "--no-update-archive"], baseSettings);
            Require(!noUpd.ReleaseUpdateOnly && !noUpd.ReleaseIncludeUpdateArchive);

            // CLI quiet test & workplace cleanup parsing / planning
            var testOpts = CliMaintenance.ParseTestArgs(["host", "-f", "weapon", "--no-build", "-j", "6"]);
            Require(testOpts.Suite == "host" && testOpts.Filter == "weapon" && testOpts.NoBuild && testOpts.Jobs == 6 && !testOpts.Verbose);
            var cleanOpts = CliMaintenance.ParseCleanWorkplaceArgs(["--workplace", Path.Combine(root, "wp-clean"), "--keep", "2", "--dry-run"], baseSettings);
            Require(cleanOpts.Keep == 2 && cleanOpts.DryRun);

            var wp = Directory.CreateDirectory(Path.Combine(root, "wp-clean")).FullName;
            var pcvrBuilds = Directory.CreateDirectory(Path.Combine(wp, "windows-pcvr-builds")).FullName;
            Directory.CreateDirectory(Path.Combine(pcvrBuilds, "20261210-100000-aaaaaa"));
            Directory.CreateDirectory(Path.Combine(pcvrBuilds, "20261211-100000-bbbbbb"));
            Directory.CreateDirectory(Path.Combine(pcvrBuilds, "20261212-100000-cccccc"));
            Directory.CreateDirectory(Path.Combine(wp, "liberty-city-vr-build")); // non-timestamped: MUST stay untouched
            Directory.CreateDirectory(Path.Combine(wp, "liberty-city-vr-build-20261210-100000-aaaaaa"));
            Directory.CreateDirectory(Path.Combine(wp, "liberty-city-vr-build-20261212-100000-cccccc"));
            Directory.CreateDirectory(Path.Combine(wp, "re3-public-b050e1c"));
            Directory.CreateDirectory(Path.Combine(wp, ".tools"));
            Directory.CreateDirectory(Path.Combine(wp, "windows-pcvr"));
            var aux = Directory.CreateDirectory(Path.Combine(wp, "auxiliary")).FullName;
            Directory.CreateDirectory(Path.Combine(aux, "0123456789abcdef0123456789abcdef"));
            Directory.CreateDirectory(Path.Combine(aux, "fedcba9876543210fedcba9876543210"));
            Directory.CreateDirectory(Path.Combine(aux, "keep-custom-folder"));

            var plan = CliMaintenance.PlanWorkplaceCleanup(wp, keep: 1, measureSizes: false);
            Require(plan.Remove.Any(c => c.Path.EndsWith("20261210-100000-aaaaaa", StringComparison.Ordinal)));
            Require(plan.Remove.Any(c => c.Path.EndsWith("20261211-100000-bbbbbb", StringComparison.Ordinal)));
            Require(plan.Keep.Any(c => c.Path.EndsWith("20261212-100000-cccccc", StringComparison.Ordinal)));
            Require(!plan.Remove.Any(c => c.Path.EndsWith("liberty-city-vr-build", StringComparison.Ordinal)));
            Require(!plan.Remove.Any(c => c.Path.EndsWith("re3-public-b050e1c", StringComparison.Ordinal)));
            Require(!plan.Remove.Any(c => c.Path.EndsWith(".tools", StringComparison.Ordinal)));
            Require(!plan.Remove.Any(c => c.Path.EndsWith("windows-pcvr", StringComparison.Ordinal)));
            Require(!plan.Remove.Any(c => c.Path.EndsWith("keep-custom-folder", StringComparison.Ordinal)));

            // CLI patch-show, quiet flag extraction, and targeted CTest/Ninja parsing
            var (isQuiet, quietRest) = CliMaintenance.ExtractQuietFlag(["--build-only", "--quiet", "--gpu-tests"]);
            Require(isQuiet && quietRest.SequenceEqual(["--build-only", "--gpu-tests"]));
            var (notQuiet, normalRest) = CliMaintenance.ExtractQuietFlag(["--build-only"]);
            Require(!notQuiet && normalRest.SequenceEqual(["--build-only"]));

            var ctestNames = CliMaintenance.ParseCTestNames("  Test #1: test-siren-input\n  Test #2: test-ambient-camera\nTotal Tests: 2\n");
            Require(ctestNames.SequenceEqual(["test-siren-input", "test-ambient-camera"]));
            var ninjaTargets = CliMaintenance.ParseNinjaTargets("test-siren-input: phony\ntest-ambient-camera: phony\nall: phony\n");
            Require(ninjaTargets.Contains("test-siren-input") && ninjaTargets.Contains("test-ambient-camera"));

            var repoPatches = Path.Combine(ManagerSettings.FindRepository(), "patches");
            var hudMatches = CliMaintenance.FindPatchMatches(repoPatches, "Hud.cpp");
            Require(hudMatches.Count >= 1 && hudMatches.All(m => m.FilePath.EndsWith("/Hud.cpp", StringComparison.OrdinalIgnoreCase)));
            var exactOnlyMatches = CliMaintenance.FindPatchMatches(repoPatches, "src/renderer/Hud.cpp");
            Require(exactOnlyMatches.Count >= 1 && exactOnlyMatches.All(m => m.FilePath.Equals("src/renderer/Hud.cpp", StringComparison.OrdinalIgnoreCase)));
        });

        await test("HdMenuMapGenerator inspects PCVR maps, resolves inputs, extracts embedded script, and exposes CLI status", async () =>
        {
            var data = Path.Combine(root, "hd-menu-map-data");
            Directory.CreateDirectory(Path.Combine(data, "variants/pc/models"));
            File.WriteAllText(Path.Combine(data, ".libertyvr-pcvr-data"), "pcvr\n");
            var pcMenu = Path.Combine(data, "variants/pc/models/menu.txd");
            File.WriteAllBytes(pcMenu, [1, 2, 3, 4]);

            var initial = HdMenuMapGenerator.InspectPcvr(data);
            Require(!initial.StockInstalled && !initial.UpstateInstalled && !initial.UpstateDataAvailable && !initial.AnyInstalled);
            Require(string.Equals(HdMenuMapGenerator.FindMenuTxd(data), pcMenu, Paths.Comparison));
            Require(HdMenuMapGenerator.FindUpstateArchive(data) is null);

            // Add Upstate archive and stock HD map
            var ulRoot = Path.Combine(data, "mods/upstate-liberty/data/maps/UL");
            Directory.CreateDirectory(ulRoot);
            File.WriteAllBytes(Path.Combine(ulRoot, "ul.dir"), [1]);
            File.WriteAllBytes(Path.Combine(ulRoot, "ul.img"), [2]);
            Directory.CreateDirectory(Path.Combine(data, "models"));
            File.WriteAllBytes(Path.Combine(data, "models/menu_map_pcvr.txd"), [5, 6]);

            var stockOnly = HdMenuMapGenerator.InspectPcvr(data);
            Require(stockOnly.StockInstalled && !stockOnly.UpstateInstalled && stockOnly.UpstateDataAvailable && !stockOnly.AllApplicableInstalled);
            Require(HdMenuMapGenerator.FindUpstateArchive(data) is not null);

            File.WriteAllBytes(Path.Combine(data, "models/menu_map_upstate_pcvr.txd"), [7, 8]);
            var both = HdMenuMapGenerator.InspectPcvr(data);
            Require(both.StockInstalled && both.UpstateInstalled && both.AllApplicableInstalled);

            // Verify embedded generator script extracts cleanly
            var scriptOut = Path.Combine(root, "hd-menu-map-script");
            Directory.CreateDirectory(scriptOut);
            var extracted = HdMenuMapGenerator.ExtractScriptTo(scriptOut);
            Require(File.Exists(extracted) && File.ReadAllText(extracted).Contains("menu_map_upstate_pcvr.txd", StringComparison.Ordinal));

            // Verify BC7 and ASTC discovery include <data>/models and ASTC selects 4x4 UI blocks for HD menu maps
            var bc7Roots = VariantInstaller.DiscoverModRootsForBc7(data, "pc");
            Require(bc7Roots.Any(r => string.Equals(Path.GetFullPath(r), Path.GetFullPath(Path.Combine(data, "models")), Paths.Comparison)));
            var astcRoots = VariantInstaller.DiscoverModRootsForAstc(data);
            Require(astcRoots.Any(r => string.Equals(Path.GetFullPath(r), Path.GetFullPath(Path.Combine(data, "models")), Paths.Comparison)));
            Require(AstcTextureCache.SelectBlockDim("models/menu_map_quest.txd", 1024, 1024) == 4);
            Require(AstcTextureCache.SelectBlockDim("models/menu_map_upstate_quest.txd", 1024, 1024) == 4);

            // Verify CLI help and --status exit cleanly
            Require(await CliRunner.ExecuteAsync(["hd-menu-maps", "--help"], default) == 0);
            Require(await CliRunner.ExecuteAsync(["hd-menu-maps", "--status", "--data", data], default) == 0);
        });
    }

    private sealed class FakeHeadsetRunner(
        Action<string> onPushedIni,
        Action onForceStop,
        string iniContent = "[VR]\nModelSet=1\nAstcTextures=1\nDynamicLights=2\n") : ICommandRunner
    {
        private string? lastPushedHash;

        public Task<CommandResult> Run(string file, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            var list = args.ToList();
            if (list.Contains("dumpsys"))
            {
                return Task.FromResult(new CommandResult(0,
                    "Package [com.libertyvr.quest]:\n  versionCode=911 minSdk=29\n  versionName=0.9.11\n"));
            }
            if (list.Contains("pm") && list.Contains("path"))
                return Task.FromResult(new CommandResult(0, "package:/data/app/com.libertyvr.quest/base.apk\n"));
            if (list.Contains("force-stop"))
            {
                onForceStop();
                return Task.FromResult(new CommandResult(0, ""));
            }
            if (list.Contains("push"))
            {
                var localFile = list[list.IndexOf("push") + 1];
                onPushedIni(File.ReadAllText(localFile));
                lastPushedHash = Digests.Sha256(localFile);
                return Task.FromResult(new CommandResult(0, "1 file pushed.\n"));
            }
            var cmd = list.LastOrDefault() ?? "";
            if (cmd.StartsWith("sha256sum ", StringComparison.Ordinal))
                return Task.FromResult(new CommandResult(0, (lastPushedHash ?? "") + "  file\n"));
            if (cmd.Contains("PC_VARIANT", StringComparison.Ordinal))
                return Task.FromResult(new CommandResult(0, "PC_VARIANT\nXBOX_VARIANT\nPC_ASTC\nXBOX_ASTC\n"));
            if (cmd.Contains("echo EXISTS", StringComparison.Ordinal))
                return Task.FromResult(new CommandResult(0, "EXISTS\n"));
            if (cmd.StartsWith("cat ", StringComparison.Ordinal))
                return Task.FromResult(new CommandResult(0, iniContent));
            if (cmd.Contains(".runtime-capabilities", StringComparison.Ordinal))
                return Task.FromResult(new CommandResult(0, "installed\nenabled\nsupported\n"));
            return Task.FromResult(new CommandResult(0, ""));
        }
    }
}
