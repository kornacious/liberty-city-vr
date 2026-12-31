using System.Runtime.InteropServices;
using System.Text.Json;
using Microsoft.Win32;

namespace LibertyManager;

public sealed record PcvrPaths(string Install, string Data, string User, GameTarget Target = GameTarget.WindowsPcvr)
{
    public static PcvrPaths From(ManagerSettings settings, GameTarget target = GameTarget.WindowsPcvr)
    {
        var linux = target == GameTarget.LinuxPcvr;
        var root = Path.Combine(settings.Workplace, linux ? "linux-pcvr" : "windows-pcvr");
        string Resolve(string value, string name)
        {
            if (string.IsNullOrWhiteSpace(value)) return Path.GetFullPath(Path.Combine(root, name));
            if (!Path.IsPathFullyQualified(value)) throw new InvalidDataException("PCVR directories must be absolute paths.");
            return Path.GetFullPath(value);
        }
        return new(Resolve(linux ? settings.LinuxPcvrInstallDirectory : settings.PcvrInstallDirectory, "app"), Resolve(linux ? settings.LinuxPcvrDataDirectory : settings.PcvrDataDirectory, "data"), Resolve(linux ? settings.LinuxPcvrUserDirectory : settings.PcvrUserDirectory, "user"), target);
    }
    public void Validate(ManagerSettings settings)
    {
        var targets = new[] { Install, Data, User };
        foreach (var path in targets)
        {
            Paths.NoLinks(path);
            foreach (var source in new[] { settings.Repository, settings.GameDirectory,
                         Path.Combine(settings.Workplace, "re3-public-b050e1c"), Path.Combine(settings.Workplace, "windows-pcvr-builds"), Path.Combine(settings.Workplace, "linux-pcvr-builds") }.Where(p => !string.IsNullOrWhiteSpace(p)))
                if (Paths.Within(source, path) || Paths.Within(path, source))
                    throw new InvalidDataException("Keep PCVR install, data and user directories separate from retail data, source trees and build directories.");
        }
        for (var i=0; i<targets.Length; ++i) for (var j=i+1; j<targets.Length; ++j)
            if (Paths.Within(targets[i], targets[j]) || Paths.Within(targets[j], targets[i]))
                throw new InvalidDataException("PCVR install, data and user directories must not overlap.");
        var other=From(settings,Target==GameTarget.LinuxPcvr?GameTarget.WindowsPcvr:GameTarget.LinuxPcvr);
        foreach(var path in targets)foreach(var alternate in new[]{other.Install,other.Data,other.User})
            if(Paths.Within(path,alternate) || Paths.Within(alternate,path))
                throw new InvalidDataException("Keep Windows and Linux PCVR install, data and save roots separate.");
    }
}

public sealed record PcvrInstallation(int Version, string Directory, GameTarget Target = GameTarget.WindowsPcvr);

public sealed partial class PcvrWorkflow(ManagerSettings settings, CommandRunner runner, PrivateLog log, GameTarget target = GameTarget.WindowsPcvr)
{
    public static GameTarget HostTarget => OperatingSystem.IsLinux() ? GameTarget.LinuxPcvr : GameTarget.WindowsPcvr;
    public static string? SetupBundle(string repository, GameTarget target)
    {
        var folder = target switch
        {
            GameTarget.WindowsPcvr => "win-x64",
            GameTarget.LinuxPcvr => "linux-x64",
            _ => null
        };
        if (folder is null) return null;
        var bundle = Path.Combine(repository, "PCVR", folder);
        return Directory.Exists(bundle) ? bundle : null;
    }

