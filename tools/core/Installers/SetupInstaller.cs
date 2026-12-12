namespace LibertyManager;

public enum InstallStage
{
    CheckingSetup,
    PreparingGameFiles,
    PreparingPcFiles,
    PreparingXboxFiles,
    BuildingGame,
    ConnectingHeadset,
    InstallingApplication,
    InstallingGameFiles,
    InstallingTriPack,
    InstallingUpstate,
    Finalizing
}
public enum InstallStatus { Installed, HeadsetPending, Cancelled, Failed }
public enum SetupCheckStatus { Ready, Automatic, NeedsAttention }

public sealed record InstallStep(InstallStage Stage, string Title);
public sealed record InstallProgress(InstallStage Stage, int Completed = 0, int Total = 0, bool CountingFiles = false, string? Detail = null);
public sealed record InstallResult(InstallStatus Status, InstallStage Stage, bool Built, string Message, string? InstallFolder = null, string? LauncherDirectory = null);
public sealed record SetupCheck(string Title, string Message, SetupCheckStatus Status);
public sealed record SetupReadiness(IReadOnlyList<SetupCheck> Checks, bool NeedsAndroidConsent)
{
    public bool CanInstall => Checks.All(check => check.Status != SetupCheckStatus.NeedsAttention);
}

internal sealed class InstallRun(IProgress<InstallProgress>? progress)
{
    public InstallStage Stage { get; private set; }
    public bool Built { get; set; }
    public bool Installed { get; set; }
    public bool ShortcutFailed { get; set; }
    public string? OutputPath { get; set; }

    public void Report(InstallStage stage, int completed = 0, int total = 0, bool countingFiles = false, string? detail = null)
    {
        Stage = stage;
        progress?.Report(new(stage, completed, total, countingFiles, detail));
    }
}

public sealed record SetupSelection(GameTarget Target, string? PcFolder, string? XboxImage,
    bool AcceptAndroidLicenses = false, bool? UseReleaseSigning = null, bool AllowUnverifiedXboxIso = false,
    bool InstallUpstate = false, string? UpstateArchive = null, string? InstallRoot = null, string? LegacyInstall = null,
    bool InstallTriPack = false, string? TriPackArchive = null,
    bool ForceReinstallAssets = false, bool EnableStandaloneUpdateCheck = false,
    bool UpdateExistingQuestInstall = false);

public sealed class SetupInstaller(ManagerSettings settings, PrivateLog log)
{
    public static GameTarget DesktopTarget => PcvrWorkflow.HostTarget;

    public static IReadOnlyList<InstallStep> PlanSteps(SetupSelection selection, bool hasPrebuiltBundle = false)
    {
        var steps = new List<InstallStep>();
        var hasPc = !string.IsNullOrWhiteSpace(selection.PcFolder);
        var hasXbox = !string.IsNullOrWhiteSpace(selection.XboxImage);
        if (selection.Target == GameTarget.Quest)
        {
            steps.Add(new(InstallStage.CheckingSetup, "Checking setup and tools"));
            if (hasPc) steps.Add(new(InstallStage.PreparingPcFiles, "Preparing PC game files"));
            if (hasXbox) steps.Add(new(InstallStage.PreparingXboxFiles, "Preparing Original Xbox game files"));
            steps.Add(new(InstallStage.BuildingGame, selection.EnableStandaloneUpdateCheck
                ? "Building standalone APK (with update check)"
                : "Building standalone APK"));
            steps.Add(new(InstallStage.ConnectingHeadset, "Connecting to headset"));
            steps.Add(new(InstallStage.InstallingApplication, "Installing standalone APK"));
            steps.Add(new(InstallStage.InstallingGameFiles, hasPc || hasXbox
                ? "Updating headset game files"
                : "Verifying headset game files"));
            if (selection.InstallUpstate) steps.Add(new(InstallStage.InstallingUpstate, "Installing Upstate Liberty"));
            steps.Add(new(InstallStage.Finalizing, "Finalizing installation"));
            return steps;
        }

        steps.Add(new(InstallStage.CheckingSetup, "Checking setup"));
        if (!hasPrebuiltBundle)
            steps.Add(new(InstallStage.BuildingGame, selection.Target == GameTarget.WindowsPcvr
                ? "Building Windows PCVR"
                : "Building Linux PCVR"));
        if (hasPc) steps.Add(new(InstallStage.PreparingPcFiles, "Preparing PC game files"));
        if (hasXbox) steps.Add(new(InstallStage.PreparingXboxFiles, "Preparing Original Xbox game files"));
        if (!hasPc && !hasXbox) steps.Add(new(InstallStage.InstallingGameFiles, "Verifying existing game files"));
        steps.Add(new(InstallStage.InstallingApplication, "Installing Liberty City VR"));
        if (selection.InstallTriPack) steps.Add(new(InstallStage.InstallingTriPack, "Installing Tri-Pack III"));
        if (selection.InstallUpstate) steps.Add(new(InstallStage.InstallingUpstate, "Installing Upstate Liberty"));
        steps.Add(new(InstallStage.Finalizing, "Finalizing installation"));
        return steps;
    }

