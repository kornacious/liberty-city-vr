using System.Buffers.Binary;
using System.Text;
using LibertyManager;

namespace LibertyManager.Tests;

/// <summary>
/// Deterministic seeded property/fuzz checks across all binary and text parsers that
/// handle untrusted local files. Verifies bounded memory usage and clean error types
/// (no IndexOutOfRangeException, NullReferenceException, OverflowException, or OOM).
/// </summary>
internal static class ParserFuzzChecks
{
    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception("Parser fuzz assertion failed: " + message);
    }

    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        var fuzzDir = Path.Combine(root, "fuzz");
        Directory.CreateDirectory(fuzzDir);

        await test("Fuzz HrirTool.Validate rejects malformed, truncated, and mutated binary inputs safely", () =>
        {
            var rng = new Random(0x48524952);
            var validPath = Path.Combine(fuzzDir, "valid.hrir");
            HrirTool.WriteTestHrir(validPath);
            var validBytes = File.ReadAllBytes(validPath);

            var probePath = Path.Combine(fuzzDir, "fuzz.hrir");
            for (var i = 0; i < 120; i++)
            {
                byte[] payload;
                if (i < 40)
                {
                    payload = new byte[rng.Next(0, 512)];
                    rng.NextBytes(payload);
                }
                else if (i < 80)
                {
                    var len = i == 40 ? 0 : rng.Next(1, Math.Min(validBytes.Length, 4096));
                    payload = validBytes[..len];
                }
                else
                {
                    payload = (byte[])validBytes.Clone();
                    var mutations = rng.Next(1, 8);
                    for (var m = 0; m < mutations; m++)
                        payload[rng.Next(0, Math.Min(64, payload.Length))] = (byte)rng.Next(0, 256);
                }

                File.WriteAllBytes(probePath, payload);
                try
                {
                    var result = HrirTool.Validate(probePath);
                    Require(result is not null, "Validate returned null");
                }
                catch (InvalidDataException) { }
            }
            return Task.CompletedTask;
        });

        await test("Fuzz VisualRegressionTool.ReadPpmP6 handles corrupt headers, integer overflows, and truncated payloads", () =>
        {
            var rng = new Random(0x50504D36);
            var probePath = Path.Combine(fuzzDir, "fuzz.ppm");
            string[] adversarialHeaders =
            [
                "",
                "P6",
                "P5 2 2 255\n0123",
                "P6 999999999999 2 255\n",
                "P6 65536 65536 255\n123",
                "P6 -10 10 255\n123",
                "P6 0 10 255\n",
                "P6 10 10 65535\n",
                "P6 # comment only",
                "P6 2 2 255\n12",
                "P6 notanint 2 255\n"
            ];

            foreach (var sample in adversarialHeaders)
            {
                File.WriteAllText(probePath, sample, Encoding.ASCII);
                try
                {
                    VisualRegressionTool.ReadPpmP6(probePath);
                    throw new Exception("Expected InvalidDataException for adversarial PPM: " + sample);
                }
                catch (InvalidDataException) { }
            }

            for (var i = 0; i < 150; i++)
            {
                var buf = new byte[rng.Next(0, 256)];
                rng.NextBytes(buf);
                if (i % 3 == 0 && buf.Length >= 3)
                {
                    buf[0] = (byte)'P';
                    buf[1] = (byte)'6';
                    buf[2] = (byte)'\n';
                }
                File.WriteAllBytes(probePath, buf);
                try { VisualRegressionTool.ReadPpmP6(probePath); }
                catch (InvalidDataException) { }
            }
            return Task.CompletedTask;
        });

        await test("Fuzz VehiclePlacementBridge.Parse rejects malformed INI, extreme numbers, and random text cleanly", () =>
        {
            var rng = new Random(0x56454850);
            string[] adversarial =
            [
                "",
                "[Placement]\nVersion=999999999999\n",
                "[Placement]\nVersion=1\n[classic:90]\nWheelRadius=NaN\n",
                "[Placement]\nVersion=1\n[classic:90]\nWheelRadius=Infinity\n",
                "[Placement]\nVersion=1\n[classic:90]\nWheelRadius=-Infinity\n",
                "[Placement]\nVersion=1\n[classic:90]\nWheelRadius=1e309\n",
                "[Placement]\nVersion=1\n[classic:-1]\nWheelRadius=15\n",
                "[Placement]\nVersion=1\n[\0bad]\nWheelRadius=15\n",
                "[Placement]\nVersion=1\n[classic:90]\nNoEqualsLine\n",
                "[Placement]\nVersion=1\n" + new string('A', 4096) + "\n"
            ];

            foreach (var text in adversarial)
            {
                try { VehiclePlacementBridge.Parse(text); }
                catch (InvalidDataException) { }
            }

            const string alphabet = "[]=:0123456789.-+eE\r\n\t classicxboxPlacementVersionWheelRadius#;";
            for (var i = 0; i < 200; i++)
            {
                var len = rng.Next(0, 256);
                var sb = new StringBuilder(len + 32);
                if (i % 2 == 0) sb.Append("[Placement]\nVersion=1\n");
                for (var c = 0; c < len; c++)
                    sb.Append(alphabet[rng.Next(alphabet.Length)]);
                try { VehiclePlacementBridge.Parse(sb.ToString()); }
                catch (InvalidDataException) { }
            }
            return Task.CompletedTask;
        });

        await test("Fuzz ModernModels.ReadImg handles truncated, oversized, and random IMG/DIR pairs cleanly", () =>
        {
            var rng = new Random(0x494D4733);
            var imgPath = Path.Combine(fuzzDir, "fuzz.img");
            var dirPath = Path.Combine(fuzzDir, "fuzz.dir");
            File.WriteAllBytes(imgPath, new byte[4096]);

            for (var i = 0; i < 150; i++)
            {
                var dirLen = (i % 4 == 0) ? rng.Next(0, 128) : rng.Next(1, 8) * 32;
                var dirBytes = new byte[dirLen];
                rng.NextBytes(dirBytes);
                if (i == 0 && dirBytes.Length >= 32)
                {
                    BinaryPrimitives.WriteUInt32LittleEndian(dirBytes.AsSpan(0, 4), uint.MaxValue);
                    BinaryPrimitives.WriteUInt32LittleEndian(dirBytes.AsSpan(4, 4), uint.MaxValue);
                }
                File.WriteAllBytes(dirPath, dirBytes);
                try { _ = ModernModels.ReadImg(imgPath, dirPath).ToArray(); }
                catch (InvalidDataException) { }
            }
            return Task.CompletedTask;
        });

        await test("Fuzz LibertySave.Validate and InspectProfile handle arbitrary and mutated GTA III save blobs", () =>
        {
            var rng = new Random(0x53415645);
            for (var i = 0; i < 200; i++)
            {
                var len = i switch
                {
                    0 => 0,
                    1 => 4,
                    2 => 64,
                    3 => 204800,
                    _ => rng.Next(0, 4096)
                };
                var blob = new byte[len];
                rng.NextBytes(blob);
                try { LibertySave.Validate(blob); }
                catch (InvalidDataException) { }

                try { _ = LibertySave.InspectProfile(blob); }
                catch (InvalidDataException) { }
            }
            return Task.CompletedTask;
        });

        await test("Fuzz XboxIso XDVDFS reader rejects corrupt descriptors, out-of-bounds sectors, and cyclic trees", () =>
        {
            var rng = new Random(0x58445644);
            var isoPath = Path.Combine(fuzzDir, "fuzz.iso");
            var magic = "MICROSOFT*XBOX*MEDIA"u8;

            for (var i = 0; i < 80; i++)
            {
                var totalLen = i < 20 ? rng.Next(0, 68000) : 65536 + 2048 + rng.Next(0, 8192);
                var data = new byte[totalLen];
                rng.NextBytes(data);
                if (totalLen >= 65536 + 2048 && i >= 20)
                {
                    // Inject valid XDVDFS volume descriptor magic so the parser exercises directory traversal.
                    magic.CopyTo(data.AsSpan(65536, 20));
                    magic.CopyTo(data.AsSpan(65536 + 2028, 20));
                    if (i >= 40)
                    {
                        // Point root directory to sector 33 (immediately after volume descriptor).
                        BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(65536 + 20, 4), 33);
                        BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(65536 + 24, 4), (uint)Math.Max(0, totalLen - 33 * 2048));
                    }
                }
                File.WriteAllBytes(isoPath, data);
                try
                {
                    using var iso = new XboxIso(isoPath);
                    iso.RequireNorthAmericanGta3();
                }
                catch (InvalidDataException) { }
                catch (IOException) { }
            }
            return Task.CompletedTask;
        });
    }
}
