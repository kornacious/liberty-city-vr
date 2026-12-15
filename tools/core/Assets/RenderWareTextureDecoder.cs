using System.Buffers.Binary;
using System.Security.Cryptography;
using System.Text;

namespace LibertyManager;

/// <summary>
/// Shared RenderWare .txd / .img+.dir scanner, D3D8 texture decoder (raw, paletted, DXT1/3/5 -> BGRA32),
/// and alpha-weighted mipmap generator used by both Quest ASTC and PCVR BC7 offline texture caches.
/// </summary>
internal static class RenderWareTextureDecoder
{
    internal const byte FlagAlphaWeightedMips = 1 << 0;
    internal const byte FlagAlphaRangeValid = 1 << 1;
    internal const int MaxDimension = 4096;
    internal const int MaxDictionaryBytes = 64 * 1024 * 1024;

    internal sealed record RawTexture(string Key, byte[] Source, string SourcePath);
    internal sealed record DecodedTexture(
        int Width,
        int Height,
        bool Alpha,
        byte Flags,
        byte MinAlpha,
        byte MaxAlpha,
        List<(int Width, int Height, byte[] Bgra)> Levels);

    // Matches librw's vkraster.cpp alpha-weighted box filter on BGRA32 payloads
    // so alpha-masked foliage/fences carry clean mip chains with zero dark halos.
    internal static byte[] DownsampleAlphaWeightedBgra(byte[] src, int srcWidth, int srcHeight, int dstWidth, int dstHeight)
    {
        var dst = new byte[dstWidth * dstHeight * 4];
        for (int y = 0; y < dstHeight; y++)
        {
            int y0 = y * 2;
            int y1 = y0 + 1 < srcHeight ? y0 + 1 : y0;
            for (int x = 0; x < dstWidth; x++)
            {
                int x0 = x * 2;
                int x1 = x0 + 1 < srcWidth ? x0 + 1 : x0;
                int o00 = (y0 * srcWidth + x0) * 4;
                int o10 = (y0 * srcWidth + x1) * 4;
                int o01 = (y1 * srcWidth + x0) * 4;
                int o11 = (y1 * srcWidth + x1) * 4;
                int a00 = src[o00 + 3], a10 = src[o10 + 3], a01 = src[o01 + 3], a11 = src[o11 + 3];
                int sumA = a00 + a10 + a01 + a11;
                int outOff = (y * dstWidth + x) * 4;
                if (sumA == 0)
                {
                    dst[outOff + 0] = (byte)((src[o00 + 0] + src[o10 + 0] + src[o01 + 0] + src[o11 + 0] + 2) / 4);
                    dst[outOff + 1] = (byte)((src[o00 + 1] + src[o10 + 1] + src[o01 + 1] + src[o11 + 1] + 2) / 4);
                    dst[outOff + 2] = (byte)((src[o00 + 2] + src[o10 + 2] + src[o01 + 2] + src[o11 + 2] + 2) / 4);
                }
                else
                {
                    int half = sumA / 2;
                    dst[outOff + 0] = (byte)((src[o00 + 0] * a00 + src[o10 + 0] * a10 + src[o01 + 0] * a01 + src[o11 + 0] * a11 + half) / sumA);
                    dst[outOff + 1] = (byte)((src[o00 + 1] * a00 + src[o10 + 1] * a10 + src[o01 + 1] * a01 + src[o11 + 1] * a11 + half) / sumA);
                    dst[outOff + 2] = (byte)((src[o00 + 2] * a00 + src[o10 + 2] * a10 + src[o01 + 2] * a01 + src[o11 + 2] * a11 + half) / sumA);
                }
                dst[outOff + 3] = (byte)((sumA + 2) / 4);
            }
        }
        return dst;
    }