    private (ManagerSettings Settings, ActionOptions Options) Request(SetupSelection selection)
    {
        var quest = selection.Target == GameTarget.Quest;
        var pc = !string.IsNullOrWhiteSpace(selection.PcFolder);
        var xbox = !string.IsNullOrWhiteSpace(selection.XboxImage);
        var release = selection.UseReleaseSigning ?? (settings.Actions.TryGetValue(ManagerAction.BuildAndInstall, out var existing)
            && existing.Target == GameTarget.Quest && existing.Release);
        return (settings with { GameDirectory = selection.PcFolder ?? settings.GameDirectory }, new ActionOptions
        {
            Target = selection.Target,
            InstallPcVariant = pc,
            InstallXboxVariant = xbox,
            XboxIsoPath = selection.XboxImage ?? "",
            AllowUnverifiedXboxIso = selection.AllowUnverifiedXboxIso,
            CacheAstcTextures = quest && (pc || xbox),
            ConvertRadioStations = quest && pc,
            AcceptSdkLicenses = quest && selection.AcceptAndroidLicenses,
            Release = quest && release,
            ForceReinstallAssets = selection.ForceReinstallAssets,
            EnableStandaloneUpdateCheck = quest && selection.EnableStandaloneUpdateCheck
        });
    }

    // An integrity check returns the first mismatch only when an unverified import is eligible.
    public static string? CheckGameFiles(SetupSelection selection, bool checkXboxIntegrity = false, CancellationToken token = default)
    {
        if (string.IsNullOrWhiteSpace(selection.PcFolder) && string.IsNullOrWhiteSpace(selection.XboxImage) &&
            ((selection.Target == GameTarget.Quest && !selection.UpdateExistingQuestInstall) ||
             (selection.Target != GameTarget.Quest && string.IsNullOrWhiteSpace(selection.LegacyInstall) &&
                (selection.InstallRoot is null || !PortablePcvrSetup.CanUpdate(selection.InstallRoot, selection.Target)))))
            throw new InvalidDataException("Choose the folder for your PC copy, the disc image for your Original Xbox copy, or both.");
        if (!string.IsNullOrWhiteSpace(selection.PcFolder))
            Workflows.ValidateGameDirectory(selection.PcFolder);
        if (!string.IsNullOrWhiteSpace(selection.XboxImage))
        {
            using var image = new XboxIso(selection.XboxImage);
            if (checkXboxIntegrity && !selection.AllowUnverifiedXboxIso)
            {
                var mismatch = OriginalXboxModels.FindDiscMismatch(image, token);
                if (mismatch is not null) OriginalXboxModels.CheckDiscFiles(image, allowUnverified: true);
                return mismatch;
            }
            OriginalXboxModels.CheckDiscFiles(image, selection.AllowUnverifiedXboxIso);
        }
        return null;
    }

