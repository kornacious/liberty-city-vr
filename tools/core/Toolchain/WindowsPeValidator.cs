using System.Reflection.PortableExecutable;
using System.Text;

namespace LibertyManager;

internal static class WindowsPeValidator
{
    private static readonly HashSet<string> StandardSystemDlls = new(StringComparer.OrdinalIgnoreCase)
    {
        "advapi32.dll", "avrt.dll", "bcrypt.dll", "cfgmgr32.dll", "comctl32.dll", "comdlg32.dll",
        "credui.dll", "crypt32.dll", "cryptsp.dll", "d3d9.dll", "d3d11.dll", "d3d12.dll",
        "dbghelp.dll", "dinput8.dll", "dnsapi.dll", "dsound.dll", "dwmapi.dll", "dxgi.dll",
        "gdi32.dll", "gdiplus.dll", "hid.dll", "imagehlp.dll", "imm32.dll", "iphlpapi.dll",
        "kernel32.dll", "kernelbase.dll", "ksuser.dll", "mfplat.dll", "mmdevapi.dll", "mpr.dll",
        "msvcrt.dll", "mswsock.dll", "ncrypt.dll", "netapi32.dll", "ntdll.dll", "ole32.dll",
        "oleacc.dll", "oleaut32.dll", "opengl32.dll", "powrprof.dll", "propsys.dll", "psapi.dll",
        "rpcrt4.dll", "secur32.dll", "setupapi.dll", "shcore.dll", "shell32.dll", "shlwapi.dll",
        "ucrtbase.dll", "user32.dll", "userenv.dll", "uxtheme.dll", "version.dll", "vulkan-1.dll",
        "wer.dll", "winhttp.dll", "winmm.dll", "winspool.drv", "wintrust.dll", "ws2_32.dll",
        "wtsapi32.dll", "xinput1_3.dll", "xinput1_4.dll", "xinput9_1_0.dll"
    };

    internal static bool IsStandardSystemDll(string dllName)
    {
        if (string.IsNullOrWhiteSpace(dllName)) return false;
        if (StandardSystemDlls.Contains(dllName)) return true;
        return (dllName.StartsWith("api-ms-win-", StringComparison.OrdinalIgnoreCase) ||
                dllName.StartsWith("ext-ms-win-", StringComparison.OrdinalIgnoreCase)) &&
               dllName.EndsWith(".dll", StringComparison.OrdinalIgnoreCase);
    }

    internal static IReadOnlyList<string> InspectPe64Imports(string path, bool expectDll)
    {
        Paths.NoLinks(path);
        if (!File.Exists(path))
            throw new IOException("Expected Windows x64 binary was not found: " + path);
        try
        {
            using var stream = File.OpenRead(path);
            using var pe = new PEReader(stream);
            var headers = pe.PEHeaders;
            if (headers.CoffHeader.Machine != Machine.Amd64 ||
                headers.PEHeader is not { Magic: PEMagic.PE32Plus } peHeader)
                throw new IOException("Binary is not a valid Windows x64 (PE32+/AMD64) image: " + Path.GetFileName(path));
            if (expectDll && !headers.IsDll)
                throw new IOException("Expected a Windows x64 DLL but found an executable: " + Path.GetFileName(path));
            if (!expectDll && headers.IsDll)
                throw new IOException("Expected a Windows x64 executable but found a DLL: " + Path.GetFileName(path));

            var imports = new List<string>();
            var importDir = peHeader.ImportTableDirectory;
            if (importDir.RelativeVirtualAddress != 0 && importDir.Size > 0)
            {
                var table = pe.GetSectionData(importDir.RelativeVirtualAddress);
                var reader = table.GetReader();
                while (reader.RemainingBytes >= 20)
                {
                    var originalFirstThunk = reader.ReadUInt32();
                    var timeDateStamp = reader.ReadUInt32();
                    var forwarderChain = reader.ReadUInt32();
                    var nameRva = reader.ReadInt32();
                    var firstThunk = reader.ReadUInt32();
                    if (originalFirstThunk == 0 && timeDateStamp == 0 && forwarderChain == 0 && nameRva == 0 && firstThunk == 0)
                        break;
                    if (nameRva <= 0) continue;
                    var name = ReadAsciiZ(pe, nameRva);
                    if (!string.IsNullOrEmpty(name))
                        imports.Add(name);
                }
            }
            return imports;
        }
        catch (BadImageFormatException)
        {
            throw new IOException("Binary is not a valid Windows x64 PE image: " + Path.GetFileName(path));
        }
    }

    private static string ReadAsciiZ(PEReader pe, int rva)
    {
        var data = pe.GetSectionData(rva);
        var reader = data.GetReader();
        var bytes = new List<byte>(32);
        while (reader.RemainingBytes > 0 && bytes.Count < 260)
        {
            var value = reader.ReadByte();
            if (value == 0) break;
            bytes.Add(value);
        }
        return Encoding.ASCII.GetString(bytes.ToArray());
    }

    internal static void ValidateStandaloneExecutable(string path, string toolLabel)
    {
        var imports = InspectPe64Imports(path, expectDll: false);
        var disallowed = imports.Where(dll => !IsStandardSystemDll(dll)).Distinct(StringComparer.OrdinalIgnoreCase).ToArray();
        if (disallowed.Length > 0)
            throw new IOException($"{toolLabel} must be a standalone Windows x64 binary without companion DLLs (unexpected imports: {string.Join(", ", disallowed)}): {path}");
    }

    internal static void ValidatePortableAppDirectory(string appDirectory)
    {
        Paths.NoLinks(appDirectory);
        var bundledDlls = Directory.EnumerateFiles(appDirectory, "*.dll", SearchOption.TopDirectoryOnly)
            .Select(Path.GetFileName)
            .Where(name => !string.IsNullOrWhiteSpace(name))
            .ToHashSet(StringComparer.OrdinalIgnoreCase)!;

        void CheckImage(string fileName, bool expectDll)
        {
            var fullPath = Paths.Child(appDirectory, fileName);
            var imports = InspectPe64Imports(fullPath, expectDll);
            var missing = imports
                .Where(dll => !IsStandardSystemDll(dll) && !bundledDlls.Contains(dll))
                .Distinct(StringComparer.OrdinalIgnoreCase)
                .ToArray();
            if (missing.Length > 0)
                throw new IOException($"Packaged Windows x64 binary {fileName} imports unbundled DLL(s): {string.Join(", ", missing)}.");
        }

        CheckImage("libertyvr-game.exe", expectDll: false);
        foreach (var optionalExe in new[] { "libertyvr-flat-client.exe", "libertyvr-server.exe" })
            if (File.Exists(Paths.Child(appDirectory, optionalExe)))
                CheckImage(optionalExe, expectDll: false);
        foreach (var dll in new[]
        {
            "libertyvr-common.dll",
            "libertyvr-engine-classic.dll",
            "libertyvr-engine-upstate.dll",
            "openxr_loader.dll",
            "SDL3.dll",
            "avformat-63.dll",
            "avcodec-63.dll",
            "avutil-61.dll",
            "swresample-7.dll"
        })
            CheckImage(dll, expectDll: true);
    }
}