    internal static IEnumerable<(string SourcePath, byte[] Bytes)> EnumerateDictionaries(string root, CancellationToken token)
    {
        foreach (var path in OriginalXboxModels.SafeFiles(root).Order(StringComparer.Ordinal))
        {
            token.ThrowIfCancellationRequested();
            var extension = Path.GetExtension(path);
            if (extension.Equals(".txd", StringComparison.OrdinalIgnoreCase))
            {
                using var file = File.OpenRead(path);
                if (file.Length <= MaxDictionaryBytes)
                    yield return (Path.GetRelativePath(root, path).Replace('\\', '/'), ReadBytes(file, (int)file.Length));
            }
            if (!extension.Equals(".img", StringComparison.OrdinalIgnoreCase)) continue;
            var directory = Path.ChangeExtension(path, ".dir");
            if (!File.Exists(directory)) continue;
            using var archive = File.OpenRead(path);
            using var index = File.OpenRead(directory);
            if (index.Length == 0 || index.Length % 32 != 0)
            {
                if (index.Length % 32 != 0)
                    throw new InvalidDataException("Invalid IMG directory: " + Path.GetFileName(directory));
                continue;
            }
            var entry = new byte[32];
            while (index.Position < index.Length)
            {
                token.ThrowIfCancellationRequested();
                index.ReadExactly(entry);
                var name = Encoding.ASCII.GetString(entry, 8, 24).TrimEnd('\0');
                if (!name.EndsWith(".txd", StringComparison.OrdinalIgnoreCase)) continue;
                var offset = U32(entry, 0) * 2048L;
                var size = U32(entry, 4) * 2048L;
                if (size == 0 || offset + size > archive.Length)
                    throw new InvalidDataException("Invalid IMG texture entry: " + name);
                if (size > MaxDictionaryBytes) continue;
                archive.Position = offset;
                yield return (name, ReadBytes(archive, (int)size));
            }
        }
    }

    // RenderWare texture dictionary -> texture native -> struct, each with a 12-byte chunk header.
    internal static IEnumerable<RawTexture> ReadD3D8Textures(byte[] dictionary, string sourcePath)
    {
        if (dictionary.Length < 12 || U32(dictionary, 0) != 0x16) yield break;
        var end = ChunkEnd(dictionary, 0, dictionary.Length);
        for (int offset = 12; offset < end;)
        {
            var next = ChunkEnd(dictionary, offset, end);
            if (U32(dictionary, offset) == 0x15)
            {
                for (int child = offset + 12; child < next;)
                {
                    var childEnd = ChunkEnd(dictionary, child, next);
                    if (U32(dictionary, child) == 1 && childEnd - child >= 100 && U32(dictionary, child + 12) == 8)
                    {
                        var bytes = dictionary[(child + 12)..childEnd];
                        yield return new RawTexture(Convert.ToHexString(SHA256.HashData(bytes)), bytes, sourcePath);
                        break;
                    }
                    child = childEnd;
                }
            }
            offset = next;
        }
    }

