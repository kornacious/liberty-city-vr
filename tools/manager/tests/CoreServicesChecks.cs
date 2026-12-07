using System.IO.Compression;
using LibertyManager;

internal static class CoreServicesChecks
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception("Core services assertion failed: " + message);
    }

    private static void Reject<T>(Action action, string message) where T : Exception
    {
        try { action(); }
        catch (T) { return; }
        throw new Exception($"Expected {typeof(T).Name}: {message}");
    }

    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        await test("DiagnosticsBundle exports redacted ZIP and strips device serials, tailnet hosts, and user paths", () =>
        {
            var logsDir = Path.Combine(root, "diag-logs");
            var settingsDir = Path.Combine(root, "diag-settings");
            var workplace = Path.Combine(root, "diag-work");
            var outZip = Path.Combine(root, "diag-out", "bundle.zip");
            Directory.CreateDirectory(logsDir);
            Directory.CreateDirectory(settingsDir);
            Directory.CreateDirectory(workplace);

            // Synthetic sensitive strings (constructed dynamically so the source file itself stays privacy-clean).
            var fakeSerial = string.Concat("2G", "0YC1ZF", "999999");
            var fakeTailnet = string.Concat("my-workstation.tail1234", ".ts.net");
            const string fakeSecret = "CUSTOM-SECRET-TOKEN-42";
            File.WriteAllText(
                Path.Combine(logsDir, "manager-20261207.log"),
                $"Connected to {fakeSerial} on {fakeTailnet}\n" +
                $"Path: C:\\Users\\AliceExample\\Documents\\GTA3\n" +
                $"adb line:\n{fakeSerial} device product:eureka model:Quest_3\n" +
                $"Secret: {fakeSecret}\n");
            File.WriteAllText(
                Path.Combine(settingsDir, "settings.json"),
                $"{{\"Workplace\":\"C:\\\\Users\\\\AliceExample\\\\LCVRBuild\",\"Note\":\"{fakeSerial}\"}}");

            var settings = new ManagerSettings
            {
                Repository = Path.Combine(root, "source"),
                Workplace = workplace
            };

            var result = DiagnosticsBundle.Export(
                settings,
                outZip,
                logsDirectory: logsDir,
                settingsDirectory: settingsDir,
                extraPrivateValues: [fakeSecret]);

            Require(File.Exists(result.OutputPath), "ZIP file was created");
            Require(result.EntryCount >= 3, "ZIP contains summary, settings, and log");
            Require(result.ByteSize > 0, "ZIP is non-empty");

            using var archive = ZipFile.OpenRead(result.OutputPath);
            var names = archive.Entries.Select(e => e.FullName).ToHashSet(StringComparer.Ordinal);
            Require(names.Contains("summary.txt"), "summary.txt present");
            Require(names.Contains("settings/manager-settings.json"), "manager-settings.json present");
            Require(names.Contains("logs/manager-20261207.log"), "sanitized log present");

            foreach (var entry in archive.Entries)
            {
                using var reader = new StreamReader(entry.Open());
                var content = reader.ReadToEnd();
                Require(!content.Contains(fakeSerial, StringComparison.OrdinalIgnoreCase), $"device serial redacted in {entry.FullName}");
                Require(!content.Contains(fakeTailnet, StringComparison.OrdinalIgnoreCase), $"tailnet host redacted in {entry.FullName}");
                Require(!content.Contains(fakeSecret, StringComparison.OrdinalIgnoreCase), $"custom secret redacted in {entry.FullName}");
                Require(!content.Contains("AliceExample", StringComparison.OrdinalIgnoreCase), $"username redacted in {entry.FullName}");
            }
            return Task.CompletedTask;
        });

        await test("VehiclePlacementBridge parses, validates bounds, and deterministically serializes placement packs", () =>
        {
            const string sample = """
                [Placement]
                Version=1

                [xbox:90]
                WheelRadius=16.5
                WheelVisible=1
                DashSize=100
                SeatHeight=12.25
                """;

            var parsed = VehiclePlacementBridge.Parse(sample);
            Require(parsed.Count == 1 && parsed.ContainsKey("xbox:90"), "parsed single xbox section");
            Require(Math.Abs(parsed["xbox:90"]["WheelRadius"] - 16.5) < 1e-6, "parsed WheelRadius");

            var serialized = VehiclePlacementBridge.Serialize(parsed);
            var reparsed = VehiclePlacementBridge.Parse(serialized);
            Require(reparsed["xbox:90"].Count == 4, "round-trip preserves all fields");

            Reject<InvalidDataException>(() => VehiclePlacementBridge.Parse("[Placement]\nVersion=2\n"), "reject unsupported version");
            Reject<InvalidDataException>(() => VehiclePlacementBridge.Parse("[Placement]\nVersion=1\n[invalid:90]\nWheelRadius=15\n"), "reject bad section");
            Reject<InvalidDataException>(() => VehiclePlacementBridge.Parse("[Placement]\nVersion=1\n[classic:90]\nWheelRadius=999\n"), "reject out-of-range WheelRadius");
            Reject<InvalidDataException>(() => VehiclePlacementBridge.Parse("[Placement]\nVersion=1\n[classic:90]\nWheelVisible=0.5\n"), "reject non-binary WheelVisible");
            Reject<InvalidDataException>(() => VehiclePlacementBridge.Parse("[Placement]\nVersion=1\n[classic:90]\nUnknownKey=1\n"), "reject unknown key");
            return Task.CompletedTask;
        });
    }
}
