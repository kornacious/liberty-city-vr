using System.IO.Compression;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record SaveSlotInfo(
    int Slot,
    string FileName,
    string Label,
    bool Occupied,
    DateTime? LastWriteUtc,
    long ByteSize,
    bool IsValid,
    SaveProfile? DetectedProfile = null,
    string? ValidationError = null);

public sealed record SaveZipInspection(
    string ZipPath,
    int[] ContainedSlots,
    int[] OccupiedDestinationSlots,
    SaveProfile? ArchiveProfile);

public sealed record SaveZipResult(
    int[] Slots,
    int BackedUpCount,
    string Path);

/// <summary>
/// ZIP export/import and live occupancy inspection for GTA III / re3 save sets.
/// Validates every save checksum via LibertySave.Validate, blocks zip-slip paths,
/// reports occupied destination conflicts up front, and backs up overwritten saves.
/// </summary>
public static class SaveArchive
{
    private const string ManifestName = "lcvr-saves.json";
    private const int MaxZipEntryBytes = 4 * 1024 * 1024;
    private sealed record SaveZipManifest(int Version, string Profile, string CreatedUtc, int[] Slots);

    public static SaveSlotInfo[] InspectDirectory(string saveDirectory)
    {
        var results = new SaveSlotInfo[9];
        var dirExists = !string.IsNullOrWhiteSpace(saveDirectory) && Directory.Exists(saveDirectory);
        for (var slot = 1; slot <= 9; slot++)
        {
            var fileName = SaveTransfer.FileName(slot);
            var label = SaveTransfer.SlotLabel(slot);
            if (!dirExists)
            {
                results[slot - 1] = new(slot, fileName, label, false, null, 0, false);
                continue;
            }
            var fullPath = Path.Combine(saveDirectory, fileName);
            if (!File.Exists(fullPath))
            {
                results[slot - 1] = new(slot, fileName, label, false, null, 0, false);
                continue;
            }
            try
            {
                Paths.NoLinks(fullPath);
                var info = new FileInfo(fullPath);
                if (info.Length is <= 0 or > MaxZipEntryBytes)
                {
                    results[slot - 1] = new(slot, fileName, label, true, info.LastWriteTimeUtc, info.Length, false, null, $"Unexpected file size ({info.Length:N0} bytes)");
                    continue;
                }
                var bytes = File.ReadAllBytes(fullPath);
                var detected = LibertySave.InspectProfile(bytes);
                results[slot - 1] = new(slot, fileName, label, true, info.LastWriteTimeUtc, info.Length, true, detected, null);
            }
            catch (Exception ex)
            {
                results[slot - 1] = new(slot, fileName, label, true, File.GetLastWriteTimeUtc(fullPath), new FileInfo(fullPath).Length, false, null, ex.Message);
            }
        }
        return results;
    }

    public static int[] OccupiedSlots(string saveDirectory) =>
        InspectDirectory(saveDirectory).Where(s => s.Occupied).Select(s => s.Slot).ToArray();

    public static SaveZipResult ExportZip(string saveDirectory, int[]? selectedSlots, string zipPath, SaveProfile profile)
    {
        if (string.IsNullOrWhiteSpace(saveDirectory) || !Directory.Exists(saveDirectory))
            throw new IOException("Save directory does not exist: " + saveDirectory);
        Paths.NoLinks(saveDirectory);

        var targetZip = Path.GetFullPath(zipPath);
        Paths.NoLinks(targetZip);
        var parentDir = Path.GetDirectoryName(targetZip);
        if (!string.IsNullOrEmpty(parentDir)) Directory.CreateDirectory(parentDir);

        var slotsToCheck = selectedSlots is { Length: > 0 }
            ? selectedSlots.Where(s => s is >= 1 and <= 9).Distinct().Order().ToArray()
            : Enumerable.Range(1, 9).ToArray();

        var payloads = new List<(int Slot, string FileName, byte[] Data)>();
        foreach (var slot in slotsToCheck)
        {
            var fileName = SaveTransfer.FileName(slot);
            var filePath = Paths.Child(saveDirectory, fileName);
            if (!File.Exists(filePath))
            {
                if (selectedSlots is { Length: > 0 })
                    throw new IOException($"Selected save {SaveTransfer.SlotLabel(slot)} ({fileName}) is empty.");
                continue;
            }
            var data = File.ReadAllBytes(filePath);
            LibertySave.Validate(data);
            payloads.Add((slot, fileName, data));
        }

        if (payloads.Count == 0)
            throw new IOException("No valid saves were found to export.");

        return ExportZipFromPayloads(payloads.Select(p => (p.Slot, p.Data)), targetZip, profile);
    }

