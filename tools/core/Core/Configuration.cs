using System.Text.Json;

namespace LibertyManager;

public sealed record ManagerSettings
{
    public int Version { get; init; } = 1;
    public string Repository { get; set; } = FindRepository();
    public string Workplace { get; set; } = DefaultWorkplace(OperatingSystem.IsWindows());
    public string AndroidSdk { get; set; } = Environment.GetEnvironmentVariable("ANDROID_HOME") ?? Environment.GetEnvironmentVariable("ANDROID_SDK_ROOT") ?? "";
    public string JavaHome { get; set; } = Environment.GetEnvironmentVariable("JAVA_HOME") ?? "";
    public string GameDirectory { get; set; } = "";
    public string XboxIsoPath { get; set; } = "";
    public string Adb { get; set; } = "";
    public string Ffprobe { get; set; } = "ffprobe";
    public string Ffmpeg { get; set; } = "ffmpeg";
    public string AstcEncoder { get; set; } = "";
    public string CMake { get; set; } = "";
    public string Python { get; set; } = "";
    public string PowerShell { get; set; } = "";
    public string Bash { get; set; } = "";
    public string SevenZip { get; set; } = "";
    public string VulkanSdk { get; set; } = Environment.GetEnvironmentVariable("VULKAN_SDK") ?? "";
    public string PcvrShaderCompiler { get; set; } = "";
    public string PcvrOpenXrSource { get; set; } = "";
    public string PcvrInstallDirectory { get; set; } = "";
    public string PcvrDataDirectory { get; set; } = "";
    public string PcvrUserDirectory { get; set; } = "";
    public string SaveSyncDirectory { get; set; } = "";
    public string PcvrDependencyPrefix { get; set; } = "";
    public string LinuxPcvrDependencyPrefix { get; set; } = "";
    public string LinuxPcvrOpenXrSource { get; set; } = "";
    public string LinuxPcvrInstallDirectory { get; set; } = "";
    public string LinuxPcvrDataDirectory { get; set; } = "";
    public string LinuxPcvrUserDirectory { get; set; } = "";
    public bool AllowToolDownloads { get; set; } = true;
    public UpdateChannel UpdateChannel { get; set; } = UpdateChannel.TaggedReleases;
    public bool AutoCheckUpdates { get; set; } = true;
    public bool NotifyOnBuildComplete { get; set; } = true;
    public bool PlaySoundOnBuildComplete { get; set; } = true;
    public string SelectedPcvrVersion { get; set; } = "";
    public GameTarget LauncherTarget { get; set; } = PcvrWorkflow.HostTarget;
    public bool PendingPostUpdateBuild { get; set; }
    public Dictionary<ManagerAction, ActionOptions> Actions { get; set; } = [];
    public static string DefaultWorkplace(bool windows) => windows ? @"C:\LCVRBuild" : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), "LCVRBuild");
    public static string ConfigurationDirectory => OperatingSystem.IsWindows()
        ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "LibertyCityVR")
        : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".liberty-city-vr");

    public static string FindRepository()
    {
        foreach (var start in new[] { Environment.CurrentDirectory, AppContext.BaseDirectory })
            for (var dir = new DirectoryInfo(start); dir is not null; dir = dir.Parent)
                if (File.Exists(Path.Combine(dir.FullName, "overlay", "android", "app", "build.gradle.kts"))) return dir.FullName;
        return Environment.CurrentDirectory;
    }

    public void Validate(bool requireRepository = true)
    {
        if (Version != 1) throw new InvalidDataException("This settings version is not supported.");
        if (requireRepository)
            Paths.RequireRepository(Repository);
        if (string.IsNullOrWhiteSpace(Workplace) || !Path.IsPathFullyQualified(Workplace))
            throw new InvalidDataException("Choose an absolute workplace path.");
        if ((requireRepository || Paths.IsRepository(Repository)) &&
            (Paths.Within(Repository, Workplace) || Paths.Within(Workplace, Repository)))
            throw new InvalidDataException("Keep the workplace separate from the source repository.");
    }
}

