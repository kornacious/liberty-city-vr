using System.Security.Cryptography;
using System.Text.Json;
using System.Text.RegularExpressions;
using LibertyManager;

internal static class MusicChecks
{
    private static void Check(bool value) { if (!value) throw new Exception("Music assertion failed"); }
    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        await test("Shift range selection, group insertion and pending multi-delete preserve remaining tracks", () =>
        {
            var music = new OrderedMusic();
            music.Load(new(new string('a',64), Enumerable.Range(1,12).Select(i => new MusicEntry { Name = i + ".mp3" }).ToArray()));
            music.Select(7,false); music.Select(9,true);
            Check(music.Selection.SetEquals(new[] { "8.mp3", "9.mp3", "10.mp3" }));
            Check(music.MoveSelection(1));
            Check(music.Tracks.Select(t => t.Name).SequenceEqual(new[] {1,8,9,10,2,3,4,5,6,7,11,12}.Select(i => i+".mp3")));
            Check(music.MoveSelection(2) && music.Selection.Count == 3);
            music.Select(4,false); music.Select(2,true); Check(music.Selection.Count == 3);
            music.Select(0,false); Check(music.Selection.SetEquals(new[] {"1.mp3"}));
            music.Select(2,true); music.DeleteSelection();
            Check(music.Deleted.Count == 3 && music.Tracks.Count == 9 && music.Dirty);
            Check(!music.Tracks.Any(t => music.Deleted.Contains(t.Name)));
            music.Select(0,false); music.Select(8,true); music.DeleteSelection();
            Check(music.Tracks.Count == 0 && music.Deleted.Count == 12 && music.Selection.Count == 0);
            music.Load(new("new", [])); Check(!music.Dirty && music.Deleted.Count == 0);
            return Task.CompletedTask;
        });
        await test("Music deletion uploads kept order and explicit removed names together", async () =>
        {
            using var log = new PrivateLog(); var runner = new MusicRunner();
            var client = new MusicLibraryClient(new(runner, log, "adb", "synthetic-target"), new() { Workplace = root }, log);
            await client.Apply(new string('a',64), ["3.mp3", "1.mp3"], ["2.mp3", "4.mp3"], default);
            Check(runner.Applied && runner.Saved!.SequenceEqual(new[] {"3.mp3", "1.mp3"}) && runner.Deleted!.SequenceEqual(new[] {"2.mp3", "4.mp3"}) && runner.Remote.Count == 0);
            try { await client.Apply(new string('a',64), ["1.mp3"], ["1.mp3"], default); throw new Exception("Duplicate deletion accepted"); } catch(ArgumentException) { }
            try { await client.Apply(new string('a',64), [], ["../song.mp3"], default); throw new Exception("Traversal accepted"); } catch(ArgumentException) { }
        });
        await test("Music library paging preserves device playlist order", async () =>
        {
            using var log = new PrivateLog(); var runner = new MusicRunner();
            var client = new MusicLibraryClient(new(runner, log, "adb", "synthetic-target"), new() { Workplace = root }, log);
            var library = await client.Read(default);
            Check(library.Tracks.Count == 51 && library.Tracks[50].Title == "Track 50" && runner.Pages == 2);
        });
        await test("Rejected music deletion cleans its local and device staging files", async () =>
        {
            using var log = new PrivateLog(); var runner = new MusicRunner { RejectApply = true };
            var client = new MusicLibraryClient(new(runner, log, "adb", "synthetic-target"), new() { Workplace = root }, log);
            try { await client.Apply(new string('a',64), [], ["1.mp3"], default); throw new Exception("Rejected deletion accepted"); }
            catch (IOException) { }
            Check(!runner.Applied && runner.Remote.Count == 0 && !Directory.EnumerateDirectories(root, ".music-*").Any());
        });
        await test("Music paging rejects changed revisions and duplicate entries", async () =>
        {
            foreach (var duplicate in new[] { false, true })
            {
                using var log = new PrivateLog(); var runner = new MusicRunner { ChangedRevision = !duplicate, Duplicate = duplicate };
                var client = new MusicLibraryClient(new(runner, log, "adb", "synthetic-target"), new() { Workplace = root }, log);
                try { await client.Read(default); throw new Exception("Invalid page accepted"); } catch (IOException) { }
            }
        });
        await test("Playlist upload uses verified binary sync, expected revision and cleanup", async () =>
        {
            using var log = new PrivateLog(); var runner = new MusicRunner();
            var client = new MusicLibraryClient(new(runner, log, "adb", "synthetic-target"), new() { Workplace = root }, log);
            await client.SaveOrder(new string('a', 64), ["3.mp3", "1.mp3", "2.mp3"], default);
            Check(runner.Saved!.SequenceEqual(new[] { "3.mp3", "1.mp3", "2.mp3" }) && runner.Applied && runner.Remote.Count == 0);
            Check(!Directory.EnumerateDirectories(root, ".music-*").Any());
        });
        await test("MusicImporter.SafeName is idempotent across repeated PCVR/Headset syncs", () =>
        {
            var sha = new string('a', 64);
            var once = MusicImporter.SafeName("01. Smack My Bitch Up.m4a", sha);
            var twice = MusicImporter.SafeName(once, sha);
            Check(once == twice && once.EndsWith("-" + sha[..16] + ".m4a", StringComparison.Ordinal));
            return Task.CompletedTask;
        });
        await test("LocalMusicLibrary imports, probes, reorders, deletes, and guards stale revisions on PCVR", async () =>
        {
            var pcvrWork = Path.Combine(root, "local-music-work");
            var srcDir = Path.Combine(root, "local-music-src");
            Directory.CreateDirectory(srcDir);
            var trackA = Path.Combine(srcDir, "01. Alpha Song.mp3");
            var trackB = Path.Combine(srcDir, "02. Beta Song.m4a");
            File.WriteAllBytes(trackA, [0x49, 0x44, 0x33, 1, 2, 3, 4]);
            File.WriteAllBytes(trackB, [0x00, 0x00, 0x00, 0x18, 5, 6, 7, 8]);

            using var log = new PrivateLog();
            var probeRunner = new LocalProbeRunner();
            var settings = new ManagerSettings { Workplace = pcvrWork, Ffprobe = "fake-ffprobe" };
            var local = new LocalMusicLibrary(settings, probeRunner, log, GameTarget.WindowsPcvr);

            var imported = await local.ImportAsync(new ActionOptions { MusicSources = [trackA, trackB] }, default);
            Check(imported == 2);
            // Repeat import deduplicates by SHA-256
            var repeat = await local.ImportAsync(new ActionOptions { MusicSources = [trackA, trackB] }, default);
            Check(repeat == 0);

            var snap = await local.ReadAsync(default);
            Check(snap.Tracks.Count == 2);
            Check(snap.Tracks[0].Filename == "01. Alpha Song.mp3" && snap.Tracks[1].Filename == "02. Beta Song.m4a");
            Check(snap.Tracks[0].Artist == "Test Artist" && snap.Tracks[0].Duration == 185000);
            Check(File.Exists(Path.Combine(local.MusicDirectory, ".playlist-v1")));
            Check(File.Exists(Path.Combine(local.MusicDirectory, ".rescan")));

            // Reorder (B before A) and delete A
            var nameA = snap.Tracks[0].Name;
            var nameB = snap.Tracks[1].Name;
            await local.ApplyAsync(snap.Revision, [nameB], [nameA], default);
            var after = await local.ReadAsync(default);
            Check(after.Tracks.Count == 1 && after.Tracks[0].Name == nameB);
            Check(!File.Exists(Path.Combine(local.MusicDirectory, nameA)));

            // Stale revision must be rejected
            try { await local.ApplyAsync(snap.Revision, [nameB], [], default); throw new Exception("Stale PCVR revision accepted"); }
            catch (IOException) { }
        });
        await test("MusicSync pulls headset tracks to PCVR non-destructively with SHA-256 verification and order", async () =>
        {
            var syncWork = Path.Combine(root, "sync-music-work");
            using var log = new PrivateLog();
            var payload1 = "track-one-bytes"u8.ToArray();
            var payload2 = "track-two-bytes"u8.ToArray();
            var syncRunner = new SyncHeadsetRunner(new Dictionary<string, (string Filename, byte[] Bytes)>
            {
                ["01-first-aaaaaaaaaaaaaaaa.mp3"] = ("01. First.mp3", payload1),
                ["02-second-bbbbbbbbbbbbbbbb.m4a"] = ("02. Second.m4a", payload2)
            });
            var settings = new ManagerSettings { Workplace = syncWork, Ffprobe = "fake-ffprobe" };
            var device = new QuestDevice(syncRunner, log, "adb", "synthetic-target");

            // Seed one existing PCVR-only track to verify non-destructive sync preserves it at the end
            var local = new LocalMusicLibrary(settings, syncRunner, log, GameTarget.WindowsPcvr);
            Directory.CreateDirectory(local.MusicDirectory);
            var pcvrOnlyPath = Path.Combine(local.MusicDirectory, "pcvr-only.mp3");
            File.WriteAllBytes(pcvrOnlyPath, "pcvr-local-only"u8.ToArray());

            var first = await MusicSync.SyncHeadsetToPcvrAsync(settings, GameTarget.WindowsPcvr, device, syncRunner, log, default);
            Check(first.CopiedCount == 2 && first.SkippedCount == 0 && first.TotalTargetTracks == 3);

            var snap = await local.ReadAsync(default);
            Check(snap.Tracks.Select(t => t.Name).SequenceEqual(["01-first-aaaaaaaaaaaaaaaa.mp3", "02-second-bbbbbbbbbbbbbbbb.m4a", "pcvr-only.mp3"]));
            Check(snap.Tracks[0].Filename == "01. First.mp3" && snap.Tracks[1].Filename == "02. Second.m4a");

            // Second sync skips both already-present files by SHA-256
            var second = await MusicSync.SyncHeadsetToPcvrAsync(settings, GameTarget.WindowsPcvr, device, syncRunner, log, default);
            Check(second.CopiedCount == 0 && second.SkippedCount == 2 && second.TotalTargetTracks == 3);
        });
    }
    private sealed class LocalProbeRunner : ICommandRunner
    {
        public Task<CommandResult> Run(string executable, IEnumerable<string> arguments, string? workingDirectory = null, bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            var file = arguments.Last();
            var codec = file.EndsWith(".m4a", StringComparison.OrdinalIgnoreCase) ? "aac" : "mp3";
            var json = """{"streams":[{"codec_type":"audio","codec_name":"__CODEC__","channels":2,"sample_rate":"44100","bit_rate":"256000"}],"format":{"duration":"185.0","tags":{"artist":"Test Artist","album":"Test Album","title":"Track Title"}}}""".Replace("__CODEC__", codec);
            return Task.FromResult(new CommandResult(0, json) { StandardOutput = json });
        }
    }
    private sealed class SyncHeadsetRunner(Dictionary<string, (string Filename, byte[] Bytes)> tracks) : ICommandRunner
    {
        public Task<CommandResult> Run(string executable, IEnumerable<string> arguments, string? workingDirectory = null, bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            var list = arguments.ToArray();
            if (executable == "fake-ffprobe")
            {
                var file = list.Last();
                var codec = file.EndsWith(".m4a", StringComparison.OrdinalIgnoreCase) ? "aac" : "mp3";
                var json = $$$"""{"streams":[{"codec_type":"audio","codec_name":"{{{codec}}}","channels":2,"sample_rate":"44100","bit_rate":"256000"}],"format":{"duration":"120.0"}}""";
                return Task.FromResult(new CommandResult(0, json) { StandardOutput = json });
            }
            var a = list.Skip(2).ToArray();
            if (a.Contains("library"))
            {
                var items = tracks.Select(kv => new { name = kv.Key, filename = kv.Value.Filename, bytes = (long)kv.Value.Bytes.Length, duration = 120000L, format = Path.GetExtension(kv.Key).TrimStart('.').ToUpperInvariant() }).ToArray();
                var outText = "Bundle[{result=" + JsonSerializer.Serialize(new { ok = true, revision = new string('c', 64), total = items.Length, tracks = items }) + "}]";
                return Task.FromResult(new CommandResult(0, outText));
            }
            if (a[0] == "pull")
            {
                var name = Path.GetFileName(a[1]);
                File.WriteAllBytes(a[2], tracks[name].Bytes);
                return Task.FromResult(new CommandResult(0, "1 file pulled.\n"));
            }
            if (a[0] == "shell" && a.Length == 2 && a[1].StartsWith("sha256sum", StringComparison.Ordinal))
            {
                var quoted = Regex.Matches(a[1], "'([^']*)'").Select(m => m.Groups[1].Value).First();
                var name = Path.GetFileName(quoted);
                var hash = Convert.ToHexString(SHA256.HashData(tracks[name].Bytes)).ToLowerInvariant();
                return Task.FromResult(new CommandResult(0, hash + "  " + quoted + "\n") { StandardOutput = hash + "  " + quoted + "\n" });
            }
            return Task.FromResult(new CommandResult(0, ""));
        }
    }
    private sealed class MusicRunner : ICommandRunner
    {
        public bool ChangedRevision, Duplicate, Applied, RejectApply;
        public int Pages;
        public string[]? Saved, Deleted;
        public Dictionary<string, byte[]> Remote { get; } = [];
        public Task<CommandResult> Run(string executable, IEnumerable<string> arguments, string? workingDirectory = null, bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
        {
            Check(!showOutput); var a = arguments.Skip(2).ToArray(); var output = "";
            if (a.Contains("library"))
            {
                int offset = Pages++ == 0 ? 0 : 50;
                var tracks = Enumerable.Range(offset, offset == 0 ? 50 : 1).Select(i => new { name = (Duplicate && i == 50 ? 0 : i) + ".mp3", title = "Track " + i });
                output = "Bundle[{result=" + JsonSerializer.Serialize(new { ok = true, revision = new string(ChangedRevision && offset > 0 ? 'b' : 'a', 64), total = 51, tracks }) + "}]";
            }
            else if (a[0] == "push") Remote[a[2]] = File.ReadAllBytes(a[1]);
            else if (a.Contains("set-order") || a.Contains("apply-library"))
            {
                Check(a[^1] == QuestDevice.Quote(new string('a',64))); Applied = !RejectApply; output = RejectApply ? "Bundle[{result={\"ok\":false}}]" : "Bundle[{result={\"ok\":true}}]";
            }
            else if (a[0] == "shell" && a.Length == 2)
            {
                var quoted = Regex.Matches(a[1], "'([^']*)'").Select(m => m.Groups[1].Value).ToArray();
                if (a[1].StartsWith("sha256sum")) output = Convert.ToHexString(SHA256.HashData(Remote[quoted[0]]));
                else if (a[1].StartsWith("content write"))
                {
                    using var doc = JsonDocument.Parse(Remote[quoted[1]]);
                    if (doc.RootElement.ValueKind == JsonValueKind.Array) Saved = doc.RootElement.Deserialize<string[]>();
                    else { Saved = doc.RootElement.GetProperty("order").Deserialize<string[]>(); Deleted = doc.RootElement.GetProperty("delete").Deserialize<string[]>(); }
                }
                else if (a[1].StartsWith("rm -f")) Remote.Remove(quoted[0]);
            }
            return Task.FromResult(new CommandResult(0, output));
        }
    }
}
