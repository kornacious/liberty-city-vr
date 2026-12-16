using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace LibertyManager.Tests;

internal static class Bc7TextureCacheChecks
{
    public static async Task Run(string root, Func<string, Func<Task>, Task> test)
    {
        await test("Bc7TextureCache Mode 6 encoder/decoder round-trips solid, gradient, and alpha-cutout blocks accurately", () =>
        {
            Span<byte> block = stackalloc byte[16];
            Span<byte> decoded = stackalloc byte[64];

            // 1. Solid color with mixed odd/even channels
            var solid = new byte[64];
            for (int i = 0; i < 16; i++)
            {
                solid[i * 4 + 0] = 255;
                solid[i * 4 + 1] = 128;
                solid[i * 4 + 2] = 63;
                solid[i * 4 + 3] = 200;
            }
            Bc7TextureCache.EncodeBlockMode6(solid, block);
            Require((block[0] & 0x7F) == 0x40, "Expected Mode 6 prefix 0x40.");
            Bc7TextureCache.DecodeBlockMode6(block, decoded);
            for (int i = 0; i < 64; i++)
                Require(Math.Abs(solid[i] - decoded[i]) <= 2, $"Solid block channel {i} error too high: {solid[i]} vs {decoded[i]}");

            // 2. Smooth 4-channel RGBA gradient
            var grad = new byte[64];
            for (int i = 0; i < 16; i++)
            {
                grad[i * 4 + 0] = (byte)(i * 17);
                grad[i * 4 + 1] = (byte)(255 - i * 16);
                grad[i * 4 + 2] = (byte)(40 + i * 10);
                grad[i * 4 + 3] = (byte)(i * 17);
            }
            Bc7TextureCache.EncodeBlockMode6(grad, block);
            Bc7TextureCache.DecodeBlockMode6(block, decoded);
            int maxGradErr = 0;
            for (int i = 0; i < 64; i++)
                maxGradErr = Math.Max(maxGradErr, Math.Abs(grad[i] - decoded[i]));
            Require(maxGradErr <= 4, $"Gradient max channel error {maxGradErr} exceeded 4.");

            // 3. Cutout foliage (opaque bright green + fully transparent pixels)
            var foliage = new byte[64];
            for (int i = 0; i < 16; i++)
            {
                bool opaque = (i % 2) == 0;
                foliage[i * 4 + 0] = 32;
                foliage[i * 4 + 1] = 180;
                foliage[i * 4 + 2] = 48;
                foliage[i * 4 + 3] = opaque ? (byte)255 : (byte)0;
            }
            Bc7TextureCache.EncodeBlockMode6(foliage, block);
            Bc7TextureCache.DecodeBlockMode6(block, decoded);
            for (int i = 0; i < 16; i++)
            {
                byte expectedA = foliage[i * 4 + 3];
                byte actualA = decoded[i * 4 + 3];
                Require(Math.Abs(expectedA - actualA) <= 2, $"Foliage alpha mismatch at texel {i}: {expectedA} vs {actualA}");
                Require(Math.Abs(decoded[i * 4 + 1] - 180) <= 2, $"Foliage green channel drifted at texel {i}: {decoded[i * 4 + 1]}");
            }

            return Task.CompletedTask;
        });

        await test("Bc7TextureCache writes valid LCVBC7_1 container with alpha-weighted mips and PreLaunchAssets toggles Bc7Textures", async () =>
        {
            var work = Path.Combine(root, "bc7-e2e-" + Guid.NewGuid().ToString("N"));
            var variantDir = Path.Combine(work, "data", "variants", "pc");
            Directory.CreateDirectory(Path.Combine(variantDir, "models"));

            // Build two valid RenderWare D3D8 TXDs:
            // - models/world.txd (16x16 with alpha cutout -> should synthesize 5 mip levels)
            // - models/frontend.txd (8x8 UI -> should keep 1 mip level, no synthesis)
            var worldD3d8 = BuildD3D8TextureStruct(16, 16, hasAlphaCutout: true);
            var uiD3d8 = BuildD3D8TextureStruct(8, 8, hasAlphaCutout: false);
            File.WriteAllBytes(Path.Combine(variantDir, "models", "world.txd"), WrapInTxd(worldD3d8));
            File.WriteAllBytes(Path.Combine(variantDir, "models", "frontend.txd"), WrapInTxd(uiD3d8));

            using var log = new PrivateLog();
            var encodedCount = await Bc7TextureCache.BuildAsync(variantDir, log, default);
            Require(encodedCount == 2, $"Expected 2 unique BC7 textures, got {encodedCount}");

            var cachePath = Path.Combine(variantDir, Bc7TextureCache.FileName);
            Require(File.Exists(cachePath), "texture-cache-bc7.bin was not created.");
            var bytes = File.ReadAllBytes(cachePath);
            Require(bytes.Length >= 20, "BC7 cache header truncated.");
            Require(Encoding.ASCII.GetString(bytes, 0, 8) == "LCVBC7_1", "Unexpected BC7 magic.");
            var indexOffset = BinaryPrimitives.ReadInt64LittleEndian(bytes.AsSpan(8, 8));
            var count = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(16, 4));
            Require(count == 2, $"Expected index count 2, got {count}");
            Require(indexOffset + count * 81L == bytes.Length, "BC7 index table size mismatch (expected 81 bytes/entry).");

            var worldKey = Convert.ToHexString(SHA256.HashData(worldD3d8));
            var uiKey = Convert.ToHexString(SHA256.HashData(uiD3d8));
            bool foundWorld = false, foundUi = false;

            Span<byte> outRgba = stackalloc byte[64];
            for (int i = 0; i < count; i++)
            {
                int off = (int)indexOffset + i * 81;
                var key = Encoding.ASCII.GetString(bytes, off, 64);
                var dataOff = BinaryPrimitives.ReadInt64LittleEndian(bytes.AsSpan(off + 64, 8));
                var w = BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(off + 72, 2));
                var h = BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(off + 74, 2));
                var levels = bytes[off + 76];
                var alpha = bytes[off + 77];
                var flags = bytes[off + 78];
                var minA = bytes[off + 79];
                var maxA = bytes[off + 80];

                Require((flags & RenderWareTextureDecoder.FlagAlphaRangeValid) != 0, "Expected FlagAlphaRangeValid.");
                Require(dataOff >= 20 && dataOff < indexOffset, "Invalid BC7 entry data offset.");

                if (key == worldKey)
                {
                    foundWorld = true;
                    Require(w == 16 && h == 16 && levels == 5, $"World texture expected 16x16x5, got {w}x{h}x{levels}");
                    Require(alpha == 1 && minA == 0 && maxA == 255, $"World alpha range mismatch: alpha={alpha} [{minA},{maxA}]");
                    Require((flags & RenderWareTextureDecoder.FlagAlphaWeightedMips) != 0, "Expected FlagAlphaWeightedMips on synthesized world texture.");
                    // Decode first block of mip 0 to verify valid Mode 6 bitstream.
                    Bc7TextureCache.DecodeBlockMode6(bytes.AsSpan((int)dataOff, 16), outRgba);
                }
                else if (key == uiKey)
                {
                    foundUi = true;
                    Require(w == 8 && h == 8 && levels == 1, $"UI frontend.txd expected 8x8x1 (no mip synthesis), got {w}x{h}x{levels}");
                    Require(alpha == 0 && minA == 255 && maxA == 255, $"UI opaque alpha mismatch: alpha={alpha} [{minA},{maxA}]");
                }
            }
            Require(foundWorld && foundUi, "Missing expected entries in BC7 cache index.");