public sealed class SettingsStore(string? directory = null)
{
    public string DirectoryPath { get; } = directory ?? Environment.GetEnvironmentVariable("LCVR_SETTINGS_DIR") ?? ManagerSettings.ConfigurationDirectory;
    public string FilePath => Path.Combine(DirectoryPath, "settings.json");
    public ManagerSettings Load()
    {
        var loaded = File.Exists(FilePath)
            ? JsonSerializer.Deserialize<ManagerSettings>(File.ReadAllText(FilePath)) ?? throw new InvalidDataException("Settings file is empty.")
            : new();
        // Migrate legacy Xbox ISO location from BuildAndInstall options into top-level Game Assets setting.
        if (string.IsNullOrWhiteSpace(loaded.XboxIsoPath) &&
            loaded.Actions.TryGetValue(ManagerAction.BuildAndInstall, out var buildOpts) &&
            !string.IsNullOrWhiteSpace(buildOpts.XboxIsoPath))
        {
            loaded.XboxIsoPath = buildOpts.XboxIsoPath;
        }
        return loaded;
    }

    public void Save(ManagerSettings settings, bool requireRepository = true)
    {
        settings.Validate(requireRepository);
        Directory.CreateDirectory(DirectoryPath);
        var temp = Path.Combine(DirectoryPath, $".settings-{Guid.NewGuid():N}");
        try
        {
            File.WriteAllText(temp, JsonSerializer.Serialize(settings, new JsonSerializerOptions { WriteIndented = true }));
            if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(temp, UnixFileMode.UserRead | UnixFileMode.UserWrite);
            File.Move(temp, FilePath, true);
        }
        finally { if (File.Exists(temp)) File.Delete(temp); }
    }
}

public enum ManagerAction { BuildAndInstall, BuildVehicleEditor, ManageMusic, InstallModernModels, RepairGameFiles, Update, TransferSave, ManageMods, LaunchPcvr = 10, DiagnosePcvr = 11, LaunchRenderDebug = 12, CreateInstallers = 13, ImportMusic = ManageMusic }
public enum GameTarget { Quest = 0, WindowsPcvr = 1, LinuxPcvr = 2 }

public enum ModOperation { Status, Install, Enable, Disable, Delete, Validate }

public enum SaveTransferDirection { QuestToPc, PcToQuest }

public enum UpdateChannel { TaggedReleases = 0, BleedingEdge = 1 }

public enum SaveProfile { Classic = 0, Upstate = 1 }

public sealed record ActionOptions
{
    public bool InstallPcVariant { get; set; }
    public bool InstallXboxVariant { get; set; }
    public bool CacheAstcTextures { get; set; }
    public bool CacheBc7Textures { get; set; } = true;
    public string XboxIsoPath { get; set; } = "";
    public bool AllowUnverifiedXboxIso { get; set; }
    // Internal preparation mode; legacy overlay commands remain readable.
    public bool CompleteVariant { get; set; }
    public GameTarget Target { get; set; }
    public bool PcvrBuildOnly { get; set; }
    public bool PcvrBuildRenderDebug { get; set; } = true;
    public bool PcvrDesktopShortcut { get; set; }
    public string PcvrLaunchApp { get; set; } = "";
    public string PcvrLaunchData { get; set; } = "";
    public string PcvrLaunchUser { get; set; } = "";
    public bool PcvrManualLaunch { get; set; }
    public bool PcvrPrepareData { get; set; }
    public bool PcvrGpuTests { get; set; }
    public bool PcvrAudioTests { get; set; }
    public int PcvrFrameLimit { get; set; }
    public string PcvrQuestProfile { get; set; } = "";
    public string RenderDebugScenario { get; set; } = "";
    public string RenderDebugOutput { get; set; } = "";
    public string ModId { get; set; } = "upstate-liberty";
    public string ModArchive { get; set; } = "";
    public string? TriPackArchive { get; set; }
    public ModOperation ModOperation { get; set; }
    public bool BuildOnly { get; set; }
    public bool Release { get; set; }
    public bool CopyGameData { get; set; }
    public bool ConvertRadioStations { get; set; }
    public bool AcceptSdkLicenses { get; set; }
    public bool PackageEditor { get; set; } = true;
    public bool ValidateMusicOnly { get; set; }
    public bool DownloadModels { get; set; }
    public bool UsePreparedModels { get; set; }
    public bool UpdateDryRun { get; set; }
    public string MusicSource { get; set; } = "";
    public string[] MusicSources { get; set; } = [];
    public string BoardExport { get; set; } = "";
    public string ModelArchive { get; set; } = "";
    public string ModelSource { get; set; } = "";
    public string ModelOutput { get; set; } = "";
    public string GameFiles { get; set; } = "";
    public string EditorOutput { get; set; } = "";
    public SaveTransferDirection SaveDirection { get; set; } = SaveTransferDirection.QuestToPc;
    public SaveProfile SaveProfile { get; set; } = SaveProfile.Classic;
    public int SaveSlot { get; set; } = 1;
    public int[]? SaveSlots { get; set; }
    public string PcSaveDirectory { get; set; } = "";
    public string MusicRevision { get; set; } = "";
    public string[] MusicOrder { get; set; } = [];
    public string[] MusicDeleted { get; set; } = [];
    public string ReleaseTag { get; set; } = "";
    public string ReleaseOutputDirectory { get; set; } = "";
    public bool ReleaseBuildWindows { get; set; }
    public bool ReleaseBuildLinux { get; set; }
    public string ReleaseWslDistro { get; set; } = "";
    public string ReleaseWslWorkplace { get; set; } = "";
    public string ReleaseWindowsSevenZip { get; set; } = "";
    public string ReleaseLinuxSevenZip { get; set; } = "";
    public string ReleaseSevenZipLicense { get; set; } = "";
    public string ReleaseSevenZipSource { get; set; } = "";
    public bool ReleaseIncludeUpdateArchive { get; set; } = true;
    public bool ReleaseUpdateOnly { get; set; }
    public bool ReleaseLauncherOnly { get; set; }
    public bool ForceReinstallAssets { get; set; }
}

