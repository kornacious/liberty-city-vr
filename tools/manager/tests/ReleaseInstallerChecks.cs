using System.IO.Compression;
using System.Text;
using System.Text.Json;
using LibertyManager;

internal static class ReleaseInstallerChecks
{
    private static void Require(bool condition, [System.Runtime.CompilerServices.CallerArgumentExpression(nameof(condition))] string? assertion = null)
    {
        if (!condition) throw new Exception("Release installer assertion failed: " + assertion);
    }

    private static void Reject<T>(Action action) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new Exception("Expected " + typeof(T).Name);
    }

    private static async Task RejectAsync<T>(Func<Task> action) where T : Exception
    {
        try { await action(); }
        catch (T) { return; }
        throw new Exception("Expected " + typeof(T).Name);
    }

    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        var fixture = Path.Combine(root, "release-installers");
        Directory.CreateDirectory(fixture);

        await test("Release tag detection, validation, archive names and SHA-256 formatting match GitHub releases", () =>
        {
            var repo = Path.Combine(fixture, "tag-repo");
            var header = Path.Combine(repo, "overlay/src/vr/OculusVR.h");
            Directory.CreateDirectory(Path.GetDirectoryName(header)!);
            File.WriteAllText(header, "#define LIBERTYVR_VERSION_TEXT \"0.9.6\"\n");
            Require(ReleaseInstallers.DefaultReleaseTag(repo) == "v0.9.6");
            Require(ReleaseInstallers.ValidateTag("", repo) == "v0.9.6");
            Require(ReleaseInstallers.ValidateTag("v0.9.7-rc1", repo) == "v0.9.7-rc1");
            Reject<InvalidDataException>(() => ReleaseInstallers.ValidateTag("../bad", repo));
            Reject<InvalidDataException>(() => ReleaseInstallers.ValidateTag("v0.9.6 bad", repo));
            Reject<InvalidDataException>(() => ReleaseInstallers.ValidateTag("-v0.9.6", repo));

            Require(ReleaseInstallers.ArchiveName("v0.9.6", GameTarget.WindowsPcvr) == "Liberty-City-VR-v0.9.6-Windows-PCVR-x64.zip");
            Require(ReleaseInstallers.ArchiveName("v0.9.6", GameTarget.LinuxPcvr) == "Liberty-City-VR-v0.9.6-Linux-PCVR-x64-experimental.tar.gz");
            Require(ReleaseInstallers.Rid(GameTarget.WindowsPcvr) == "win-x64");
            Require(ReleaseInstallers.Rid(GameTarget.LinuxPcvr) == "linux-x64");

            var sample = Path.Combine(fixture, "Liberty-City-VR-v0.9.6-Windows-PCVR-x64.zip");
            File.WriteAllText(sample, "synthetic archive bytes");
            var hash = Digests.Sha256(sample).ToLowerInvariant();
            var line = ReleaseInstallers.FormatSha256Line(hash, Path.GetFileName(sample));
            Require(line == $"{hash}  Liberty-City-VR-v0.9.6-Windows-PCVR-x64.zip\n");
            var shaFile = sample + ".sha256";
            File.WriteAllText(shaFile, line, Encoding.ASCII);
            ReleaseInstallers.VerifySha256File(sample, shaFile);
            File.WriteAllText(shaFile, new string('0', 64) + "  Liberty-City-VR-v0.9.6-Windows-PCVR-x64.zip\n", Encoding.ASCII);
            Reject<InvalidDataException>(() => ReleaseInstallers.VerifySha256File(sample, shaFile));
            return Task.CompletedTask;
        });

        await test("Release installer validates target selection, output isolation, overwrite safety and clean Git state", async () =>
        {
            var repo = Path.Combine(fixture, "clean-repo");
            Directory.CreateDirectory(Path.Combine(repo, "patches"));
            Directory.CreateDirectory(Path.Combine(repo, "overlay/android/app"));
            File.WriteAllText(Path.Combine(repo, "overlay/android/app/build.gradle.kts"), "versionCode = 906\n");
            using var log = new PrivateLog();
            var runner = new CommandRunner(log);
            await runner.Run("git", ["init", "-q", repo], showOutput: false);
            await runner.Run("git", ["-C", repo, "add", "."], showOutput: false);
            await runner.Run("git", ["-C", repo, "-c", "user.name=Fixture", "-c", "user.email=fixture@example.invalid", "-c", "core.hooksPath=/dev/null", "commit", "-q", "-m", "Clean fixture"], showOutput: false);

            var work = Path.Combine(fixture, "clean-work");
            var outDir = Path.Combine(fixture, "clean-out");
            Directory.CreateDirectory(outDir);
            var settings = new ManagerSettings { Repository = repo, Workplace = work };
            var installer = new ReleaseInstallers(settings, runner, log);

            await RejectAsync<InvalidDataException>(() => installer.Create(new ActionOptions(), default));
            await RejectAsync<InvalidDataException>(() => installer.Create(new ActionOptions
            {
                ReleaseBuildWindows = OperatingSystem.IsWindows(),
                ReleaseBuildLinux = OperatingSystem.IsLinux(),
                ReleaseOutputDirectory = Path.Combine(repo, "out-inside-repo")
            }, default));

            var hostTarget = OperatingSystem.IsWindows() ? GameTarget.WindowsPcvr : GameTarget.LinuxPcvr;
            var existing = Path.Combine(outDir, ReleaseInstallers.ArchiveName("v0.9.6", hostTarget));
            File.WriteAllText(existing, "existing");
            await RejectAsync<IOException>(() => installer.Create(new ActionOptions
            {
                ReleaseBuildWindows = OperatingSystem.IsWindows(),
                ReleaseBuildLinux = OperatingSystem.IsLinux(),
                ReleaseTag = "v0.9.6",
                ReleaseOutputDirectory = outDir
            }, default));
            File.Delete(existing);

            File.WriteAllText(Path.Combine(repo, "dirty.txt"), "uncommitted");
            await RejectAsync<IOException>(() => installer.Create(new ActionOptions
            {
                ReleaseBuildWindows = OperatingSystem.IsWindows(),
                ReleaseBuildLinux = OperatingSystem.IsLinux(),
                ReleaseTag = "v0.9.6",
                ReleaseOutputDirectory = outDir
            }, default));
        });

        await test("7-Zip release tool resolver enforces complete overrides, source archive naming and standalone probe", async () =>
        {
            var work = Path.Combine(fixture, "sevenzip-work");
            var repo = Path.Combine(fixture, "sevenzip-repo");
            Directory.CreateDirectory(work);
            Directory.CreateDirectory(repo);
            var settings = new ManagerSettings { Repository = repo, Workplace = work, AllowToolDownloads = false };
            using var log = new PrivateLog();
            var fake = new ScriptedRunner();
            var tools = new SevenZipReleaseTools(settings, fake, log, GameTarget.WindowsPcvr);

            var exe = Path.GetFullPath(Path.Combine(fixture, "7za.exe"));
            var lic = Path.GetFullPath(Path.Combine(fixture, "License.txt"));
            var src = Path.GetFullPath(Path.Combine(fixture, "7z2606-src.tar.xz"));
            var badSrc = Path.GetFullPath(Path.Combine(fixture, "7zip-source.zip"));
            File.WriteAllText(exe, "exe");
            File.WriteAllText(lic, "LGPL");
            File.WriteAllText(src, "src");
            File.WriteAllText(badSrc, "src");

            // Partial override must be rejected.
            await RejectAsync<InvalidDataException>(() => tools.Resolve(exe, "", "", default));
            await RejectAsync<InvalidDataException>(() => tools.Resolve(exe, lic, "", default));
            // Wrong source filename must be rejected.
            await RejectAsync<InvalidDataException>(() => tools.Resolve(exe, lic, badSrc, default));
            // Non-working standalone probe must be rejected.
            fake.ExitCodes[exe] = 1;
            await RejectAsync<IOException>(() => tools.Resolve(exe, lic, src, default));
            // Working explicit triple succeeds.
            fake.ExitCodes[exe] = 0;
            var resolved = await tools.Resolve(exe, lic, src, default);
            Require(!resolved.Portable && resolved.Executable == Path.GetFullPath(exe) && resolved.License == Path.GetFullPath(lic) && resolved.SourceArchive == Path.GetFullPath(src));
            // Disabled downloads rejects blank override when cache is empty.
            await RejectAsync<IOException>(() => tools.Resolve(null, null, null, default));
            // Corrupt cached download fails SHA-256 verification.
            var downloads = Directory.CreateDirectory(Path.Combine(work, ".downloads")).FullName;
            File.WriteAllText(Path.Combine(downloads, SevenZipReleaseTools.SourceArchive), "tampered");
            await RejectAsync<InvalidDataException>(() => new SevenZipReleaseTools(settings with { AllowToolDownloads = true }, fake, log, GameTarget.WindowsPcvr)
                .Resolve(null, null, null, default));
        });

        await test("Release kit staging and packaging produce verified Windows ZIP, Linux tarball and SHA-256 files", async () =>
        {
            var repo = Path.Combine(fixture, "pack-repo");
            var lzokay = Path.Combine(repo, "tools/modelsets/vendor/lzokay/LICENSE");
            Directory.CreateDirectory(Path.GetDirectoryName(lzokay)!);
            File.WriteAllText(lzokay, "MIT lzokay");
            var work = Path.Combine(fixture, "pack-work");
            var settings = new ManagerSettings { Repository = repo, Workplace = work };
            using var log = new PrivateLog();
            var fake = new ScriptedRunner();
            var installer = new ReleaseInstallers(settings, fake, log);

            // Stage + package Windows kit
            var winStage = Path.Combine(fixture, "win-stage");
            var winKitParent = Path.Combine(winStage, "kit");
            var winKit = Path.Combine(winKitParent, ReleaseInstallers.KitFolderName);
            Directory.CreateDirectory(Path.Combine(winKit, "PCVR/win-x64/app"));
            Directory.CreateDirectory(Path.Combine(winKit, "Setup"));
            File.WriteAllText(Path.Combine(winKit, "PCVR/win-x64/app/libertyvr-game.exe"), "game");
            File.WriteAllText(Path.Combine(winKit, "PCVR/win-x64/port-assets.json"), "{}");
            File.WriteAllText(Path.Combine(winKit, "Setup/LibertySetup.exe"), "setup");
            File.WriteAllText(Path.Combine(winKit, "Setup/LibertyManager.exe"), "manager");
            File.WriteAllText(Path.Combine(winKit, "SOURCE-REVISION.txt"), "deadbeef\n");
            File.WriteAllText(Path.Combine(winKit, "PACKAGE-BUILD.txt"), "Release v0.9.6, win-x64, source deadbeef\n");

            var converter = Path.GetFullPath(Path.Combine(fixture, "xbox-convert.exe"));
            var sevenZipExe = Path.GetFullPath(Path.Combine(fixture, "stage-7za.exe"));
            var sevenZipLic = Path.GetFullPath(Path.Combine(fixture, "stage-License.txt"));
            var sevenZipSrc = Path.GetFullPath(Path.Combine(fixture, "7z2606-src.tar.xz"));
            File.WriteAllText(converter, "converter");
            File.WriteAllText(sevenZipExe, "7za");
            File.WriteAllText(sevenZipLic, "license");
            File.WriteAllText(sevenZipSrc, "source");
            fake.ExitCodes[converter] = 0;
            fake.ExitCodes[Path.GetFullPath(Path.Combine(winKit, "Setup/tools/win-x64/7za.exe"))] = 0;

            await installer.StageTools(winKit, GameTarget.WindowsPcvr, converter, new(sevenZipExe, sevenZipLic, sevenZipSrc), repo, default);
            Require(SetupKitTools.Find(winKit, "xbox-convert.exe") == Path.GetFullPath(Path.Combine(winKit, "Setup/tools/win-x64/xbox-convert.exe")));
            Require(SetupKitTools.Find(winKit, "7za.exe") == Path.GetFullPath(Path.Combine(winKit, "Setup/tools/win-x64/7za.exe")));
            Require(File.Exists(Path.Combine(winKit, "Setup/tools/win-x64/7-Zip-LICENSE.txt")));
            Require(File.Exists(Path.Combine(winKit, "Setup/tools/win-x64/LZOKAY_LICENSE.txt")));
            Require(File.Exists(Path.Combine(winKit, "Setup/tools/win-x64/7z2606-src.tar.xz")));

            var outDir = Path.Combine(fixture, "pack-out");
            var winArchive = Path.Combine(outDir, ReleaseInstallers.ArchiveName("v0.9.6", GameTarget.WindowsPcvr));
            var result = await installer.PackageAndVerifyKit(winKitParent, winKit, GameTarget.WindowsPcvr, outDir, winArchive, winStage, default);
            Require(File.Exists(result.ArchivePath) && File.Exists(result.Sha256Path));
            ReleaseInstallers.VerifySha256File(result.ArchivePath, result.Sha256Path);
            using (var zip = ZipFile.OpenRead(result.ArchivePath))
            {
                var names = zip.Entries.Select(e => e.FullName.Replace('\\', '/')).ToHashSet(StringComparer.Ordinal);
                Require(names.Contains("Liberty City VR Setup/PCVR/win-x64/app/libertyvr-game.exe"));
                Require(names.Contains("Liberty City VR Setup/Setup/LibertySetup.exe"));
                Require(names.Contains("Liberty City VR Setup/Setup/LibertyManager.exe"));
                Require(names.Contains("Liberty City VR Setup/Setup/tools/win-x64/xbox-convert.exe"));
                Require(names.Contains("Liberty City VR Setup/Setup/tools/win-x64/7za.exe"));
                Require(names.Contains("Liberty City VR Setup/SOURCE-REVISION.txt"));
            }

            // Missing binary fails verification before publishing to output directory.
            File.Delete(Path.Combine(winKit, "PCVR/win-x64/app/libertyvr-game.exe"));
            var missingArchive = Path.Combine(outDir, "Liberty-City-VR-v0.9.7-Windows-PCVR-x64.zip");
            await RejectAsync<InvalidDataException>(() => installer.PackageAndVerifyKit(winKitParent, winKit, GameTarget.WindowsPcvr, outDir, missingArchive, winStage, default));
            Require(!File.Exists(missingArchive) && !File.Exists(missingArchive + ".sha256"));
        });

        await test("WSL Linux installer builds safe arguments, validates environment and verifies output SHA-256", async () =>
        {
            var args = ReleaseInstallers.BuildWslArgs("Ubuntu-24.04", "dotnet", ["--version"]);
            Require(args.SequenceEqual(["-d", "Ubuntu-24.04", "--exec", "bash", "-lc", "export PATH=\"$HOME/.dotnet:$HOME/.local/bin:$PATH\"; exec \"$@\"", "_", "dotnet", "--version"]));
            var defaultArgs = ReleaseInstallers.BuildWslArgs("", "uname", ["-m"]);
            Require(defaultArgs[0] == "--exec" && defaultArgs[^2] == "uname" && defaultArgs[^1] == "-m");
            Reject<InvalidDataException>(() => ReleaseInstallers.ValidateWslDistro("Ubuntu; rm -rf /"));
            Reject<InvalidDataException>(() => ReleaseInstallers.ValidateWslDistro("-bad"));
            Require(ReleaseInstallers.IsLinuxPath("/home/user/LCVRBuild") && ReleaseInstallers.IsLinuxPath("~/LCVRBuild") && !ReleaseInstallers.IsLinuxPath(@"C:\LCVRBuild"));

            var repo = Path.Combine(fixture, "wsl-repo");
            Directory.CreateDirectory(Path.Combine(repo, "patches"));
            Directory.CreateDirectory(Path.Combine(repo, "overlay/android/app"));
            File.WriteAllText(Path.Combine(repo, "overlay/android/app/build.gradle.kts"), "versionCode = 906\n");
            var work = Path.Combine(fixture, "wsl-work");
            var outDir = Path.Combine(fixture, "wsl-out");
            Directory.CreateDirectory(work);
            using var log = new PrivateLog();
            var settings = new ManagerSettings { Repository = repo, Workplace = work };

            // Missing WSL tool reporting
            var missingRunner = new FakeWslRunner(outDir, "v0.9.6") { MissingTools = "cmake ninja", HasSdk10 = false };
            var missingInstaller = new ReleaseInstallers(settings, missingRunner, log);
            try
            {
                await missingInstaller.BuildLinuxViaWsl("git", "v0.9.6", "0123456789abcdef", outDir, new ActionOptions { ReleaseBuildLinux = true }, default, wslExecutable: "wsl.exe");
                throw new Exception("Expected missing WSL tools error.");
            }
            catch (IOException error) { Require(error.Message.Contains(".NET 10 SDK") && error.Message.Contains("cmake ninja")); }

            // Non-x86_64 WSL rejected
            var armRunner = new FakeWslRunner(outDir, "v0.9.6") { Arch = "aarch64" };
            await RejectAsync<PlatformNotSupportedException>(() =>
                new ReleaseInstallers(settings, armRunner, log).BuildLinuxViaWsl("git", "v0.9.6", "0123456789abcdef", outDir, new ActionOptions { ReleaseBuildLinux = true }, default, wslExecutable: "wsl.exe"));

            // Full mocked WSL flow verifies request JSON and final archive + SHA-256
            var okRunner = new FakeWslRunner(outDir, "v0.9.6");
            var okResult = await new ReleaseInstallers(settings, okRunner, log).BuildLinuxViaWsl("git", "v0.9.6", "0123456789abcdef", outDir,
                new ActionOptions { ReleaseBuildLinux = true, ReleaseWslDistro = "Ubuntu", ReleaseWslWorkplace = "~/MyLCVR" }, default, wslExecutable: "wsl.exe");
            Require(okResult.Target == GameTarget.LinuxPcvr);
            Require(okResult.ArchivePath.EndsWith("Liberty-City-VR-v0.9.6-Linux-PCVR-x64-experimental.tar.gz"));
            Require(File.Exists(okResult.ArchivePath) && File.Exists(okResult.Sha256Path));
            ReleaseInstallers.VerifySha256File(okResult.ArchivePath, okResult.Sha256Path);
            Require(okRunner.CapturedRequestJson is not null);
            var parsed = JsonSerializer.Deserialize<ReleaseInstallerRequest>(okRunner.CapturedRequestJson!)!;
            Require(parsed.ReleaseTag == "v0.9.6" && parsed.Revision == "0123456789abcdef" && parsed.Workplace == "/home/tester/MyLCVR" && parsed.UsePersistentDesktopDeps);
            Require(!parsed.Repository.StartsWith(parsed.Workplace + "/", StringComparison.Ordinal) && parsed.Repository != parsed.Workplace);
            Require(okRunner.Calls.Any(call => call.Args.Contains("-d") && call.Args.Contains("Ubuntu") && call.Args.Contains("--build-release-installer")));
        });

        await test("Release installer ActionOptions round-trip cleanly without altering existing actions", () =>
        {
            var opts = new ActionOptions
            {
                ReleaseTag = "v0.9.7",
                ReleaseOutputDirectory = Path.Combine(fixture, "out"),
                ReleaseBuildWindows = true,
                ReleaseBuildLinux = true,
                ReleaseWslDistro = "Ubuntu-24.04",
                ReleaseWslWorkplace = "~/LCVRBuild"
            };
            var copy = JsonSerializer.Deserialize<ActionOptions>(JsonSerializer.Serialize(opts))!;
            Require(copy.ReleaseTag == "v0.9.7" && copy.ReleaseBuildWindows && copy.ReleaseBuildLinux &&
                copy.ReleaseWslDistro == "Ubuntu-24.04" && copy.ReleaseWslWorkplace == "~/LCVRBuild" &&
                (int)ManagerAction.CreateInstallers == 13);
            return Task.CompletedTask;
        });
    }

    private sealed class ScriptedRunner : ICommandRunner
    {
        public Dictionary<string, int> ExitCodes { get; } = new(StringComparer.OrdinalIgnoreCase);
        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            token.ThrowIfCancellationRequested();
            var code = ExitCodes.TryGetValue(Path.GetFullPath(executable), out var mapped) ? mapped
                : ExitCodes.TryGetValue(executable, out var direct) ? direct : 0;
            if (check && code != 0) throw new IOException($"{executable} failed (exit {code}).");
            return Task.FromResult(new CommandResult(code, ""));
        }
    }

    private sealed class FakeWslRunner(string outputDirectory, string tag) : ICommandRunner
    {
        public sealed record Call(string Executable, string[] Args, string? Input);
        public List<Call> Calls { get; } = [];
        public string Arch { get; init; } = "x86_64";
        public string MissingTools { get; init; } = "";
        public bool HasSdk10 { get; init; } = true;
        public string? CapturedRequestJson { get; private set; }

        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
            bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            token.ThrowIfCancellationRequested();
            var list = args.ToArray();
            Calls.Add(new(executable, list, input));
            if (executable == "git")
            {
                var outArg = list.FirstOrDefault(a => a.StartsWith("--output=", StringComparison.Ordinal));
                if (outArg is not null) File.WriteAllText(outArg["--output=".Length..], "synthetic tar");
                return Task.FromResult(new CommandResult(0, ""));
            }
            var underscore = Array.IndexOf(list, "_");
            var cmd = underscore >= 0 && underscore + 1 < list.Length ? list[underscore + 1] : "";
            var cmdArgs = underscore >= 0 ? list[(underscore + 2)..] : [];
            if (cmd == "uname") return Task.FromResult(new CommandResult(0, Arch + "\n"));
            if (cmd == "wslpath") return Task.FromResult(new CommandResult(0, "/mnt/synthetic/" + Path.GetFileName(cmdArgs[^1]) + "\n"));
            if (cmd == "bash" && cmdArgs.Length >= 2 && cmdArgs[1].Contains("case \"$1\""))
            {
                var raw = cmdArgs[^1];
                var expanded = raw == "~" ? "/home/tester" : raw.StartsWith("~/", StringComparison.Ordinal) ? "/home/tester/" + raw[2..] : raw;
                return Task.FromResult(new CommandResult(0, expanded));
            }
            if (cmd == "bash" && cmdArgs.Length >= 2 && cmdArgs[1].Contains("MISSING="))
                return Task.FromResult(new CommandResult(0, $"MISSING={MissingTools}\nSDK={(HasSdk10 ? "10.0.403 [/usr/share/dotnet/sdk]" : "")}\n"));
            if (cmd == "bash" && cmdArgs.Length >= 2 && cmdArgs[1].StartsWith("cat >", StringComparison.Ordinal))
            {
                CapturedRequestJson = input;
                return Task.FromResult(new CommandResult(0, ""));
            }
            if (cmd == "dotnet" && cmdArgs.Contains("--build-release-installer"))
            {
                Directory.CreateDirectory(outputDirectory);
                var archive = Path.Combine(outputDirectory, ReleaseInstallers.ArchiveName(tag, GameTarget.LinuxPcvr));
                File.WriteAllText(archive, "synthetic linux tar.gz");
                var hash = Digests.Sha256(archive).ToLowerInvariant();
                File.WriteAllText(archive + ".sha256", ReleaseInstallers.FormatSha256Line(hash, Path.GetFileName(archive)), Encoding.ASCII);
                return Task.FromResult(new CommandResult(0, "Created release installer\n"));
            }
            return Task.FromResult(new CommandResult(0, ""));
        }
    }
}