    public static SaveZipResult ExportZipFromPayloads(IEnumerable<(int Slot, byte[] Data)> sourcePayloads, string zipPath, SaveProfile profile)
    {
        var targetZip = Path.GetFullPath(zipPath);
        Paths.NoLinks(targetZip);
        var parentDir = Path.GetDirectoryName(targetZip);
        if (!string.IsNullOrEmpty(parentDir)) Directory.CreateDirectory(parentDir);

        var payloads = new List<(int Slot, string FileName, byte[] Data)>();
        var seen = new HashSet<int>();
        foreach (var (slot, data) in sourcePayloads.OrderBy(p => p.Slot))
        {
            if (slot is < 1 or > 9) throw new ArgumentOutOfRangeException(nameof(sourcePayloads));
            if (!seen.Add(slot)) throw new InvalidDataException($"Duplicate save slot {SaveTransfer.SlotLabel(slot)}.");
            LibertySave.Validate(data);
            payloads.Add((slot, SaveTransfer.FileName(slot), data));
        }

        if (payloads.Count == 0)
            throw new IOException("No valid saves were found to export.");

        var stage = targetZip + ".tmp-" + Guid.NewGuid().ToString("N");
        try
        {
            using (var stream = new FileStream(stage, FileMode.CreateNew, FileAccess.Write, FileShare.None))
            using (var archive = new ZipArchive(stream, ZipArchiveMode.Create, leaveOpen: false))
            {
                foreach (var (_, fileName, data) in payloads)
                {
                    var entry = archive.CreateEntry(fileName, CompressionLevel.Optimal);
                    using var entryStream = entry.Open();
                    entryStream.Write(data, 0, data.Length);
                }
                var manifest = new SaveZipManifest(1, profile.ToString(), DateTime.UtcNow.ToString("O"), payloads.Select(p => p.Slot).ToArray());
                var manifestEntry = archive.CreateEntry(ManifestName, CompressionLevel.Optimal);
                using var manifestStream = manifestEntry.Open();
                JsonSerializer.Serialize(manifestStream, manifest, new JsonSerializerOptions { WriteIndented = true });
            }
            File.Move(stage, targetZip, overwrite: true);
        }
        finally
        {
            if (File.Exists(stage)) File.Delete(stage);
        }

        return new(payloads.Select(p => p.Slot).ToArray(), 0, targetZip);
    }

    public static (byte[] Data, SaveProfile DetectedProfile) InspectSingleFile(string filePath, SaveProfile expectedProfile)
    {
        var fullPath = Path.GetFullPath(filePath);
        Paths.NoLinks(fullPath);
        if (!File.Exists(fullPath))
            throw new IOException("Save file was not found: " + fullPath);
        var info = new FileInfo(fullPath);
        if (info.Length is <= 0 or > MaxZipEntryBytes)
            throw new InvalidDataException($"Save file has an invalid size ({info.Length:N0} bytes).");
        var bytes = File.ReadAllBytes(fullPath);
        var detected = LibertySave.InspectProfile(bytes);
        if (detected != expectedProfile)
        {
            throw new InvalidDataException(
                $"This save file belongs to {SaveTransfer.ProfileDisplayName(detected)}, not {SaveTransfer.ProfileDisplayName(expectedProfile)}. " +
                $"Switch to the {SaveTransfer.ProfileDisplayName(detected)} profile to import it.");
        }
        return (bytes, detected);
    }