    internal static DecodedTexture? DecodeD3D8Texture(byte[] source, bool allowMipSynthesis, CancellationToken token)
    {
        if (source.Length < 88) return null;
        int format = (int)U32(source, 72), width = U16(source, 80), height = U16(source, 82);
        int levels = source[85], compression = source[87], layout = format & 0xf00;
        bool paletted = (format & 0x6000) != 0, formatAlpha = layout is 0x100 or 0x300 or 0x500;
        int offset = 88 + ((format & 0x4000) != 0 ? 128 : paletted ? 1024 : 0);
        int maxPossibleLevels = System.Numerics.BitOperations.Log2((uint)Math.Max(width, height)) + 1;
        if (width is < 1 or > MaxDimension || height is < 1 or > MaxDimension || levels < 1 ||
            levels > maxPossibleLevels ||
            compression is not (0 or 1 or 3 or 5) ||
            (!paletted && compression == 0 && layout is not (0x100 or 0x200 or 0x300 or 0x400 or 0x500 or 0x600)))
            return null;

        bool synthesizeMips = allowMipSynthesis && levels == 1 && Math.Max(width, height) >= 4;
        int totalLevels = synthesizeMips ? maxPossibleLevels : levels;

        var decodedLevels = new List<(int Width, int Height, byte[] Bgra)>(totalLevels);
        byte minAlpha = 255, maxAlpha = 0;

        for (int level = 0; level < levels; level++)
        {
            token.ThrowIfCancellationRequested();
            if (source.Length - offset < 4) return null;
            var size = U32(source, offset);
            int w = Math.Max(1, width >> level), h = Math.Max(1, height >> level);
            int bpp = paletted || layout == 0x400 ? 1 : layout is 0x500 or 0x600 ? 4 : 2;
            int expected = compression == 0 ? w * h * bpp : ((w + 3) / 4) * ((h + 3) / 4) * (compression == 1 ? 8 : 16);
            offset += 4;
            if (size < expected || size > source.Length - offset) return null;
            var tga = new byte[18 + w * h * 4];
            if (compression == 0) DecodeRaw(source, offset, tga, w * h, layout, bpp, paletted, formatAlpha);
            else DecodeDxt(source, offset, tga, w, h, compression);
            offset += (int)size;
            var bgra = new byte[w * h * 4];
            Buffer.BlockCopy(tga, 18, bgra, 0, bgra.Length);
            for (int i = 3; i < bgra.Length; i += 4)
            {
                byte a = bgra[i];
                if (a < minAlpha) minAlpha = a;
                if (a > maxAlpha) maxAlpha = a;
            }
            decodedLevels.Add((w, h, bgra));
        }

        if (synthesizeMips)
        {
            var prev = decodedLevels[0];
            for (int level = 1; level < totalLevels; level++)
            {
                token.ThrowIfCancellationRequested();
                int w = Math.Max(1, prev.Width / 2);
                int h = Math.Max(1, prev.Height / 2);
                var nextBgra = DownsampleAlphaWeightedBgra(prev.Bgra, prev.Width, prev.Height, w, h);
                for (int i = 3; i < nextBgra.Length; i += 4)
                {
                    byte a = nextBgra[i];
                    if (a < minAlpha) minAlpha = a;
                    if (a > maxAlpha) maxAlpha = a;
                }
                prev = (w, h, nextBgra);
                decodedLevels.Add(prev);
            }
        }

        bool alpha = minAlpha < 255;
        byte flags = FlagAlphaRangeValid;
        if (synthesizeMips || (!alpha && totalLevels > 1))
            flags |= FlagAlphaWeightedMips;

        return new DecodedTexture(width, height, alpha, flags, minAlpha, maxAlpha, decodedLevels);
    }

    private static byte[] ReadBytes(Stream file, int size)
    {
        var bytes = new byte[size];
        file.ReadExactly(bytes);
        return bytes;
    }

    private static int ChunkEnd(byte[] bytes, int offset, int end)
    {
        if (end - offset < 12 || U32(bytes, offset + 4) > (uint)(end - offset - 12))
            throw new InvalidDataException("Truncated RenderWare texture chunk.");
        return offset + 12 + (int)U32(bytes, offset + 4);
    }

    private static void DecodeRaw(byte[] source, int offset, byte[] tga, int count, int layout, int bpp, bool paletted, bool alpha)
    {
        for (int i = 0, dest = 18; i < count; i++, offset += bpp, dest += 4)
        {
            if (paletted)
            {
                int entry = source[offset];
                int start = 88 + entry * 4;
                if (start + 4 > 88 + (((U32(source, 72) & 0x4000) != 0) ? 128 : 1024))
                    throw new InvalidDataException("Texture palette index is out of range.");
                tga[dest] = source[start + 2];
                tga[dest + 1] = source[start + 1];
                tga[dest + 2] = source[start];
                tga[dest + 3] = alpha ? source[start + 3] : (byte)255;
            }
            else if (bpp == 4)
            {
                Array.Copy(source, offset, tga, dest, 3);
                tga[dest + 3] = alpha ? source[offset + 3] : (byte)255;
            }
            else if (bpp == 1)
            {
                tga[dest] = tga[dest + 1] = tga[dest + 2] = source[offset];
                tga[dest + 3] = 255;
            }
            else
            {
                int c = U16(source, offset);
                uint pixel = layout switch
                {
                    0x100 => Pixel(Scale(c, 0, 31), Scale(c, 5, 31), Scale(c, 10, 31), (c >> 15) * 255),
                    0x200 => Color565(c),
                    _ => Pixel(Scale(c, 0, 15), Scale(c, 4, 15), Scale(c, 8, 15), Scale(c, 12, 15))
                };
                BinaryPrimitives.WriteUInt32LittleEndian(tga.AsSpan(dest), pixel);
            }
        }
    }

