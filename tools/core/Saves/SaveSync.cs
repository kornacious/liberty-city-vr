using System.Security.Cryptography;

namespace LibertyManager;

public enum SaveSyncPolicy
{
    NewestWins = 0,
    PushLocalToSync = 1,
    PullSyncToLocal = 2
}

public enum SaveSyncSlotAction
{
    Unchanged = 0,
    CopyLocalToSync = 1,
    CopySyncToLocal = 2,
    SkippedProfileMismatch = 3
}

public sealed record SaveSyncSlotPlan(
    int Slot,
    string FileName,
    SaveSyncSlotAction Action,
    string Reason);

public sealed record SaveSyncResult(
    SaveProfile Profile,
    string LocalDirectory,
    string SyncDirectory,
    int PushedCount,
    int PulledCount,
    int UnchangedCount,
    int SkippedCount,
    string BackupDirectory,
    SaveSyncSlotPlan[] Plans);

// Optional local-network / cloud-folder save synchronizer keeping Classic and
// Upstate profiles strictly isolated, validating GTA III save checksums,
// enforcing symlink safety, and backing up overwritten slots durably.
public static class SaveSync
{
    public static string ProfileSubdirectory(string syncRoot, SaveProfile profile)
    {
        if (string.IsNullOrWhiteSpace(syncRoot) || !Path.IsPathFullyQualified(syncRoot))
            throw new InvalidDataException("Choose an absolute save sync folder path.");
        Paths.NoLinks(syncRoot);
        var leaf = profile == SaveProfile.Upstate ? "upstate" : "classic";
        var dir = Paths.Child(syncRoot, leaf);
        Paths.NoLinks(dir);
        return dir;
    }

    public static SaveSyncResult Synchronize(
        string localDirectory,
        string syncRootDirectory,
        SaveProfile expectedProfile,
        SaveSyncPolicy policy,
        string backupRoot,
        bool dryRun = false,
        PrivateLog? log = null)
    {
        if (string.IsNullOrWhiteSpace(localDirectory) || !Path.IsPathFullyQualified(localDirectory))
            throw new InvalidDataException("Choose an absolute local save directory.");
        Paths.NoLinks(localDirectory);
        var syncDir = ProfileSubdirectory(syncRootDirectory, expectedProfile);
        if (!dryRun)
        {
            Directory.CreateDirectory(localDirectory);
            Directory.CreateDirectory(syncDir);
        }

        var stamp = DateTime.UtcNow.ToString("yyyyMMdd-HHmmss");
        var backupDir = Path.Combine(backupRoot, "backups", $"sync-{stamp}");
        var plans = new List<SaveSyncSlotPlan>(9);
        int pushed = 0, pulled = 0, unchanged = 0, skipped = 0;

        for (int slot = 1; slot <= SaveTransfer.AutosaveSlot; slot++)
        {
            var fileName = SaveTransfer.FileName(slot);
            var localPath = Paths.Child(localDirectory, fileName);
            var remotePath = Paths.Child(syncDir, fileName);
            var localState = TryLoadValidated(localPath, expectedProfile);
            var remoteState = TryLoadValidated(remotePath, expectedProfile);

            if (localState.ProfileMismatch || remoteState.ProfileMismatch)
            {
                skipped++;
                plans.Add(new SaveSyncSlotPlan(slot, fileName, SaveSyncSlotAction.SkippedProfileMismatch,
                    "Skipped: save profile does not match selected Classic/Upstate profile."));
                continue;
            }
            if (!localState.Exists && !remoteState.Exists)
                continue;

            if (localState.Exists && remoteState.Exists && localState.Hash.SequenceEqual(remoteState.Hash))
            {
                unchanged++;
                plans.Add(new SaveSyncSlotPlan(slot, fileName, SaveSyncSlotAction.Unchanged, "Identical SHA-256"));
                continue;
            }

            SaveSyncSlotAction action;
            string reason;
            if (policy == SaveSyncPolicy.PushLocalToSync)
            {
                if (!localState.Exists) { unchanged++; continue; }
                action = SaveSyncSlotAction.CopyLocalToSync;
                reason = "Push local -> sync folder";
            }
            else if (policy == SaveSyncPolicy.PullSyncToLocal)
            {
                if (!remoteState.Exists) { unchanged++; continue; }
                action = SaveSyncSlotAction.CopySyncToLocal;
                reason = "Pull sync folder -> local";
            }
            else
            {
                if (localState.Exists && !remoteState.Exists)
                {
                    action = SaveSyncSlotAction.CopyLocalToSync;
                    reason = "Present only locally";
                }
                else if (!localState.Exists && remoteState.Exists)
                {
                    action = SaveSyncSlotAction.CopySyncToLocal;
                    reason = "Present only in sync folder";
                }
                else if (localState.LastWriteUtc >= remoteState.LastWriteUtc)
                {
                    action = SaveSyncSlotAction.CopyLocalToSync;
                    reason = "Local timestamp is newer";
                }
                else
                {
                    action = SaveSyncSlotAction.CopySyncToLocal;
                    reason = "Sync folder timestamp is newer";
                }
            }

            if (!dryRun)
            {
                if (action == SaveSyncSlotAction.CopyLocalToSync)
                {
                    if (remoteState.Exists) BackupFile(remotePath, backupDir, fileName + ".remote.sync.bak");
                    WriteDurable(remotePath, localState.Data!, localState.LastWriteUtc);
                }
                else
                {
                    if (localState.Exists) BackupFile(localPath, backupDir, fileName + ".local.sync.bak");
                    WriteDurable(localPath, remoteState.Data!, remoteState.LastWriteUtc);
                }
            }

            if (action == SaveSyncSlotAction.CopyLocalToSync) pushed++;
            else pulled++;
            plans.Add(new SaveSyncSlotPlan(slot, fileName, action, reason));
            log?.Write($"SaveSync slot {slot} ({fileName}): {reason}");
        }

        return new SaveSyncResult(expectedProfile, localDirectory, syncDir, pushed, pulled, unchanged, skipped, backupDir, plans.ToArray());
    }

