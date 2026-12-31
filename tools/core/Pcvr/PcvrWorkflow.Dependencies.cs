using System.Text.Json;

namespace LibertyManager;

public sealed partial class PcvrWorkflow
{
    private async Task<(string Cmake, string Ninja, LlvmMingwLayout? Mingw)> FindBuildTools(CancellationToken token, bool resolveMingw = true)
    {
        if (Linux)
        {
            var cm = Paths.FindExecutable(settings.CMake.Length > 0 ? settings.CMake : "cmake") ?? throw new IOException("Install CMake.");
            var nj = Paths.FindExecutable("ninja") ?? throw new IOException("Install Ninja.");
            if (Paths.FindExecutable("c++") is null) throw new IOException("Install GCC or Clang C++ tools.");
            return (cm, nj, null);
        }
        var mingwTools = new LlvmMingwTools(settings, runner, log);
        LlvmMingwLayout? mingw = resolveMingw ? await mingwTools.Resolve(token) : null;
        var tools = new Toolchain(settings, runner, log);
        var cmake = await tools.EnsureCMake(token);
        var ninja = await tools.EnsureNinja(cmake, token);
        return (cmake, ninja, mingw);
    }
    private async Task<(string Cmake, string Ninja, string Include, string Library, string Shader, LlvmMingwLayout? Mingw)> FindTools(CancellationToken token)
    {
        var (cmake, ninja, mingw) = await FindBuildTools(token, resolveMingw: true);
        var vulkan = CrossWindows
            ? await new VulkanSdkTools(settings, runner, log, GameTarget.LinuxPcvr).ResolveForCrossWindows(mingw!, token)
            : await new VulkanSdkTools(settings, runner, log, target).Resolve(token);
        await runner.Run(cmake, ["--version"], token: token);
        await runner.Run(ninja, ["--version"], token: token);
        await runner.Run(vulkan.Shader, ["--version"], token: token);
        log.Write((Linux ? "Linux" : (CrossWindows ? "Linux->Windows llvm-mingw" : "Windows llvm-mingw")) +
            " x64 C++ tools, CMake, Ninja and " +
            (vulkan.Portable ? "portable Vulkan SDK" : "Vulkan SDK") +
            " found. No Android tools or headset deployment required.");
        return (cmake, ninja, vulkan.Include, vulkan.Library, vulkan.Shader, mingw);
    }
    internal (string DirPath, string ImgPath)? FindServerMapUpstateArchive(PcvrPaths? paths = null)
    {
        if (paths is not null && HdMenuMapGenerator.FindUpstateArchive(paths.Data) is { } installed)
            return installed;
        if (!string.IsNullOrWhiteSpace(settings.Workplace))
        {
            var cachedRoot = Path.Combine(settings.Workplace, "mods", CuratedMods.Upstate.Id + "-" + CuratedMods.Upstate.Version);
            var ulDir = Paths.Child(cachedRoot, "data/maps/UL/ul.dir");
            var ulImg = Paths.Child(cachedRoot, "data/maps/UL/ul.img");
            if (File.Exists(ulDir) && File.Exists(ulImg))
                return (ulDir, ulImg);
        }
        return null;
    }

    internal static string[] ServerMapCMakeArguments(string? menuTxd, (string DirPath, string ImgPath)? upstate)
    {
        var args = new List<string>();
        if (!string.IsNullOrWhiteSpace(menuTxd) && File.Exists(menuTxd))
            args.Add("-DLIBERTYVR_SERVER_MAP_MENU_TXD=" + menuTxd);
        if (upstate is { } ul && File.Exists(ul.DirPath) && File.Exists(ul.ImgPath))
        {
            args.Add("-DLIBERTYVR_SERVER_MAP_UL_DIR=" + ul.DirPath);
            args.Add("-DLIBERTYVR_SERVER_MAP_UL_IMG=" + ul.ImgPath);
        }
        return args.ToArray();
    }

