using System.Runtime.InteropServices;

namespace LibertyManager;

internal sealed record WindowsDependencyToolchain(string Bash, string? NasmDirectory, bool PortableMsys2 = false, bool PortableNasm = false);

internal sealed class WindowsDependencyTools(ManagerSettings settings, ICommandRunner runner, PrivateLog log)
{
    internal const string Msys2Version = "20261120";
    internal const string Msys2Archive = "msys2-base-x86_64-" + Msys2Version + ".tar.xz";
    private const string Msys2Url = "https://github.com/msys2/msys2-installer/releases/download/2026-11-20/" + Msys2Archive;
    private const string Msys2Hash = "BD267F65E3656706D5E3B27D4F7D6C498E8EE3A54FCC3BE200B7079BFC01F74A";

    internal const string NasmVersion = "2.16.03";
    internal const string NasmArchive = "nasm-" + NasmVersion + "-win64.zip";
    private const string NasmUrl = "https://www.nasm.us/pub/nasm/releasebuilds/" + NasmVersion + "/win64/" + NasmArchive;
    private const string NasmHash = "3EE4782247BCB874378D02F7EAB4E294A84D3D15F3F6EE2DE2F47A46AA7226E6";

    private static readonly string[] RequiredMsysTools = ["bash.exe", "make.exe", "diff.exe", "curl.exe", "tar.exe", "sha256sum.exe"];

    internal const string Msys2InitCommand =
        "for p in /etc/post-install/01-devices.post /etc/post-install/03-mtab.post /etc/post-install/05-home-dir.post /etc/post-install/06-windows-files.post; do [ -e \"$p\" ] && . \"$p\"; done; " +
        "if [ ! -s /etc/pacman.d/gnupg/pubring.gpg ] && [ ! -s /etc/pacman.d/gnupg/pubring.kbx ]; then " +
        "rm -rf /etc/pacman.d/gnupg; " +
        "export GNUPGHOME=\"$(pacman-conf.exe gpgdir)\"; " +
        "/usr/bin/pacman-key --init && /usr/bin/pacman-key --populate msys2; " +
        "/usr/bin/gpgconf --kill all || true; " +
        "fi";

    internal string Msys2Cache => Paths.Child(settings.Workplace, ".tools/msys2-" + Msys2Version);
    internal string NasmCache => Paths.Child(settings.Workplace, ".tools/nasm-" + NasmVersion);
    internal string CachedMsysBash => Paths.Child(Msys2Cache, "msys64/usr/bin/bash.exe");
    internal string CachedNasm => Paths.Child(NasmCache, "nasm.exe");

    internal static bool IsCompleteMsysBash(string? bashPath)
    {
        if (string.IsNullOrWhiteSpace(bashPath) || !File.Exists(bashPath)) return false;
        var bin = Path.GetDirectoryName(Path.GetFullPath(bashPath));
        if (string.IsNullOrWhiteSpace(bin) || !Directory.Exists(bin)) return false;
        return RequiredMsysTools.All(tool => File.Exists(Path.Combine(bin, tool)));
    }

    internal static string? FindNasmDirectory(string? msysBash, string? cachedNasm, bool checkSystem = true)
    {
        if (!string.IsNullOrWhiteSpace(msysBash))
        {
            var bin = Path.GetDirectoryName(Path.GetFullPath(msysBash));
            var root = bin is null ? null : Directory.GetParent(bin)?.Parent?.FullName;
            foreach (var dir in new[]
            {
                bin,
                root is null ? null : Path.Combine(root, "mingw64", "bin"),
                root is null ? null : Path.Combine(root, "ucrt64", "bin"),
                root is null ? null : Path.Combine(root, "clang64", "bin")
            })
                if (dir is not null && File.Exists(Path.Combine(dir, "nasm.exe")))
                    return Path.GetFullPath(dir);
        }
        if (checkSystem && Paths.FindExecutable("nasm") is { } onPath)
            return Path.GetDirectoryName(Path.GetFullPath(onPath));
        if (!string.IsNullOrWhiteSpace(cachedNasm) && File.Exists(cachedNasm))
            return Path.GetDirectoryName(Path.GetFullPath(cachedNasm));
        return null;
    }

    private (string? Bash, bool Portable) FindExistingMsys2(bool checkSystem)
    {
        if (!string.IsNullOrWhiteSpace(settings.Bash) && IsCompleteMsysBash(settings.Bash))
            return (Path.GetFullPath(settings.Bash), false);
        if (checkSystem)
        {
            var defaultMsys = @"C:\msys64\usr\bin\bash.exe";
            if (IsCompleteMsysBash(defaultMsys))
                return (defaultMsys, false);
        }
        if (IsCompleteMsysBash(CachedMsysBash))
            return (CachedMsysBash, true);
        return (null, false);
    }