    internal static string ValidateSetupBundle(string bundle, GameTarget target)
    {
        var app = Paths.Child(bundle, "app");
        ValidateBinaries(app, target);
        var converter = Paths.Child(bundle, target == GameTarget.WindowsPcvr ? "xbox-convert.exe" : "xbox-convert");
        Paths.NoLinks(converter);
        if (!File.Exists(converter)) throw new IOException("PCVR package is missing the Original Xbox converter. Extract the complete Setup kit again.");
        return converter;
    }
    private bool Linux => target == GameTarget.LinuxPcvr;
    private string Name => Linux ? "Linux PCVR" : "Windows PCVR";
    private string Executable(string name) => name + (Linux ? "" : ".exe");
    private string ConfiguredPrefix => Linux ? settings.LinuxPcvrDependencyPrefix : settings.PcvrDependencyPrefix;
    private string LocalPrefix => Path.GetFullPath(string.IsNullOrWhiteSpace(ConfiguredPrefix)
        ? Path.Combine(settings.Repository, ".cache", "desktop-deps", Linux ? "linux" : "windows") : ConfiguredPrefix);
    private string Prefix => resolvedDependencyPrefix ?? LocalPrefix;
    private string? resolvedDependencyPrefix;
    private const string OpenXrArchive = "https://github.com/KhronosGroup/OpenXR-SDK/archive/refs/tags/release-1.1.58.zip";
    private const string OpenXrHash = "43d75ce00e31be8f662b58e8c74af8c04156bcaa7acbfc19112aa2880f3a3669";
    private bool CrossWindows => !Linux && OperatingSystem.IsLinux();
    private string HostExecutable(string name) => name + (OperatingSystem.IsLinux() ? "" : ".exe");
    private void RequireHost(bool allowCrossWindows = false)
    {
        if (target is not (GameTarget.WindowsPcvr or GameTarget.LinuxPcvr) || RuntimeInformation.ProcessArchitecture != Architecture.X64)
            throw new PlatformNotSupportedException("Build and run PCVR on its matching Windows/Linux x64 host.");
        if (Linux ? !OperatingSystem.IsLinux() : (!OperatingSystem.IsWindows() && !(allowCrossWindows && OperatingSystem.IsLinux())))
            throw new PlatformNotSupportedException("Build and run PCVR on its matching Windows/Linux x64 host.");
    }
    internal PcvrPaths Layout()
    {
        var paths=PcvrPaths.From(settings,target); paths.Validate(settings); return paths;
    }
    public static void ValidatePreparedData(string path)
    {
        Paths.NoLinks(path);
        if (!File.Exists(Path.Combine(path,".libertyvr-pcvr-data")) ||
            (!Directory.Exists(Path.Combine(path,"variants")) && (!Directory.Exists(Path.Combine(path,"data")) || !Directory.Exists(Path.Combine(path,"models")))))
            throw new IOException("No prepared PCVR data directory. Use Build and install to prepare a PC or Original Xbox variant, or choose an existing prepared directory.");
    }
    public static bool IsPortableInstall(string directory, GameTarget target = GameTarget.WindowsPcvr) =>
        File.Exists(Paths.Child(directory, ".portable-pcvr")) ||
        File.Exists(Paths.Child(directory, PcvrMods.PortableEngine(target, "classic"))) ||
        File.Exists(Paths.Child(directory, PcvrMods.PortableEngine(target, "upstate")));