    internal async Task<string> BuildPortablePackage(string package, CancellationToken token, bool runChecks = true, string? buildRoot = null)
    {
        RequireHost(allowCrossWindows: true);
        var found = await FindTools(token);
        await EnsureDependencies(found.Cmake, found.Ninja, found.Mingw, token);
        var tools = new Toolchain(settings, runner, log);
        var sdk = await OpenXrSource(tools, token);
        var source = await tools.Re3(token);
        var scratch = buildRoot ?? settings.Workplace;
        var assembled = Paths.Child(scratch, "portable-source");
        var build = Paths.Child(scratch, "portable-build");
        await Workflows.Assemble(settings.Repository, source, assembled, await tools.Git(token), runner, log, token);
        var upstateServerMap = FindServerMapUpstateArchive();
        if (upstateServerMap is null && settings.AllowToolDownloads)
        {
            try
            {
                var prepared = await new CuratedMods(settings, runner, log).Prepare(CuratedMods.Upstate, "", token);
                var ulDir = Paths.Child(prepared, "data/maps/UL/ul.dir");
                var ulImg = Paths.Child(prepared, "data/maps/UL/ul.img");
                if (File.Exists(ulDir) && File.Exists(ulImg))
                    upstateServerMap = (ulDir, ulImg);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or HttpRequestException)
            {
                log.Write("Optional Upstate wireframe map input unavailable; continuing with Classic wireframe: " + ex.Message);
            }
        }
        var serverMapArgs = ServerMapCMakeArguments(Path.Combine(assembled, "gamefiles/models/menu.txd"), upstateServerMap);
        await runner.Run(found.Cmake, ["-S", Path.Combine(assembled, "desktop"), "-B", build, "-G", "Ninja",
            "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_MAKE_PROGRAM=" + found.Ninja,
            .. (found.Mingw is null ? Array.Empty<string>() : LlvmMingwTools.CMakeArguments(assembled, found.Mingw)),
            "-DLIBERTYVR_RE3_ROOT=" + assembled, "-DLIBERTYVR_DESKTOP_PREFIX=" + Prefix, "-DGLSLC=" + found.Shader,
            "-DCMAKE_DISABLE_FIND_PACKAGE_OpenXR=TRUE", "-DFETCHCONTENT_SOURCE_DIR_OPENXR_SDK=" + sdk,
            "-DFETCHCONTENT_FULLY_DISCONNECTED=ON", "-DLIBERTYVR_PORTABLE_SETUP=ON", "-DBUILD_TESTING=" + (runChecks && !CrossWindows ? "ON" : "OFF"),
            .. serverMapArgs,
            .. (string.IsNullOrWhiteSpace(found.Include) ? Array.Empty<string>() : new[] { "-DVulkan_INCLUDE_DIR=" + found.Include, "-DVulkan_LIBRARY=" + found.Library })], token: token);
        await runner.Run(found.Cmake, ["--build", build, "--parallel", "8"], token: token);
        if (runChecks && !CrossWindows)
            await runner.Run(Path.Combine(Path.GetDirectoryName(found.Cmake)!, HostExecutable("ctest")),
                ["--test-dir", build, "--output-on-failure"], token: token);
        else if (runChecks && CrossWindows)
            log.Write("Cross-compiled Windows PCVR portable package on Linux; native Windows CTest checks were skipped.");
        await runner.Run(found.Cmake, ["--install", build, "--prefix", package], token: token);
        return Path.Combine(source, "gamefiles");
    }

