using System.Text.Json;
using Microsoft.Win32;

namespace LibertyManager;

public sealed partial class PcvrWorkflow
{
    public static string ValidateRuntimeManifest(string path)
    {
        if (!File.Exists(path)) throw new IOException("The selected OpenXR runtime manifest does not exist. Select a PC OpenXR runtime in its own application.");
        try
        {
            // Linux runtime selection commonly links to a vendor manifest whose
            // library path is relative to that manifest's actual location.
            var manifest=new FileInfo(path);
            path=manifest.ResolveLinkTarget(true)?.FullName ?? manifest.FullName;
            using var document=JsonDocument.Parse(File.ReadAllText(path));
            var library=document.RootElement.GetProperty("runtime").GetProperty("library_path").GetString();
            if (string.IsNullOrWhiteSpace(library)) throw new InvalidDataException("OpenXR runtime manifest has no library path.");
            var absolute=Path.GetFullPath(library,Path.GetDirectoryName(Path.GetFullPath(path))!);
            if (!File.Exists(absolute)) throw new IOException("The selected OpenXR runtime library is missing. Repair or select the runtime in its own application.");
            return absolute;
        }
        catch(Exception error) when (error is JsonException or KeyNotFoundException or InvalidOperationException)
        { throw new InvalidDataException("The selected OpenXR runtime manifest is malformed. Repair or select the runtime in its own application."); }
    }
    private void Runtime()
    {
        var manifest=Environment.GetEnvironmentVariable("XR_RUNTIME_JSON");
        if (string.IsNullOrWhiteSpace(manifest) && Linux)
        {
            manifest=FindLinuxRuntimeManifest(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile),Environment.GetEnvironmentVariable("XDG_CONFIG_HOME"),Environment.GetEnvironmentVariable("XDG_CONFIG_DIRS"));
        }
        if (string.IsNullOrWhiteSpace(manifest) && OperatingSystem.IsWindows())
        {
            using var registry=RegistryKey.OpenBaseKey(RegistryHive.LocalMachine,RegistryView.Registry64);
            using var key=registry.OpenSubKey(@"SOFTWARE\Khronos\OpenXR\1");
            manifest=key?.GetValue("ActiveRuntime") as string;
        }
        if (string.IsNullOrWhiteSpace(manifest)) throw new IOException("No active PC OpenXR runtime. Select one in Virtual Desktop, SteamVR or your headset software, then connect the headset.");
        ValidateRuntimeManifest(manifest);
        log.Write("Active x64 OpenXR runtime manifest and library found. Runtime selection was not changed.");
    }
    public static string? FindLinuxRuntimeManifest(string home,string? configHome,string? configDirs)
    {
        var user=string.IsNullOrWhiteSpace(configHome)||!Path.IsPathFullyQualified(configHome)?Path.Combine(home,".config"):configHome;
        var system=(string.IsNullOrWhiteSpace(configDirs)?"/etc/xdg":configDirs).Split(Path.PathSeparator,StringSplitOptions.RemoveEmptyEntries).Where(Path.IsPathFullyQualified);
        return new[]{user}.Concat(system).SelectMany(root=>new[]{Path.Combine(root,"openxr/1/active_runtime.x86_64.json"),Path.Combine(root,"openxr/1/active_runtime.json")}).FirstOrDefault(File.Exists);
    }
    public static async Task Probe(ICommandRunner commands,string executable,PrivateLog log,CancellationToken token)
    {
        foreach (var mode in new[] { "--vulkan-probe", "--probe" })
        {
            using var limit=CancellationTokenSource.CreateLinkedTokenSource(token); limit.CancelAfter(TimeSpan.FromSeconds(60));
            CommandResult result;
            try { result=await commands.Run(executable,[mode],check:false,token:limit.Token); }
            catch (OperationCanceledException) when (!token.IsCancellationRequested) { throw new IOException("PCVR runtime probe timed out. Restart the runtime and reconnect the headset."); }
            if (result.ExitCode!=0)
            {
                if (mode=="--probe" && result.Output.Contains("OpenXR -35",StringComparison.Ordinal))
                    throw new IOException("No PCVR headset available to the active OpenXR runtime. Connect it through your PCVR software; ADB alone is insufficient.");
                throw new IOException(mode=="--vulkan-probe" ? "Vulkan probe failed. Check GPU driver and Vulkan 1.1 multiview support." : "OpenXR/Vulkan session probe failed. Check the active runtime, headset connection and Vulkan support; see the action log.");
            }
        }
        log.Write("Vulkan and OpenXR device/session probes passed. This does not verify stereo presentation or gameplay.");
    }
    public async Task Diagnose(CancellationToken token)
    {
        RequireHost(); var paths=Layout();
        var install=ResolveInstallation(paths.Install,target);
        Runtime();
        var probeExe = Path.Combine(install, Executable("libertyvr-pcvr"));
        if (!File.Exists(probeExe) && IsPortableInstall(install, target))
        {
            log.Write("Portable PCVR installation verified and OpenXR runtime detected. The standalone libertyvr-pcvr bring-up probe is only included in full source builds.");
            return;
        }
        await Probe(runner, probeExe, log, token);
    }
    public static string[] LaunchArguments(PcvrPaths paths,int frames,string questProfile="")
    {
        if (frames<0 || frames>1000000) throw new InvalidDataException("PCVR frame limit must be between 0 and 1000000 (0 means unlimited).");
        string[] arguments=["--game-data",paths.Data,"--user-data",paths.User,"--frames",frames.ToString(System.Globalization.CultureInfo.InvariantCulture)];
        if(string.IsNullOrWhiteSpace(questProfile)) return arguments;
        Paths.NoLinks(questProfile);
        if(!File.Exists(questProfile) || new FileInfo(questProfile).Length>32768) throw new InvalidDataException("Choose a local Quest profile exported by a profiler capture (maximum 32 KiB).");
        return [..arguments,"--quest-profile",Path.GetFullPath(questProfile)];
    }
    public async Task LaunchRenderDebug(ActionOptions options,CancellationToken token)
    {
        RequireHost();var paths=Layout();
        if(!string.IsNullOrWhiteSpace(options.PcvrLaunchApp))paths=paths with {Install=Path.GetFullPath(options.PcvrLaunchApp)};
        if(!string.IsNullOrWhiteSpace(options.PcvrLaunchData))paths=paths with {Data=Path.GetFullPath(options.PcvrLaunchData)};
        if(!string.IsNullOrWhiteSpace(options.PcvrLaunchUser))paths=paths with {User=Path.GetFullPath(options.PcvrLaunchUser)};
        paths.Validate(settings);ValidatePreparedData(paths.Data);var install=ResolveInstallation(paths.Install,target,viewer:true);
        var executable=Path.Combine(install,Executable("libertyvr-render-debug"));
        if(!File.Exists(executable))throw new IOException("This PCVR build does not include the renderer debug viewer. Enable \"Build renderer debug viewer\" under Build and install and rebuild.");
        var arguments=LaunchArguments(paths,options.PcvrFrameLimit,options.PcvrQuestProfile).ToList();
        if(!string.IsNullOrWhiteSpace(options.RenderDebugScenario)) {Paths.NoLinks(options.RenderDebugScenario);if(!File.Exists(options.RenderDebugScenario))throw new IOException("Scenario file is missing.");arguments.AddRange(["--scenario",Path.GetFullPath(options.RenderDebugScenario)]);}
        if(!string.IsNullOrWhiteSpace(options.RenderDebugOutput)) {Paths.NoLinks(options.RenderDebugOutput);arguments.AddRange(["--output",Path.GetFullPath(options.RenderDebugOutput)]);}
        log.Write("Starting renderer debug viewer. No runtime probe or headset connection is required.");
        var previous=runner.CommandTimeout;runner.CommandTimeout=Timeout.InfiniteTimeSpan;
        try {await runner.Run(executable,arguments,paths.Data,token:token);}finally {runner.CommandTimeout=previous;}
    }
    public async Task Launch(ActionOptions options,CancellationToken token)
    {
        RequireHost(); var paths=Layout();
        if (!string.IsNullOrWhiteSpace(options.PcvrLaunchApp)) paths=paths with {Install=Path.GetFullPath(options.PcvrLaunchApp)};
        if (!string.IsNullOrWhiteSpace(options.PcvrLaunchData)) paths=paths with {Data=Path.GetFullPath(options.PcvrLaunchData)};
        if (!string.IsNullOrWhiteSpace(options.PcvrLaunchUser)) paths=paths with {User=Path.GetFullPath(options.PcvrLaunchUser)};
        paths.Validate(settings);
        var arguments=LaunchArguments(paths,options.PcvrFrameLimit,options.PcvrQuestProfile);
        ValidatePreparedData(paths.Data); var install=ResolveInstallation(paths.Install,target); Runtime();
        var engine=PcvrMods.SelectEngine(paths);
        var probeExe = Path.Combine(install, Executable("libertyvr-pcvr"));
        if (File.Exists(probeExe))
            await Probe(runner, probeExe, log, token);
        else if (IsPortableInstall(install, target))
            log.Write("Portable PCVR install detected; skipping standalone bring-up probe and launching " + engine + " directly.");
        else
            await Probe(runner, probeExe, log, token);
        Directory.CreateDirectory(paths.User);
        log.Write("Starting desktop PCVR. Quit in-game to return to the manager. Cancel stops the game process.");
        var previous=runner.CommandTimeout; runner.CommandTimeout=Timeout.InfiniteTimeSpan;
        var upstateActive = engine == PcvrMods.EngineFor(target) || PcvrMods.Status(paths, CuratedMods.Upstate).Enabled;
        log.Write(upstateActive ? "Selected Upstate Liberty engine with separate Upstate saves." : "Selected Classic / Xbox engine.");
        try { await runner.Run(Path.Combine(install,Linux ? Path.GetFileNameWithoutExtension(engine) : engine),arguments,paths.Data,token:token); }
        finally { runner.CommandTimeout=previous; }
        log.Write(Name+" exited successfully.");
    }
}
