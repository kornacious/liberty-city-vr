using System.Text;

namespace LibertyManager;

/// <summary>
/// Pure C#, zero-dependency, multithreaded BC7 Mode 6 offline texture cache builder for PCVR.
/// Produces "LCVBC7_1" (texture-cache-bc7.bin) matching overlay/src/core/QuestBc7Cache.h
/// for both Classic PC and Original Xbox variants with pre-baked alpha-weighted mip chains.
/// </summary>
public static class Bc7TextureCache
{
    public const string FileName = "texture-cache-bc7.bin";
    private const int MaxEntries = 65536;

    // Exact Khronos Vulkan / D3D11 4-bit BC7 interpolation weights (out of 64).
    private static readonly int[] Weights4 = [0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64];

    private sealed record Encoded(int Width, int Height, bool Alpha, byte Flags, byte MinAlpha, byte MaxAlpha, List<byte[]> Levels);

    public static async Task<int> BuildAsync(string root, PrivateLog log, CancellationToken token, bool throwIfEmpty = true,
        IReadOnlyList<string>? extraRoots = null)
    {
        log.Write("Encoding PCVR BC7 textures locally (Mode 6 RGBA, alpha-weighted mipmaps)...");
        var tempFile = Path.Combine(root, ".bc7-cache-" + Guid.NewGuid().ToString("N") + ".tmp");
        var seen = new HashSet<string>(StringComparer.Ordinal);
        var pending = new List<RenderWareTextureDecoder.RawTexture>();
        var entries = new List<(string Key, long Offset, int Width, int Height, int Levels, bool Alpha, byte Flags, byte MinAlpha, byte MaxAlpha)>();
        int nextProgress = 500;
        var parallelOptions = new ParallelOptions
        {
            MaxDegreeOfParallelism = Math.Clamp(Environment.ProcessorCount, 1, 16),
            CancellationToken = token
        };

        try
        {
            using (var writer = new BinaryWriter(File.Create(tempFile)))
            {
                writer.Write("LCVBC7_1"u8);
                writer.Write(0L);
                writer.Write(0);

                void Flush()
                {
                    if (pending.Count == 0) return;
                    var encoded = new Encoded?[pending.Count];
                    Parallel.For(0, pending.Count, parallelOptions, index =>
                    {
                        encoded[index] = EncodeTexture(pending[index].Source, pending[index].SourcePath, token);
                    });

                    for (int i = 0; i < pending.Count; i++)
                    {
                        if (encoded[i] is not { } texture) continue;
                        entries.Add((pending[i].Key, writer.BaseStream.Position, texture.Width, texture.Height,
                            texture.Levels.Count, texture.Alpha, texture.Flags, texture.MinAlpha, texture.MaxAlpha));
                        foreach (var level in texture.Levels)
                            writer.Write(level);
                    }
                    pending.Clear();
                    if (entries.Count >= nextProgress)
                    {
                        log.Write($"Encoded {entries.Count} unique PCVR BC7 textures.");
                        nextProgress = entries.Count + 500;
                    }
                }

                await Task.Run(() =>
                {
                    foreach (var (sourcePath, dictionary) in RenderWareTextureDecoder.EnumerateDictionaries(root, token))
                    {
                        foreach (var texture in RenderWareTextureDecoder.ReadD3D8Textures(dictionary, sourcePath))
                        {
                            token.ThrowIfCancellationRequested();
                            if (!seen.Add(texture.Key)) continue;
                            pending.Add(texture);
                            if (pending.Count == 64) Flush();
                        }
                    }
                    Flush();

                    if (extraRoots is { Count: > 0 })
                    {
                        foreach (var extraRoot in extraRoots)
                        {
                            token.ThrowIfCancellationRequested();
                            if (string.IsNullOrWhiteSpace(extraRoot) || !Directory.Exists(extraRoot)) continue;
                            if (entries.Count >= MaxEntries)
                            {
                                log.Write($"PCVR BC7 cache reached {MaxEntries:N0} entries; skipping remaining mod roots.");
                                break;
                            }
                            var beforeCount = entries.Count;
                            var modLabel = Path.GetFileName(Path.TrimEndingDirectorySeparator(extraRoot));
                            try
                            {
                                foreach (var (sourcePath, dictionary) in RenderWareTextureDecoder.EnumerateDictionaries(extraRoot, token))
                                {
                                    if (IsQuestOnlyDictionary(sourcePath)) continue;
                                    foreach (var texture in RenderWareTextureDecoder.ReadD3D8Textures(dictionary, sourcePath))
                                    {
                                        token.ThrowIfCancellationRequested();
                                        if (entries.Count + pending.Count >= MaxEntries) break;
                                        if (!seen.Add(texture.Key)) continue;
                                        pending.Add(texture);
                                        if (pending.Count == 64) Flush();
                                    }
                                    if (entries.Count + pending.Count >= MaxEntries) break;
                                }
                                Flush();
                            }
                            catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException)
                            {
                                pending.Clear();
                                log.Write($"Skipping unreadable mod textures in {modLabel}: {ex.Message}");
                                continue;
                            }
                            var added = entries.Count - beforeCount;
                            if (added > 0)
                                log.Write($"Encoded {added:N0} additional BC7 texture(s) from mod '{modLabel}'.");
                        }
                    }
                }, token);

                if (entries.Count == 0)
                {
                    if (throwIfEmpty)
                        throw new InvalidDataException("No compatible D3D8 textures were found for the PCVR BC7 cache.");
                    log.Write("No compatible D3D8 textures found; skipping PCVR BC7 texture cache.");
                    return 0;
                }
                if (entries.Count > MaxEntries)
                    throw new InvalidDataException("PCVR BC7 cache has too many textures.");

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
                }

                writer.BaseStream.Position = 8;
                writer.Write(indexOffset);
                writer.Write(entries.Count);
            }