    private async Task<string> OpenXrSource(Toolchain tools,CancellationToken token)
    {
        string source;
        var configured=Linux?settings.LinuxPcvrOpenXrSource:settings.PcvrOpenXrSource;
        if (!string.IsNullOrWhiteSpace(configured)) source=Path.GetFullPath(configured);
        else
        {
            source=Path.Combine(settings.Workplace,".tools/OpenXR-SDK-release-1.1.58");
            if (!Directory.Exists(source))
            {
                var zip=await tools.Download(OpenXrArchive,"openxr-sdk-1.1.58.zip",OpenXrHash,token);
                var extracted=Path.Combine(settings.Workplace,".tools/openxr-extract-"+Guid.NewGuid().ToString("N"));
                try
                {
                    Toolchain.ExtractZip(zip,extracted,token);
                    var unpacked=Path.Combine(extracted,"OpenXR-SDK-release-1.1.58");
                    Directory.Move(unpacked,source);
                }
                finally
                {
                    if (Directory.Exists(extracted))
                    {
                        try { Directory.Delete(extracted, recursive: true); }
                        catch (IOException) { }
                        catch (UnauthorizedAccessException) { }
                    }
                }
            }
        }
        Paths.NoLinks(source);
        foreach (var file in new[] { "CMakeLists.txt", "LICENSE", "COPYING.adoc", "src/loader/xr_generated_loader.cpp", "src/external/jsoncpp/LICENSE" })
            if (!File.Exists(Paths.Child(source,file))) throw new IOException("Choose the complete OpenXR-SDK 1.1.58 source directory, or leave it blank for the pinned download.");
        return source;
    }
    internal static bool HasDependencies(string prefix, bool linux)
    {
        string[] required = ["include/SDL3/SDL.h", "include/libavcodec/avcodec.h", "include/libavformat/avformat.h",
            "include/libavutil/avutil.h", "include/libswresample/swresample.h",
            "share/libertyvr-dependencies/config.mak", "share/libertyvr-dependencies/SDL_LICENSE.txt",
            "share/libertyvr-dependencies/FFMPEG_LICENSE.txt"];
        if (required.Any(file => !File.Exists(Path.Combine(prefix, file)))) return false;
        foreach (var (name, major) in new[] { ("SDL3", "0"), ("avcodec", "63"), ("avformat", "63"), ("avutil", "61"), ("swresample", "7") })
        {
            if (linux)
            {
                var link = Path.Combine(prefix, "lib", "lib" + name + ".so");
                var runtime = link + "." + major;
                if (!File.Exists(link) || !File.Exists(runtime)) return false;
                ValidateBundledLibrary(prefix, link);
                ValidateBundledLibrary(prefix, runtime);
            }
            else
            {
                var importFound = new[]
                {
                    "lib/" + name + ".lib",
                    "bin/" + name + ".lib",
                    "lib/lib" + name + ".dll.a",
                    "lib/lib" + name + ".a"
                }.Any(candidate => File.Exists(Paths.Child(prefix, candidate)));
                var runtime = name == "SDL3" ? "SDL3.dll" : name + "-" + major + ".dll";
                if (!importFound || !File.Exists(Paths.Child(prefix, "bin/" + runtime))) return false;
            }
        }
        return true;
    }

    private sealed record DependencyBundle(string Url, string Sha256);
    private DependencyBundle? PinnedDependencies()
    {
        if (!string.IsNullOrWhiteSpace(ConfiguredPrefix)) return null;
        var rid = Linux ? "linux-x64" : "win-x64";
        var manifest = Paths.Child(settings.Repository, $"Setup/tools/{rid}/desktop-deps.json");
        if (!File.Exists(manifest)) return null;
        var bundle = JsonSerializer.Deserialize<DependencyBundle>(File.ReadAllText(manifest));
        var extension = Linux ? ".tar.gz" : ".zip";
        if (bundle is null || !Uri.TryCreate(bundle.Url, UriKind.Absolute, out var uri) ||
            uri.Scheme != "https" || uri.Host != "github.com" ||
            !uri.AbsolutePath.StartsWith("/kornacious/liberty-city-vr/releases/download/", StringComparison.Ordinal) ||
            !uri.AbsolutePath.EndsWith(extension, StringComparison.Ordinal) ||
            bundle.Sha256 is not { Length: 64 } || !bundle.Sha256.All(Uri.IsHexDigit))
            throw new InvalidDataException("Invalid pinned desktop dependency bundle in the Setup kit.");
        return bundle;
    }

    private string BundlePrefix(DependencyBundle bundle) => Paths.Child(settings.Workplace, ".tools/desktop-deps-" + bundle.Sha256.ToLowerInvariant());
    private string BundleArchive(DependencyBundle bundle) => "desktop-deps-" + bundle.Sha256.ToLowerInvariant() + (Linux ? ".tar.gz" : ".zip");

    private bool CheckDependencyBundle(DependencyBundle bundle)
    {
        if (HasDependencies(BundlePrefix(bundle), Linux)) return true;
        if (!settings.AllowToolDownloads && !File.Exists(Paths.Child(settings.Workplace, ".downloads/" + BundleArchive(bundle))))
            throw new IOException("Choose a complete desktop dependency prefix or allow verified tool downloads in Setup help.");
        if (Linux && Paths.FindExecutable("tar") is null)
            throw new IOException("Install tar to unpack the desktop libraries.");
        return false;
    }

    private bool CanBuildDependencies => string.IsNullOrWhiteSpace(ConfiguredPrefix);