    private readonly record struct SlotFileState(bool Exists, bool ProfileMismatch, byte[]? Data, byte[] Hash, DateTime LastWriteUtc);

    private static SlotFileState TryLoadValidated(string path, SaveProfile expectedProfile)
    {
        if (!File.Exists(path))
            return new SlotFileState(false, false, null, [], DateTime.MinValue);
        Paths.NoLinks(path);
        var info = new FileInfo(path);
        if (info.Length <= 0 || info.Length > 4 * 1024 * 1024)
            return new SlotFileState(false, true, null, [], DateTime.MinValue);
        var bytes = File.ReadAllBytes(path);
        SaveProfile detected;
        try
        {
            detected = LibertySave.InspectProfile(bytes);
        }
        catch (InvalidDataException)
        {
            return new SlotFileState(false, true, null, [], DateTime.MinValue);
        }
        if (detected != expectedProfile)
            return new SlotFileState(false, true, null, [], DateTime.MinValue);
        return new SlotFileState(true, false, bytes, SHA256.HashData(bytes), info.LastWriteTimeUtc);
    }

    private static void BackupFile(string sourcePath, string backupDir, string backupLeaf)
    {
        Directory.CreateDirectory(backupDir);
        File.Copy(sourcePath, Paths.Child(backupDir, backupLeaf), overwrite: true);
    }

    private static void WriteDurable(string path, byte[] data, DateTime timestampUtc)
    {
        var temp = path + $".sync-tmp-{Guid.NewGuid():N}";
        using (var fs = new FileStream(temp, FileMode.CreateNew, FileAccess.Write, FileShare.None, 4096, FileOptions.WriteThrough))
        {
            fs.Write(data);
            fs.Flush(true);
        }
        File.Move(temp, path, overwrite: true);
        if (timestampUtc > DateTime.UnixEpoch)
            File.SetLastWriteTimeUtc(path, timestampUtc);
    }
}