    public static SaveZipResult ImportSingleFile(string sourcePath, string destinationDirectory, int targetSlot,
        SaveProfile expectedProfile, string backupRoot, PrivateLog? log = null)
    {
        if (targetSlot is < 1 or > 9)
            throw new ArgumentOutOfRangeException(nameof(targetSlot));
        var (bytes, _) = InspectSingleFile(sourcePath, expectedProfile);

        var dest = Path.GetFullPath(destinationDirectory);
        Paths.NoLinks(dest);
        Directory.CreateDirectory(dest);

        var fileName = SaveTransfer.FileName(targetSlot);
        var destFile = Paths.Child(dest, fileName);
        var backedUp = 0;
        if (File.Exists(destFile))
        {
            var backupStamp = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N")[..8];
            BackupBytes(backupRoot, backupStamp, targetSlot, File.ReadAllBytes(destFile), "single-import", log);
            backedUp = 1;
        }

        var stage = Path.Combine(dest, ".lcvr-single-save-" + Guid.NewGuid().ToString("N"));
        try
        {
            WriteDurable(stage, bytes);
            File.Move(stage, destFile, overwrite: true);
        }
        finally
        {
            if (File.Exists(stage)) File.Delete(stage);
        }

        log?.Write($"Imported {Path.GetFileName(sourcePath)} into {SaveTransfer.SlotLabel(targetSlot)} ({fileName}).");
        return new([targetSlot], backedUp, dest);
    }

    public static SaveZipInspection InspectZip(string zipPath, string destinationDirectory, int[]? slotFilter = null, SaveProfile? expectedProfile = null)
    {
        var (inspection, _) = InspectZipForSlots(zipPath, OccupiedSlots(destinationDirectory), expectedProfile, slotFilter);
        return inspection;
    }

    public static (SaveZipInspection Inspection, Dictionary<int, byte[]> Entries) InspectZipForSlots(
        string zipPath, IEnumerable<int> occupiedDestinationSlots, SaveProfile? expectedProfile = null, int[]? slotFilter = null)
    {
        var fullZip = Path.GetFullPath(zipPath);
        Paths.NoLinks(fullZip);
        if (!File.Exists(fullZip))
            throw new IOException("Save archive was not found: " + fullZip);

        var entries = ReadValidatedZipEntries(fullZip, slotFilter, expectedProfile, out var profile);
        var contained = entries.Keys.Order().ToArray();
        if (contained.Length == 0)
            throw new InvalidDataException("The selected ZIP archive does not contain any matching GTA III save files.");

        var existingOccupied = occupiedDestinationSlots.ToHashSet();
        var conflicts = contained.Where(existingOccupied.Contains).ToArray();
        return (new SaveZipInspection(fullZip, contained, conflicts, profile), entries);
    }

    public static SaveZipResult ImportZip(string zipPath, string destinationDirectory, string backupRoot,
        PrivateLog? log = null, int[]? slotFilter = null, SaveProfile? expectedProfile = null)
    {
        var fullZip = Path.GetFullPath(zipPath);
        Paths.NoLinks(fullZip);
        if (!File.Exists(fullZip))
            throw new IOException("Save archive was not found: " + fullZip);

        var dest = Path.GetFullPath(destinationDirectory);
        Paths.NoLinks(dest);
        var entries = ReadValidatedZipEntries(fullZip, slotFilter, expectedProfile, out _);
        if (entries.Count == 0)
            throw new InvalidDataException("The selected ZIP archive does not contain any matching GTA III save files.");

        Directory.CreateDirectory(dest);
        var backedUp = 0;
        var backupStamp = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss") + "-" + Guid.NewGuid().ToString("N")[..8];

        // Back up every occupied destination slot BEFORE overwriting anything.
        foreach (var slot in entries.Keys.Order())
        {
            var fileName = SaveTransfer.FileName(slot);
            var destFile = Paths.Child(dest, fileName);
            if (!File.Exists(destFile)) continue;
            BackupBytes(backupRoot, backupStamp, slot, File.ReadAllBytes(destFile), "zip-import", log);
            backedUp++;
        }

        // Write imported saves atomically.
        var imported = new List<int>();
        foreach (var (slot, data) in entries.OrderBy(kv => kv.Key))
        {
            var fileName = SaveTransfer.FileName(slot);
            var destFile = Paths.Child(dest, fileName);
            var stage = Path.Combine(dest, ".lcvr-zip-save-" + Guid.NewGuid().ToString("N"));
            try
            {
                WriteDurable(stage, data);
                File.Move(stage, destFile, overwrite: true);
            }
            finally
            {
                if (File.Exists(stage)) File.Delete(stage);
            }
            imported.Add(slot);
            log?.Write($"Imported {SaveTransfer.SlotLabel(slot)} ({fileName}) from {Path.GetFileName(fullZip)}.");
        }

        return new(imported.ToArray(), backedUp, dest);
    }