    private static readonly string[] DependencyTools = ["curl", "tar", "sha256sum", "make", "pkg-config", "nasm"];
    private static readonly string[] DependencyArchives = ["SDL3-3.4.16.tar.gz", "ffmpeg-9.0.2.tar.xz"];
    private string DependencyCache => Path.Combine(settings.Repository, ".cache", "desktop-deps");

    private void RequireDependencySources()
    {
        if (!settings.AllowToolDownloads && DependencyArchives.Any(name => !File.Exists(Path.Combine(DependencyCache, name))))
            throw new IOException("Desktop dependency source archives are missing and pinned build-tool downloads are disabled in Settings.");
    }

    internal async Task<bool> CheckSetupTools(CancellationToken token)
    {
        RequireHost();
        bool buildToolsReady;
        if (Linux)
        {
            var (cmake, _, _) = await FindBuildTools(token, resolveMingw: false);
            if (!File.Exists(Path.Combine(Path.GetDirectoryName(cmake)!, HostExecutable("ctest"))))
                throw new IOException("Install CMake with CTest.");
            buildToolsReady = true;
        }
        else
        {
            var tools = new Toolchain(settings, runner, log);
            var cmakeReady = tools.CheckCMake();
            var cmake = cmakeReady ? tools.TryFindCMake() : null;
            if (cmake is not null && !File.Exists(Path.Combine(Path.GetDirectoryName(cmake)!, HostExecutable("ctest"))))
                throw new IOException("Install CMake with CTest.");
            var ninjaReady = tools.CheckNinja(cmake);
            buildToolsReady = cmakeReady && ninjaReady;
        }
        var compilerReady = Linux || new LlvmMingwTools(settings, runner, log).Check();
        var vulkanReady = await new VulkanSdkTools(settings, runner, log, target).Check(token);
        var depsReady = HasDependencies(Prefix, Linux);
        if (!depsReady)
        {
            if (PinnedDependencies() is { } bundle) depsReady = CheckDependencyBundle(bundle);
            else if (!CanBuildDependencies)
                throw new IOException("Prepare the desktop libraries using the PCVR build guide, then check again.");
            else
            {
                RequireDependencySources();
                if (Linux)
                {
                    var missing = DependencyTools.Prepend("bash").Where(name => Paths.FindExecutable(name) is null).ToArray();
                    if (missing.Length > 0)
                        throw new IOException("Install these Linux build tools: " + string.Join(", ", missing) + ".");
                }
                else
                {
                    new WindowsDependencyTools(settings, runner, log).Check();
                }
            }
        }
        return buildToolsReady && compilerReady && vulkanReady && depsReady;
    }

