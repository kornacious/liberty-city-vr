using System.Diagnostics;
using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed class PcvrTriPack(ManagerSettings settings, ICommandRunner runner, PrivateLog log)
{
    public const string Id = "tri-pack-iii";
    public const string Page = "https://libertycity.net/files/gta-3/38239-gta3-hd-vehicles-tri-pack-iii.html";
    private const string DownloadUrl = "https://libertycity.ru/index.php?do=files&op=showfile&v2=0&lid=38239";
    private const string FileName = "GTA3HDVEHICLES-Tri-Pack-III.rar";
    private const string ArchiveHash = "A1640CD9EAB70EB937A4BB1E00CD874375BD5064F0189B5C410BC5F4F2663BBF";
    private const int ArchiveLength = 150427114;
    private const string InventoryVersion = "LCVR_TRI_PACK_PC_16";
    private const string InstallDefaults = ".install-defaults";
    private const string Capability = "tri-pack-iii/1";

    public static void OpenPage() =>
        Process.Start(new ProcessStartInfo(Page) { UseShellExecute = true })?.Dispose();

    internal static void RequireTarget(GameTarget target)
    {
        if (target != GameTarget.WindowsPcvr || !OperatingSystem.IsWindows())
            throw new PlatformNotSupportedException("Tri-Pack III requires Windows PCVR with PC Classic game data.");
    }

    internal static void RequireClassic(string data)
    {
        PcvrWorkflow.ValidatePreparedData(data);
        VariantInstaller.Validate(Paths.Child(data, "variants/pc"), "pc", allowAdditionalFiles: true);
    }

    internal static void RequireEngine(PcvrPaths paths)
    {
        var portable = File.Exists(Paths.Child(paths.Install, ".portable-pcvr"));
        var app = portable ? paths.Install : PcvrWorkflow.ResolveInstallation(paths.Install, paths.Target);
        RequireEngineAt(app);
    }

    internal static void RequireEngineAt(string app)
    {
        var marker = Paths.Child(app, PcvrMods.Capabilities);
        if (!File.Exists(marker) || !File.ReadLines(marker).Contains(Capability, StringComparer.Ordinal))
            throw new IOException("Install a Windows PCVR build with Tri-Pack III support first.");
    }

    private static string? Inventory(string directory)
    {
        var path = Paths.Child(directory, "inventory.txt");
        return File.Exists(path) ? File.ReadLines(path).FirstOrDefault() : null;
    }

    internal static bool IsInstalled(string data) =>
        Inventory(Paths.Child(data, "mods/" + Id)) == InventoryVersion;

    private static readonly string[] ExpectedInventoryFiles =
    [
        "models/tripack.img", "models/tripack.dir",
        "data/default.dat", "data/default.ide", "models/generic/triwheels.dff", "models/generic/triwheels.txd",
        "models/tripack-beta.dir", "data/carcols-beta.dat", "models/coll/vehicles.col", "data/carcols.dat",
        "models/hud.txd", "models/tripack-radar.img", "models/tripack-radar.dir",
        "models/generic/weapons.dff", "models/generic/weapons.txd",
        "data/handling-tripack.cfg", "data/carcols-tripack.dat", "data/carcols-tripack-beta.dat", "models/coll/vehicles-tripack.col",
        "models/tripack-patriot-1.img", "models/tripack-patriot-1.dir",
        "models/tripack-patriot-2.img", "models/tripack-patriot-2.dir",
        "models/tripack-patriot-3.img", "models/tripack-patriot-3.dir",
        "models/tripack-patriot-4.img", "models/tripack-patriot-4.dir",
        "models/tripack-patriot-5.img", "models/tripack-patriot-5.dir",
        "models/tripack-cuban-1.img", "models/tripack-cuban-1.dir",
        "models/fonts.txd", "models/particle.txd", "data/particle.cfg",
        "models/tripack-claude.img", "models/tripack-claude.dir"
    ];

    internal static bool ValidateInstalled(string data)
    {
        try
        {
            var package = Paths.Child(data, "mods/" + Id);
            var pc = Paths.Child(data, "variants/pc");
            if (!Directory.Exists(package) || !Directory.Exists(pc)) return false;
            Paths.NoLinks(package);
            Paths.NoLinks(pc);
            var inventory = Paths.Child(package, "inventory.txt");
            if (!File.Exists(inventory) || new FileInfo(inventory).Length > 8192) return false;
            var lines = File.ReadAllLines(inventory);
            string[] baseFiles = ["data/default.dat", "data/default.ide", "models/gta3.dir"];
            if (lines.Length != 1 + baseFiles.Length + ExpectedInventoryFiles.Length || lines[0] != InventoryVersion)
                return false;
            var index = 1;
            foreach (var rel in baseFiles)
            {
                var file = Paths.Child(pc, rel);
                if (!File.Exists(file) || !Digests.Sha256(file).Equals(lines[index++], StringComparison.OrdinalIgnoreCase))
                    return false;
            }
            foreach (var rel in ExpectedInventoryFiles)
            {
                var file = Paths.Child(package, rel);
                if (!File.Exists(file) || !Digests.Sha256(file).Equals(lines[index++], StringComparison.OrdinalIgnoreCase))
                    return false;
            }
            return true;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
        {
            return false;
        }
    }

    internal bool CheckArchive(string? source)
    {
        if (LocalArchive(source) is { } archive)
        {
            VerifyArchive(archive);
            return true;
        }
        if (!settings.AllowToolDownloads)
            throw new IOException("Choose the Tri-Pack III RAR or allow verified downloads in Settings or Setup help.");
        return false;
    }

    private static string? LocalArchive(string? source)
    {
        if (string.IsNullOrWhiteSpace(source) ||
            Uri.TryCreate(source, UriKind.Absolute, out var uri) && uri.Scheme == Uri.UriSchemeHttps)
            return null;
        if (!Path.IsPathFullyQualified(source) || !Path.GetExtension(source).Equals(".rar", StringComparison.OrdinalIgnoreCase))
            throw new IOException("Choose a local Tri-Pack III .rar file or enter a direct HTTPS archive link.");
        Paths.NoLinks(source);
        return source;
    }

    private static void VerifyArchive(string archive)
    {
        if (!File.Exists(archive) || new FileInfo(archive).Length != ArchiveLength ||
            !Digests.Sha256(archive).Equals(ArchiveHash, StringComparison.OrdinalIgnoreCase))
            throw new InvalidDataException("The archive must match the verified Tri-Pack III v1.0 RAR. Use Open download page to get the supported file.");
    }

    internal async Task<(string Python, string SevenZip)> CheckTools(CancellationToken token)
    {
        var localPython = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Python/bin/python.exe");
        var python = string.IsNullOrWhiteSpace(settings.Python)
            ? new[] { localPython, "python3", "python" }.Select(Paths.FindExecutable)
                .FirstOrDefault(path => path is not null && !path.Contains("WindowsApps", StringComparison.OrdinalIgnoreCase))
            : Paths.FindExecutable(settings.Python);
        if (python is null || (await runner.Run(python, ["-I", "-c", "import sys; sys.exit(sys.version_info < (3, 11))"],
                check: false, showOutput: false, token: token)).ExitCode != 0)
            throw new IOException("Install Python 3.11 or newer or select its executable in Settings or Setup help.");
        var isBundled7za = !string.IsNullOrWhiteSpace(settings.SevenZip) &&
            Path.GetFileName(settings.SevenZip).Equals("7za.exe", StringComparison.OrdinalIgnoreCase) &&
            !string.IsNullOrWhiteSpace(settings.Workplace) &&
            Paths.Within(settings.Workplace, Path.GetFullPath(settings.SevenZip));
        var sevenZip = (string.IsNullOrWhiteSpace(settings.SevenZip) || isBundled7za)
            ? new[]
                {
                    Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "7-Zip/7z.exe"),
                    Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "7-Zip/7z.exe"),
                    "7z", "7zz"
                }
                .Select(Paths.FindExecutable).FirstOrDefault(path => path is not null)
            : Paths.FindExecutable(settings.SevenZip);
        if (sevenZip is null)
            throw new IOException("Install full 7-Zip with RAR support (7z.exe) or select its executable in Settings.");
        var formats = await runner.Run(sevenZip, ["i"], showOutput: false, token: token);
        if (!Regex.IsMatch(formats.StandardOutput, @"(?m)^\s*\d+ +\S+ +Rar +rar\b"))
            throw new IOException("The selected 7-Zip cannot open RAR archives. Select the full 7z.exe in Settings or Setup help.");
        return (python, sevenZip);
    }

    private async Task DownloadArchive(string url, string path, CancellationToken token)
    {
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(TimeSpan.FromMinutes(15));
        using var client = new HttpClient();
        try
        {
            using var response = await client.GetAsync(url, HttpCompletionOption.ResponseHeadersRead, timeout.Token);
            response.EnsureSuccessStatusCode();
            if (response.RequestMessage?.RequestUri?.Scheme != Uri.UriSchemeHttps ||
                response.Content.Headers.ContentType?.MediaType is "text/html" or "application/json" ||
                response.Content.Headers.ContentLength is long length && length != ArchiveLength)
                throw new InvalidDataException("The source returned a page or a different file.");
            await using var input = await response.Content.ReadAsStreamAsync(timeout.Token);
            await using var output = File.Create(path);
            var buffer = new byte[1024 * 1024];
            var total = 0L;
            var nextProgress = 16 * 1024 * 1024L;
            for (int count; (count = await input.ReadAsync(buffer, timeout.Token)) != 0;)
            {
                total += count;
                if (total > ArchiveLength) throw new InvalidDataException("The download exceeded the expected archive size.");
                await output.WriteAsync(buffer.AsMemory(0, count), timeout.Token);
                if (total < nextProgress) continue;
                log.Write($"Tri-Pack III download: {total / 1048576} of {ArchiveLength / 1048576} MiB.");
                nextProgress += 16 * 1024 * 1024L;
            }
        }
        catch (Exception error) when (!token.IsCancellationRequested &&
            error is HttpRequestException or IOException or InvalidDataException or OperationCanceledException)
        {
            throw new IOException("Direct Tri-Pack III download failed. Use Open download page, download the RAR in your browser, then choose the file.", error);
        }
        VerifyArchive(path);
    }

    internal Task Install(PcvrPaths paths, string? source, bool validateOnly, CancellationToken token) =>
        Install(paths, source, validateOnly, token, forceReinstall: false);

    internal async Task Install(PcvrPaths paths, string? source, bool validateOnly, CancellationToken token, bool forceReinstall)
    {
        RequireTarget(paths.Target);
        RequireClassic(paths.Data);
        if (!validateOnly) { RequireEngine(paths); PcvrMods.RequireStopped(); }
        if (!validateOnly && !forceReinstall && ValidateInstalled(paths.Data))
        {
            log.Write("Verified Tri-Pack III is already installed and up to date; skipping reinstall.");
            return;
        }
        var archive = LocalArchive(source);
        if (archive is null && !settings.AllowToolDownloads)
            throw new IOException("Choose the Tri-Pack III RAR or allow verified downloads.");
        if (archive is not null) VerifyArchive(archive);
        var (python, sevenZip) = await CheckTools(token);

        var mods = Paths.Child(paths.Data, "mods");
        Directory.CreateDirectory(mods);
        var target = Paths.Child(mods, Id);
        var job = Paths.Child(mods, ".tri-pack-preparing-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(job);
        try
        {
            if (archive is null)
            {
                archive = Paths.Child(job, FileName);
                log.Write("Downloading and verifying the Tri-Pack III RAR.");
                await DownloadArchive(string.IsNullOrWhiteSpace(source) ? DownloadUrl : source, archive, token);
            }
            var script = Paths.Child(job, "prepare.py");
            using (var resource = typeof(PcvrTriPack).Assembly.GetManifestResourceStream("LibertyManager.PrepareTriPack.py")
                ?? throw new IOException("The Tri-Pack III preparer is missing from this tool."))
            using (var file = File.Create(script))
                await resource.CopyToAsync(file, token);
            var prepared = Paths.Child(job, "prepared");
            await runner.Run(python, ["-I", script, "--archive", archive, "--data", paths.Data, "--seven-zip", sevenZip,
                "--output", prepared], workingDirectory: job, token: token);
            if (Inventory(prepared) != InventoryVersion) throw new IOException("Tri-Pack III preparation did not produce the expected package.");
            token.ThrowIfCancellationRequested();
            if (validateOnly) { log.Write("The Tri-Pack III archive and PC Classic data were verified."); return; }

            using var installLock = new FileStream(Paths.Child(mods, ".tri-pack-install.lock"), FileMode.OpenOrCreate, FileAccess.ReadWrite, FileShare.None);
            PcvrMods.RequireStopped();
            token.ThrowIfCancellationRequested();
            var hadPackage = Directory.Exists(target);
            if (hadPackage)
            {
                if (!Regex.IsMatch(Inventory(target) ?? "", @"^LCVR_TRI_PACK_PC_(?:[1-9]|1[0-6])$"))
                    throw new IOException("The existing Tri-Pack folder does not contain a recognized inventory.");
                _ = OriginalXboxModels.SafeFiles(target).ToArray();
            }
            if (!hadPackage || File.Exists(Paths.Child(target, InstallDefaults)))
                File.WriteAllText(Paths.Child(prepared, InstallDefaults), "");
            var backup = job + "-previous";
            if (hadPackage) Directory.Move(target, backup);
            try { Directory.Move(prepared, target); }
            catch
            {
                if (hadPackage) Directory.Move(backup, target);
                throw;
            }
            if (hadPackage)
            {
                try { Directory.Delete(backup, recursive: true); }
                catch (IOException error) { log.Write("The previous Tri-Pack III package was retained at " + backup + ". " + error.Message); }
                catch (UnauthorizedAccessException error) { log.Write("The previous Tri-Pack III package was retained at " + backup + ". " + error.Message); }
            }
            log.Write("Tri-Pack III installed. Select Asset Source: PC and use Appearance → Tri-Pack III to adjust its settings.");
        }
        finally { Directory.Delete(job, recursive: true); }
    }
}