            // Verify PreLaunchAssets.InspectPcvr + SetPcvrBc7 toggle
            var dataDir = Path.Combine(work, "data");
            File.WriteAllText(Path.Combine(dataDir, ".libertyvr-pcvr-data"), "v1\n");
            File.WriteAllText(Path.Combine(variantDir, VariantInstaller.Marker), VariantInstaller.Identity("pc") + "\n");
            var settings = new ManagerSettings
            {
                Workplace = work,
                PcvrInstallDirectory = Path.Combine(work, "app"),
                PcvrDataDirectory = dataDir,
                PcvrUserDirectory = Path.Combine(work, "user"),
                LinuxPcvrInstallDirectory = Path.Combine(work, "app"),
                LinuxPcvrDataDirectory = dataDir,
                LinuxPcvrUserDirectory = Path.Combine(work, "user")
            };
            var state = PreLaunchAssets.InspectPcvr(settings, PcvrWorkflow.HostTarget);
            Require(state.PcBc7Available && state.Bc7Requested, "Expected PcBc7Available=true and Bc7Requested=true by default.");

            PreLaunchAssets.SetPcvrBc7(state.Paths, false);
            var afterDisable = PreLaunchAssets.InspectPcvr(settings, PcvrWorkflow.HostTarget);
            Require(afterDisable.PcBc7Available && !afterDisable.Bc7Requested, "Expected Bc7Requested=false after disabling.");