    public async Task<SetupReadiness> Check(SetupSelection selection, CancellationToken token)
    {
        var checks = new List<SetupCheck>();
        var (local, options) = Request(selection);
        var runner = new CommandRunner(log) { CommandTimeout = TimeSpan.FromSeconds(30) };
        var tools = new Toolchain(local, runner, log);
        var quest = selection.Target == GameTarget.Quest;
        var portable = quest ? null : new PortablePcvrSetup(local, selection, log);
        var needsConsent = false;
        void Add(string title, string message, SetupCheckStatus status = SetupCheckStatus.Ready) =>
            checks.Add(new(title, message, status));
        async Task Probe(string title, Func<Task> action)
        {
            token.ThrowIfCancellationRequested();
            try { await action(); }
            catch (OperationCanceledException) when (token.IsCancellationRequested) { throw; }
            catch (Exception error)
            {
                Add(title, error is OperationCanceledException ? "The check timed out. Check your tools and try again." : log.Sanitize(error.Message),
                    SetupCheckStatus.NeedsAttention);
            }
        }

        await Probe("Source kit and build folder", () =>
        {
            if (System.Runtime.InteropServices.RuntimeInformation.ProcessArchitecture != System.Runtime.InteropServices.Architecture.X64 ||
                (!OperatingSystem.IsWindows() && !OperatingSystem.IsLinux()) || (!quest && selection.Target != DesktopTarget))
                throw new PlatformNotSupportedException("Choose a target that can be installed from this Windows or Linux x64 computer.");
            if (portable is not null)
            {
                Paths.RequireRepository(local.Repository);
                portable.CheckDestination();
                portable.FindLegacy();
                Add("Install folder", "Found the source kit and a dedicated PCVR install folder.");
                return Task.CompletedTask;
            }
            local.Validate();
            Paths.NoLinks(local.Workplace);
            foreach (var source in new[] { selection.PcFolder, selection.XboxImage })
                if (!string.IsNullOrWhiteSpace(source) && (Paths.Within(source, local.Workplace) || Paths.Within(local.Workplace, source)))
                    throw new IOException("Choose a build folder in Setup help that is separate from your original game files.");
            if (File.Exists(local.Workplace))
                throw new IOException("Choose a folder for local builds in Setup help. The current location is a file.");
            Add("Source kit and build folder", "Found the source kit and a separate location for local builds.");
            return Task.CompletedTask;
        });
        if (checks.Any(check => check.Status == SetupCheckStatus.NeedsAttention)) return new(checks, false);

        await Probe("Your game files", () =>
        {
            CheckGameFiles(selection);
            if (portable is not null && !selection.ForceReinstallAssets && selection.InstallRoot is { } root &&
                PortablePcvrSetup.CanUpdate(root, selection.Target))
            {
                var summary = DescribePortableAssetPlan(root, selection, local.Repository);
                Add("Your game files", summary.Message, summary.NeedsAttention ? SetupCheckStatus.NeedsAttention : SetupCheckStatus.Ready);
                return Task.CompletedTask;
            }
            if (quest && selection.UpdateExistingQuestInstall && string.IsNullOrWhiteSpace(selection.PcFolder) && string.IsNullOrWhiteSpace(selection.XboxImage))
            {
                Add("Your game files", "Setup will verify and update the game files already installed on your headset.", SetupCheckStatus.Automatic);
                return Task.CompletedTask;
            }
            Add("Your game files", selection.AllowUnverifiedXboxIso
                ? "The unverified Xbox image has the required files. Setup checks conversions during installation."
                : selection.ForceReinstallAssets
                    ? "Found the selected files. Force reinstall is enabled; Setup will rebuild selected variants."
                    : "Found the selected files. Existing verified variants on target will be kept; missing or changed files will be updated.");
            return Task.CompletedTask;
        });
        if (selection.InstallTriPack)
            await Probe("Tri-Pack III", async () =>
            {
                PcvrTriPack.RequireTarget(selection.Target);
                portable!.RequireTriPackSource();
                if (portable.Bundle is { } bundle)
                    PcvrTriPack.RequireEngineAt(Paths.Child(bundle, "app"));
                var liveData = Paths.Child(selection.InstallRoot ?? local.Workplace, "data");
                if (!selection.ForceReinstallAssets && Directory.Exists(liveData) && PcvrTriPack.ValidateInstalled(liveData))
                {
                    Add("Tri-Pack III", "Verified existing Tri-Pack III installation (will keep).", SetupCheckStatus.Ready);
                    return;
                }
                var triPack = new PcvrTriPack(portable.ScratchSettings, runner, log);
                var available = triPack.CheckArchive(selection.TriPackArchive);
                await triPack.CheckTools(token);
                Add("Tri-Pack III", available ? "Verified the Tri-Pack III v1.0 RAR." :
                    "Setup will attempt a direct download. If the host opens a web page, use Open download page on the previous step and choose the RAR.",
                    available ? SetupCheckStatus.Ready : SetupCheckStatus.Automatic);
            });
        if (selection.InstallUpstate)
            await Probe("Upstate Liberty", () =>
            {
                var liveData = selection.InstallRoot is not null && !quest ? Paths.Child(selection.InstallRoot, "data") : null;
                if (!selection.ForceReinstallAssets && liveData is not null && Directory.Exists(liveData) &&
                    AssetVerification.InspectInstalledLocalMod(liveData, CuratedMods.Upstate).State == ModInstallState.UpToDate)
                {
                    Add("Upstate Liberty", "Verified existing Upstate Liberty v1.1.2 installation (will keep).", SetupCheckStatus.Ready);
                    return Task.CompletedTask;
                }
                var available = new CuratedMods(portable?.ScratchSettings ?? local, runner, log).CheckSetupArchive(CuratedMods.Upstate, selection.UpstateArchive);
                Add("Upstate Liberty", available ? "Verified the official v1.1.2 archive." :
                    "Setup will download and verify the official v1.1.2 archive.",
                    available ? SetupCheckStatus.Ready : SetupCheckStatus.Automatic);
                return Task.CompletedTask;
            });
        if (portable?.Bundle is null)
        {
            if (tools.HasGit) Add("Git", "Found.");
            else if (OperatingSystem.IsWindows() && local.AllowToolDownloads)
                Add("Git", "Setup can use or download a verified copy.", SetupCheckStatus.Automatic);
            else if (!OperatingSystem.IsWindows()) Add("Git", "Install Git with your Linux package manager, then check again.", SetupCheckStatus.NeedsAttention);
            else Add("Git", "Install Git or allow verified downloads in Setup help.", SetupCheckStatus.NeedsAttention);
        }

        if (quest)
        {
            var javaFound = tools.HasJava;
            Add("Java build tools", javaFound ? "Found." : "Setup can obtain a verified Java 21 download.",
                javaFound ? SetupCheckStatus.Ready : SetupCheckStatus.Automatic);
            if (!javaFound && (!string.IsNullOrWhiteSpace(local.JavaHome) || !local.AllowToolDownloads))
                checks[^1] = new("Java build tools", "Choose a JDK 21 folder in Setup help or clear it to use the verified download.", SetupCheckStatus.NeedsAttention);
            needsConsent = true;
            await Probe("Android build tools", () =>
            {
                var sdkPending = tools.NeedsSdkPackages || !tools.HasAndroidSdkLicense;
                Add("Android build tools", sdkPending ? "Setup will prepare the SDK after you accept Google’s Android SDK license terms." : "Found.",
                    sdkPending ? SetupCheckStatus.Automatic : SetupCheckStatus.Ready);
                return Task.CompletedTask;
            });
            Add("Standalone VR headset", "Enable Developer Mode / USB debugging, connect your Quest 3, Quest 2, or Pico 4 / 4 Pro by USB and accept the USB debugging prompt. Setup checks the connection after the local build.",
                SetupCheckStatus.Automatic);
        }
        else if (PcvrWorkflow.SetupBundle(local.Repository, selection.Target) is { } bundle)
            await Probe("Prebuilt PCVR package", () =>
            {
                var app = Paths.Child(bundle, "app");
                PortablePcvrSetup.ValidateApp(app, selection.Target);
                if (VariantInstaller.WantsAny(options) && PortablePortAssets.Read(bundle, local).Count > 0 && !local.AllowToolDownloads)
                    throw new IOException("Allow verified downloads in Setup help to retrieve port assets.");
                Add("Prebuilt PCVR package", "Found the desktop game.");
                return Task.CompletedTask;
            });
        else
            await Probe("PCVR build tools", async () =>
            {
                var ready = await new PcvrWorkflow(portable!.ScratchSettings, runner, log, selection.Target).CheckSetupTools(token);
                Add("PCVR build tools", ready ? "Found the compiler, build tools, Vulkan SDK and desktop libraries." :
                    "Setup will prepare the required PCVR build tools and desktop libraries using verified downloads.",
                    ready ? SetupCheckStatus.Ready : SetupCheckStatus.Automatic);
            });

        if (options.InstallXboxVariant)
            await Probe("Xbox conversion tools", async () =>
            {
                if (SetupKitTools.XboxConverter(local.Repository) is { } converter)
                {
                    await SetupKitTools.TestXboxConverter(runner, converter, token);
                    Add("Xbox conversion tools", "Verified the converter included with Setup.");
                    return;
                }
                if (portable?.Bundle is not null)
                    throw new IOException("The PCVR kit is missing its Xbox converter. Extract the complete matching kit.");
                if (OperatingSystem.IsWindows()) new LlvmMingwTools(local, runner, log).Check();
                else if (Paths.FindExecutable("c++") is null) throw new IOException("Install GCC or Clang C++ tools, then check again.");
                if (!quest || !tools.NeedsSdkPackages || !string.IsNullOrWhiteSpace(local.CMake))
                {
                    var cmakeReady = tools.CheckCMake();
                    var cmake = cmakeReady ? tools.TryFindCMake() : null;
                    if (cmake is not null && !File.Exists(Path.Combine(Path.GetDirectoryName(cmake)!, OperatingSystem.IsWindows() ? "ctest.exe" : "ctest")))
                        throw new IOException("Choose a CMake installation that includes CTest.");
                    tools.CheckNinja(cmake);
                }
                Add("Xbox conversion tools", "Setup will compile the Xbox converter using CMake, Ninja and your C++ compiler.",
                    SetupCheckStatus.Automatic);
            });

        if (options.ConvertRadioStations || options.InstallXboxVariant)
            await Probe("FFmpeg tools", async () =>
            {
                var ready = await new FfmpegTools(local, runner, log).Check(token);
                Add("FFmpeg tools", ready ? "Found FFmpeg and ffprobe." : "Setup will prepare verified copies of FFmpeg and ffprobe.",
                    ready ? SetupCheckStatus.Ready : SetupCheckStatus.Automatic);
            });
        if (quest || options.InstallXboxVariant)
            await Probe("Game file preparation", () =>
            {
                if (quest && !tools.CanUseAstcEncoder)
                    throw new IOException("Choose the required game-file preparation tool in Setup help or allow verified tool downloads.");
                Add("Game file preparation", "Setup prepares a separate copy. Your original files stay in place.",
                    quest ? SetupCheckStatus.Automatic : SetupCheckStatus.Ready);
                return Task.CompletedTask;
            });
        return new(checks, needsConsent);
    }

