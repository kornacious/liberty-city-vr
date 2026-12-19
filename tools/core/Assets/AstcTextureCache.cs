using System.Buffers.Binary;
using System.Text;

namespace LibertyManager;

internal static class AstcTextureCache
{
    internal const byte FlagAlphaWeightedMips = RenderWareTextureDecoder.FlagAlphaWeightedMips;
    internal const byte FlagAlphaRangeValid = RenderWareTextureDecoder.FlagAlphaRangeValid;
    private const int DefaultBlock = 6;
    private sealed record Encoded(int Width, int Height, bool Alpha, byte Flags, byte MinAlpha, byte MaxAlpha, int BlockDim, List<byte[]> Levels);

    private static bool IsPcvrOnlyDictionary(string? sourcePath)
    {
        if (string.IsNullOrWhiteSpace(sourcePath)) return false;
        var fileName = Path.GetFileName(sourcePath).ToLowerInvariant();
        return fileName is "menu_map_pcvr.txd" or "menu_map_upstate_pcvr.txd";
    }

    internal static int SelectBlockDim(string? sourcePath, int width, int height)
    {
        if (string.IsNullOrWhiteSpace(sourcePath))
            return DefaultBlock;
        var fileName = Path.GetFileName(sourcePath).ToLowerInvariant();
        if (fileName is "frontend.txd" or "menu.txd" or "fonts.txd" or "hud.txd"
            or "menu_map_quest.txd" or "menu_map_upstate_quest.txd"
            or "menu_map_pcvr.txd" or "menu_map_upstate_pcvr.txd")
            return 4;
        if (width >= 8 && height >= 8 &&
            (fileName.StartsWith("lod", StringComparison.Ordinal) ||
             fileName.Contains("_lod", StringComparison.Ordinal)))
            return 8;
        return DefaultBlock;
    }

    internal static byte[] DownsampleAlphaWeightedBgra(byte[] src, int srcWidth, int srcHeight, int dstWidth, int dstHeight) =>
        RenderWareTextureDecoder.DownsampleAlphaWeightedBgra(src, srcWidth, srcHeight, dstWidth, dstHeight);

    public static string? FindEncoder(ManagerSettings settings)
    {
        var names = string.IsNullOrWhiteSpace(settings.AstcEncoder)
            ? new[] { "astcenc", "astcenc-sse2", "astcenc-neon" }
            : new[] { settings.AstcEncoder };
        return names.Select(Paths.FindExecutable).FirstOrDefault(path => path is not null);
    }

    public static async Task<int> Build(string root, string encoder, ICommandRunner runner, PrivateLog log, CancellationToken token,
        IReadOnlyList<string>? extraRoots = null, string? outputPath = null)
    {
        log.Write("Encoding Quest ASTC textures locally (alpha-weighted mipmaps, tiered blocks). This can take several minutes.");
        var destination = string.IsNullOrWhiteSpace(outputPath)
            ? Path.Combine(root, "texture-cache-astc.bin")
            : Path.GetFullPath(outputPath);
        var scratchParent = Path.GetDirectoryName(destination) ?? Path.GetDirectoryName(root)!;
        Directory.CreateDirectory(scratchParent);
        using var scratch = new TemporaryDirectory(scratchParent);
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var pending = new List<RenderWareTextureDecoder.RawTexture>();
        var entries = new List<(string Key, long Offset, int Width, int Height, int Levels, bool Alpha, byte Flags, byte MinAlpha, byte MaxAlpha, byte BlockDim)>();
        int nextProgress = 500;
        const int maxEntries = 65536;
        using (var writer = new BinaryWriter(File.Create(Path.Combine(scratch.Path, "cache.bin"))))
        {
            writer.Write("LCVASTC2"u8);
            writer.Write(0L);
            writer.Write(0);
            async Task Flush()
            {
                if (pending.Count == 0) return;
                var encoded = new Encoded?[pending.Count];
                await Parallel.ForEachAsync(Enumerable.Range(0, pending.Count),
                    new ParallelOptions { MaxDegreeOfParallelism = Math.Clamp(Environment.ProcessorCount / 2, 1, 8), CancellationToken = token },
                    async (index, cancellation) =>
                    {
                        encoded[index] = await Encode(pending[index].Source, pending[index].SourcePath, encoder, runner,
                            Path.Combine(scratch.Path, index.ToString()), cancellation);
                    });
                for (int i = 0; i < pending.Count; i++)
                {
                    if (encoded[i] is not { } texture) continue;
                    entries.Add((pending[i].Key, writer.BaseStream.Position, texture.Width, texture.Height, texture.Levels.Count, texture.Alpha, texture.Flags, texture.MinAlpha, texture.MaxAlpha, (byte)texture.BlockDim));
                    foreach (var level in texture.Levels) writer.Write(level);
                }
                pending.Clear();
                if (entries.Count >= nextProgress)
                {
                    log.Write($"Encoded {entries.Count} unique Quest textures.");
                    nextProgress = entries.Count + 500;
                }
            }
            foreach (var (sourcePath, dictionary) in RenderWareTextureDecoder.EnumerateDictionaries(root, token))
            {
                foreach (var texture in RenderWareTextureDecoder.ReadD3D8Textures(dictionary, sourcePath))
                {
                    token.ThrowIfCancellationRequested();
                    if (!seen.Add(texture.Key)) continue;
                    pending.Add(texture);
                    if (pending.Count == 16) await Flush();
                }
            }
            await Flush();

            if (extraRoots is { Count: > 0 })
            {
                foreach (var extraRoot in extraRoots)
                {
                    token.ThrowIfCancellationRequested();
                    if (string.IsNullOrWhiteSpace(extraRoot) || !Directory.Exists(extraRoot)) continue;
                    if (entries.Count >= maxEntries)
                    {
                        log.Write($"Quest ASTC cache reached {maxEntries:N0} entries; skipping remaining mod roots.");
                        break;
                    }
                    var beforeCount = entries.Count;
                    var modLabel = Path.GetFileName(Path.TrimEndingDirectorySeparator(extraRoot));
                    try
                    {
                        foreach (var (sourcePath, dictionary) in RenderWareTextureDecoder.EnumerateDictionaries(extraRoot, token))
                        {
                            if (IsPcvrOnlyDictionary(sourcePath)) continue;
                            foreach (var texture in RenderWareTextureDecoder.ReadD3D8Textures(dictionary, sourcePath))
                            {
                                token.ThrowIfCancellationRequested();
                                if (entries.Count + pending.Count >= maxEntries) break;
                                if (!seen.Add(texture.Key)) continue;
                                pending.Add(texture);
                                if (pending.Count == 16) await Flush();
                            }
                            if (entries.Count + pending.Count >= maxEntries) break;
                        }
                        await Flush();
                    }
                    catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
                    {
                        pending.Clear();
                        log.Write($"Skipping unreadable mod textures in {modLabel}: {ex.Message}");
                        continue;
                    }
                    var added = entries.Count - beforeCount;
                    if (added > 0)
                        log.Write($"Encoded {added:N0} additional ASTC texture(s) from mod '{modLabel}'.");
                }
            }

            if (entries.Count == 0) throw new InvalidDataException("No compatible D3D8 textures were found for the ASTC cache.");
            if (entries.Count > maxEntries) throw new InvalidDataException("Quest ASTC cache has too many textures.");
            var indexOffset = writer.BaseStream.Position;
            foreach (var entry in entries)
            {
                writer.Write(Encoding.ASCII.GetBytes(entry.Key));
                writer.Write(entry.Offset);
                writer.Write((ushort)entry.Width);
                writer.Write((ushort)entry.Height);
                writer.Write((byte)entry.Levels);
                writer.Write(entry.Alpha);
                writer.Write(entry.Flags);
                writer.Write(entry.MinAlpha);
                writer.Write(entry.MaxAlpha);
                writer.Write(entry.BlockDim);
            }
            writer.BaseStream.Position = 8;
            writer.Write(indexOffset);
            writer.Write(entries.Count);
        }
        token.ThrowIfCancellationRequested();
        File.Move(Path.Combine(scratch.Path, "cache.bin"), destination, overwrite: true);
        log.Write($"Quest ASTC cache prepared with {entries.Count} unique textures. {seen.Count - entries.Count} unsupported textures will use the original loader.");
        return entries.Count;
    }