            PreLaunchAssets.SetPcvrBc7(state.Paths, true);
            var afterEnable = PreLaunchAssets.InspectPcvr(settings, PcvrWorkflow.HostTarget);
            Require(afterEnable.Bc7Requested, "Expected Bc7Requested=true after re-enabling.");
        });

        await test("BuildBc7ForInstalledVariantAsync includes Upstate Liberty, Tri-Pack III (PC only), and custom mod textures", async () =>
        {
            var work = Path.Combine(root, "bc7-mods-" + Guid.NewGuid().ToString("N"));
            var dataDir = Path.Combine(work, "data");

            static void SeedManagedVariant(string dataRoot, string id, byte[] textureStruct)
            {
                var dir = Path.Combine(dataRoot, "variants", id);
                Directory.CreateDirectory(dir);
                foreach (var rel in VariantInstaller.Required)
                {
                    var full = Path.Combine(dir, rel.Replace('/', Path.DirectorySeparatorChar));
                    Directory.CreateDirectory(Path.GetDirectoryName(full)!);
                    if (rel.EndsWith(".dir", StringComparison.OrdinalIgnoreCase))
                        File.WriteAllBytes(full, []);
                    else
                        File.WriteAllText(full, id + ":" + rel);
                }
                File.WriteAllBytes(Path.Combine(dir, "models", "base_unique.txd"), WrapInTxd(textureStruct));
                VariantInstaller.Seal(dir, id);
            }

            var pcBaseTex = BuildD3D8TextureStruct(8, 8, hasAlphaCutout: false);
            var xboxBaseTex = BuildD3D8TextureStruct(12, 12, hasAlphaCutout: false);
            var upstateTex = BuildD3D8TextureStruct(16, 16, hasAlphaCutout: false);
            var triPackTex = BuildD3D8TextureStruct(16, 8, hasAlphaCutout: true);
            var customModTex = BuildD3D8TextureStruct(8, 16, hasAlphaCutout: false);
            var stagingTex = BuildD3D8TextureStruct(4, 4, hasAlphaCutout: false);

            SeedManagedVariant(dataDir, "pc", pcBaseTex);
            SeedManagedVariant(dataDir, "xbox", xboxBaseTex);

            Directory.CreateDirectory(Path.Combine(dataDir, "mods", CuratedMods.Upstate.Id, "models"));
            File.WriteAllBytes(Path.Combine(dataDir, "mods", CuratedMods.Upstate.Id, "models", "upstate.txd"), WrapInTxd(upstateTex));

            Directory.CreateDirectory(Path.Combine(dataDir, "mods", PcvrTriPack.Id, "models"));
            File.WriteAllBytes(Path.Combine(dataDir, "mods", PcvrTriPack.Id, "models", "tripack.txd"), WrapInTxd(triPackTex));

            Directory.CreateDirectory(Path.Combine(dataDir, "mods", "hd-roads", "models"));
            File.WriteAllBytes(Path.Combine(dataDir, "mods", "hd-roads", "models", "roads.txd"), WrapInTxd(customModTex));

            // Hidden staging directory should be ignored
            Directory.CreateDirectory(Path.Combine(dataDir, "mods", ".incoming-temp", "models"));
            File.WriteAllBytes(Path.Combine(dataDir, "mods", ".incoming-temp", "models", "staging.txd"), WrapInTxd(stagingTex));

            // Malformed custom mod IMG/DIR should be skipped with a warning instead of aborting
            Directory.CreateDirectory(Path.Combine(dataDir, "mods", "broken-mod", "models"));
            File.WriteAllBytes(Path.Combine(dataDir, "mods", "broken-mod", "models", "bad.img"), new byte[16]);
            File.WriteAllBytes(Path.Combine(dataDir, "mods", "broken-mod", "models", "bad.dir"), new byte[7]);

            using var log = new PrivateLog();

            // PC Classic should include base + Upstate + Tri-Pack III + custom mod = 4 unique textures (not staging)
            var pcCount = await VariantInstaller.BuildBc7ForInstalledVariantAsync(dataDir, "pc", log, default);
            Require(pcCount == 4, $"Expected 4 unique BC7 textures for PC Classic + mods, got {pcCount}");

            static HashSet<string> ReadCacheKeys(string cachePath)
            {
                var bytes = File.ReadAllBytes(cachePath);
                var indexOffset = BinaryPrimitives.ReadInt64LittleEndian(bytes.AsSpan(8, 8));
                var count = BinaryPrimitives.ReadInt32LittleEndian(bytes.AsSpan(16, 4));
                var keys = new HashSet<string>(StringComparer.Ordinal);
                for (int i = 0; i < count; i++)
                    keys.Add(Encoding.ASCII.GetString(bytes, (int)indexOffset + i * 81, 64));
                return keys;
            }

            var pcKeys = ReadCacheKeys(Path.Combine(dataDir, "variants", "pc", Bc7TextureCache.FileName));
            Require(pcKeys.Contains(Convert.ToHexString(SHA256.HashData(pcBaseTex))), "Missing PC base texture in BC7 cache.");
            Require(pcKeys.Contains(Convert.ToHexString(SHA256.HashData(upstateTex))), "Missing Upstate Liberty texture in PC BC7 cache.");
            Require(pcKeys.Contains(Convert.ToHexString(SHA256.HashData(triPackTex))), "Missing Tri-Pack III texture in PC BC7 cache.");
            Require(pcKeys.Contains(Convert.ToHexString(SHA256.HashData(customModTex))), "Missing custom mod texture in PC BC7 cache.");
            Require(!pcKeys.Contains(Convert.ToHexString(SHA256.HashData(stagingTex))), "Hidden staging directory should not be included in BC7 cache.");

            // Original Xbox should include base + Upstate + custom mod = 3 unique textures (skipping Tri-Pack III)
            var xboxCount = await VariantInstaller.BuildBc7ForInstalledVariantAsync(dataDir, "xbox", log, default);
            Require(xboxCount == 3, $"Expected 3 unique BC7 textures for Xbox + mods (excluding Tri-Pack III), got {xboxCount}");

            var xboxKeys = ReadCacheKeys(Path.Combine(dataDir, "variants", "xbox", Bc7TextureCache.FileName));
            Require(xboxKeys.Contains(Convert.ToHexString(SHA256.HashData(xboxBaseTex))), "Missing Xbox base texture in BC7 cache.");
            Require(xboxKeys.Contains(Convert.ToHexString(SHA256.HashData(upstateTex))), "Missing Upstate Liberty texture in Xbox BC7 cache.");
            Require(xboxKeys.Contains(Convert.ToHexString(SHA256.HashData(customModTex))), "Missing custom mod texture in Xbox BC7 cache.");
            Require(!xboxKeys.Contains(Convert.ToHexString(SHA256.HashData(triPackTex))), "Tri-Pack III should not be included in Xbox BC7 cache.");
        });
    }

    private static byte[] BuildD3D8TextureStruct(int width, int height, bool hasAlphaCutout)
    {
        int pixelBytes = width * height * 4;
        var data = new byte[88 + 4 + pixelBytes];
        BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(0, 4), 8);          // D3D8 platform id
        BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(72, 4), 0x0500);    // C8888 (32-bit BGRA with alpha)
        BinaryPrimitives.WriteUInt16LittleEndian(data.AsSpan(80, 2), (ushort)width);
        BinaryPrimitives.WriteUInt16LittleEndian(data.AsSpan(82, 2), (ushort)height);
        data[84] = 32; // depth
        data[85] = 1;  // 1 mip level
        data[86] = 4;  // texture type
        data[87] = 0;  // uncompressed
        BinaryPrimitives.WriteUInt32LittleEndian(data.AsSpan(88, 4), (uint)pixelBytes);
        for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++)
        {
            int o = 92 + (y * width + x) * 4;
            bool transparent = hasAlphaCutout && ((x + y) % 2 == 1);
            data[o + 0] = (byte)(30 + x * 4);  // B
            data[o + 1] = (byte)(160 + y * 4); // G
            data[o + 2] = (byte)(40 + x * 3);  // R
            data[o + 3] = transparent ? (byte)0 : (byte)255; // A
        }
        return data;
    }

    private static byte[] WrapInTxd(byte[] d3d8Struct)
    {
        static byte[] Chunk(uint type, byte[] payload)
        {
            var buf = new byte[12 + payload.Length];
            BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(0, 4), type);
            BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(4, 4), (uint)payload.Length);
            BinaryPrimitives.WriteUInt32LittleEndian(buf.AsSpan(8, 4), 0x0800FFFF);
            Buffer.BlockCopy(payload, 0, buf, 12, payload.Length);
            return buf;
        }
        var structChunk = Chunk(0x01, d3d8Struct);
        var texNative = Chunk(0x15, structChunk);
        return Chunk(0x16, texNative);
    }

    private static void Require(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
    }
}