    private async Task EnsureDependencies(string cmake, string ninja, LlvmMingwLayout? mingw, CancellationToken token)
    {
        if (HasDependencies(Prefix, Linux)) return;
        if (PinnedDependencies() is { } bundle)
        {
            var prefix = BundlePrefix(bundle);
            if (!CheckDependencyBundle(bundle))
            {
                var tools = new Toolchain(settings, runner, log);
                var archive = await tools.Download(bundle.Url, BundleArchive(bundle), bundle.Sha256, token);
                var stage = Paths.Child(settings.Workplace, ".tools/.desktop-deps-" + Guid.NewGuid().ToString("N"));
                Directory.CreateDirectory(stage);
                try
                {
                    if (Linux) await runner.Run(Paths.FindExecutable("tar")!, ["-xzf", archive, "-C", stage], token: token);
                    else Toolchain.ExtractZip(archive, stage, token);
                    if (!HasDependencies(stage, Linux)) throw new InvalidDataException("The desktop dependency bundle is incomplete.");
                    token.ThrowIfCancellationRequested();
                    if (Directory.Exists(prefix))
                        throw new IOException("The cached desktop dependency prefix is incomplete. Move it aside, then retry: " + prefix);
                    Directory.Move(stage, prefix);
                }
                finally { if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true); }
            }
            resolvedDependencyPrefix = prefix;
            return;
        }
        if (!CanBuildDependencies)
            throw new IOException("Desktop dependencies are missing or incomplete at " + Prefix +
                ". Clear the dependency prefix setting to build them automatically at the default location, or build the custom prefix with tools/desktop/build-deps.sh (Linux) or tools/desktop/build-deps.ps1 (Windows). See overlay/desktop/README.md for prerequisites.");
        RequireDependencySources();
        var script = Path.Combine(settings.Repository, "tools", "desktop", "build-deps.sh");
        if (Linux || CrossWindows)
        {
            var bash = Paths.FindExecutable("bash") ?? throw new IOException("Install Bash to build desktop dependencies.");
            foreach (var command in DependencyTools)
                if (Paths.FindExecutable(command) is null)
                    throw new IOException("Install " + command + " to build desktop dependencies. See overlay/desktop/README.md for prerequisites.");
            var hadMingw = runner.EnvironmentOverrides.TryGetValue("LLVM_MINGW_ROOT", out var previousMingw);
            var hadPath = runner.EnvironmentOverrides.TryGetValue("PATH", out var previousPath);
            try
            {
                var currentPath = hadPath ? previousPath : Environment.GetEnvironmentVariable("PATH") ?? "";
                var extraPaths = new[] { Path.GetDirectoryName(cmake), Path.GetDirectoryName(ninja) }
                    .Where(dir => !string.IsNullOrWhiteSpace(dir))
                    .Distinct(StringComparer.Ordinal);
                runner.EnvironmentOverrides["PATH"] = string.Join(Path.PathSeparator, extraPaths.Append(currentPath));
                if (CrossWindows && mingw is not null) runner.EnvironmentOverrides["LLVM_MINGW_ROOT"] = mingw.Root;
                log.Write(CrossWindows
                    ? "Cross-building pinned Windows SDL3 and FFmpeg dependencies with llvm-mingw. The first build downloads verified source archives and can take several minutes."
                    : "Building pinned SDL3 and FFmpeg dependencies. The first build downloads verified source archives and can take several minutes. Linux X11, Wayland/EGL and audio development packages must already be installed; see overlay/desktop/README.md.");
                await runner.Run(bash, [script, DependencyCache, Prefix, Linux ? "linux" : "windows"], settings.Repository, token: token);
            }
            finally
            {
                if (hadPath) runner.EnvironmentOverrides["PATH"] = previousPath!;
                else runner.EnvironmentOverrides.Remove("PATH");
                if (hadMingw) runner.EnvironmentOverrides["LLVM_MINGW_ROOT"] = previousMingw!;
                else runner.EnvironmentOverrides.Remove("LLVM_MINGW_ROOT");
            }
        }
        else
        {
            var winDeps = await new WindowsDependencyTools(settings, runner, log).Resolve(token);
            log.Write("Building pinned Windows SDL3 and FFmpeg dependencies with llvm-mingw. The first build downloads verified source archives and can take several minutes.");
            var hadPath = runner.EnvironmentOverrides.TryGetValue("PATH", out var previousPath);
            var hadMingw = runner.EnvironmentOverrides.TryGetValue("LLVM_MINGW_ROOT", out var previousMingw);
            try
            {
                var currentPath = hadPath ? previousPath : Environment.GetEnvironmentVariable("PATH") ?? "";
                var extraPaths = new[] { mingw?.BinDirectory, Path.GetDirectoryName(cmake), Path.GetDirectoryName(ninja), winDeps.NasmDirectory, Path.GetDirectoryName(winDeps.Bash) }
                    .Where(dir => !string.IsNullOrWhiteSpace(dir))
                    .Distinct(StringComparer.OrdinalIgnoreCase);
                runner.EnvironmentOverrides["PATH"] = string.Join(Path.PathSeparator, extraPaths.Append(currentPath));
                if (mingw is not null) runner.EnvironmentOverrides["LLVM_MINGW_ROOT"] = mingw.Root;
                await runner.Run(winDeps.Bash, [script, DependencyCache, Prefix, "windows"], settings.Repository, token: token);
            }
            finally
            {
                if (hadPath) runner.EnvironmentOverrides["PATH"] = previousPath!; else runner.EnvironmentOverrides.Remove("PATH");
                if (hadMingw) runner.EnvironmentOverrides["LLVM_MINGW_ROOT"] = previousMingw!; else runner.EnvironmentOverrides.Remove("LLVM_MINGW_ROOT");
            }
        }
        if (!HasDependencies(Prefix, Linux)) throw new IOException("Desktop dependency build did not produce a complete prefix at " + Prefix + ". See the preceding build output.");
    }
}