    private sealed class TemporaryDirectory : IDisposable
    {
        public string Path { get; }
        public TemporaryDirectory(string parent)
        {
            Path = System.IO.Path.Combine(parent, ".astc-" + Guid.NewGuid().ToString("N"));
            Directory.CreateDirectory(Path);
        }
        public void Dispose() => Directory.Delete(Path, recursive: true);
    }

    private static async Task<Encoded?> Encode(byte[] source, string sourcePath, string encoder, ICommandRunner runner, string scratch, CancellationToken token)
    {
        if (source.Length < 88) return null;
        int width = RenderWareTextureDecoder.U16(source, 80), height = RenderWareTextureDecoder.U16(source, 82);
        int blockDim = SelectBlockDim(sourcePath, width, height);
        string blockArg = $"{blockDim}x{blockDim}";
        var decoded = RenderWareTextureDecoder.DecodeD3D8Texture(source, allowMipSynthesis: blockDim != 4, token);
        if (decoded is null) return null;

        var output = new List<byte[]>(decoded.Levels.Count);
        for (int level = 0; level < decoded.Levels.Count; level++)
        {
            token.ThrowIfCancellationRequested();
            var (w, h, bgra) = decoded.Levels[level];
            var tga = new byte[18 + bgra.Length];
            tga[2] = 2;
            BinaryPrimitives.WriteUInt16LittleEndian(tga.AsSpan(12), (ushort)w);
            BinaryPrimitives.WriteUInt16LittleEndian(tga.AsSpan(14), (ushort)h);
            tga[16] = 32;
            tga[17] = 0x28; // top-left origin, eight alpha bits
            Buffer.BlockCopy(bgra, 0, tga, 18, bgra.Length);

            var input = scratch + ".tga";
            var encoded = scratch + ".astc";
            await File.WriteAllBytesAsync(input, tga, token);
            File.Delete(encoded);
            await runner.Run(encoder, ["-cl", input, encoded, blockArg, "-medium", "-j", "1", "-silent"], showOutput: false, token: token);
            var bytes = await File.ReadAllBytesAsync(encoded, token);
            if (bytes.Length != 16 + ((w + blockDim - 1) / blockDim) * ((h + blockDim - 1) / blockDim) * 16 ||
                RenderWareTextureDecoder.U32(bytes, 0) != 0x5CA1AB13 || bytes[4] != blockDim || bytes[5] != blockDim || bytes[6] != 1 ||
                RenderWareTextureDecoder.U24(bytes, 7) != w || RenderWareTextureDecoder.U24(bytes, 10) != h || RenderWareTextureDecoder.U24(bytes, 13) != 1)
                throw new InvalidDataException("astcenc returned a texture with an unexpected format or size.");
            output.Add(bytes[16..]);
        }
        return new Encoded(decoded.Width, decoded.Height, decoded.Alpha, decoded.Flags, decoded.MinAlpha, decoded.MaxAlpha, blockDim, output);
    }
}