    public async Task<InstallResult> Install(SetupSelection selection, IProgress<InstallProgress>? progress, CancellationToken token)
    {
        var run = new InstallRun(progress);
        run.Report(InstallStage.CheckingSetup, detail: "Checking setup requirements and tools…");
        InstallResult Result(InstallStatus status, string message, string? launcherDir = null) => new(status, run.Stage, run.Built, message, run.OutputPath, launcherDir);
        try
        {
            var readiness = await Check(selection, token);
            var blocker = readiness.Checks.FirstOrDefault(check => check.Status == SetupCheckStatus.NeedsAttention);
            if (blocker is not null) return Result(InstallStatus.Failed, blocker.Message);
            if (readiness.NeedsAndroidConsent && !selection.AcceptAndroidLicenses)
                return Result(InstallStatus.Failed, "Accept the Android SDK license terms on the setup checklist before installing.");
            var (local, options) = Request(selection);
            if (options.Target != GameTarget.Quest)
            {
                await new PortablePcvrSetup(local, selection, log).Install(options, run, token);
                var launcherDir = run.OutputPath is not null ? Paths.Child(run.OutputPath, "launcher") : null;
                return Result(InstallStatus.Installed, "Connect your headset through your PCVR software, then open Liberty City VR Launcher from the install folder or desktop shortcut.", launcherDir);
            }
            Directory.CreateDirectory(local.Workplace);
            // Setup windows sharing a workplace must not install over each other.
            var lockPath = Path.Combine(local.Workplace, ".graphical-setup.lock");
            Paths.NoLinks(lockPath);
            using var installLock = new FileStream(lockPath, FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            var runner = new CommandRunner(log);
            run.Report(InstallStage.CheckingSetup, detail: "Preparing FFmpeg and build tools…");
            if (options.ConvertRadioStations || options.InstallXboxVariant)
                local = await new FfmpegTools(local, runner, log).Resolve(token);
            var converter = options.InstallXboxVariant ? SetupKitTools.XboxConverter(local.Repository) : null;
            var workflow = new Workflows(local, runner, log, _ => throw new SeveralHeadsetsException());
            await workflow.Build(options, false, token, run, converter,
                installUpstate: selection.InstallUpstate, upstateArchive: selection.UpstateArchive);
            if (!run.Installed)
                return Result(InstallStatus.HeadsetPending, "Connect your Quest 3, Quest 2, or Pico 4 / 4 Pro, accept USB debugging inside the headset, then retry.");

            var headsetLauncherDir = Paths.Child(local.Workplace, "HeadsetLauncher");
            try
            {
                run.Report(InstallStage.Finalizing, detail: "Installing Standalone Headset Launcher…");
                var headsetProfile = new LauncherProfile
                {
                    Mode = nameof(LauncherMode.StandaloneHeadset),
                    Workplace = "..",
                    Repository = local.Repository,
                    InstalledTag = ReleaseInstallers.DefaultReleaseTag(local.Repository),
                    ToolsDirectory = "tools"
                };
                LauncherProfiles.Deploy(local.Repository, DesktopTarget, headsetLauncherDir, headsetProfile, token);
                LauncherProfiles.WriteParentLauncherScript(local.Workplace, "HeadsetLauncher", DesktopTarget, "HEADSET-LAUNCHER");
                PersistHeadsetLauncherSettings(headsetLauncherDir, local, selection);
                log.Write("Installed Standalone Headset Launcher: " + headsetLauncherDir);
            }
            catch (Exception ex) when (ex is IOException or UnauthorizedAccessException)
            {
                log.Write("Could not deploy Standalone Headset Launcher: " + ex.Message);
                headsetLauncherDir = null;
            }
            return Result(InstallStatus.Installed, "Open the app library on your headset (Unknown Sources on Quest, or Unknown on Pico), and open Liberty City VR.", headsetLauncherDir);
        }
        catch (SeveralHeadsetsException)
        {
            return Result(InstallStatus.HeadsetPending, "More than one eligible standalone headset is connected. Connect only the intended headset, then retry.");
        }
        catch (OperationCanceledException) when (token.IsCancellationRequested)
        {
            return Result(InstallStatus.Cancelled, "Setup stopped. You can retry with the same game files.");
        }
        catch (Exception error)
        {
            var detail = log.Sanitize(error.Message);
            log.Write(detail);
            var message = detail;
            if (selection.Target == GameTarget.Quest && run.Stage == InstallStage.InstallingApplication)
                message += " Check that your headset is connected and unlocked.";
            if (OperatingSystem.IsWindows() && run.Stage == InstallStage.BuildingGame)
                message += " If the log shows a path-length error, choose a shorter folder on Where will you play? and try again.";
            return Result(InstallStatus.Failed, message);
        }
    }

    private static (string Message, bool NeedsAttention) DescribePortableAssetPlan(string installRoot, SetupSelection selection, string repository)
    {
        var variantsRoot = Paths.Child(installRoot, "data/variants");
        var parts = new List<string>();
        var needsAttention = false;
        var hasPc = !string.IsNullOrWhiteSpace(selection.PcFolder);
        var hasXbox = !string.IsNullOrWhiteSpace(selection.XboxImage);
        var ids = new[] { "pc", "xbox" }.Where(id =>
            (id == "pc" && (hasPc || (!hasXbox && Directory.Exists(Paths.Child(variantsRoot, "pc"))))) ||
            (id == "xbox" && (hasXbox || (!hasPc && Directory.Exists(Paths.Child(variantsRoot, "xbox"))))));
        foreach (var id in ids)
        {
            var dir = Paths.Child(variantsRoot, id);
            var inspection = AssetVerification.InspectLocalVariant(dir, id, repository, null,
                convertRadio: false, wantAstc: false, forceReinstall: false);
            var label = id == "pc" ? "PC" : "Xbox";
            switch (inspection.State)
            {
                case VariantInstallState.UpToDate:
                    parts.Add($"{label}: installed & verified (will keep)");
                    break;
                case VariantInstallState.PortRefreshOnly:
                    parts.Add($"{label}: will refresh {inspection.OutdatedPortFiles.Count} port asset(s)");
                    break;
                case VariantInstallState.Repairable:
                case VariantInstallState.StageRebuildNeeded:
                    var missingSource = (id == "pc" && !hasPc) || (id == "xbox" && !hasXbox);
                    if (missingSource)
                    {
                        needsAttention = true;
                        parts.Add($"{label}: {inspection.Reason} Choose your {(id == "pc" ? "GTA III PC folder" : "Original Xbox ISO")} on the previous step to repair.");
                    }
                    else
                    {
                        parts.Add($"{label}: {inspection.Reason} (will repair)");
                    }
                    break;
                default:
                    parts.Add($"{label}: will install from selected source");
                    break;
            }
        }
        return (parts.Count == 0 ? "Found existing installation." : string.Join("  ", parts), needsAttention);
    }

    internal static void PersistHeadsetLauncherSettings(string headsetLauncherDir, ManagerSettings local, SetupSelection selection)
    {
        var store = new SettingsStore(Paths.Child(headsetLauncherDir, "config"));
        ManagerSettings isolated;
        try { isolated = store.Load(); }
        catch (Exception ex) when (ex is IOException or InvalidDataException or System.Text.Json.JsonException)
        {
            isolated = new ManagerSettings();
        }

        if (!string.IsNullOrWhiteSpace(selection.PcFolder))
            isolated.GameDirectory = Path.GetFullPath(selection.PcFolder.Trim());
        if (!string.IsNullOrWhiteSpace(selection.XboxImage))
            isolated.XboxIsoPath = Path.GetFullPath(selection.XboxImage.Trim());

        isolated.Workplace = local.Workplace;
        isolated.Repository = local.Repository;
        isolated.LauncherTarget = GameTarget.Quest;
        store.Save(isolated, requireRepository: Paths.IsRepository(isolated.Repository));
    }

    private sealed class SeveralHeadsetsException : Exception;
}