    private static void DecodeDxt(byte[] source, int offset, byte[] tga, int width, int height, int compression)
    {
        Span<uint> colors = stackalloc uint[4];
        Span<int> alphas = stackalloc int[8];
        for (int y = 0; y < height; y += 4)
        for (int x = 0; x < width; x += 4, offset += compression == 1 ? 8 : 16)
        {
            int colorStart = offset + (compression == 1 ? 0 : 8);
            int first = U16(source, colorStart), second = U16(source, colorStart + 2);
            colors[0] = Color565(first);
            colors[1] = Color565(second);
            bool threeColors = compression == 1 && first <= second;
            colors[2] = Blend(colors[0], colors[1], threeColors ? 1 : 2, threeColors ? 2 : 3);
            colors[3] = threeColors ? 0 : Blend(colors[0], colors[1], 1, 3);
            uint selectors = U32(source, colorStart + 4);
            ulong alphaSelectors = compression == 1 ? 0 : BinaryPrimitives.ReadUInt64LittleEndian(source.AsSpan(offset));
            if (compression == 5)
            {
                alphas[0] = source[offset];
                alphas[1] = source[offset + 1];
                int count = alphas[0] > alphas[1] ? 8 : 6;
                for (int i = 2; i < count; i++)
                    alphas[i] = ((count - i) * alphas[0] + (i - 1) * alphas[1]) / (count - 1);
                if (count == 6) { alphas[6] = 0; alphas[7] = 255; }
                alphaSelectors >>= 16;
            }
            for (int row = 0; row < Math.Min(4, height - y); row++)
            for (int column = 0; column < Math.Min(4, width - x); column++)
            {
                int index = row * 4 + column;
                uint color = colors[(int)(selectors >> (index * 2) & 3)];
                if (compression == 3) color = (color & 0xffffff) | (uint)((alphaSelectors >> (index * 4) & 15) * 17) << 24;
                if (compression == 5) color = (color & 0xffffff) | (uint)alphas[(int)(alphaSelectors >> (index * 3) & 7)] << 24;
                BinaryPrimitives.WriteUInt32LittleEndian(tga.AsSpan(18 + ((y + row) * width + x + column) * 4), color);
            }
        }
    }

    private static int Scale(int value, int shift, int mask) => ((value >> shift) & mask) * 255 / mask;
    private static uint Pixel(int b, int g, int r, int a) => (uint)b | (uint)g << 8 | (uint)r << 16 | (uint)a << 24;
    private static uint Color565(int color) => Pixel(Scale(color, 0, 31), Scale(color, 5, 63), Scale(color, 11, 31), 255);
    private static uint Blend(uint a, uint b, int weight, int divisor)
    {
        int Channel(int shift) => ((int)(a >> shift & 255) * weight + (int)(b >> shift & 255) * (divisor - weight)) / divisor;
        return Pixel(Channel(0), Channel(8), Channel(16), 255);
    }
    internal static int U16(byte[] bytes, int offset) => BinaryPrimitives.ReadUInt16LittleEndian(bytes.AsSpan(offset));
    internal static uint U32(byte[] bytes, int offset) => BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(offset));
    internal static int U24(byte[] bytes, int offset) =>
        bytes[offset] | bytes[offset + 1] << 8 | bytes[offset + 2] << 16;
}