    private static string? FindWindowsTar()
    {
        var systemTar = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.System), "tar.exe");
        return File.Exists(systemTar) ? systemTar : Paths.FindExecutable("tar");
    }

    private void RequireDownload(string archive, bool needsTar)
    {
        if (RuntimeInformation.ProcessArchitecture != Architecture.X64)
            throw new PlatformNotSupportedException("Automatic desktop dependency builds support x64. Prepare dependencies manually for this architecture.");
        var cachedArchive = Paths.Child(settings.Workplace, ".downloads/" + archive);
        if (!settings.AllowToolDownloads && !File.Exists(cachedArchive))
            throw new IOException("MSYS2 (with make and diffutils) and NASM are required to build Windows desktop dependencies automatically, or enable pinned build-tool downloads in Settings.");
        if (needsTar && FindWindowsTar() is null)
            throw new IOException("Windows tar.exe is required to extract the portable MSYS2 toolchain. Install MSYS2 with make, diffutils and nasm, or build desktop dependencies manually.");
    }

    public bool Check(bool checkSystem = true)
    {
        var (bash, _) = FindExistingMsys2(checkSystem);
        var nasm = FindNasmDirectory(bash, CachedNasm, checkSystem);
        if (bash is null) RequireDownload(Msys2Archive, needsTar: true);
        if (nasm is null) RequireDownload(NasmArchive, needsTar: false);
        return bash is not null && nasm is not null;
    }

    public async Task<WindowsDependencyToolchain> Resolve(CancellationToken token, bool checkSystem = true)
    {
        token.ThrowIfCancellationRequested();
        var (bash, portableMsys2) = FindExistingMsys2(checkSystem);
        if (bash is null)
        {
            RequireDownload(Msys2Archive, needsTar: true);
            var tools = new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log);
            var archive = await tools.Download(Msys2Url, Msys2Archive, Msys2Hash, token);
            var stage = Paths.Child(settings.Workplace, ".tools/.msys2-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stage);
            try
            {
                log.Write($"Extracting portable MSYS2 {Msys2Version} for Windows dependency build...");
                await runner.Run(FindWindowsTar()!, ["-xJf", archive, "-C", stage], token: token);
                var stageBash = Paths.Child(stage, "msys64/usr/bin/bash.exe");
                if (!File.Exists(stageBash))
                    throw new InvalidDataException("Portable MSYS2 archive did not contain msys64/usr/bin/bash.exe.");
                log.Write("Initializing portable MSYS2 and installing make and diffutils...");
                await runner.Run(stageBash, ["-lc", Msys2InitCommand], showOutput: true, token: token);
                await runner.Run(stageBash, ["-lc", "pacman -Sy --noconfirm --needed make diffutils"], token: token);
                if (!IsCompleteMsysBash(stageBash))
                    throw new IOException("Portable MSYS2 setup did not produce make and diffutils. See the action log.");
                token.ThrowIfCancellationRequested();
                var previous = Paths.Child(settings.Workplace, ".tools/.msys2-prev-" + Guid.NewGuid().ToString("N"));
                if (Directory.Exists(Msys2Cache)) Directory.Move(Msys2Cache, previous);
                try
                {
                    Directory.Move(stage, Msys2Cache);
                    if (Directory.Exists(previous)) Directory.Delete(previous, recursive: true);
                }
                catch
                {
                    if (Directory.Exists(previous) && !Directory.Exists(Msys2Cache)) Directory.Move(previous, Msys2Cache);
                    throw;
                }
            }
            finally
            {
                if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true);
            }
            bash = CachedMsysBash;
            portableMsys2 = true;
            log.Write($"Using portable MSYS2 {Msys2Version} at {Msys2Cache}.");
        }
        else if (portableMsys2)
        {
            log.Write($"Using cached portable MSYS2 {Msys2Version} at {Msys2Cache}.");
        }

        var nasmDir = FindNasmDirectory(bash, CachedNasm, checkSystem);
        var portableNasm = nasmDir is not null && Paths.Within(NasmCache, nasmDir);
        if (nasmDir is null)
        {
            RequireDownload(NasmArchive, needsTar: false);
            var tools = new Toolchain(settings, runner as CommandRunner ?? new CommandRunner(log), log);
            var zip = await tools.Download(NasmUrl, NasmArchive, NasmHash, token);
            var stage = Paths.Child(settings.Workplace, ".tools/.nasm-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(stage);
            try
            {
                Toolchain.ExtractZip(zip, stage, token);
                var unpacked = Paths.Child(stage, "nasm-" + NasmVersion);
                if (!File.Exists(Paths.Child(unpacked, "nasm.exe")))
                    throw new InvalidDataException("Portable NASM archive did not contain nasm.exe.");
                token.ThrowIfCancellationRequested();
                var previous = Paths.Child(stage, "previous");
                if (Directory.Exists(NasmCache)) Directory.Move(NasmCache, previous);
                try { Directory.Move(unpacked, NasmCache); }
                catch
                {
                    if (Directory.Exists(previous) && !Directory.Exists(NasmCache)) Directory.Move(previous, NasmCache);
                    throw;
                }
            }
            finally
            {
                if (Directory.Exists(stage)) Directory.Delete(stage, recursive: true);
            }
            nasmDir = NasmCache;
            portableNasm = true;
            log.Write($"Using portable NASM {NasmVersion} at {NasmCache}.");
        }
        else if (portableNasm)
        {
            log.Write($"Using cached portable NASM {NasmVersion} at {NasmCache}.");
        }

        return new(bash, nasmDir, portableMsys2, portableNasm);
    }
}
