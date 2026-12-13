using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed partial class Workflows
{
    internal static void RequireUpstateApk(string path)
    {
        using var apk = System.IO.Compression.ZipFile.OpenRead(path);
        // The full Quest CMake build links the selector with Upstate support
        // and packages both engines. A bring-up APK only contains libertyvr.
        foreach (var name in new[] { "libertyvr", "libertyvr_classic", "libertyvr_upstate" })
            if (apk.GetEntry($"lib/arm64-v8a/lib{name}.so") is not { Length: > 0 })
                throw new InvalidDataException("The built Quest APK does not include Upstate Liberty runtime support.");
    }

    public static async Task Assemble(string repository, string re3, string destination, string git,
        ICommandRunner runner, PrivateLog log, CancellationToken token)
    {
        if (Directory.Exists(destination) || File.Exists(destination)) throw new IOException("Assembly destination already exists.");
        if (Paths.Within(re3, destination) || Paths.Within(destination, re3) || Paths.Within(repository, destination) || Paths.Within(destination, repository))
            throw new IOException("Assembly destination must be separate from source trees.");
        if (!File.Exists(Path.Combine(re3, "src/core/main.cpp"))) throw new IOException("The selected source is not a re3 tree.");
        Paths.CopyTree(re3, destination, token);
        // git apply --no-index applies directly to the private copy; no temporary Git metadata is needed.
        foreach (var patch in Directory.GetFiles(Path.Combine(repository, "patches"), "*.patch").Order(StringComparer.Ordinal))
        {
            log.Write("Applying " + Path.GetFileName(patch));
            await runner.Run(git, ["apply", "--no-index", "--whitespace=nowarn", Path.GetFullPath(patch)], destination, token: token);
        }
        Paths.CopyTree(Path.Combine(repository, "overlay"), destination, token);
        Paths.CopyTree(Path.Combine(repository, "librw"), Path.Combine(destination, "vendor/librw"), token);
        Directory.CreateDirectory(Path.Combine(destination,"src/xr"));
        File.WriteAllText(Path.Combine(destination,"src/xr/SourceIdentity.h"),
            "#pragma once\n#define LCVR_SOURCE_IDENTITY \""+BenchmarkReports.SourceIdentity(repository)+"\"\n");
        // Android requires a shell wrapper inside diagnostic APKs. Keep its source in the manager,
        // and generate it only in the private build product.
        var wrapper = Path.Combine(destination, "android/diagnostics/asan-wrap.sh");
        Directory.CreateDirectory(Path.GetDirectoryName(wrapper)!);
        File.WriteAllText(wrapper, AuxiliaryTools.Sources["overlay/android/diagnostics/asan-wrap.sh"]);
    }

    public static List<string> ValidateGameDirectory(string root)
    {
        if (!Directory.Exists(root)) throw new IOException("Choose your legally owned GTA III PC installation in Settings before copying game data.");
        Paths.NoLinks(root);
        string[] required = ["data", "TEXT", "anim", "models", "movies", "Audio"];
        string[] optional = ["mp3", "skins", "txd"];
        var known = required.Concat(optional).ToHashSet(StringComparer.OrdinalIgnoreCase);
        var directories = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
        foreach (var dir in Directory.GetDirectories(root))
        {
            var name = Path.GetFileName(dir);
            if (!known.Contains(name)) continue;
            if (!directories.TryAdd(name, dir))
                throw new IOException($"The game folder contains duplicate '{name}' directories with different casing. Merge or remove the duplicate folder and try again.");
        }
        if (required.Any(name => !directories.ContainsKey(name))) throw new IOException("The game folder must contain data, TEXT, anim, models, movies and Audio.");
        var audio = Directory.GetFiles(directories["Audio"]).Select(Path.GetFileName).ToHashSet(StringComparer.OrdinalIgnoreCase);
        if (!audio.Contains("sfx.raw") || !audio.Contains("sfx.sdt")) throw new IOException("Audio/sfx.RAW and sfx.SDT are required. Use a complete PC installation.");
        return required.Concat(optional.Where(directories.ContainsKey)).Select(n => directories[n]).ToList();
    }

    public static void PrepareWindowsData(string repository, string source, string destination, CancellationToken token)
    {
        Paths.RequireRepository(repository);
        var directories = ValidateGameDirectory(source);
        Paths.NoLinks(source); Paths.NoLinks(destination);
        if (Directory.Exists(destination) || File.Exists(destination)) throw new IOException("Windows data preparation requires a new destination.");
        if (Paths.Within(source, destination) || Paths.Within(destination, source) ||
            Paths.Within(repository, destination) || Paths.Within(destination, repository))
            throw new IOException("Windows game data must remain separate from source and repository directories.");
        Directory.CreateDirectory(destination);
        foreach (var directory in directories) Paths.CopyTree(directory, Path.Combine(destination, Path.GetFileName(directory)), token);
        RefreshWindowsPortFiles(repository,destination,token);
        // Marker is written last so an interrupted preparation cannot be launched as complete.
        File.WriteAllText(Path.Combine(destination, ".libertyvr-pcvr-data"), "Liberty City VR local Windows data v1\n");
    }

    internal static void RefreshVariantPortFiles(string repository, string variantDir, CancellationToken token)
    {
        var gamefiles = Path.Combine(repository, "overlay/gamefiles");
        CopyPortFilesIntoVariant(gamefiles, variantDir, token);
        token.ThrowIfCancellationRequested();
        var baseline = Paths.Child(repository, "overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
        if (File.Exists(baseline))
            CopyFileIfChanged(baseline, Paths.Child(variantDir, "vehicle_placements.bundled.ini"));
    }

    public static void RefreshWindowsPortFiles(string repository,string destination,CancellationToken token)
    {
        var gamefiles=Path.Combine(repository,"overlay/gamefiles");
        CopyTreeIfChanged(gamefiles,destination,token);
        var baseline=Paths.Child(repository,"overlay/android/app/src/main/assets/vehicle_placements.bundled.ini");
        var target=Paths.Child(destination,"vehicle_placements.bundled.ini");
        token.ThrowIfCancellationRequested();
        if (File.Exists(baseline))
            CopyFileIfChanged(baseline,target);

        // Also refresh and re-seal any already-installed managed variants only when
        // bundled port assets (such as models/vrhands) actually changed.
        var variantsRoot=Path.Combine(destination,"variants");
        if (!Directory.Exists(variantsRoot)) return;
        Paths.NoLinks(variantsRoot);
        foreach (var id in new[]{"pc","xbox"})
        {
            var variantDir=Path.Combine(variantsRoot,id);
            if (!Directory.Exists(variantDir)) continue;
            Paths.NoLinks(variantDir);
            if (!File.Exists(Path.Combine(variantDir,VariantInstaller.Marker)) ||
                !File.Exists(Path.Combine(variantDir,VariantInstaller.HashesFile)))
                continue;
            var changed = CopyPortFilesIntoVariant(gamefiles,variantDir,token);
            token.ThrowIfCancellationRequested();
            if (File.Exists(baseline))
                changed |= CopyFileIfChanged(baseline,Paths.Child(variantDir,"vehicle_placements.bundled.ini"));
            if (changed) VariantInstaller.Seal(variantDir,id);
        }
    }

    private static bool CopyFileIfChanged(string source, string target)
    {
        if (File.Exists(target) && new FileInfo(source).Length == new FileInfo(target).Length &&
            Digests.Sha256(source).Equals(Digests.Sha256(target), StringComparison.OrdinalIgnoreCase))
            return false;
        Directory.CreateDirectory(Path.GetDirectoryName(target)!);
        File.Copy(source, target, true);
        return true;
    }

    private static void CopyTreeIfChanged(string source, string destination, CancellationToken token)
    {
        Paths.NoLinks(source);
        Paths.NoLinks(destination);
        Directory.CreateDirectory(destination);
        foreach (var entry in Directory.EnumerateFileSystemEntries(source))
        {
            token.ThrowIfCancellationRequested();
            if (Path.GetFileName(entry) == ".git") continue;
            NoLinksEntry(entry);
            var target = Path.Combine(destination, Path.GetFileName(entry));
            NoLinksEntry(target);
            if (Directory.Exists(entry)) CopyTreeIfChanged(entry, target, token);
            else CopyFileIfChanged(entry, target);
        }
        static void NoLinksEntry(string path) => Paths.NoLinks(path);
    }

    private static bool CopyPortFilesIntoVariant(string sourceRoot,string variantRoot,CancellationToken token)
    {
        var changed = false;
        foreach (var source in OriginalXboxModels.SafeFiles(sourceRoot))
        {
            token.ThrowIfCancellationRequested();
            var relative=Path.GetRelativePath(sourceRoot,source).Replace('\\','/');
            var lower=relative.ToLowerInvariant();
            var lowerTarget=Paths.Child(variantRoot,lower);
            var target=File.Exists(lowerTarget)?lowerTarget:Paths.Child(variantRoot,relative);
            changed |= CopyFileIfChanged(source,target);
        }
        return changed;
    }

    public static async Task PushGameTree(QuestDevice device, string source, string relative, CancellationToken token, bool convertedRadio = false)
    {
        Paths.NoLinks(source);
        await device.Run(["shell", "content", "call", "--uri", QuestDevice.SaveUri, "--method", "mkdir", "--arg", QuestDevice.Quote(relative)], token);
        foreach (var directory in Directory.GetDirectories(source))
            await PushGameTree(device, directory, relative + "/" + Path.GetFileName(directory), token, convertedRadio);
        foreach (var file in Directory.GetFiles(source))
        {
            Paths.NoLinks(file);
            var radio = relative.Equals("Audio", StringComparison.OrdinalIgnoreCase);
            if (radio && (RadioStations.IsStation(file, ".m4a") || (convertedRadio && RadioStations.IsStation(file, ".wav")))) continue;
            var remote = QuestDevice.GameData + "/" + relative + "/" + Path.GetFileName(file);
            await device.Push(file, remote, token);
            if (radio && !convertedRadio && RadioStations.IsStation(file, ".wav"))
                await device.Shell("rm -f " + QuestDevice.Quote(RadioStations.CompressedPath(remote)), token);
        }
    }

    public static readonly string[] PortText = ["american.gxt", "english.gxt", "french.gxt", "german.gxt", "italian.gxt", "JAPANESE.gxt", "polish.gxt", "russian.gxt", "spanish.gxt"];
    public static readonly string[] PortModels = ["fonts_j.txd", "fonts_p.txd", "fonts_r.txd", "frontend_ds3.txd", "frontend_ds4.txd", "frontend_nsw.txd", "frontend_x360.txd", "frontend_xone.txd", "generic.txd", "menu.txd", "nswbtns.txd", "particle.txd", "ps3btns.txd", "x360btns.txd"];
    public static IEnumerable<string> PortAssets(bool includeHands) => PortText.Select(n => "TEXT/" + n).Concat(PortModels.Select(n => "models/" + n))
        .Concat(includeHands ? new[] { "BigHandLeft.uxrh", "BigHandRight.uxrh", "BigHandsAlbedo.png" }.Select(n => "models/vrhands/" + n) : []);

    private static async Task CopyPortAssets(QuestDevice device, string source, bool includeHands, CancellationToken token)
    {
        var assets = PortAssets(includeHands).ToArray();
        foreach (var relative in assets)
            if (!File.Exists(Paths.Child(source, relative))) throw new IOException("Required bundled asset is missing: " + relative);
        foreach (var relative in assets)
        {
            var remote = QuestDevice.GameData + "/" + relative;
            await device.Shell("mkdir -p " + QuestDevice.Quote(remote[..remote.LastIndexOf('/')]), token);
            await device.Push(Path.Combine(source, relative), remote, token);
        }
    }

    public static string FormatAdbInstallError(string output)
    {
        if (output.Contains("INSTALL_FAILED_UPDATE_INCOMPATIBLE", StringComparison.Ordinal))
            return "This build uses a different signing key from the installed game. Use the original key to keep your game data and saves.";
        if (output.Contains("INSTALL_FAILED_VERSION_DOWNGRADE", StringComparison.Ordinal))
            return "A newer game version is installed. Open Setup from a source kit at least as recent as that version.";
        if (output.Contains("INSTALL_FAILED_INSUFFICIENT_STORAGE", StringComparison.Ordinal))
            return "Free some storage on your headset and try again.";
        var match = Regex.Match(output, @"\b(INSTALL_(?:FAILED|PARSE_FAILED)_[A-Z0-9_]+)\b");
        return match.Success
            ? $"The headset did not accept the application ({match.Groups[1].Value})."
            : "The headset did not accept the application.";
    }

    public static int ReadVersion(string source)
    {
        var matches = Regex.Matches(source, @"(?m)^\s*(?:VERSION_CODE|versionCode)\s*=\s*(\d+)\s*$");
        if (matches.Count != 1 || !int.TryParse(matches[0].Groups[1].Value, out var version)) throw new InvalidDataException("Cannot read a unique numeric versionCode.");
        return version;
    }

    public static (int VersionCode, string VersionName) TryReadSourceKitVersion(string repository)
    {
        try
        {
            var versionFile = Path.Combine(repository, "overlay", "VERSION");
            var gradleFile = Path.Combine(repository, "overlay", "android", "app", "build.gradle.kts");
            var text = File.Exists(versionFile) ? File.ReadAllText(versionFile)
                : File.Exists(gradleFile) ? File.ReadAllText(gradleFile) : "";
            if (string.IsNullOrWhiteSpace(text)) return (0, "");
            var code = ReadVersion(text);
            var nameMatch = Regex.Match(text, @"(?m)^\s*(?:VERSION_NAME|versionName)\s*=\s*""?([^""\r\n]+)""?\s*$");
            var name = nameMatch.Success ? nameMatch.Groups[1].Value.Trim() : ReleaseInstallers.DefaultReleaseTag(repository).TrimStart('v', 'V');
            return (code, name);
        }
        catch (Exception)
        {
            return (0, "");
        }
    }

    public static void EnsureNoDowngrade(int sourceVersionCode, string sourceVersionName, InstalledApkVersion? installed, string headsetModel)
    {
        if (installed is null || sourceVersionCode <= 0 || sourceVersionCode >= installed.VersionCode)
            return;
        var srcDisplay = string.IsNullOrWhiteSpace(sourceVersionName) ? sourceVersionCode.ToString() : sourceVersionName.TrimStart('v', 'V');
        var instDisplay = installed.VersionName.TrimStart('v', 'V');
        throw new IOException(
            $"Cannot install Liberty City VR {srcDisplay} (code {sourceVersionCode}) over newer installed version {instDisplay} (code {installed.VersionCode}) on personal {headsetModel} device. " +
            $"Android blocks APK downgrades without uninstalling (which would erase saves). Update your repository to {instDisplay} or newer first.");
    }
}
