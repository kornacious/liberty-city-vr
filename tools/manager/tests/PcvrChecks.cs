using System.Text.Json;
using LibertyManager;

internal static class PcvrChecks
{
    static void Check(bool value) { if (!value) throw new Exception("PCVR assertion failed."); }
    static void Reject(Action action)
    {
        try { action(); } catch (Exception error) when (error is IOException or InvalidDataException or ArgumentException or JsonException) { return; }
        throw new Exception("Unsafe PCVR operation accepted.");
    }
    static void Package(string root,string version)
    {
        foreach (var name in new[] { "libertyvr-game.exe", "libertyvr-pcvr.exe", "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE", "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt" })
        { var path=Path.Combine(root,"versions",version,name); Directory.CreateDirectory(Path.GetDirectoryName(path)!); File.WriteAllText(path,"synthetic"); }
    }
    public static async Task Run(string root,Func<string,Func<Task>,Task> test)
    {
        var fixture=Path.Combine(root,"pcvr"); Directory.CreateDirectory(fixture);
        var settings=new ManagerSettings { Repository=Path.Combine(fixture,"repository"), Workplace=Path.Combine(fixture,"work"), GameDirectory=Path.Combine(fixture,"retail") };
        Directory.CreateDirectory(Path.Combine(settings.Repository,"patches"));
        Directory.CreateDirectory(Path.Combine(settings.Repository,"overlay/android/app"));
        File.WriteAllText(Path.Combine(settings.Repository,"overlay/android/app/build.gradle.kts"),"versionCode = 805");
        await test("Legacy settings retain Quest defaults and PCVR options remain separate",()=>
        {
            var old=JsonSerializer.Deserialize<ActionOptions>("{\"BuildOnly\":true,\"Release\":true,\"CopyGameData\":true}")!;
            Check(old.Target==GameTarget.Quest && !old.PcvrBuildOnly && !old.PcvrBuildRenderDebug && !old.PcvrPrepareData);
            old.Target=GameTarget.WindowsPcvr; old.PcvrBuildOnly=true; old.PcvrBuildRenderDebug=true;
            var copy=JsonSerializer.Deserialize<ActionOptions>(JsonSerializer.Serialize(old))!;
            Check(copy.Target==GameTarget.WindowsPcvr && copy.BuildOnly && copy.Release && copy.CopyGameData && copy.PcvrBuildOnly && copy.PcvrBuildRenderDebug);
            return Task.CompletedTask;
        });
        await test("Renderer debug viewer validation explains when a PCVR build excludes the viewer",()=>
        {
            var gameOnly=Path.Combine(fixture,"game-only-build");
            foreach (var name in new[] { "libertyvr-game.exe", "libertyvr-pcvr.exe", "openxr_loader.dll", "openxr-notices/LICENSE", "openxr-notices/JsonCpp-LICENSE", "IMGUI_LICENSE.txt", "LIBRW_LICENSE.txt" })
            { var path=Path.Combine(gameOnly,name); Directory.CreateDirectory(Path.GetDirectoryName(path)!); File.WriteAllText(path,"synthetic"); }
            PcvrWorkflow.ValidateBinaries(gameOnly,GameTarget.WindowsPcvr,viewer:false);
            try { PcvrWorkflow.ValidateBinaries(gameOnly,GameTarget.WindowsPcvr,viewer:true); throw new Exception("Expected missing viewer rejection."); }
            catch (IOException error) { Check(error.Message.Contains("Build renderer debug viewer")); }
            return Task.CompletedTask;
        });
        await test("Portable Vulkan SDK resolves configured, cached and auto-download states for Windows and Linux",async()=>
        {
            using var log=new PrivateLog();
            var runner=new ShaderProbeRunner();
            var vkWork=Path.Combine(fixture,"vulkan-sdk-work");
            var baseSettings=settings with { Workplace=vkWork, VulkanSdk="", PcvrShaderCompiler="", AllowToolDownloads=false };
            Directory.CreateDirectory(vkWork);
            void CreateFakeSdk(string dir,bool linux)
            {
                var include=Path.Combine(dir,linux?"include":"Include","vulkan");
                var lib=Path.Combine(dir,linux?"lib":"Lib");
                var bin=Path.Combine(dir,linux?"bin":"Bin");
                Directory.CreateDirectory(include); Directory.CreateDirectory(lib); Directory.CreateDirectory(bin);
                File.WriteAllText(Path.Combine(include,"vulkan.h"),"/* synthetic */");
                File.WriteAllText(Path.Combine(lib,linux?"libvulkan.so":"vulkan-1.lib"),"synthetic");
                var shader=Path.Combine(bin,linux?"glslc":"glslc.exe");
                File.WriteAllText(shader,"synthetic");
                runner.Working.Add(Path.GetFullPath(shader));
            }
            // Disabled downloads with no local SDK must reject cleanly.
            var winTools=new VulkanSdkTools(baseSettings,runner,log,GameTarget.WindowsPcvr);
            try { await winTools.Check(default,checkEnvironment:false); throw new Exception("Expected missing Windows Vulkan SDK rejection."); }
            catch (IOException error) { Check(error.Message.Contains("Vulkan SDK")); }
            // Enabled downloads reports automatic preparation without downloading during Check().
            var winAuto=new VulkanSdkTools(baseSettings with { AllowToolDownloads=true },runner,log,GameTarget.WindowsPcvr);
            Check(!await winAuto.Check(default,checkEnvironment:false));
            // Cached portable Windows SDK resolves cleanly.
            CreateFakeSdk(winTools.Cache,linux:false);
            Check(await winTools.Check(default,checkEnvironment:false));
            var resolvedWin=await winTools.Resolve(default,checkEnvironment:false);
            Check(resolvedWin.Portable && resolvedWin.Include.EndsWith("Include") && resolvedWin.Library.EndsWith("vulkan-1.lib") && resolvedWin.Shader.EndsWith("glslc.exe"));
            // Explicit configured SDK takes precedence over cached portable SDK.
            var customWin=Path.Combine(fixture,"custom-win-vulkan");
            CreateFakeSdk(customWin,linux:false);
            var resolvedCustom=await new VulkanSdkTools(baseSettings with { VulkanSdk=customWin },runner,log,GameTarget.WindowsPcvr).Resolve(default,checkEnvironment:false);
            Check(!resolvedCustom.Portable && resolvedCustom.Include==Path.GetFullPath(Path.Combine(customWin,"Include")));
            // Broken explicit SDK rejects instead of silently ignoring user setting.
            var brokenWin=Path.Combine(fixture,"broken-win-vulkan"); Directory.CreateDirectory(brokenWin);
            try { await new VulkanSdkTools(baseSettings with { VulkanSdk=brokenWin },runner,log,GameTarget.WindowsPcvr).Check(default,checkEnvironment:false); throw new Exception("Expected broken Vulkan SDK rejection."); }
            catch (IOException error) { Check(error.Message.Contains("Configured Vulkan SDK")); }
            // Linux nested x86_64 layout resolves cleanly.
            var customLinux=Path.Combine(fixture,"custom-linux-vulkan");
            CreateFakeSdk(Path.Combine(customLinux,"x86_64"),linux:true);
            var resolvedLinux=await new VulkanSdkTools(baseSettings with { VulkanSdk=customLinux },runner,log,GameTarget.LinuxPcvr).Resolve(default,checkEnvironment:false);
            Check(!resolvedLinux.Portable && resolvedLinux.Include==Path.GetFullPath(Path.Combine(customLinux,"x86_64","include")) && resolvedLinux.Library.EndsWith("libvulkan.so"));
            // Corrupt cached download fails SHA-256 verification.
            var badWork=Path.Combine(fixture,"vulkan-bad-hash");
            Directory.CreateDirectory(Path.Combine(badWork,".downloads"));
            File.WriteAllText(Path.Combine(badWork,".downloads","vulkansdk-windows-X64-"+VulkanSdkTools.Version+".exe"),"corrupt");
            try { await new VulkanSdkTools(baseSettings with { Workplace=badWork },runner,log,GameTarget.WindowsPcvr).Resolve(default,checkEnvironment:false); throw new Exception("Expected SHA-256 mismatch."); }
            catch (InvalidDataException error) { Check(error.Message.Contains("checksum")); }
            // Cancellation is respected.
            using var cancelled=new CancellationTokenSource(); cancelled.Cancel();
            try { await winAuto.Resolve(cancelled.Token,checkEnvironment:false); throw new Exception("Cancellation ignored."); }
            catch (OperationCanceledException) { }
        });
        await test("Windows dependency tools resolve system, cached and portable MSYS2/NASM states",async()=>
        {
            using var log=new PrivateLog();
            var runner=new ShaderProbeRunner();
            var depWork=Path.Combine(fixture,"win-deps-work");
            Directory.CreateDirectory(depWork);
            var baseSettings=settings with { Workplace=depWork, Bash="", AllowToolDownloads=false };
            void CreateFakeMsys(string usrBin,bool includeMake=true,bool includeNasm=false)
            {
                Directory.CreateDirectory(usrBin);
                foreach (var tool in new[] { "bash.exe", "diff.exe", "curl.exe", "tar.exe", "sha256sum.exe" })
                    File.WriteAllText(Path.Combine(usrBin,tool),"synthetic");
                if (includeMake) File.WriteAllText(Path.Combine(usrBin,"make.exe"),"synthetic");
                if (includeNasm) File.WriteAllText(Path.Combine(usrBin,"nasm.exe"),"synthetic");
            }
            var disabled=new WindowsDependencyTools(baseSettings,runner,log);
            try { disabled.Check(checkSystem:false); throw new Exception("Expected missing Windows dependency tools rejection."); }
            catch (IOException error) { Check(error.Message.Contains("MSYS2")); }
            var auto=new WindowsDependencyTools(baseSettings with { AllowToolDownloads=true },runner,log);
            if (OperatingSystem.IsWindows()) Check(!auto.Check(checkSystem:false));
            // Git-like bash without make.exe must not be accepted as a complete MSYS2 build shell.
            var gitLikeBin=Path.Combine(fixture,"git-like-usr-bin");
            CreateFakeMsys(gitLikeBin,includeMake:false);
            Check(!WindowsDependencyTools.IsCompleteMsysBash(Path.Combine(gitLikeBin,"bash.exe")));
            // Cached portable MSYS2 + cached portable NASM resolve even if settings.Bash points to Git Bash.
            CreateFakeMsys(Path.GetDirectoryName(disabled.CachedMsysBash)!);
            Directory.CreateDirectory(disabled.NasmCache);
            File.WriteAllText(disabled.CachedNasm,"synthetic");
            var withGitBash=new WindowsDependencyTools(baseSettings with { Bash=Path.Combine(gitLikeBin,"bash.exe") },runner,log);
            Check(withGitBash.Check(checkSystem:false));
            var resolvedCached=await withGitBash.Resolve(default,checkSystem:false);
            Check(resolvedCached.PortableMsys2 && resolvedCached.PortableNasm &&
                resolvedCached.Bash==disabled.CachedMsysBash && resolvedCached.NasmDirectory==disabled.NasmCache);
            // Complete configured MSYS2 with mingw64/bin/nasm.exe takes precedence over portable cache.
            var customMsys=Path.Combine(fixture,"custom-msys64");
            CreateFakeMsys(Path.Combine(customMsys,"usr","bin"));
            Directory.CreateDirectory(Path.Combine(customMsys,"mingw64","bin"));
            File.WriteAllText(Path.Combine(customMsys,"mingw64","bin","nasm.exe"),"synthetic");
            var customTools=new WindowsDependencyTools(baseSettings with { Bash=Path.Combine(customMsys,"usr","bin","bash.exe") },runner,log);
            var resolvedCustom=await customTools.Resolve(default,checkSystem:false);
            Check(!resolvedCustom.PortableMsys2 && !resolvedCustom.PortableNasm &&
                resolvedCustom.Bash==Path.GetFullPath(Path.Combine(customMsys,"usr","bin","bash.exe")) &&
                resolvedCustom.NasmDirectory==Path.GetFullPath(Path.Combine(customMsys,"mingw64","bin")));
            // Corrupt cached MSYS2 archive fails SHA-256 verification.
            var badWork=Path.Combine(fixture,"msys-bad-hash");
            Directory.CreateDirectory(Path.Combine(badWork,".downloads"));
            File.WriteAllText(Path.Combine(badWork,".downloads",WindowsDependencyTools.Msys2Archive),"corrupt");
            try { await new WindowsDependencyTools(baseSettings with { Workplace=badWork },runner,log).Resolve(default,checkSystem:false); throw new Exception("Expected MSYS2 SHA-256 mismatch."); }
            catch (InvalidDataException error) { Check(error.Message.Contains("checksum")); }
            // Portable MSYS2 init command must explicitly initialize post-install and pacman keyring even when HOME already exists (e.g. Git Bash / CI).
            Check(WindowsDependencyTools.Msys2InitCommand.Contains("/etc/post-install/01-devices.post") &&
                WindowsDependencyTools.Msys2InitCommand.Contains("pacman-key --init") &&
                WindowsDependencyTools.Msys2InitCommand.Contains("pacman-key --populate msys2"));
            // Cancellation is respected.
            using var cancelled=new CancellationTokenSource(); cancelled.Cancel();
            try { await auto.Resolve(cancelled.Token,checkSystem:false); throw new Exception("Cancellation ignored."); }
            catch (OperationCanceledException) { }
        });
        await test("Portable llvm-mingw resolves cached/auto-download states and MinGW dependency prefixes",async()=>
        {
            using var log=new PrivateLog();
            var runner=new ShaderProbeRunner();
            var mingwWork=Path.Combine(fixture,"llvm-mingw-work");
            Directory.CreateDirectory(mingwWork);
            var baseSettings=settings with { Workplace=mingwWork, AllowToolDownloads=false };
            var exe=OperatingSystem.IsLinux()?"":".exe";
            void CreateFakeMingw(string root)
            {
                var bin=Path.Combine(root,"bin");
                Directory.CreateDirectory(bin);
                foreach (var tool in new[] { "x86_64-w64-mingw32-clang", "x86_64-w64-mingw32-clang++", "x86_64-w64-mingw32-windres", "llvm-ar", "ld.lld" })
                    File.WriteAllText(Path.Combine(bin,tool+exe),"synthetic");
            }
            var disabled=new LlvmMingwTools(baseSettings,runner,log);
            try { disabled.Check(checkEnvironment:false); throw new Exception("Expected missing llvm-mingw rejection."); }
            catch (IOException error) { Check(error.Message.Contains("llvm-mingw")); }
            var auto=new LlvmMingwTools(baseSettings with { AllowToolDownloads=true },runner,log);
            Check(!auto.Check(checkEnvironment:false));
            // Cached portable toolchain resolves cleanly.
            CreateFakeMingw(disabled.Cache);
            Check(disabled.Check(checkEnvironment:false));
            var resolved=await disabled.Resolve(default,checkEnvironment:false);
            Check(resolved.Portable && resolved.Root==Path.GetFullPath(disabled.Cache));
            // Corrupt cached archive fails SHA-256 verification.
            var badWork=Path.Combine(fixture,"mingw-bad-hash");
            Directory.CreateDirectory(Path.Combine(badWork,".downloads"));
            File.WriteAllText(Path.Combine(badWork,".downloads",OperatingSystem.IsLinux()?LlvmMingwTools.LinuxArchive:LlvmMingwTools.WindowsArchive),"corrupt");
            try { await new LlvmMingwTools(baseSettings with { Workplace=badWork },runner,log).Resolve(default,checkEnvironment:false); throw new Exception("Expected llvm-mingw SHA-256 mismatch."); }
            catch (InvalidDataException error) { Check(error.Message.Contains("checksum")); }
            // Cancellation is respected.
            using var cancelled=new CancellationTokenSource(); cancelled.Cancel();
            try { await auto.Resolve(cancelled.Token,checkEnvironment:false); throw new Exception("Cancellation ignored."); }
            catch (OperationCanceledException) { }
            // Windows dependency prefix accepts MinGW .dll.a import libraries.
            var mingwPrefix=Path.Combine(fixture,"mingw-deps-prefix");
            foreach (var file in new[]
            {
                "include/SDL3/SDL.h", "include/libavcodec/avcodec.h", "include/libavformat/avformat.h",
                "include/libavutil/avutil.h", "include/libswresample/swresample.h",
                "share/libertyvr-dependencies/config.mak", "share/libertyvr-dependencies/SDL_LICENSE.txt",
                "share/libertyvr-dependencies/FFMPEG_LICENSE.txt",
                "lib/libSDL3.dll.a", "bin/SDL3.dll",
                "lib/libavcodec.dll.a", "bin/avcodec-63.dll",
                "lib/libavformat.dll.a", "bin/avformat-63.dll",
                "lib/libavutil.dll.a", "bin/avutil-61.dll",
                "lib/libswresample.dll.a", "bin/swresample-7.dll"
            })
            {
                var path=Path.Combine(mingwPrefix,file);
                Directory.CreateDirectory(Path.GetDirectoryName(path)!);
                File.WriteAllText(path,"synthetic");
            }
            Check(PcvrWorkflow.HasDependencies(mingwPrefix,linux:false));
        });
        await test("Portable CMake and Ninja resolve cached, auto-download, corrupt-hash and cancellation states",async()=>
        {
            using var log=new PrivateLog();
            var runner=new CommandRunner(log);
            var buildWork=Path.Combine(fixture,"portable-cmake-ninja-work");
            Directory.CreateDirectory(buildWork);
            var baseSettings=settings with { Workplace=buildWork, CMake="", AllowToolDownloads=false };
            var disabled=new Toolchain(baseSettings,runner,log);
            try { disabled.CheckCMake(checkEnvironment:false); throw new Exception("Expected missing CMake rejection."); }
            catch (IOException error) { Check(error.Message.Contains("CMake")); }
            try { disabled.CheckNinja(null,checkEnvironment:false); throw new Exception("Expected missing Ninja rejection."); }
            catch (IOException error) { Check(error.Message.Contains("Ninja")); }
            var auto=new Toolchain(baseSettings with { AllowToolDownloads=true },runner,log);
            if (OperatingSystem.IsWindows())
            {
                Check(!auto.CheckCMake(checkEnvironment:false));
                Check(!auto.CheckNinja(null,checkEnvironment:false));
                // Cached portable CMake and Ninja resolve cleanly even with downloads disabled.
                Directory.CreateDirectory(Path.GetDirectoryName(disabled.PortableCMakeExecutable)!);
                File.WriteAllText(disabled.PortableCMakeExecutable,"synthetic");
                File.WriteAllText(Path.Combine(Path.GetDirectoryName(disabled.PortableCMakeExecutable)!,"ctest.exe"),"synthetic");
                Directory.CreateDirectory(disabled.PortableNinjaDirectory);
                File.WriteAllText(disabled.PortableNinjaExecutable,"synthetic");
                Check(disabled.CheckCMake(checkEnvironment:false));
                Check(disabled.CheckNinja(disabled.PortableCMakeExecutable,checkEnvironment:false));
                Check(await disabled.EnsureCMake(default,checkEnvironment:false)==disabled.PortableCMakeExecutable);
                Check(await disabled.EnsureNinja(disabled.PortableCMakeExecutable,default,checkEnvironment:false)==disabled.PortableNinjaExecutable);
                // Corrupt cached archives fail SHA-256 verification.
                var badWork=Path.Combine(fixture,"cmake-ninja-bad-hash");
                Directory.CreateDirectory(Path.Combine(badWork,".downloads"));
                File.WriteAllText(Path.Combine(badWork,".downloads",Toolchain.PortableCMakeArchive),"corrupt");
                File.WriteAllText(Path.Combine(badWork,".downloads",Toolchain.PortableNinjaArchive),"corrupt");
                var badTools=new Toolchain(baseSettings with { Workplace=badWork },runner,log);
                try { await badTools.EnsureCMake(default,checkEnvironment:false); throw new Exception("Expected CMake SHA-256 mismatch."); }
                catch (InvalidDataException error) { Check(error.Message.Contains("checksum")); }
                try { await badTools.EnsureNinja(null,default,checkEnvironment:false); throw new Exception("Expected Ninja SHA-256 mismatch."); }
                catch (InvalidDataException error) { Check(error.Message.Contains("checksum")); }
                // Cancellation is respected.
                using var cancelled=new CancellationTokenSource(); cancelled.Cancel();
                try { await auto.EnsureCMake(cancelled.Token,checkEnvironment:false); throw new Exception("CMake cancellation ignored."); }
                catch (OperationCanceledException) { }
                try { await auto.EnsureNinja(null,cancelled.Token,checkEnvironment:false); throw new Exception("Ninja cancellation ignored."); }
                catch (OperationCanceledException) { }
            }
        });
        await test("Linux-to-Windows Vulkan cross-build stages isolated headers and generates libvulkan-1.dll.a",async()=>
        {
            if(!OperatingSystem.IsLinux()) return;
            using var log=new PrivateLog();
            var crossWork=Path.Combine(fixture,"cross-vulkan-work");
            var fakeSdk=Path.Combine(fixture,"cross-linux-vulkan-sdk");
            var fakeMingw=Path.Combine(fixture,"cross-fake-mingw");
            Directory.CreateDirectory(Path.Combine(fakeSdk,"include","vulkan"));
            Directory.CreateDirectory(Path.Combine(fakeSdk,"include","vk_video"));
            Directory.CreateDirectory(Path.Combine(fakeSdk,"lib"));
            Directory.CreateDirectory(Path.Combine(fakeSdk,"bin"));
            Directory.CreateDirectory(Path.Combine(fakeMingw,"bin"));
            File.WriteAllText(Path.Combine(fakeSdk,"include","vulkan","vulkan.h"),"#include \"vulkan_core.h\"\n");
            File.WriteAllText(Path.Combine(fakeSdk,"include","vulkan","vulkan_core.h"),
                "VKAPI_ATTR VkResult VKAPI_CALL vkCreateInstance(const void* a, const void* b, void* c);\n" +
                "VKAPI_ATTR void* VKAPI_CALL vkGetInstanceProcAddr(void* i, const char* n);\n");
            File.WriteAllText(Path.Combine(fakeSdk,"include","vulkan","vulkan_win32.h"),
                "VKAPI_ATTR VkResult VKAPI_CALL vkCreateWin32SurfaceKHR(void* i, const void* ci, const void* a, void* s);\n");
            File.WriteAllText(Path.Combine(fakeSdk,"include","vk_video","vulkan_video_codec_h264std.h"),"/* synthetic */\n");
            File.WriteAllText(Path.Combine(fakeSdk,"lib","libvulkan.so"),"synthetic");
            var fakeShader=Path.Combine(fakeSdk,"bin","glslc");
            File.WriteAllText(fakeShader,"synthetic");
            var fakeDlltool=Path.Combine(fakeMingw,"bin","llvm-dlltool");
            File.WriteAllText(fakeDlltool,"synthetic");

            var exports=VulkanSdkTools.ParseVulkanExports(
                Path.Combine(fakeSdk,"include","vulkan","vulkan_core.h"),
                Path.Combine(fakeSdk,"include","vulkan","vulkan_win32.h"));
            Check(exports.SequenceEqual(["vkCreateInstance","vkCreateWin32SurfaceKHR","vkGetInstanceProcAddr"]));

            var runner=new CrossVulkanRunner(fakeShader,fakeDlltool);
            var crossSettings=settings with { Workplace=crossWork, VulkanSdk=fakeSdk, PcvrShaderCompiler="", AllowToolDownloads=false };
            var tools=new VulkanSdkTools(crossSettings,runner,log,GameTarget.LinuxPcvr);
            var mingwLayout=new LlvmMingwLayout(fakeMingw,Portable:true);

            var resolved=await tools.ResolveForCrossWindows(mingwLayout,default,checkEnvironment:false);
            Check(resolved.Shader==Path.GetFullPath(fakeShader));
            Check(resolved.Include.StartsWith(Path.GetFullPath(tools.CrossWindowsCache),StringComparison.Ordinal));
            Check(resolved.Library.EndsWith("libvulkan-1.dll.a",StringComparison.Ordinal) && File.Exists(resolved.Library));
            Check(File.Exists(Path.Combine(resolved.Include,"vulkan","vulkan_win32.h")));
            Check(File.Exists(Path.Combine(resolved.Include,"vk_video","vulkan_video_codec_h264std.h")));
            Check(runner.DlltoolCalls==1 && runner.CapturedDef is not null && runner.CapturedDef.Contains("LIBRARY vulkan-1.dll") && runner.CapturedDef.Contains("vkCreateWin32SurfaceKHR"));

            // Second resolve must hit the hash-verified cache without invoking llvm-dlltool again.
            var cached=await tools.ResolveForCrossWindows(mingwLayout,default,checkEnvironment:false);
            Check(cached.Library==resolved.Library && runner.DlltoolCalls==1);
        });
        await test("PCVR directories reject retail/source overlap and shared live saves",()=>
        {
            var paths=PcvrPaths.From(settings); paths.Validate(settings);
            Check(paths.Install!=paths.Data && paths.Data!=paths.User);
            Reject(()=>(paths with { Data=settings.GameDirectory }).Validate(settings));
            Reject(()=>(paths with { User=Path.Combine(paths.Install,"saves") }).Validate(settings));
            Reject(()=>(paths with { Install=settings.Repository }).Validate(settings));
            Reject(()=>PcvrPaths.From(settings with { PcvrDataDirectory="relative" }));
            return Task.CompletedTask;
        });
        await test("Failed PCVR install publication preserves the current version and data",()=>
        {
            var paths=PcvrPaths.From(settings); Directory.CreateDirectory(paths.User);
            File.WriteAllText(Path.Combine(paths.User,"save.fixture"),"unchanged");
            Package(paths.Install,"first"); PcvrWorkflow.PublishInstallation(paths.Install,"versions/first");
            var manifest=File.ReadAllText(Path.Combine(paths.Install,"current.json"));
            Package(paths.Install,"broken"); File.Delete(Path.Combine(paths.Install,"versions/broken/openxr_loader.dll"));
            Reject(()=>PcvrWorkflow.PublishInstallation(paths.Install,"versions/broken"));
            Check(File.ReadAllText(Path.Combine(paths.Install,"current.json"))==manifest);
            Check(PcvrWorkflow.ResolveInstallation(paths.Install).EndsWith("first"));
            Package(paths.Install,"second"); PcvrWorkflow.PublishInstallation(paths.Install,"versions/second");
            Check(PcvrWorkflow.ResolveInstallation(paths.Install).EndsWith("second"));
            Check(File.Exists(Path.Combine(paths.Install,"versions/first/libertyvr-game.exe")));
            Check(File.ReadAllText(Path.Combine(paths.User,"save.fixture"))=="unchanged");
            Reject(()=>PcvrWorkflow.PublishInstallation(paths.Install,"versions/../../outside"));
            return Task.CompletedTask;
        });
        await test("PCVR launch retains exact path arguments and validates frame bounds",()=>
        {
            var paths=new PcvrPaths("unused","data with spaces & literal $()","user with spaces");
            var arguments=PcvrWorkflow.LaunchArguments(paths,45);
            Check(arguments.SequenceEqual(new[] {"--game-data",paths.Data,"--user-data",paths.User,"--frames","45"}));
            Reject(()=>PcvrWorkflow.LaunchArguments(paths,-1)); Reject(()=>PcvrWorkflow.LaunchArguments(paths,1000001));
            Reject(()=>PcvrWorkflow.ValidatePreparedData(Path.Combine(fixture,"unprepared")));
            return Task.CompletedTask;
        });
        await test("PCVR asset refresh refuses a linked destination without modifying its target",()=>
        {
            var source=Path.Combine(fixture,"authored"); var data=Path.Combine(fixture,"linked-data");
            var target=Path.Combine(fixture,"protected-original");
            Directory.CreateDirectory(source); Directory.CreateDirectory(data); Directory.CreateDirectory(target);
            File.WriteAllText(Path.Combine(source,"asset.fixture"),"replacement");
            File.WriteAllText(Path.Combine(target,"asset.fixture"),"original");
            var link=Path.Combine(data,"models");
            if (OperatingSystem.IsWindows())
            {
                // Junctions exercise the same reparse-point guard without requiring
                // administrator symbolic-link privileges on Windows test machines.
                var script="$ErrorActionPreference='Stop'; New-Item -ItemType Junction -Path '"+link.Replace("'","''")+"' -Target '"+target.Replace("'","''")+"' | Out-Null";
                var start=new System.Diagnostics.ProcessStartInfo(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System),"WindowsPowerShell/v1.0/powershell.exe"))
                    { UseShellExecute=false, CreateNoWindow=true, RedirectStandardOutput=true, RedirectStandardError=true };
                foreach(var argument in new[] { "-NoProfile","-NonInteractive","-EncodedCommand",Convert.ToBase64String(System.Text.Encoding.Unicode.GetBytes(script)) }) start.ArgumentList.Add(argument);
                using var process=System.Diagnostics.Process.Start(start)!;
                var output=process.StandardOutput.ReadToEndAsync(); var error=process.StandardError.ReadToEndAsync();
                if(!process.WaitForExit(10000)) { process.Kill(true); throw new Exception("Junction fixture timed out."); }
                Task.WhenAll(output,error).GetAwaiter().GetResult(); Check(process.ExitCode==0);
            }
            else Directory.CreateSymbolicLink(link,target);
            Directory.CreateDirectory(Path.Combine(source,"models"));
            File.WriteAllText(Path.Combine(source,"models/asset.fixture"),"replacement");
            Reject(()=>Paths.CopyTree(source,data,default));
            Check(File.ReadAllText(Path.Combine(target,"asset.fixture"))=="original");
            return Task.CompletedTask;
        });
        await test("OpenXR manifest resolves a relative runtime library without selecting a runtime",()=>
        {
            var runtime=Path.Combine(fixture,"runtime"); Directory.CreateDirectory(runtime);
            var dll=Path.Combine(runtime,"runtime.dll"); File.WriteAllText(dll,"synthetic");
            var manifest=Path.Combine(runtime,"active.json");
            File.WriteAllText(manifest,"{\"runtime\":{\"library_path\":\"runtime.dll\"}}");
            var before=File.ReadAllText(manifest);
            Check(PcvrWorkflow.ValidateRuntimeManifest(manifest)==Path.GetFullPath(dll) && File.ReadAllText(manifest)==before);
            File.Delete(dll); Reject(()=>PcvrWorkflow.ValidateRuntimeManifest(manifest));
            File.WriteAllText(manifest,"invalid"); Reject(()=>PcvrWorkflow.ValidateRuntimeManifest(manifest));
            File.WriteAllText(manifest,"{}"); Reject(()=>PcvrWorkflow.ValidateRuntimeManifest(manifest));
            return Task.CompletedTask;
        });
        await test("Linux OpenXR selection resolves relative libraries from the linked vendor manifest",()=>
        {
            if(!OperatingSystem.IsLinux()) return Task.CompletedTask;
            var vendor=Path.Combine(fixture,"vendor-runtime"); Directory.CreateDirectory(vendor);
            var library=Path.Combine(vendor,"runtime.so"); File.WriteAllText(library,"synthetic");
            var manifest=Path.Combine(vendor,"runtime.json");
            var contents="{\"runtime\":{\"library_path\":\"runtime.so\"}}";
            File.WriteAllText(manifest,contents);
            var selection=Path.Combine(fixture,"active-runtime.json");
            File.CreateSymbolicLink(selection,Path.GetRelativePath(fixture,manifest));
            Check(PcvrWorkflow.ValidateRuntimeManifest(selection)==Path.GetFullPath(library));
            Check(new FileInfo(selection).LinkTarget is not null && File.ReadAllText(manifest)==contents);
            File.Delete(library); Reject(()=>PcvrWorkflow.ValidateRuntimeManifest(selection));
            return Task.CompletedTask;
        });
        await test("PCVR diagnostics report an unavailable headset without game or ADB calls",async()=>
        {
            using var log=new PrivateLog(); var commands=new ProbeRunner { MissingHeadset=true };
            try { await PcvrWorkflow.Probe(commands,"diagnostic.exe",log,default); throw new Exception("Expected absent headset failure."); }
            catch(IOException error) { Check(error.Message.Contains("No PCVR headset")); }
            Check(commands.Modes.SequenceEqual(new[] {"--vulkan-probe","--probe"}));
        });
        await test("PCVR diagnostics honor cancellation and distinguish successful negotiation",async()=>
        {
            using var log=new PrivateLog(); var commands=new ProbeRunner();
            await PcvrWorkflow.Probe(commands,"diagnostic.exe",log,default);
            using var cancelled=new CancellationTokenSource(); cancelled.Cancel();
            try { await PcvrWorkflow.Probe(commands,"diagnostic.exe",log,cancelled.Token); throw new Exception("Cancellation ignored."); }
            catch(OperationCanceledException) { }
        });
        await test("Compiler environment lookup respects host variable-name case rules",()=>
        {
            using var log=new PrivateLog(); var runner=new CommandRunner(log);
            runner.EnvironmentOverrides["Path"]="synthetic";
            if(OperatingSystem.IsWindows()) Check(runner.EnvironmentOverrides["PATH"]=="synthetic");
            else Check(!runner.EnvironmentOverrides.ContainsKey("PATH"));
            return Task.CompletedTask;
        });
        await test("Linux PCVR settings preserve existing targets and isolate all desktop roots",()=>
        {
            Check((int)GameTarget.Quest==0 && (int)GameTarget.WindowsPcvr==1 && (int)GameTarget.LinuxPcvr==2);
            var windows=PcvrPaths.From(settings,GameTarget.WindowsPcvr);
            var linux=PcvrPaths.From(settings,GameTarget.LinuxPcvr);
            windows.Validate(settings);linux.Validate(settings);
            Check(windows.Install!=linux.Install && windows.Data!=linux.Data && windows.User!=linux.User);
            var configured=settings with {LinuxPcvrUserDirectory=Path.Combine(fixture,"linux-saves"),PcvrUserDirectory=Path.Combine(fixture,"windows-saves")};
            Check(PcvrPaths.From(configured,GameTarget.LinuxPcvr).User==Path.GetFullPath(configured.LinuxPcvrUserDirectory));
            Check(PcvrPaths.From(configured,GameTarget.WindowsPcvr).User==Path.GetFullPath(configured.PcvrUserDirectory));
            var copy=JsonSerializer.Deserialize<ManagerSettings>(JsonSerializer.Serialize(configured))!;
            Check(copy.LinuxPcvrUserDirectory==configured.LinuxPcvrUserDirectory && copy.PcvrUserDirectory==configured.PcvrUserDirectory);
            return Task.CompletedTask;
        });
        await test("Linux desktop installation rejects Windows packages and preserves the previous pointer",()=>
        {
            var install=Path.Combine(fixture,"linux-install");var version=Path.Combine(install,"versions/linux");
            foreach(var name in new[]{"libertyvr-game","libertyvr-pcvr","libopenxr_loader.so.1","IMGUI_LICENSE.txt","LIBRW_LICENSE.txt","desktop-backend.txt"}){
                Directory.CreateDirectory(version);File.WriteAllText(Path.Combine(version,name),"synthetic");
            }
            foreach(var (name,major) in new[]{("SDL3","0"),("avformat","63"),("avcodec","63"),("avutil","61"),("swresample","7")})File.WriteAllText(Path.Combine(version,"lib"+name+".so."+major),"synthetic");
            Directory.CreateDirectory(Path.Combine(version,"dependency-notices"));
            foreach(var name in new[]{"SDL_LICENSE.txt","FFMPEG_LICENSE.txt","config.mak"})File.WriteAllText(Path.Combine(version,"dependency-notices",name),"synthetic");
            PcvrWorkflow.PublishInstallation(install,"versions/linux",GameTarget.LinuxPcvr);
            Check(PcvrWorkflow.ResolveInstallation(install,GameTarget.LinuxPcvr)==Path.GetFullPath(version));
            Reject(()=>PcvrWorkflow.ResolveInstallation(install,GameTarget.WindowsPcvr));
            var before=File.ReadAllText(Path.Combine(install,"current.json"));
            Reject(()=>PcvrWorkflow.PublishInstallation(install,"versions/incomplete",GameTarget.LinuxPcvr));
            Check(File.ReadAllText(Path.Combine(install,"current.json"))==before);
            if(OperatingSystem.IsLinux()) {
                var link=Path.Combine(version,"libavcodec.so.63");File.Delete(link);
                File.WriteAllText(Path.Combine(version,"libavcodec.so.63.1"),"synthetic");
                File.CreateSymbolicLink(link,"libavcodec.so.63.1");
                Check(PcvrWorkflow.ResolveInstallation(install,GameTarget.LinuxPcvr)==Path.GetFullPath(version));
                File.Delete(link);var outside=Path.Combine(fixture,"outside-library");File.WriteAllText(outside,"synthetic");
                File.CreateSymbolicLink(link,outside);Reject(()=>PcvrWorkflow.ResolveInstallation(install,GameTarget.LinuxPcvr));File.Delete(link);
            }
            File.Delete(Path.Combine(version,"libavcodec.so.63"));
            Reject(()=>PcvrWorkflow.ResolveInstallation(install,GameTarget.LinuxPcvr));
            return Task.CompletedTask;
        });
        await test("Linux runtime discovery follows user and configured system manifest precedence",()=>
        {
            var home=Path.Combine(fixture,"runtime-home");var user=Path.Combine(home,".config");var system=Path.Combine(fixture,"runtime-system");
            Directory.CreateDirectory(Path.Combine(system,"openxr/1"));var manifest=Path.Combine(system,"openxr/1/active_runtime.json");File.WriteAllText(manifest,"{}");
            Check(PcvrWorkflow.FindLinuxRuntimeManifest(home,null,system)==manifest);
            Directory.CreateDirectory(Path.Combine(user,"openxr/1"));var overrideFile=Path.Combine(user,"openxr/1/active_runtime.x86_64.json");File.WriteAllText(overrideFile,"{}");
            Check(PcvrWorkflow.FindLinuxRuntimeManifest(home,null,system)==overrideFile);
            return Task.CompletedTask;
        });
        await test("PCVR requests cannot enter the Quest updater or an undefined build target",async()=>
        {
            using var log=new PrivateLog(); var workflow=new Workflows(settings,new CommandRunner(log),log);
            try { await workflow.Perform(ManagerAction.Update,new ActionOptions { Target=GameTarget.WindowsPcvr },default); throw new Exception("PCVR entered the Quest updater."); }
            catch(InvalidDataException error) { Check(error.Message.Contains("updater targets Quest")); }
            try { await workflow.Perform(ManagerAction.Update,new ActionOptions { Target=GameTarget.LinuxPcvr },default); throw new Exception("Linux PCVR entered Quest updater."); }
            catch(InvalidDataException error) { Check(error.Message.Contains("updater targets Quest")); }
            try { await workflow.Perform(ManagerAction.BuildAndInstall,new ActionOptions { Target=(GameTarget)99 },default); throw new Exception("Undefined target accepted."); }
            catch(InvalidDataException error) { Check(error.Message.Contains("valid game target")); }
        });
    }
    sealed class CrossVulkanRunner(string workingShader, string dlltoolPath) : ICommandRunner
    {
        public int DlltoolCalls { get; private set; }
        public string? CapturedDef { get; private set; }
        public Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null, bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            token.ThrowIfCancellationRequested();
            var full = Path.GetFullPath(executable);
            if (full == Path.GetFullPath(workingShader))
                return Task.FromResult(new CommandResult(0, "shaderc"));
            if (full == Path.GetFullPath(dlltoolPath))
            {
                DlltoolCalls++;
                var list = args.ToArray();
                var dIndex = Array.IndexOf(list, "-d");
                var lIndex = Array.IndexOf(list, "-l");
                if (dIndex >= 0 && dIndex + 1 < list.Length)
                    CapturedDef = File.ReadAllText(list[dIndex + 1]);
                if (lIndex >= 0 && lIndex + 1 < list.Length)
                    File.WriteAllText(list[lIndex + 1], "synthetic import lib");
                return Task.FromResult(new CommandResult(0, ""));
            }
            return Task.FromResult(new CommandResult(1, ""));
        }
    }
    sealed class ShaderProbeRunner : ICommandRunner
    {
        public HashSet<string> Working { get; } = new(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
        public Task<CommandResult> Run(string executable,IEnumerable<string> args,string? workingDirectory=null,bool showOutput=true,bool check=true,CancellationToken token=default,string? input=null)
        {
            token.ThrowIfCancellationRequested();
            return Task.FromResult(new CommandResult(Working.Contains(Path.GetFullPath(executable)) ? 0 : 1, "shaderc"));
        }
    }
    sealed class ProbeRunner : ICommandRunner
    {
        public bool MissingHeadset {get;init;}
        public List<string> Modes {get;}=[];
        public Task<CommandResult> Run(string executable,IEnumerable<string> args,string? workingDirectory=null,bool showOutput=true,bool check=true,CancellationToken token=default,string? input=null)
        {
            token.ThrowIfCancellationRequested(); var mode=args.Single(); Modes.Add(mode);
            return Task.FromResult(new CommandResult(MissingHeadset && mode=="--probe" ? 1 : 0,mode=="--probe" ? "system failed (OpenXR -35)" : "Vulkan multiview available"));
        }
    }
}