public static class Paths
{
    public static StringComparison Comparison => OperatingSystem.IsWindows() ? StringComparison.OrdinalIgnoreCase : StringComparison.Ordinal;
    public static bool Within(string root, string path)
    {
        root = Path.TrimEndingDirectorySeparator(Path.GetFullPath(root));
        path = Path.GetFullPath(path);
        return path.Equals(root, Comparison) || path.StartsWith(root + Path.DirectorySeparatorChar, Comparison);
    }
    public static string Child(string root, string relative)
    {
        if (string.IsNullOrWhiteSpace(relative) || Path.IsPathRooted(relative) || relative.Contains('\\') || relative.Split('/').Any(p => p is ".." or "." or ""))
            throw new InvalidDataException("Unsafe relative path.");
        var result = Path.GetFullPath(Path.Combine(root, relative));
        if (!Within(root, result)) throw new InvalidDataException("Path escapes its destination.");
        NoLinks(root);
        for (var dir = new FileInfo(result) as FileSystemInfo; dir is not null && Within(root, dir.FullName); dir = Directory.GetParent(dir.FullName))
            NoLinks(dir.FullName);
        return result;
    }
    public static void NoLinks(string path)
    {
        for (string? current = Path.GetFullPath(path); current is not null;
             current = Path.GetDirectoryName(Path.TrimEndingDirectorySeparator(current)))
        {
            try
            {
                if ((File.GetAttributes(current) & FileAttributes.ReparsePoint) != 0)
                    throw new InvalidDataException("Linked paths are not supported for managed files.");
            }
            catch (FileNotFoundException) { }
            catch (DirectoryNotFoundException) { }
        }
    }
    public static bool IsRepository(string? root) =>
        !string.IsNullOrWhiteSpace(root) &&
        File.Exists(Path.Combine(root, "overlay/android/app/build.gradle.kts")) &&
        Directory.Exists(Path.Combine(root, "patches"));

    public static void RequireRepository(string root)
    {
        if (!IsRepository(root))
            throw new InvalidDataException("Choose the complete Liberty City VR source repository.");
    }
    public static string? FindExecutable(string name)
    {
        if (Path.IsPathRooted(name)) return File.Exists(name) ? name : null;
        foreach (var dir in (Environment.GetEnvironmentVariable("PATH") ?? "").Split(Path.PathSeparator))
            foreach (var ext in OperatingSystem.IsWindows() ? new[] { "", ".exe" } : new[] { "" })
            {
                var candidate = Path.Combine(dir.Trim('"'), name + ext);
                if (File.Exists(candidate)) return Path.GetFullPath(candidate);
            }
        return null;
    }
    public static void CopyTree(string source, string destination, CancellationToken token)
    {
        NoLinks(source);
        NoLinks(destination);
        Directory.CreateDirectory(destination);
        foreach (var entry in Directory.EnumerateFileSystemEntries(source))
        {
            token.ThrowIfCancellationRequested();
            if (Path.GetFileName(entry) == ".git") continue;
            NoLinks(entry);
            var target = Path.Combine(destination, Path.GetFileName(entry));
            NoLinks(target);
            if (Directory.Exists(entry)) CopyTree(entry, target, token);
            else File.Copy(entry, target, true);
        }
    }
}