    // Versioned installs avoid replacing a running EXE. Publish the pointer only
    // after CMake installation and all required files have been verified.
    public static string ResolveInstallation(string root, GameTarget target = GameTarget.WindowsPcvr, bool viewer = false)
    {
        Paths.NoLinks(root);
        var executable = (viewer ? "libertyvr-render-debug" : "libertyvr-game") + (target == GameTarget.LinuxPcvr ? "" : ".exe");
        if (File.Exists(Paths.Child(root, executable)))
        {
            ValidateBinaries(root, target, viewer, portable: !viewer && IsPortableInstall(root, target));
            return Path.GetFullPath(root);
        }
        var physical = Paths.Child(root,"current");
        if (Directory.Exists(physical)) { ValidateBinaries(physical,target,viewer); return physical; }
        var manifest=Paths.Child(root,"current.json");
        if (!File.Exists(manifest)) throw new IOException($"No PCVR build installed. Select {(target == GameTarget.LinuxPcvr ? "Linux PCVR" : "Windows PCVR")} under Build and install first.");
        var current=JsonSerializer.Deserialize<PcvrInstallation>(File.ReadAllText(manifest)) ?? throw new InvalidDataException("Invalid PCVR installation record.");
        if (current.Version is not (1 or 2) || (current.Version==1 && target!=GameTarget.WindowsPcvr) || (current.Version==2 && current.Target!=target) || !current.Directory.StartsWith("versions/",StringComparison.Ordinal)) throw new InvalidDataException("Unsupported PCVR installation record.");
        var directory=Paths.Child(root,current.Directory);
        ValidateBinaries(directory,target,viewer);
        return directory;
    }
    public static void ValidateBinaries(string directory, GameTarget target = GameTarget.WindowsPcvr, bool viewer = false, bool portable = false)
    {
        var requiredFiles=viewer
            ? new[] {target==GameTarget.LinuxPcvr?"libertyvr-render-debug":"libertyvr-render-debug.exe","IMGUI_LICENSE.txt","LIBRW_LICENSE.txt","desktop-backend.txt"}
            : target==GameTarget.LinuxPcvr ? new[] { "libertyvr-game", "libertyvr-pcvr", "libopenxr_loader.so.1", "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt", "desktop-backend.txt" } : new[] { "libertyvr-game.exe", "libertyvr-pcvr.exe", "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE", "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt" };
        foreach (var name in requiredFiles)
            if (portable && name is "libertyvr-pcvr" or "libertyvr-pcvr.exe") continue;
            else if(name=="libopenxr_loader.so.1") ValidateBundledLibrary(directory,Path.Combine(directory,name));
            else if (!File.Exists(Paths.Child(directory,name)))
                throw new IOException(viewer && name is "libertyvr-render-debug" or "libertyvr-render-debug.exe"
                    ? "This PCVR build does not include the renderer debug viewer. Rebuild from source under Build & Install to include it."
                    : "PCVR installation is incomplete: " + name);
        if (portable)
            foreach (var mode in new[] { "classic", "upstate" })
                if (!File.Exists(Paths.Child(directory, PcvrMods.PortableEngine(target, mode))))
                    throw new IOException("The portable " + mode + " engine library is missing.");
        if(File.Exists(Path.Combine(directory,"desktop-backend.txt"))) {
            foreach(var (component,major) in new[]{("SDL3","0"),("avformat","63"),("avcodec","63"),("avutil","61"),("swresample","7")}) {
                var required=target==GameTarget.LinuxPcvr?"lib"+component+".so."+major:component=="SDL3"?"SDL3.dll":component+"-"+major+".dll";
                ValidateBundledLibrary(directory,Path.Combine(directory,required));
                var pattern=target==GameTarget.LinuxPcvr?"lib"+component+".so*":component=="SDL3"?"SDL3.dll":component+"-*.dll";
                var libraries=Directory.EnumerateFiles(directory,pattern).ToArray();
                if(libraries.Length==0)throw new IOException("PCVR dependency missing: "+component);
                foreach(var library in libraries)ValidateBundledLibrary(directory,library);
            }
            foreach(var name in new[]{"SDL_LICENSE.txt","FFMPEG_LICENSE.txt","config.mak"})
                if(!File.Exists(Paths.Child(directory,"dependency-notices/"+name)))throw new IOException("PCVR dependency notice missing: "+name);
        }
    }
    private static void ValidateBundledLibrary(string directory,string path)
    {
        Paths.NoLinks(directory);var file=new FileInfo(path);
        if(!file.Exists)throw new IOException("PCVR bundled library is missing.");
        var resolved=file.ResolveLinkTarget(true)?.FullName??file.FullName;
        if(!Paths.Within(directory,resolved))throw new InvalidDataException("PCVR library link escapes its installation.");
        Paths.NoLinks(resolved);
    }
    public static void PublishInstallation(string root, string relative, GameTarget target = GameTarget.WindowsPcvr)
    {
        if (!relative.StartsWith("versions/",StringComparison.Ordinal)) throw new InvalidDataException("Installations must use a versioned subdirectory.");
        var directory=Paths.Child(root,relative); ValidateBinaries(directory,target);
        var destination=Paths.Child(root,"current.json");
        var temporary=Paths.Child(root,".current-"+Guid.NewGuid().ToString("N"));
        try
        {
            File.WriteAllText(temporary,JsonSerializer.Serialize(new PcvrInstallation(File.Exists(Path.Combine(directory,"desktop-backend.txt")) ? 2 : 1,relative,target)));
            File.Move(temporary,destination,true);
        }
        finally { if (File.Exists(temporary)) File.Delete(temporary); }
    }
    public Task Build(ActionOptions options, CancellationToken token) => Build(options, token, null);