            token.ThrowIfCancellationRequested();
            File.Move(tempFile, Path.Combine(root, FileName), overwrite: true);
            log.Write($"PCVR BC7 cache prepared with {entries.Count} unique textures ({seen.Count - entries.Count} unsupported will use the original loader).");
            return entries.Count;
        }
        finally
        {
            try { if (File.Exists(tempFile)) File.Delete(tempFile); } catch (Exception) { }
        }
    }

    private static bool IsQuestOnlyDictionary(string? sourcePath)
    {
        if (string.IsNullOrWhiteSpace(sourcePath)) return false;
        var fileName = Path.GetFileName(sourcePath).ToLowerInvariant();
        return fileName is "menu_map_quest.txd" or "menu_map_upstate_quest.txd";
    }

    private static bool IsUiDictionary(string? sourcePath)
    {
        if (string.IsNullOrWhiteSpace(sourcePath)) return false;
        var fileName = Path.GetFileName(sourcePath).ToLowerInvariant();
        return fileName is "frontend.txd" or "menu.txd" or "fonts.txd" or "hud.txd"
            or "menu_map_pcvr.txd" or "menu_map_upstate_pcvr.txd"
            or "menu_map_quest.txd" or "menu_map_upstate_quest.txd";
    }

    private static Encoded? EncodeTexture(byte[] source, string sourcePath, CancellationToken token)
    {
        var decoded = RenderWareTextureDecoder.DecodeD3D8Texture(source, allowMipSynthesis: !IsUiDictionary(sourcePath), token);
        if (decoded is null) return null;

        var levels = new List<byte[]>(decoded.Levels.Count);
        foreach (var (w, h, bgra) in decoded.Levels)
        {
            token.ThrowIfCancellationRequested();
            levels.Add(EncodeBgraSurfaceToBc7(bgra, w, h));
        }

        return new Encoded(decoded.Width, decoded.Height, decoded.Alpha, decoded.Flags, decoded.MinAlpha, decoded.MaxAlpha, levels);
    }

    internal static byte[] EncodeBgraSurfaceToBc7(ReadOnlySpan<byte> bgra, int width, int height)
    {
        int blocksX = (width + 3) / 4;
        int blocksY = (height + 3) / 4;
        var output = new byte[blocksX * blocksY * 16];
        Span<byte> blockRgba = stackalloc byte[64];

        int outOffset = 0;
        for (int by = 0; by < blocksY; by++)
        {
            int py0 = by * 4;
            for (int bx = 0; bx < blocksX; bx++)
            {
                int px0 = bx * 4;
                for (int row = 0; row < 4; row++)
                {
                    int sy = py0 + row < height ? py0 + row : height - 1;
                    int rowBase = sy * width;
                    for (int col = 0; col < 4; col++)
                    {
                        int sx = px0 + col < width ? px0 + col : width - 1;
                        int srcOff = (rowBase + sx) * 4;
                        int dstOff = (row * 4 + col) * 4;
                        blockRgba[dstOff + 0] = bgra[srcOff + 2]; // R
                        blockRgba[dstOff + 1] = bgra[srcOff + 1]; // G
                        blockRgba[dstOff + 2] = bgra[srcOff + 0]; // B
                        blockRgba[dstOff + 3] = bgra[srcOff + 3]; // A
                    }
                }
                EncodeBlockMode6(blockRgba, output.AsSpan(outOffset, 16));
                outOffset += 16;
            }
        }
        return output;
    }

    /// <summary>
    /// Encodes a 4x4 RGBA8 block (64 bytes, row-major R,G,B,A) into a spec-compliant 16-byte BC7 Mode 6 block:
    /// 7-bit mode prefix (0x40), 7-bit RGBA endpoints x2, 2 unique p-bits (full 8-bit endpoint precision),
    /// and 16x 4-bit indices (anchor index 0 uses 3 bits with implicit MSB 0).
    /// </summary>
    internal static void EncodeBlockMode6(ReadOnlySpan<byte> rgba, Span<byte> outBlock)
    {
        // 1. Compute mean and bounding box.
        float meanR = 0, meanG = 0, meanB = 0, meanA = 0;
        int minR = 255, minG = 255, minB = 255, minA = 255;
        int maxR = 0, maxG = 0, maxB = 0, maxA = 0;
        for (int i = 0; i < 16; i++)
        {
            int o = i * 4;
            int r = rgba[o], g = rgba[o + 1], b = rgba[o + 2], a = rgba[o + 3];
            meanR += r; meanG += g; meanB += b; meanA += a;
            if (r < minR) minR = r; if (r > maxR) maxR = r;
            if (g < minG) minG = g; if (g > maxG) maxG = g;
            if (b < minB) minB = b; if (b > maxB) maxB = b;
            if (a < minA) minA = a; if (a > maxA) maxA = a;
        }
        meanR *= 0.0625f; meanG *= 0.0625f; meanB *= 0.0625f; meanA *= 0.0625f;

        float e0r = minR, e0g = minG, e0b = minB, e0a = minA;
        float e1r = maxR, e1g = maxG, e1b = maxB, e1a = maxA;

        bool isSolid = minR == maxR && minG == maxG && minB == maxB && minA == maxA;
        if (!isSolid)
        {
            // 2. Principal axis via symmetric 4x4 covariance matrix + 4 power iterations.
            float c00 = 0, c01 = 0, c02 = 0, c03 = 0;
            float c11 = 0, c12 = 0, c13 = 0;
            float c22 = 0, c23 = 0, c33 = 0;
            for (int i = 0; i < 16; i++)
            {
                int o = i * 4;
                float dr = rgba[o] - meanR;
                float dg = rgba[o + 1] - meanG;
                float db = rgba[o + 2] - meanB;
                float da = rgba[o + 3] - meanA;
                c00 += dr * dr; c01 += dr * dg; c02 += dr * db; c03 += dr * da;
                c11 += dg * dg; c12 += dg * db; c13 += dg * da;
                c22 += db * db; c23 += db * da; c33 += da * da;
            }

            float ax = maxR - minR, ay = maxG - minG, az = maxB - minB, aw = maxA - minA;
            for (int iter = 0; iter < 4; iter++)
            {
                float nx = c00 * ax + c01 * ay + c02 * az + c03 * aw;
                float ny = c01 * ax + c11 * ay + c12 * az + c13 * aw;
                float nz = c02 * ax + c12 * ay + c22 * az + c23 * aw;
                float nw = c03 * ax + c13 * ay + c23 * az + c33 * aw;
                float len = MathF.Sqrt(nx * nx + ny * ny + nz * nz + nw * nw);
                if (len < 1e-6f) break;
                float inv = 1.0f / len;
                ax = nx * inv; ay = ny * inv; az = nz * inv; aw = nw * inv;
            }

            float minDot = float.MaxValue, maxDot = float.MinValue;
            int minIdx = 0, maxIdx = 0;
            for (int i = 0; i < 16; i++)
            {
                int o = i * 4;
                float d = (rgba[o] - meanR) * ax + (rgba[o + 1] - meanG) * ay +
                          (rgba[o + 2] - meanB) * az + (rgba[o + 3] - meanA) * aw;
                if (d < minDot) { minDot = d; minIdx = i; }
                if (d > maxDot) { maxDot = d; maxIdx = i; }
            }
            e0r = rgba[minIdx * 4 + 0]; e0g = rgba[minIdx * 4 + 1]; e0b = rgba[minIdx * 4 + 2]; e0a = rgba[minIdx * 4 + 3];
            e1r = rgba[maxIdx * 4 + 0]; e1g = rgba[maxIdx * 4 + 1]; e1b = rgba[maxIdx * 4 + 2]; e1a = rgba[maxIdx * 4 + 3];

            // 3. Two rounds of closed-form least-squares endpoint refinement.
            for (int pass = 0; pass < 2; pass++)
            {
                float dr = e1r - e0r, dg = e1g - e0g, db = e1b - e0b, da = e1a - e0a;
                float denom = dr * dr + dg * dg + db * db + da * da;
                if (denom < 1e-4f) break;
                float invDenom = 15.0f / denom;

                float sumA2 = 0, sumB2 = 0, sumAB = 0;
                float sumAr = 0, sumAg = 0, sumAb = 0, sumAa = 0;
                float sumBr = 0, sumBg = 0, sumBb = 0, sumBa = 0;

                for (int i = 0; i < 16; i++)
                {
                    int o = i * 4;
                    float pr = rgba[o], pg = rgba[o + 1], pb = rgba[o + 2], pa = rgba[o + 3];
                    float proj = ((pr - e0r) * dr + (pg - e0g) * dg + (pb - e0b) * db + (pa - e0a) * da) * invDenom;
                    int qi = Math.Clamp((int)MathF.Round(proj), 0, 15);
                    float w = Weights4[qi] * (1.0f / 64.0f);
                    float iw = 1.0f - w;
                    sumA2 += iw * iw;
                    sumB2 += w * w;
                    sumAB += iw * w;
                    sumAr += iw * pr; sumAg += iw * pg; sumAb += iw * pb; sumAa += iw * pa;
                    sumBr += w * pr; sumBg += w * pg; sumBb += w * pb; sumBa += w * pa;
                }

                float det = sumA2 * sumB2 - sumAB * sumAB;
                if (det > 1e-4f)
                {
                    float invDet = 1.0f / det;
                    e0r = Math.Clamp((sumB2 * sumAr - sumAB * sumBr) * invDet, 0f, 255f);
                    e0g = Math.Clamp((sumB2 * sumAg - sumAB * sumBg) * invDet, 0f, 255f);
                    e0b = Math.Clamp((sumB2 * sumAb - sumAB * sumBb) * invDet, 0f, 255f);
                    e0a = Math.Clamp((sumB2 * sumAa - sumAB * sumBa) * invDet, 0f, 255f);
                    e1r = Math.Clamp((sumA2 * sumBr - sumAB * sumAr) * invDet, 0f, 255f);
                    e1g = Math.Clamp((sumA2 * sumBg - sumAB * sumAg) * invDet, 0f, 255f);
                    e1b = Math.Clamp((sumA2 * sumBb - sumAB * sumAb) * invDet, 0f, 255f);
                    e1a = Math.Clamp((sumA2 * sumBa - sumAB * sumAa) * invDet, 0f, 255f);
                }
            }
        }

        // 4. Evaluate all 4 parity-bit pairs (p0, p1) with exact BC7 integer interpolation.
        long bestError = long.MaxValue;
        int bestR0 = 0, bestG0 = 0, bestB0 = 0, bestA0 = 0, bestP0 = 0;
        int bestR1 = 0, bestG1 = 0, bestB1 = 0, bestA1 = 0, bestP1 = 0;
        Span<byte> bestIndices = stackalloc byte[16];
        Span<byte> candIndices = stackalloc byte[16];
        Span<int> palR = stackalloc int[16];
        Span<int> palG = stackalloc int[16];
        Span<int> palB = stackalloc int[16];
        Span<int> palA = stackalloc int[16];

        static int Quant7(float v, int p) => Math.Clamp((int)MathF.Round((v - p) * 0.5f), 0, 127);

        for (int p0 = 0; p0 <= 1; p0++)
        {
            int qR0 = Quant7(e0r, p0), qG0 = Quant7(e0g, p0), qB0 = Quant7(e0b, p0), qA0 = Quant7(e0a, p0);
            int fullR0 = (qR0 << 1) | p0, fullG0 = (qG0 << 1) | p0, fullB0 = (qB0 << 1) | p0, fullA0 = (qA0 << 1) | p0;

            for (int p1 = 0; p1 <= 1; p1++)
            {
                int qR1 = Quant7(e1r, p1), qG1 = Quant7(e1g, p1), qB1 = Quant7(e1b, p1), qA1 = Quant7(e1a, p1);
                int fullR1 = (qR1 << 1) | p1, fullG1 = (qG1 << 1) | p1, fullB1 = (qB1 << 1) | p1, fullA1 = (qA1 << 1) | p1;

                for (int k = 0; k < 16; k++)
                {
                    int w = Weights4[k];
                    int iw = 64 - w;
                    palR[k] = (iw * fullR0 + w * fullR1 + 32) >> 6;
                    palG[k] = (iw * fullG0 + w * fullG1 + 32) >> 6;
                    palB[k] = (iw * fullB0 + w * fullB1 + 32) >> 6;
                    palA[k] = (iw * fullA0 + w * fullA1 + 32) >> 6;
                }

                long err = 0;
                for (int t = 0; t < 16; t++)
                {
                    int o = t * 4;
                    int tr = rgba[o], tg = rgba[o + 1], tb = rgba[o + 2], ta = rgba[o + 3];
                    int bestK = 0;
                    int bestPixelErr = int.MaxValue;
                    for (int k = 0; k < 16; k++)
                    {
                        int dr = tr - palR[k], dg = tg - palG[k], db = tb - palB[k], da = ta - palA[k];
                        int pe = dr * dr + dg * dg + db * db + da * da;
                        if (pe < bestPixelErr)
                        {
                            bestPixelErr = pe;
                            bestK = k;
                            if (pe == 0) break;
                        }
                    }
                    candIndices[t] = (byte)bestK;
                    err += bestPixelErr;
                    if (err >= bestError) break;
                }

                if (err < bestError)
                {
                    bestError = err;
                    bestR0 = qR0; bestG0 = qG0; bestB0 = qB0; bestA0 = qA0; bestP0 = p0;
                    bestR1 = qR1; bestG1 = qG1; bestB1 = qB1; bestA1 = qA1; bestP1 = p1;
                    candIndices.CopyTo(bestIndices);
                    if (err == 0) goto Pack;
                }
            }
        }

    Pack:
        // 5. Enforce anchor index 0 MSB == 0 (index 0 must be in 0..7).
        if (bestIndices[0] >= 8)
        {
            (bestR0, bestR1) = (bestR1, bestR0);
            (bestG0, bestG1) = (bestG1, bestG0);
            (bestB0, bestB1) = (bestB1, bestB0);
            (bestA0, bestA1) = (bestA1, bestA0);
            (bestP0, bestP1) = (bestP1, bestP0);
            for (int t = 0; t < 16; t++)
                bestIndices[t] = (byte)(15 - bestIndices[t]);
        }

        // 6. Pack 128-bit BC7 Mode 6 bitstream LSB-first.
        outBlock.Clear();
        int bitPos = 0;
        WriteBits(outBlock, ref bitPos, 0x40, 7); // Mode 6: bits 0..5 = 0, bit 6 = 1
        WriteBits(outBlock, ref bitPos, bestR0, 7);
        WriteBits(outBlock, ref bitPos, bestR1, 7);
        WriteBits(outBlock, ref bitPos, bestG0, 7);
        WriteBits(outBlock, ref bitPos, bestG1, 7);
        WriteBits(outBlock, ref bitPos, bestB0, 7);
        WriteBits(outBlock, ref bitPos, bestB1, 7);
        WriteBits(outBlock, ref bitPos, bestA0, 7);
        WriteBits(outBlock, ref bitPos, bestA1, 7);
        WriteBits(outBlock, ref bitPos, bestP0, 1);
        WriteBits(outBlock, ref bitPos, bestP1, 1);
        WriteBits(outBlock, ref bitPos, bestIndices[0], 3); // Anchor texel 0: 3 bits
        for (int t = 1; t < 16; t++)
            WriteBits(outBlock, ref bitPos, bestIndices[t], 4);
    }

    /// <summary>Reference BC7 Mode 6 decoder (Khronos spec) for unit-test round-trip verification.</summary>
    internal static void DecodeBlockMode6(ReadOnlySpan<byte> block, Span<byte> outRgba)
    {
        int bitPos = 0;
        int mode = ReadBits(block, ref bitPos, 7);
        if (mode != 0x40)
            throw new InvalidDataException($"Expected BC7 Mode 6 prefix 0x40, got 0x{mode:X2}.");

        int r0 = ReadBits(block, ref bitPos, 7);
        int r1 = ReadBits(block, ref bitPos, 7);
        int g0 = ReadBits(block, ref bitPos, 7);
        int g1 = ReadBits(block, ref bitPos, 7);
        int b0 = ReadBits(block, ref bitPos, 7);
        int b1 = ReadBits(block, ref bitPos, 7);
        int a0 = ReadBits(block, ref bitPos, 7);
        int a1 = ReadBits(block, ref bitPos, 7);
        int p0 = ReadBits(block, ref bitPos, 1);
        int p1 = ReadBits(block, ref bitPos, 1);

        int e0r = (r0 << 1) | p0, e1r = (r1 << 1) | p1;
        int e0g = (g0 << 1) | p0, e1g = (g1 << 1) | p1;
        int e0b = (b0 << 1) | p0, e1b = (b1 << 1) | p1;
        int e0a = (a0 << 1) | p0, e1a = (a1 << 1) | p1;

        for (int t = 0; t < 16; t++)
        {
            int idx = ReadBits(block, ref bitPos, t == 0 ? 3 : 4);
            int w = Weights4[idx];
            int iw = 64 - w;
            int o = t * 4;
            outRgba[o + 0] = (byte)((iw * e0r + w * e1r + 32) >> 6);
            outRgba[o + 1] = (byte)((iw * e0g + w * e1g + 32) >> 6);
            outRgba[o + 2] = (byte)((iw * e0b + w * e1b + 32) >> 6);
            outRgba[o + 3] = (byte)((iw * e0a + w * e1a + 32) >> 6);
        }
    }

    private static void WriteBits(Span<byte> dst, ref int bitPos, int value, int count)
    {
        for (int i = 0; i < count; i++)
        {
            if (((value >> i) & 1) != 0)
                dst[bitPos >> 3] |= (byte)(1 << (bitPos & 7));
            bitPos++;
        }
    }

    private static int ReadBits(ReadOnlySpan<byte> src, ref int bitPos, int count)
    {
        int value = 0;
        for (int i = 0; i < count; i++)
        {
            if (((src[bitPos >> 3] >> (bitPos & 7)) & 1) != 0)
                value |= 1 << i;
            bitPos++;
        }
        return value;
    }
}
