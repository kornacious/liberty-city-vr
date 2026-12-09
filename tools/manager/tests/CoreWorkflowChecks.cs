using System.Buffers.Binary;
using System.IO.Compression;
using System.Text;
using System.Text.Json;
using LibertyManager;

namespace LibertyManager.Tests;

internal static class TestCleanup
{
    public static void DeleteDirectory(string path)
    {
        if (!Directory.Exists(path)) return;
        try
        {
            DeleteRecursive(path);
        }
        catch (IOException) { }
        catch (UnauthorizedAccessException) { }
    }

    private static void DeleteRecursive(string dir)
    {
        var dirAttrs = File.GetAttributes(dir);
        if ((dirAttrs & FileAttributes.ReparsePoint) != 0)
        {
            Directory.Delete(dir, recursive: false);
            return;
        }
        if ((dirAttrs & FileAttributes.ReadOnly) != 0)
            File.SetAttributes(dir, dirAttrs & ~FileAttributes.ReadOnly);

        foreach (var file in Directory.EnumerateFiles(dir))
        {
            try
            {
                var attrs = File.GetAttributes(file);
                if ((attrs & FileAttributes.ReadOnly) != 0)
                    File.SetAttributes(file, attrs & ~FileAttributes.ReadOnly);
                File.Delete(file);
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        foreach (var sub in Directory.EnumerateDirectories(dir))
        {
            try { DeleteRecursive(sub); }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }

        Directory.Delete(dir, recursive: false);
    }
}

internal static class CoreWorkflowChecks
{
    private const string GoodProbe =
        """{"streams":[{"codec_type":"audio","codec_name":"mp3","channels":2,"sample_rate":"44100"}],"format":{"duration":"10.2"}}""";

    private static void Assert(bool condition, string message = "Assertion failed")
    {
        if (!condition) throw new Exception(message);
    }

    private static void Throws<T>(Action body) where T : Exception
    {
        try { body(); } catch (T) { return; }
        throw new Exception("Expected " + typeof(T).Name);
    }

    private static async Task ThrowsAsync<T>(Func<Task> body) where T : Exception
    {
        try { await body(); } catch (T) { return; }
        throw new Exception("Expected " + typeof(T).Name);
    }

    private static (string Repository, ManagerSettings Config) PrepareSyntheticContext(string root)
    {
        var repository = Path.Combine(root, "source");
        Directory.CreateDirectory(Path.Combine(repository, "patches"));
        Directory.CreateDirectory(Path.Combine(repository, "overlay/android/app"));
        File.WriteAllText(Path.Combine(repository, "overlay/android/app/build.gradle.kts"), "versionCode = 600\n");
        var config = new ManagerSettings { Repository = repository, Workplace = Path.Combine(root, "work") };
        return (repository, config);
    }

    private static (string Host, string[] Args) TestSubprocessArgs(string flag)
    {
        var dll = Path.Combine(AppContext.BaseDirectory, "LibertyManager.Tests.dll");
        var dotnet = Paths.FindExecutable("dotnet") ?? Environment.ProcessPath!;
        return (dotnet, [dll, flag]);
    }

    public static async Task RunAll(string root, Func<string, Func<Task>, Task> test)
    {
        await RunSettingsAndPaths(root, test);
        await RunPrivacyAndDevices(root, test);
        await RunMusicAndModernModels(root, test);
        await RunWorkflowsAndRunner(root, test);
    }

    public static async Task RunSettingsAndPaths(string root, Func<string, Func<Task>, Task> test)
    {
        var (repository, config) = PrepareSyntheticContext(root);

        await test("Graphical setup validates local game selections without creating a workplace", async () =>
        {
            var pc = Path.Combine(root, "setup-retail-fixture");
            foreach (var folder in new[] { "data", "TEXT", "anim", "models", "movies", "Audio" })
                Directory.CreateDirectory(Path.Combine(pc, folder));
            File.WriteAllText(Path.Combine(pc, "Audio", "sfx.RAW"), "");
            File.WriteAllText(Path.Combine(pc, "Audio", "sfx.SDT"), "");
            var invalidIso = Path.Combine(root, "setup-wrong-disc.iso");
            File.WriteAllText(invalidIso, "fixture");
            SetupInstaller.CheckGameFiles(new(GameTarget.Quest, pc, null));
            Throws<InvalidDataException>(() => SetupInstaller.CheckGameFiles(new(GameTarget.Quest, pc, invalidIso)));
            Throws<InvalidDataException>(() => SetupInstaller.CheckGameFiles(new(GameTarget.Quest, null, null)));

            using var log = new PrivateLog();
            var workspace = Path.Combine(root, "setup-unused-workspace");
            var installer = new SetupInstaller(config with { Workplace = workspace }, log);
            var result = await installer.Install(new(GameTarget.Quest, null, null), null, default);
            Assert(result is { Status: InstallStatus.Failed, Stage: InstallStage.CheckingSetup, Built: false });
            Assert(result.Message.Contains("Choose the folder"));
            using var cancelled = new CancellationTokenSource();
            cancelled.Cancel();
            result = await installer.Install(new(GameTarget.Quest, pc, null), null, cancelled.Token);
            Assert(result is { Status: InstallStatus.Cancelled, Stage: InstallStage.CheckingSetup, Built: false });
            Assert(!Directory.Exists(workspace));
        });

        await test("Quest Setup requires consent even when Android tools and licenses are present", async () =>
        {
            using var log = new PrivateLog();
            var source = Path.Combine(root, "consent-kit");
            var pc = Path.Combine(root, "consent-pc-copy");
            var sdk = Path.Combine(root, "consent-sdk");
            var installWork = Path.Combine(root, "consent-work");
            var suffix = OperatingSystem.IsWindows() ? ".exe" : "";
            Directory.CreateDirectory(Path.Combine(source, "patches"));
            foreach (var folder in new[] { "data", "TEXT", "anim", "models", "movies", "Audio" })
                Directory.CreateDirectory(Path.Combine(pc, folder));
            foreach (var file in new[] { Path.Combine(source, "overlay/android/app/build.gradle.kts"),
                Path.Combine(pc, "Audio/sfx.RAW"), Path.Combine(pc, "Audio/sfx.SDT"),
                Path.Combine(sdk, "platforms/android-35/android.jar"), Path.Combine(sdk, "build-tools/34.0.0/source.properties"),
                Path.Combine(sdk, "platform-tools/adb" + suffix), Path.Combine(sdk, "ndk/27.2.12479018/source.properties"),
                Path.Combine(sdk, "cmake/3.22.1/bin/cmake" + suffix) })
            {
                Directory.CreateDirectory(Path.GetDirectoryName(file)!);
                File.WriteAllText(file, "fixture");
            }
            var local = config with
            {
                Repository = source,
                Workplace = installWork,
                AndroidSdk = sdk,
                AllowToolDownloads = true,
                AstcEncoder = "",
                JavaHome = ""
            };
            var toolchain = new Toolchain(local, new CommandRunner(log), log);
            var installer = new SetupInstaller(local, log);
            var selection = new SetupSelection(GameTarget.Quest, pc, null);
            var readiness = await installer.Check(selection, default);
            Assert(readiness.NeedsAndroidConsent && readiness.Checks.Any(c => c.Title == "Android build tools" && c.Status == SetupCheckStatus.Automatic));

            var licenses = Path.Combine(sdk, "licenses");
            await ThrowsAsync<IOException>(() => toolchain.EnsureSdk(false, default));
            Assert(!Directory.Exists(licenses));
            await toolchain.EnsureSdk(true, default);
            Assert(File.Exists(Path.Combine(licenses, "android-sdk-license")));
            Assert(Directory.GetFiles(licenses).Select(Path.GetFileName).SequenceEqual(["android-sdk-license"]));
            readiness = await installer.Check(selection, default);
            Assert(readiness.NeedsAndroidConsent && readiness.Checks.Any(c => c.Title == "Android build tools" && c.Status == SetupCheckStatus.Ready));
            var declined = await installer.Install(selection, null, default);
            Assert(declined is { Status: InstallStatus.Failed, Stage: InstallStage.CheckingSetup, Built: false });
            if (readiness.CanInstall) Assert(declined.Message.Contains("license terms", StringComparison.Ordinal));
            Assert(!Directory.Exists(installWork));
        });

        await test("Windows and Linux workplace defaults", () =>
        {
            Assert(ManagerSettings.DefaultWorkplace(true) == @"C:\LCVRBuild");
            Assert(ManagerSettings.DefaultWorkplace(false).EndsWith("LCVRBuild"));
            return Task.CompletedTask;
        });

        await test("Settings survive save/load without device identifiers", () =>
        {
            var store = new SettingsStore(Path.Combine(root, "settings"));
            store.Save(config);
            var actual = store.Load();
            Assert(actual.Workplace == config.Workplace && actual.Repository == config.Repository);
            Assert(!File.ReadAllText(store.FilePath).Contains("serial", StringComparison.OrdinalIgnoreCase));
            return Task.CompletedTask;
        });

        await test("Invalid settings do not replace the saved file", () =>
        {
            var store = new SettingsStore(Path.Combine(root, "atomic-settings"));
            store.Save(config);
            var before = File.ReadAllText(store.FilePath);
            Throws<InvalidDataException>(() => store.Save(config with { Workplace = repository }));
            Assert(File.ReadAllText(store.FilePath) == before);
            return Task.CompletedTask;
        });

        await test("Corrupt settings fail without silently resetting", () =>
        {
            var store = new SettingsStore(Path.Combine(root, "bad-settings"));
            Directory.CreateDirectory(store.DirectoryPath);
            File.WriteAllText(store.FilePath, "{bad");
            Throws<JsonException>(() => store.Load());
            return Task.CompletedTask;
        });

        await test("Reject unsupported settings version", () =>
        {
            Throws<InvalidDataException>(() => (config with { Version = 2 }).Validate());
            return Task.CompletedTask;
        });

        await test("Reject relative and overlapping workplaces", () =>
        {
            Throws<InvalidDataException>(() => (config with { Workplace = "relative" }).Validate());
            Throws<InvalidDataException>(() => (config with { Workplace = Path.Combine(repository, "work") }).Validate());
            Throws<InvalidDataException>(() => (config with { Workplace = root }).Validate());
            return Task.CompletedTask;
        });

        await test("Reject traversal and absolute archive paths", () =>
        {
            foreach (var path in new[] { "../escape", "a/../../escape", "/escape", "a\\escape", "a//b" })
                Throws<InvalidDataException>(() => Paths.Child(root, path));
            Assert(Paths.Within(root, Paths.Child(root, "safe/file.txt")));
            return Task.CompletedTask;
        });

        await test("ZIP extraction rejects traversal", () =>
        {
            var path = Path.Combine(root, "bad.zip");
            using (var archive = ZipFile.Open(path, ZipArchiveMode.Create))
                archive.CreateEntry("../outside");
            Throws<InvalidDataException>(() => Toolchain.ExtractZip(path, Path.Combine(root, "extract"), default));
            Assert(!File.Exists(Path.Combine(root, "outside")));
            return Task.CompletedTask;
        });

        if (!OperatingSystem.IsWindows())
        {
            await test("Linked directory traversal is rejected", () =>
            {
                var target = Path.Combine(root, "link-target");
                Directory.CreateDirectory(target);
                var link = Path.Combine(root, "linked");
                Directory.CreateSymbolicLink(link, target);
                Throws<InvalidDataException>(() => Paths.NoLinks(link));
                Throws<InvalidDataException>(() => Paths.Child(root, "linked/file"));
                return Task.CompletedTask;
            });
        }
    }

    public static async Task RunPrivacyAndDevices(string root, Func<string, Func<Task>, Task> test)
    {
        var (repository, _) = PrepareSyntheticContext(root);

        await test("Private logs redact known identifiers and terminal escapes", () =>
        {
            using var log = new PrivateLog();
            log.Remember("synthetic-device-token");
            var device = "2G" + new string('X', 12);
            var host = "fixture.example." + "ts.net";
            var text = log.Sanitize("synthetic-device-token " + device + " " + host + "\u001b[31mhello");
            Assert(!text.Contains("synthetic-device-token") && !text.Contains(device) && !text.Contains(host) && !text.Contains('\u001b'));
            return Task.CompletedTask;
        });

        await test("Privacy scanner blocks device patterns in binary blobs", () =>
        {
            var bytes = Encoding.ASCII.GetBytes("\0" + "2G" + new string('X', 12) + "\0");
            Throws<InvalidDataException>(() => new PrivacyGuard(repository).Check(bytes));
            return Task.CompletedTask;
        });

        await test("Private denylist matching ignores ASCII case", () =>
        {
            Assert(PrivacyGuard.ContainsPrivate([0, 65, 66, 99, 0], [97, 98, 67]));
            Assert(!PrivacyGuard.ContainsPrivate([65], [65, 66]));
            return Task.CompletedTask;
        });

        await test("Quest selection verifies model and hides discovery output", async () =>
        {
            using var log = new PrivateLog();
            var runner = new FakeCoreRunner();
            var device = await QuestDevice.Connect(runner, log, "adb", null, default);
            Assert(device is not null);
            Assert(runner.Calls.All(c => !c.Show));
            await device!.Run(["install", "-r", "personal.apk"]);
            var args = runner.Calls.Last().Args;
            Assert(args[0] == "-s" && args[1] == "synthetic-eligible" && args[2] == "install");
            Assert(log.Sanitize("synthetic-eligible synthetic-offline") == "personal Quest 3 device personal Quest 3 device");
        });

        await test("Multiple eligible devices require explicit selection", async () =>
        {
            using var log = new PrivateLog();
            var runner = new FakeCoreRunner { Multiple = true };
            await ThrowsAsync<InvalidOperationException>(async () => await QuestDevice.Connect(runner, log, "adb", null, default));
            var device = await QuestDevice.Connect(runner, log, "adb", models => Task.FromResult<int?>(models.Count - 1), default);
            Assert(device is not null);
            await device!.Run(["install", "-r", "personal.apk"]);
            Assert(runner.Calls.Last().Args[1] == "synthetic-other");
        });

        await test("No eligible Quest skips deployment", async () =>
        {
            using var log = new PrivateLog();
            var runner = new FakeCoreRunner { WrongModel = true };
            Assert(await QuestDevice.Connect(runner, log, "adb", null, default, allowQuest2: true) is null);
            Assert(!runner.Calls.Any(c => c.Args.Contains("install")));
        });

        await test("APK deployment accepts Quest 2 by itself or among explicitly selected headsets", async () =>
        {
            using var log = new PrivateLog();
            var single = new FakeCoreRunner { Model = "Quest 2" };
            Assert(await QuestDevice.Connect(single, log, "adb", null, default) is null);
            Assert((await QuestDevice.Connect(single, log, "adb", null, default, allowQuest2: true))?.Model == "Quest 2");
            var mixed = new FakeCoreRunner { Multiple = true, OtherModel = "Quest 2" };
            await ThrowsAsync<InvalidOperationException>(async () => await QuestDevice.Connect(mixed, log, "adb", null, default, allowQuest2: true));
            var device = await QuestDevice.Connect(mixed, log, "adb", models =>
            {
                Assert(models.SequenceEqual(new[] { "Quest 3", "Quest 2" }));
                return Task.FromResult<int?>(1);
            }, default, allowQuest2: true);
            Assert(device?.Model == "Quest 2");
            await device!.Run(["install", "-r", "personal.apk"]);
            Assert(mixed.Calls.Last().Args.SequenceEqual(new[] { "-s", "synthetic-other", "install", "-r", "personal.apk" }));
            Assert(mixed.Calls.All(call => !call.Show));
        });

        await test("APK deployment accepts Pico 4 and Pico 4 Pro, verifies manufacturer, and redacts with Pico labels", async () =>
        {
            using var log = new PrivateLog();
            var pico4 = new FakeCoreRunner { Model = "A8110", Manufacturer = "Pico" };
            Assert(await QuestDevice.Connect(pico4, log, "adb", null, default, allowQuest2: true) is null);
            var device4 = await QuestDevice.Connect(pico4, log, "adb", null, default, allowQuest2: true, allowPico4: true);
            Assert(device4?.Model == "Pico 4");
            Assert(log.Sanitize("synthetic-eligible") == "personal Pico 4 device");

            using var proLog = new PrivateLog();
            var pico4Pro = new FakeCoreRunner { Model = "A8150", Manufacturer = "Pico" };
            var devicePro = await QuestDevice.Connect(pico4Pro, proLog, "adb", null, default, allowPico4: true);
            Assert(devicePro?.Model == "Pico 4 Pro");
            Assert(proLog.Sanitize("synthetic-eligible") == "personal Pico 4 Pro device");

            using var spoofLog = new PrivateLog();
            var spoof = new FakeCoreRunner { Model = "A8110", Manufacturer = "Generic" };
            Assert(await QuestDevice.Connect(spoof, spoofLog, "adb", null, default, allowQuest2: true, allowPico4: true) is null);

            using var mixedLog = new PrivateLog();
            var mixed = new FakeCoreRunner { Multiple = true, OtherModel = "A8110", OtherManufacturer = "Pico" };
            await ThrowsAsync<InvalidOperationException>(async () =>
                await QuestDevice.Connect(mixed, mixedLog, "adb", null, default, allowQuest2: true, allowPico4: true));
            var chosen = await QuestDevice.Connect(mixed, mixedLog, "adb", models =>
            {
                Assert(models.SequenceEqual(new[] { "Quest 3", "Pico 4" }));
                return Task.FromResult<int?>(1);
            }, default, allowQuest2: true, allowPico4: true);
            Assert(chosen?.Model == "Pico 4");
        });

        await test("Native privacy staged and history scans", async () =>
        {
            var path = Path.Combine(root, "privacy-repo");
            Directory.CreateDirectory(path);
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            await runner.Run("git", ["init", "-q", path], showOutput: false);
            var guard = new PrivacyGuard(path);
            File.WriteAllText(Path.Combine(path, "safe.txt"), "safe");
            await runner.Run("git", ["-C", path, "add", "safe.txt"], showOutput: false);
            await guard.Run("staged");
            await runner.Run("git", ["-C", path, "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "-c", "core.hooksPath=/dev/null", "commit", "-q", "-m", "Safe fixture"], showOutput: false);
            await guard.Run("history");
            File.WriteAllBytes(Path.Combine(path, "secret.dat"), Encoding.ASCII.GetBytes("prefix 2G" + new string('X', 12) + " suffix"));
            await runner.Run("git", ["-C", path, "add", "secret.dat"], showOutput: false);
            await ThrowsAsync<InvalidDataException>(() => guard.Run("staged"));
            await runner.Run("git", ["-C", path, "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "-c", "core.hooksPath=/dev/null", "commit", "-q", "-m", "Synthetic blocked fixture"], showOutput: false);
            await ThrowsAsync<InvalidDataException>(() => guard.Run("history"));
            await ThrowsAsync<InvalidDataException>(() => guard.Run("pre-push", pushInput: "refs/heads/master " + new string('a', 40) + " refs/checkpoint/local " + new string('0', 40)));
        });
    }

    public static async Task RunMusicAndModernModels(string root, Func<string, Func<Task>, Task> test)
    {
        var (_, config) = PrepareSyntheticContext(root);

        await test("Music duration validation uses invariant decimal parsing", () =>
        {
            Assert(MusicImporter.ValidateProbe(".mp3", 32, GoodProbe) == 10200);
            return Task.CompletedTask;
        });

        await test("Music rejects surround channels, wrong codec and excessive size", () =>
        {
            Throws<InvalidDataException>(() => MusicImporter.ValidateProbe(".mp3", 32, GoodProbe.Replace("\"channels\":2", "\"channels\":6")));
            Throws<InvalidDataException>(() => MusicImporter.ValidateProbe(".flac", 32, GoodProbe));
            Throws<InvalidDataException>(() => MusicImporter.ValidateProbe(".mp3", 513L * 1024 * 1024, GoodProbe));
            return Task.CompletedTask;
        });

        await test("Music rejects non-finite or zero duration", () =>
        {
            Throws<InvalidDataException>(() => MusicImporter.ValidateProbe(".mp3", 32, GoodProbe.Replace("10.2", "NaN")));
            Throws<InvalidDataException>(() => MusicImporter.ValidateProbe(".mp3", 32, GoodProbe.Replace("10.2", "0")));
            return Task.CompletedTask;
        });

        await test("Music safe names are deterministic and shell-safe", () =>
        {
            var name = MusicImporter.SafeName("_Tést & song.mp3", new string('A', 64));
            Assert(name == "Test-song-aaaaaaaaaaaaaaaa.mp3");
            return Task.CompletedTask;
        });

        await test("Provider parsing accepts Bundle wrapping and rejects errors", () =>
        {
            var result = MusicImporter.ParseProvider("Result: Bundle[{payload={\"ok\":true,\"count\":1}}]");
            Assert(result.GetProperty("count").GetInt32() == 1);
            Throws<IOException>(() => MusicImporter.ParseProvider("Result: Bundle[{\"ok\":false,\"error\":\"failure\"}]"));
            Throws<IOException>(() => MusicImporter.ParseProvider("no provider"));
            return Task.CompletedTask;
        });

        await test("Music validation-only never queries ADB", async () =>
        {
            var file = Path.Combine(root, "sample.mp3");
            File.WriteAllText(file, "synthetic fixture");
            var runner = new FakeCoreRunner { Probe = GoodProbe };
            using var log = new PrivateLog();
            await new MusicImporter(config, runner, log, _ => throw new Exception("Unexpected headset access")).Import(new() { MusicSource = file, ValidateMusicOnly = true }, default);
            Assert(runner.Calls.Count == 1 && runner.Calls[0].Args.Contains("-show_streams"));
        });

        await test("Explicit music selection imports only chosen files and supports mixed folder/file input", async () =>
        {
            var folder = Path.GetFullPath(Path.Combine(root, "selected-music"));
            Directory.CreateDirectory(folder);
            var a = Path.Combine(folder, "A.mp3");
            var b = Path.Combine(folder, "B.mp3");
            var c = Path.Combine(folder, "C.mp3");
            File.WriteAllText(a, "a");
            File.WriteAllText(b, "b");
            File.WriteAllText(c, "c");
            File.WriteAllText(Path.Combine(folder, "ignored.txt"), "text");
            var options = new ActionOptions { MusicSource = folder, MusicSources = [a, c], ValidateMusicOnly = true };
            Assert(MusicImporter.SourcePaths(options).SequenceEqual(new[] { a, c }));
            var runner = new FakeCoreRunner { Probe = GoodProbe };
            using var log = new PrivateLog();
            await new MusicImporter(config, runner, log, _ => throw new Exception("Unexpected headset access")).Import(options, default);
            Assert(runner.Calls.Count == 2 && runner.Calls.All(call => call.Args[^1] == a || call.Args[^1] == c));
            Assert(MusicImporter.SourcePaths(new() { MusicSources = [a, folder, c] }).Order().SequenceEqual(new[] { a, b, c }.Order()));
            Assert(MusicImporter.SourcePaths(new() { MusicSource = folder }).Length == 3);
        });

        await test("Malformed IMG directories and out-of-range entries fail", () =>
        {
            var img = Path.Combine(root, "bad.img");
            var dir = Path.ChangeExtension(img, ".dir");
            File.WriteAllBytes(img, new byte[2048]);
            File.WriteAllBytes(dir, [1]);
            Throws<InvalidDataException>(() => _ = ModernModels.ReadImg(img, dir).ToArray());
            var bytes = new byte[32];
            BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(4), 2);
            Encoding.ASCII.GetBytes("car.dff").CopyTo(bytes, 8);
            File.WriteAllBytes(dir, bytes);
            Throws<InvalidDataException>(() => _ = ModernModels.ReadImg(img, dir).ToArray());
            return Task.CompletedTask;
        });

        await test("Overlay manifests detect modified and unmanifested files", () =>
        {
            var overlay = Path.Combine(root, "modern");
            Directory.CreateDirectory(Path.Combine(overlay, "models/generic"));
            Directory.CreateDirectory(Path.Combine(overlay, "data"));
            var img = Path.Combine(overlay, "models/gta3.img");
            File.WriteAllBytes(img, new byte[2048]);
            var dir = new byte[32];
            BinaryPrimitives.WriteUInt32LittleEndian(dir.AsSpan(4), 1);
            Encoding.ASCII.GetBytes("car.dff").CopyTo(dir, 8);
            File.WriteAllBytes(Path.Combine(overlay, "models/gta3.dir"), dir);
            foreach (var p in new[] { "models/generic/player.bmp", "vegetation_models.txt", "vehicle_models.txt", "asset_categories.json", "models/generic.txd", "data/default.ide" })
                File.WriteAllText(Path.Combine(overlay, p), "fixture");
            Directory.CreateDirectory(Path.Combine(overlay, "neo"));
            foreach (var p in new[] { "data/particle.cfg", "neo/tuning.bin", "neo/neo.txd" })
                File.WriteAllText(Path.Combine(overlay, p), "fixture");
            Directory.CreateDirectory(Path.Combine(overlay, "audio"));
            foreach (var p in OriginalXboxAudio.RequiredFiles)
                File.WriteAllText(Path.Combine(overlay, p), "fixture");
            File.WriteAllLines(Path.Combine(overlay, "audio/READY.txt"), new[] { OriginalXboxAudio.Identity }.Concat(OriginalXboxAudio.RequiredFiles.Where(p => p != "audio/READY.txt").Order(StringComparer.Ordinal)));
            var manifest = new List<string> { "Profile=MODERN", "BuilderVersion=" + OriginalXboxModels.Disc.BuilderVersion, "Source=" + OriginalXboxModels.Identity };
            foreach (var file in Directory.GetFiles(overlay, "*", SearchOption.AllDirectories))
                manifest.Add("SHA256 " + Path.GetRelativePath(overlay, file).Replace('\\', '/') + "=" + Digests.Sha256(file));
            File.WriteAllLines(Path.Combine(overlay, "BUILD_INFO.txt"), manifest);
            Assert(ModernModels.ValidateOverlay(overlay).Count == 209);
            var pcvr = PcvrPaths.From(config, PcvrWorkflow.HostTarget);
            Directory.CreateDirectory(Path.Combine(pcvr.Data, "data"));
            Directory.CreateDirectory(Path.Combine(pcvr.Data, "models"));
            File.WriteAllText(Path.Combine(pcvr.Data, ".libertyvr-pcvr-data"), "fixture");
            File.WriteAllText(Path.Combine(pcvr.Data, "vehicle_placements.personal.ini"), "preserve-personal");
            PcvrXboxAssets.Install(config, overlay, default);
            Assert(ModernModels.ValidateOverlay(Path.Combine(pcvr.Data, "modelsets/modern")).Count == 209);
            Assert(File.ReadAllText(Path.Combine(pcvr.Data, "vehicle_placements.personal.ini")) == "preserve-personal");
            PcvrXboxAssets.Install(config, overlay, default);
            Assert(Directory.GetDirectories(Path.Combine(pcvr.Data, ".libertyvr-modelset-backups"), "modern-*").Length == 1);
            Throws<IOException>(() => PcvrXboxAssets.ValidateOutput(config, Path.Combine(pcvr.Data, "modelsets/modern")));
            var invalid = new Dictionary<string, string> { { "models/gta3.img", new string('0', 64) } };
            Throws<IOException>(() => PcvrXboxAssets.InstallFiles(pcvr.Data, overlay, invalid, default));
            Assert(ModernModels.ValidateOverlay(Path.Combine(pcvr.Data, "modelsets/modern")).Count == 209);
            File.WriteAllText(Path.Combine(overlay, "extra.txt"), "extra");
            Throws<InvalidDataException>(() => ModernModels.ValidateOverlay(overlay));
            File.Delete(Path.Combine(overlay, "extra.txt"));
            File.AppendAllText(Path.Combine(overlay, "vegetation_models.txt"), "tampered");
            Throws<InvalidDataException>(() => ModernModels.ValidateOverlay(overlay));
            return Task.CompletedTask;
        });

        await test("Original Xbox import rejects downloads and extracted mod sources before tools or devices", async () =>
        {
            var fake = new FakeCoreRunner();
            using var log = new PrivateLog();
            var models = new OriginalXboxModels(config, fake, log);
            await ThrowsAsync<InvalidDataException>(() => models.Prepare(new() { DownloadModels = true }, default));
            await ThrowsAsync<InvalidDataException>(() => models.Prepare(new() { ModelSource = "mod-folder" }, default));
            await ThrowsAsync<IOException>(() => models.Prepare(new(), default));
            Assert(fake.Calls.Count == 0);
        });

        await test("Playlist insertion moves tenth to second and preserves every other entry", () =>
        {
            var music = new OrderedMusic();
            music.Load(new(new string('a', 64), Enumerable.Range(1, 12).Select(i => new MusicEntry { Name = i + ".mp3" }).ToArray()));
            Assert(music.Move(9, 1));
            Assert(music.Tracks.Select(t => t.Name).SequenceEqual(new[] { 1, 10, 2, 3, 4, 5, 6, 7, 8, 9, 11, 12 }.Select(i => i + ".mp3")));
            Assert(music.Dirty && !music.Move(-1, 2) && !music.Move(1, 12));
            Assert(music.Move(1, 9) && music.Tracks[9].Name == "10.mp3");
            music.Load(new("revision", []));
            Assert(!music.Dirty && music.Tracks.Count == 0);
            return Task.CompletedTask;
        });

        await test("Music metadata display and file details retain original filename fallback", () =>
        {
            var entry = new MusicEntry { Name = "hashed.mp3", Filename = "Original song.mp3", Artist = " Artist ", Album = "Album", Title = "Title", SampleRate = 48000, Channels = 2, Bytes = 1048576, Format = "MP3" };
            Assert(entry.Display == "Artist - Album - Title");
            Assert((entry with { Title = "" }).Display == "Artist - Album - Original song.mp3");
            Assert(new MusicEntry { Name = "plain.ogg" }.Display == "plain.ogg");
            Assert(entry.Details.Contains("48,000") && entry.Details.Contains("Original song.mp3") && entry.Details.Contains("1.00 MiB"));
            Assert((int)ManagerAction.ManageMusic == (int)ManagerAction.ImportMusic);
            return Task.CompletedTask;
        });

        await test("Music validation-only never applies pending deletion or contacts a headset", async () =>
        {
            using var log = new PrivateLog();
            await new Workflows(config, new CommandRunner(log), log).Perform(ManagerAction.ManageMusic,
                new() { ValidateMusicOnly = true, MusicRevision = new string('a', 64), MusicDeleted = ["synthetic.mp3"] }, default);
        });
    }

    public static async Task RunWorkflowsAndRunner(string root, Func<string, Func<Task>, Task> test)
    {
        var (repository, config) = PrepareSyntheticContext(root);

        await test("Game data copy rejects incomplete retail folders", () =>
        {
            Throws<IOException>(() => Workflows.ValidateGameDirectory(root));
            return Task.CompletedTask;
        });

        await test("Windows data preparation isolates assets and refuses overwrites or overlapping paths", () =>
        {
            var retail = Path.Combine(root, "windows-retail");
            foreach (var directory in new[] { "data", "TEXT", "anim", "models", "movies", "Audio" })
                Directory.CreateDirectory(Path.Combine(retail, directory));
            File.WriteAllText(Path.Combine(retail, "Audio/sfx.RAW"), "synthetic raw");
            File.WriteAllText(Path.Combine(retail, "Audio/sfx.SDT"), "synthetic descriptors");
            File.WriteAllText(Path.Combine(retail, "re3.ini"), "original preferences");
            var publicFiles = Path.Combine(repository, "overlay/gamefiles/models");
            Directory.CreateDirectory(publicFiles);
            File.WriteAllText(Path.Combine(publicFiles, "test.txt"), "synthetic public overlay");
            var bundled = Path.Combine(repository, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
            Directory.CreateDirectory(Path.GetDirectoryName(bundled)!);
            File.WriteAllText(bundled, "[Placement]\nVersion=1\n");
            var output = Path.Combine(root, "windows-data");
            Workflows.PrepareWindowsData(repository, retail, output, default);
            Assert(File.Exists(Path.Combine(output, ".libertyvr-pcvr-data")));
            Assert(File.ReadAllText(Path.Combine(output, "models/test.txt")) == "synthetic public overlay");
            Assert(File.ReadAllText(Path.Combine(output, "vehicle_placements.bundled.ini")) == File.ReadAllText(bundled));
            File.WriteAllText(Path.Combine(output, "vehicle_placements.personal.ini"), "personal");
            File.WriteAllText(Path.Combine(output, "vehicle_placements.template.ini"), "template");
            Workflows.RefreshWindowsPortFiles(repository, output, default);
            Assert(File.ReadAllText(Path.Combine(output, "vehicle_placements.personal.ini")) == "personal" && File.ReadAllText(Path.Combine(output, "vehicle_placements.template.ini")) == "template");
            var pcVariant = Path.Combine(output, "variants", "pc");
            foreach (var req in VariantInstaller.Required)
            {
                var p = Paths.Child(pcVariant, req);
                Directory.CreateDirectory(Path.GetDirectoryName(p)!);
                File.WriteAllText(p, "req");
            }
            var oldHand = Paths.Child(pcVariant, "models/vrhands/bighandleft.uxrh");
            Directory.CreateDirectory(Path.GetDirectoryName(oldHand)!);
            File.WriteAllText(oldHand, "old-v1");
            VariantInstaller.Seal(pcVariant, "pc");
            var newHandSrc = Paths.Child(repository, "overlay/gamefiles/models/vrhands/BigHandLeft.uxrh");
            Directory.CreateDirectory(Path.GetDirectoryName(newHandSrc)!);
            File.WriteAllText(newHandSrc, "new-v2-hand");
            Workflows.RefreshWindowsPortFiles(repository, output, default);
            Assert(File.ReadAllText(oldHand) == "new-v2-hand");
            VariantInstaller.Validate(pcVariant, "pc");
            Assert(!File.Exists(Path.Combine(output, "re3.ini")));
            Assert(File.ReadAllText(Path.Combine(retail, "re3.ini")) == "original preferences");
            Throws<IOException>(() => Workflows.PrepareWindowsData(repository, retail, output, default));
            Throws<IOException>(() => Workflows.PrepareWindowsData(repository, retail, Path.Combine(retail, "child"), default));
            Throws<IOException>(() => Workflows.PrepareWindowsData(repository, retail, Path.Combine(repository, "data"), default));
            return Task.CompletedTask;
        });

        await test("Version parsing rejects missing and duplicate versionCode", () =>
        {
            Assert(Workflows.ReadVersion("versionCode = 600\n") == 600);
            Assert(Workflows.ReadVersion("VERSION_NAME=0.9.10\nVERSION_CODE=910\n") == 910);
            Throws<InvalidDataException>(() => Workflows.ReadVersion("versionCode = 600\nversionCode = 601\n"));
            Throws<InvalidDataException>(() => Workflows.ReadVersion("VERSION_CODE=910\nVERSION_CODE=911\n"));
            Throws<InvalidDataException>(() => Workflows.ReadVersion("nothing"));
            return Task.CompletedTask;
        });

        await test("Argument parsing preserves paths and avoids shell evaluation", () =>
        {
            var values = AuxiliaryTools.ParseArguments("--input \"C:\\My Folder\\song.wav\" '--value=$(command)' \"\"");
            Assert(values.SequenceEqual(new[] { "--input", @"C:\My Folder\song.wav", "--value=$(command)", "" }));
            Throws<ArgumentException>(() => AuxiliaryTools.ParseArguments("\"unfinished"));
            return Task.CompletedTask;
        });

        await test("Active auxiliary modules remain available without retired workflows", () =>
        {
            Assert(AuxiliaryTools.Catalog.Any(t => t.Path.EndsWith("test_device_bridge.py")));
            Assert(AuxiliaryTools.Catalog.Any(t => t.Path == "tools/tests/test-player-rig.ps1"));
            Assert(AuxiliaryTools.Catalog.Any(t => t.Path == "tools/tests/test-head-attachment.ps1"));
            Assert(AuxiliaryTools.Catalog.Any(t => t.Path == "tools/tests/test-gta3-ragdoll-rig.ps1"));
            Assert(AuxiliaryTools.Catalog.Any(t => t.Path == "tools/tests/test-ped-vehicle-damage.ps1"));
            Assert(AuxiliaryTools.Catalog.Any(t => t.Path == "tools/tests/test-dodo-flight.ps1"));
            Assert(AuxiliaryTools.Catalog.All(t => !t.Path.Contains("build-and-install")));
            string[] retired = ["overlay/tools/saves/convert_vr_save.py", "tools/modelsets/xbox-modelset.py",
                "tools/tests/test-vehicle-driveby.ps1", "tools/tests/test-heli-bullets.ps1", "tools/tests/test-devtools-culling.ps1",
                "tools/tests/test-modelset-wheels.ps1", "tools/tests/test-ragdoll-visibility.ps1", "tools/tests/test-unix-updater.py"];
            Assert(retired.All(p => !AuxiliaryTools.Sources.ContainsKey(p)));
            Assert(AuxiliaryTools.Sources.ContainsKey("overlay/android/diagnostics/asan-wrap.sh"));
            Assert(AuxiliaryTools.Sources.ContainsKey("tools/assemble.ps1"));
            return Task.CompletedTask;
        });

        await test("Command runner keeps stderr diagnostics out of structured stdout", async () =>
        {
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            var (host, childArgs) = TestSubprocessArgs("--probe-noise");
            var result = await runner.Run(host, childArgs, showOutput: false);
            using var metadata = JsonDocument.Parse(result.StandardOutput);
            Assert(metadata.RootElement.GetProperty("format").GetProperty("duration").GetString() == "10");
            Assert(result.Output.Contains("[mp3 @ synthetic]") && !result.StandardOutput.Contains("diagnostic"));
        });

        await test("Cancellation terminates the child process", async () =>
        {
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            using var timeout = new CancellationTokenSource(TimeSpan.FromMilliseconds(800));
            var (host, childArgs) = TestSubprocessArgs("--child");
            await ThrowsAsync<OperationCanceledException>(() => runner.Run(host, childArgs, token: timeout.Token));
        });

        await test("Update dry run accepts clean main and rejects legacy master without changing HEAD", async () =>
        {
            var path = Path.Combine(root, "update-repo");
            Directory.CreateDirectory(Path.Combine(path, "overlay/android/app"));
            Directory.CreateDirectory(Path.Combine(path, "patches"));
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            var lines = new List<string>();
            log.Line += lines.Add;
            async Task<string> Git(params string[] arguments) =>
                (await runner.Run("git", new[] { "-C", path }.Concat(arguments), showOutput: false)).Output.Trim();
            await Git("init", "-q", "--initial-branch=main");
            File.WriteAllText(Path.Combine(path, "overlay/android/app/build.gradle.kts"), "versionCode = 805\n");
            await Git("add", ".");
            await Git("-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "-c", "core.hooksPath=/dev/null", "commit", "-q", "-m", "Update fixture");
            var before = await Git("rev-parse", "HEAD");
            var workflows = new Workflows(config with { Repository = path }, runner, log);
            var options = new ActionOptions { UpdateDryRun = true };
            await workflows.Perform(ManagerAction.Update, options, default);
            Assert(lines.Any(line => line.Contains("Dry run: clean main; version floor 805")));
            Assert(await Git("rev-parse", "HEAD") == before);
            Assert(!File.Exists(Path.Combine(path, ".git/FETCH_HEAD")));
            File.AppendAllText(Path.Combine(path, "overlay/android/app/build.gradle.kts"), "// local change\n");
            await ThrowsAsync<IOException>(() => workflows.Perform(ManagerAction.Update, options, default));
            await Git("checkout", "--", "overlay/android/app/build.gradle.kts");
            await Git("checkout", "-q", "-b", "master");
            try
            {
                await workflows.Perform(ManagerAction.Update, options, default);
                throw new Exception("Expected master to be rejected");
            }
            catch (IOException error) { Assert(error.Message.Contains("requires the main branch")); }
            Assert(await Git("symbolic-ref", "--short", "HEAD") == "master");
            Assert(await Git("rev-parse", "HEAD") == before);
        });
    }

    private sealed class FakeCoreRunner : ICommandRunner
    {
        public sealed record Call(string Executable, string[] Args, bool Show);
        public List<Call> Calls { get; } = [];
        public bool Multiple { get; init; }
        public bool WrongModel { get; init; }
        public string Model { get; init; } = "Quest 3";
        public string OtherModel { get; init; } = "Quest 3";
        public string Manufacturer { get; init; } = "Meta";
        public string OtherManufacturer { get; init; } = "Meta";
        public string? Probe { get; init; }

        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            var a = args.ToArray();
            Calls.Add(new(executable, a, showOutput));
            if (a.Contains("-show_streams")) return Task.FromResult(new CommandResult(0, Probe!));
            if (a.SequenceEqual(new[] { "devices", "-l" })) return Task.FromResult(new CommandResult(0,
                "List of devices attached\nsynthetic-offline offline\nsynthetic-eligible device\n" + (Multiple ? "synthetic-other device\n" : "")));
            if (a.Contains("ro.product.model"))
                return Task.FromResult(new CommandResult(0, (WrongModel ? "Quest 3S" : a[1] == "synthetic-other" ? OtherModel : Model) + "\n"));
            if (a.Contains("ro.product.manufacturer"))
                return Task.FromResult(new CommandResult(0, (a[1] == "synthetic-other" ? OtherManufacturer : Manufacturer) + "\n"));
            return Task.FromResult(new CommandResult(0, "Success\n"));
        }
    }
}