    internal async Task Build(ActionOptions options, CancellationToken token, InstallRun? progress, string? setupBundle = null,
        string? xboxConverter = null, string? preparedUpstate = null)
    {
        RequireHost(allowCrossWindows: options.PcvrBuildOnly); var paths=Layout();
        if (preparedUpstate is not null) PcvrMods.RequireStopped();
        if (!options.PcvrBuildOnly)
        {
            VariantInstaller.ValidateSource(settings,options);
            // An application-only installation is allowed before importing assets.
        }
        var converter = xboxConverter;
        if (setupBundle is not null)
        {
            ValidateBinaries(Paths.Child(setupBundle, "app"), target);
            if (options.InstallXboxVariant && converter is null) converter = ValidateSetupBundle(setupBundle, target);
        }
        var found = setupBundle is null ? await FindTools(token) : default;
        if (setupBundle is null) await EnsureDependencies(found.Cmake, found.Ninja, found.Mingw, token);
        var tools=new Toolchain(settings,runner,log);
        var sdk = setupBundle is null ? await OpenXrSource(tools,token) : "";
        var source=await tools.Re3(token);
        var id=DateTime.Now.ToString("yyyyMMdd-HHmmss")+"-"+Guid.NewGuid().ToString("N")[..6];
        var work=Path.Combine(settings.Workplace,Linux?"linux-pcvr-builds":"windows-pcvr-builds",id);
        var assembled=Path.Combine(work,"source"); var build=Path.Combine(work,"build");
        progress?.Report(InstallStage.PreparingGameFiles);
        if (setupBundle is null)
            await Workflows.Assemble(settings.Repository,source,assembled,await tools.Git(token),runner,log,token);
        var portFiles = Path.Combine(setupBundle is null ? assembled : source, "gamefiles");
        var preparedVariants = new Dictionary<string, string>();
        var variantsToRepair = new List<VariantInspection>();
        if (!options.PcvrBuildOnly && VariantInstaller.WantsAny(options))
        {
            var requestedIds = new[] { "pc", "xbox" }.Where(id => id == "pc" ? VariantInstaller.WantsPc(options) : options.InstallXboxVariant).ToArray();
            foreach (var variantId in requestedIds)
            {
                var existingDir = Path.Combine(paths.Data, "variants", variantId);
                var inspection = AssetVerification.InspectLocalVariant(existingDir, variantId, settings.Repository, portFiles,
                    options.ConvertRadioStations, wantAstc: false, options.ForceReinstallAssets);
                log.Write($"Variant {variantId}: {inspection.Reason}");
                if (inspection.State == VariantInstallState.UpToDate)
                    continue;
                if (inspection.State is VariantInstallState.PortRefreshOnly or VariantInstallState.Repairable or VariantInstallState.StageRebuildNeeded)
                {
                    variantsToRepair.Add(inspection);
                    continue;
                }
                var singleOptions = options with
                {
                    Target = target,
                    InstallPcVariant = variantId == "pc",
                    CopyGameData = false,
                    PcvrPrepareData = false,
                    InstallXboxVariant = variantId == "xbox"
                };
                var prepared = await VariantInstaller.Prepare(settings, singleOptions, portFiles, runner, log, token,
                    xboxConverter: converter, deferBc7: preparedUpstate is not null && options.CacheBc7Textures);
                preparedVariants[variantId] = prepared[variantId];
            }
        }
        if (setupBundle is null)
        {
            progress?.Report(InstallStage.BuildingGame);
            var serverMapArgs = ServerMapCMakeArguments(
                Path.Combine(assembled, "gamefiles/models/menu.txd"),
                FindServerMapUpstateArchive(paths));
            await runner.Run(found.Cmake,["-S",Path.Combine(assembled,"desktop"),"-B",build,"-G","Ninja",
                "-DCMAKE_BUILD_TYPE=Release","-DCMAKE_MAKE_PROGRAM="+found.Ninja,
                ..(found.Mingw is null ? Array.Empty<string>() : LlvmMingwTools.CMakeArguments(assembled, found.Mingw)),
                "-DLIBERTYVR_RE3_ROOT="+assembled,
                "-DLIBERTYVR_VEHICLE_EDITOR_DIR="+Path.Combine(settings.Repository,"tools","vehicle-editor"),
                "-DLIBERTYVR_DESKTOP_PREFIX="+Prefix,"-DGLSLC="+found.Shader,
                "-DCMAKE_DISABLE_FIND_PACKAGE_OpenXR=TRUE","-DFETCHCONTENT_SOURCE_DIR_OPENXR_SDK="+sdk,
                "-DFETCHCONTENT_FULLY_DISCONNECTED=ON","-DLIBERTYVR_BUILD_RENDER_DEBUG=ON","-DLIBERTYVR_BUILD_VEHICLE_EDITOR=ON",
                "-DLIBERTYVR_GPU_TESTS="+(options.PcvrGpuTests && !CrossWindows ? "ON" : "OFF"),
                "-DLIBERTYVR_AUDIO_TESTS="+(options.PcvrAudioTests && !CrossWindows ? "ON" : "OFF"),
                "-DBUILD_TESTING="+(CrossWindows ? "OFF" : "ON"),
                ..serverMapArgs,
                ..(string.IsNullOrWhiteSpace(found.Include)?Array.Empty<string>():new[]{"-DVulkan_INCLUDE_DIR="+found.Include,"-DVulkan_LIBRARY="+found.Library})],token:token);
            await runner.Run(found.Cmake,["--build",build,"--parallel","8"],token:token);
            if (!CrossWindows)
            {
                var ctest=Path.Combine(Path.GetDirectoryName(found.Cmake)!,HostExecutable("ctest"));
                await runner.Run(ctest,["--test-dir",build,"--output-on-failure"],token:token);
            }
            if (progress is not null) progress.Built = true;
            log.Write(CrossWindows
                ? Name+" Release cross-build succeeded on Linux (native Windows CTest/runtime checks skipped): "+build
                : Name+" Release build and selected checks passed: "+build);
        }
        if (options.PcvrBuildOnly) { log.Write("Build only: installation and game-data preparation skipped."); return; }
        Directory.CreateDirectory(paths.Data);
        Directory.CreateDirectory(Path.Combine(paths.Data,"variants"));
        var totalUpdates = preparedVariants.Count + variantsToRepair.Count;
        var installedVariants = 0;
        foreach (var inspection in variantsToRepair)
        {
            progress?.Report(InstallStage.InstallingGameFiles, installedVariants, totalUpdates);
            await AssetVerification.RepairOrRefreshLocalVariant(Path.Combine(paths.Data, "variants", inspection.VariantId),
                inspection, settings, options, settings.Repository, portFiles, runner, log, token);
            progress?.Report(InstallStage.InstallingGameFiles, ++installedVariants, totalUpdates);
        }
        foreach (var (variant, prepared) in preparedVariants)
        {
            progress?.Report(InstallStage.InstallingGameFiles, installedVariants, totalUpdates);
            VariantInstaller.InstallLocal(paths.Data, variant, prepared, token);
            progress?.Report(InstallStage.InstallingGameFiles, ++installedVariants, totalUpdates);
        }
        File.WriteAllText(Path.Combine(paths.Data,".libertyvr-pcvr-data"),"Liberty City VR local Windows data v1\n");
        Workflows.RefreshWindowsPortFiles(settings.Repository,paths.Data,token);
        Directory.CreateDirectory(paths.Install);
        var install=Path.Combine(work,"package");
        progress?.Report(InstallStage.InstallingApplication);
        if (setupBundle is null)
            await runner.Run(found.Cmake,["--install",build,"--prefix",install],token:token);
        else
            PcvrBuilds.CopyPackage(Paths.Child(setupBundle, "app"), install, token);
        foreach (var notice in new[] { "LICENSE", "NOTICE.md" })
            File.Copy(Path.Combine(settings.Repository,notice),Path.Combine(install,notice),true);
        File.WriteAllText(Path.Combine(install,PcvrBuilds.Identity),id+"\n");
        PcvrBuilds.WritePaths(install,Path.Combine(paths.Install,"current"),paths.Data,paths.User);
        if (preparedUpstate is not null && !PcvrMods.Supports(install, target, CuratedMods.Upstate))
            throw new IOException("The PCVR build does not include Upstate Liberty runtime support.");
        PcvrBuilds.Publish(paths.Install,install,id,paths,token);
        if (preparedUpstate is not null)
        {
            progress?.Report(InstallStage.InstallingGameFiles);
            var status = PcvrMods.Install(paths, CuratedMods.Upstate, preparedUpstate, token);
            if (!status.Installed || !status.Enabled || !status.Supported)
                throw new IOException("Setup could not verify Upstate Liberty activation on PCVR.");
            if (options.CacheBc7Textures)
            {
                foreach (var variantId in new[] { "pc", "xbox" })
                {
                    if (Directory.Exists(Path.Combine(paths.Data, "variants", variantId)))
                        await VariantInstaller.BuildBc7ForInstalledVariantAsync(paths.Data, variantId, log, token, throwIfEmpty: false);
                }
            }
        }
        if (progress is not null)
        {
            progress.Installed = true;
            progress.OutputPath = Path.Combine(paths.Install, "current");
        }
        if (options.PcvrDesktopShortcut)
        {
            try { await PcvrShortcuts.Create(paths,token); }
            catch (Exception error)
            {
                if (progress is not null) progress.ShortcutFailed = true;
                log.Write("Build installed; desktop shortcut was not updated: " + error.Message);
            }
        }
        log.Write(Name+" installed: "+Path.Combine(paths.Install,"current")+". Previous versions, game data and saves preserved.");
        log.Write("Use Launch PCVR to play, or PCVR diagnostics to check the active runtime.");
    }
}
