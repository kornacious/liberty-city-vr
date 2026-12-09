using System.Globalization;
using System.Text;
using System.Text.Json;

namespace LibertyManager;

public sealed record FrameBudgetMetrics(
    int DrawCalls,
    long Triangles,
    double GpuMs,
    double CpuMs);

public sealed record MetricsRegressionResult(
    bool Passed,
    double DrawCallDeltaPercent,
    double GpuMsDeltaPercent,
    string Summary);

public sealed record ImageRegressionResult(
    bool Passed,
    int Width,
    int Height,
    double Mae,
    double Rmse,
    double PsnrDb,
    double DiffPixelPercent,
    string Summary);

/// <summary>
/// Automated draw-call/frame-budget and visual PPM/RGBA regression checker
/// for PCVR and Quest captures (zero external NuGet dependencies).
/// </summary>
public static class VisualRegressionTool
{
    public static MetricsRegressionResult CompareMetrics(
        FrameBudgetMetrics baseline,
        FrameBudgetMetrics candidate,
        double maxDrawCallRegressionPct = 5.0,
        double maxGpuRegressionPct = 10.0)
    {
        var drawDeltaPct = baseline.DrawCalls > 0
            ? 100.0 * (candidate.DrawCalls - baseline.DrawCalls) / baseline.DrawCalls
            : (candidate.DrawCalls > 0 ? 100.0 : 0.0);
        var gpuDeltaPct = baseline.GpuMs > 1e-6
            ? 100.0 * (candidate.GpuMs - baseline.GpuMs) / baseline.GpuMs
            : 0.0;

        var drawOk = drawDeltaPct <= maxDrawCallRegressionPct;
        var gpuOk = gpuDeltaPct <= maxGpuRegressionPct;
        var passed = drawOk && gpuOk;

        var summary =
            $"{(passed ? "PASS" : "FAIL")}: draws {baseline.DrawCalls} -> {candidate.DrawCalls} ({drawDeltaPct:+0.0;-0.0;0.0}%, limit +{maxDrawCallRegressionPct:0.0}%), " +
            $"GPU {baseline.GpuMs:0.00} -> {candidate.GpuMs:0.00} ms ({gpuDeltaPct:+0.0;-0.0;0.0}%, limit +{maxGpuRegressionPct:0.0}%)";

        return new MetricsRegressionResult(passed, drawDeltaPct, gpuDeltaPct, summary);
    }

    public static FrameBudgetMetrics LoadMetricsJson(string path)
    {
        var json = File.ReadAllText(path);
        var parsed = JsonSerializer.Deserialize<FrameBudgetMetrics>(
            json,
            new JsonSerializerOptions { PropertyNameCaseInsensitive = true })
            ?? throw new InvalidDataException("Invalid frame budget metrics JSON: " + path);
        return parsed;
    }

    public static (int Width, int Height, byte[] Rgb) ReadPpmP6(string path)
    {
        var data = File.ReadAllBytes(path);
        var pos = 0;
        string NextToken()
        {
            while (pos < data.Length)
            {
                if (data[pos] == (byte)'#')
                {
                    while (pos < data.Length && data[pos] != (byte)'\n') pos++;
                }
                else if (data[pos] is (byte)' ' or (byte)'\t' or (byte)'\r' or (byte)'\n')
                {
                    pos++;
                }
                else break;
            }
            var start = pos;
            while (pos < data.Length && data[pos] is not ((byte)' ' or (byte)'\t' or (byte)'\r' or (byte)'\n' or (byte)'#'))
                pos++;
            if (pos == start)
                throw new InvalidDataException("Unexpected end of PPM header.");
            return Encoding.ASCII.GetString(data, start, pos - start);
        }

        var magic = NextToken();
        if (magic != "P6")
            throw new InvalidDataException("Expected binary PPM P6 image, got: " + magic);
        if (!int.TryParse(NextToken(), NumberStyles.None, CultureInfo.InvariantCulture, out var width) ||
            !int.TryParse(NextToken(), NumberStyles.None, CultureInfo.InvariantCulture, out var height) ||
            !int.TryParse(NextToken(), NumberStyles.None, CultureInfo.InvariantCulture, out var maxVal))
            throw new InvalidDataException("Malformed PPM header dimensions or maxval.");
        if (width <= 0 || height <= 0 || maxVal != 255)
            throw new InvalidDataException($"Unsupported PPM dimensions/maxval: {width}x{height} max={maxVal}");

        // Skip single whitespace byte after maxVal.
        if (pos < data.Length && data[pos] is (byte)' ' or (byte)'\t' or (byte)'\r' or (byte)'\n')
            pos++;

        long expectedLong = (long)width * height * 3L;
        if (expectedLong <= 0 || expectedLong > int.MaxValue || (long)(data.Length - pos) < expectedLong)
            throw new InvalidDataException($"Truncated or oversized PPM payload ({data.Length - pos} bytes; expected {expectedLong}).");
        var expectedBytes = (int)expectedLong;

        var rgb = new byte[expectedBytes];
        Buffer.BlockCopy(data, pos, rgb, 0, expectedBytes);
        return (width, height, rgb);
    }

    public static void WritePpmP6(string path, int width, int height, byte[] rgb)
    {
        if (rgb.Length != width * height * 3)
            throw new ArgumentException("RGB buffer length must equal width * height * 3.", nameof(rgb));
        var header = Encoding.ASCII.GetBytes($"P6\n{width} {height}\n255\n");
        using var fs = File.Create(path);
        fs.Write(header);
        fs.Write(rgb);
    }

    public static ImageRegressionResult ComparePpmImages(
        string baselinePath,
        string candidatePath,
        double minPsnrDb = 35.0,
        double maxDiffPixelPercent = 1.0,
        int channelTolerance = 2)
    {
        var (bw, bh, brgb) = ReadPpmP6(baselinePath);
        var (cw, ch, crgb) = ReadPpmP6(candidatePath);
        if (bw != cw || bh != ch)
            throw new InvalidDataException($"Image dimension mismatch: baseline {bw}x{bh} vs candidate {cw}x{ch}.");

        var pixels = bw * bh;
        double sumAbs = 0.0, sumSq = 0.0;
        var diffPixels = 0;

        for (var p = 0; p < pixels; p++)
        {
            var changed = false;
            var o = p * 3;
            for (var c = 0; c < 3; c++)
            {
                var d = Math.Abs(brgb[o + c] - crgb[o + c]);
                sumAbs += d;
                sumSq += (double)d * d;
                if (d > channelTolerance)
                    changed = true;
            }
            if (changed)
                diffPixels++;
        }

        var channels = (double)(pixels * 3);
        var mae = channels > 0 ? sumAbs / channels : 0.0;
        var mse = channels > 0 ? sumSq / channels : 0.0;
        var rmse = Math.Sqrt(mse);
        var psnr = mse <= 1e-12 ? 999.0 : 10.0 * Math.Log10((255.0 * 255.0) / mse);
        var diffPct = pixels > 0 ? 100.0 * diffPixels / pixels : 0.0;
        var passed = psnr >= minPsnrDb && diffPct <= maxDiffPixelPercent;

        var summary =
            $"{(passed ? "PASS" : "FAIL")}: {bw}x{bh} PSNR={psnr:0.00} dB (min {minPsnrDb:0.0}), " +
            $"diffPixels={diffPct:0.00}% (max {maxDiffPixelPercent:0.00}%), MAE={mae:0.00}";

        return new ImageRegressionResult(passed, bw, bh, mae, rmse, psnr, diffPct, summary);
    }
}