    public static string BackupBytes(string backupRoot, string backupStamp, int slot, byte[] existing, string suffix, PrivateLog? log = null)
    {
        var fileName = SaveTransfer.FileName(slot);
        var backupDir = Paths.Child(backupRoot, "backups/" + backupStamp);
        Directory.CreateDirectory(backupDir);
        var backupFile = Path.Combine(backupDir, $"{fileName}.{suffix}.bak");
        WriteDurable(backupFile, existing);
        log?.Write($"Backed up existing {SaveTransfer.SlotLabel(slot)} to {backupFile}");
        return backupFile;
    }

    private static Dictionary<int, byte[]> ReadValidatedZipEntries(string zipPath, int[]? slotFilter, SaveProfile? expectedProfile, out SaveProfile? profile)
    {
        profile = null;
        var filterSet = slotFilter is { Length: > 0 } ? slotFilter.ToHashSet() : null;
        var result = new Dictionary<int, byte[]>();

        using var archive = ZipFile.OpenRead(zipPath);
        if (archive.Entries.Count > 64)
            throw new InvalidDataException("Save archive contains too many entries.");

        foreach (var entry in archive.Entries)
        {
            if (string.IsNullOrEmpty(entry.Name)) continue; // folder entry
            var normalized = entry.FullName.Replace('\\', '/');
            if (normalized.Contains("..", StringComparison.Ordinal) || Path.IsPathRooted(normalized))
                throw new InvalidDataException("Save archive contains an unsafe path: " + entry.FullName);

            if (entry.Name.Equals(ManifestName, StringComparison.OrdinalIgnoreCase))
            {
                if (entry.Length <= 65536)
                {
                    try
                    {
                        using var ms = entry.Open();
                        var manifest = JsonSerializer.Deserialize<SaveZipManifest>(ms);
                        if (manifest is not null && Enum.TryParse<SaveProfile>(manifest.Profile, true, out var parsedProfile))
                            profile = parsedProfile;
                    }
                    catch (JsonException) { }
                }
                continue;
            }

            if (!TryParseSlotFileName(entry.Name, out var slot)) continue;
            if (filterSet is not null && !filterSet.Contains(slot)) continue;
            if (entry.Length is <= 0 or > MaxZipEntryBytes)
                throw new InvalidDataException($"Save entry {entry.Name} has an invalid size.");

            using var stream = entry.Open();
            using var buffer = new MemoryStream();
            stream.CopyTo(buffer);
            var bytes = buffer.ToArray();
            var detected = LibertySave.InspectProfile(bytes);
            if (expectedProfile is { } exp && detected != exp)
            {
                throw new InvalidDataException(
                    $"Save entry {entry.Name} belongs to {SaveTransfer.ProfileDisplayName(detected)}, not {SaveTransfer.ProfileDisplayName(exp)}. " +
                    $"Switch to the {SaveTransfer.ProfileDisplayName(detected)} profile to import this archive.");
            }
            profile ??= detected;
            if (!result.TryAdd(slot, bytes))
                throw new InvalidDataException($"Save archive contains duplicate entries for {SaveTransfer.SlotLabel(slot)}.");
        }

        return result;
    }

    public static bool TryParseSlotFileName(string fileName, out int slot)
    {
        slot = 0;
        if (fileName.Equals("GTA3sfautosave.b", StringComparison.OrdinalIgnoreCase) ||
            fileName.Equals("autosave.b", StringComparison.OrdinalIgnoreCase))
        {
            slot = SaveTransfer.AutosaveSlot;
            return true;
        }
        if (fileName.Length == 9 &&
            fileName.StartsWith("GTA3sf", StringComparison.OrdinalIgnoreCase) &&
            fileName.EndsWith(".b", StringComparison.OrdinalIgnoreCase) &&
            fileName[6] is >= '1' and <= '8')
        {
            slot = fileName[6] - '0';
            return true;
        }
        if (fileName.Length == 3 &&
            fileName[0] is >= '1' and <= '8' &&
            fileName.EndsWith(".b", StringComparison.OrdinalIgnoreCase))
        {
            slot = fileName[0] - '0';
            return true;
        }
        return false;
    }

    private static void WriteDurable(string file, byte[] data)
    {
        using var stream = new FileStream(file, FileMode.CreateNew, FileAccess.Write, FileShare.None);
        stream.Write(data);
        stream.Flush(flushToDisk: true);
    }
}
