namespace LibertyManager;

public static class VisualRegressionChecks
{
    public static void Run()
    {
        CheckMetricsGate();
        CheckPpmVisualGate();
    }

    private static void CheckMetricsGate()
    {
        var baseline = new FrameBudgetMetrics(DrawCalls: 200, Triangles: 150000, GpuMs: 8.0, CpuMs: 4.5);
        var withinBudget = new FrameBudgetMetrics(DrawCalls: 208, Triangles: 155000, GpuMs: 8.6, CpuMs: 4.7);
        var drawRegression = new FrameBudgetMetrics(DrawCalls: 240, Triangles: 160000, GpuMs: 8.2, CpuMs: 4.8);
        var gpuRegression = new FrameBudgetMetrics(DrawCalls: 200, Triangles: 150000, GpuMs: 10.5, CpuMs: 4.5);

        var ok = VisualRegressionTool.CompareMetrics(baseline, withinBudget);
        Require(ok.Passed, "within-budget candidate should pass");

        var badDraws = VisualRegressionTool.CompareMetrics(baseline, drawRegression);
        Require(!badDraws.Passed && badDraws.DrawCallDeltaPercent > 15.0, "draw-call spike should fail");

        var badGpu = VisualRegressionTool.CompareMetrics(baseline, gpuRegression);
        Require(!badGpu.Passed && badGpu.GpuMsDeltaPercent > 25.0, "GPU time spike should fail");
    }

    private static void CheckPpmVisualGate()
    {
        var temp = Path.Combine(Path.GetTempPath(), "lcvr-visreg-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(temp);
        try
        {
            const int w = 32, h = 32;
            var baseRgb = new byte[w * h * 3];
            for (var i = 0; i < baseRgb.Length; i++)
                baseRgb[i] = (byte)((i * 13) & 0xFF);

            var basePath = Path.Combine(temp, "baseline.ppm");
            var samePath = Path.Combine(temp, "same.ppm");
            var brokenPath = Path.Combine(temp, "broken.ppm");

            VisualRegressionTool.WritePpmP6(basePath, w, h, baseRgb);
            VisualRegressionTool.WritePpmP6(samePath, w, h, baseRgb);

            var brokenRgb = (byte[])baseRgb.Clone();
            Array.Clear(brokenRgb, 0, brokenRgb.Length / 2);
            VisualRegressionTool.WritePpmP6(brokenPath, w, h, brokenRgb);

            var exact = VisualRegressionTool.ComparePpmImages(basePath, samePath);
            Require(exact.Passed && exact.PsnrDb > 99.0 && exact.DiffPixelPercent == 0.0, "identical images should pass");

            var regressed = VisualRegressionTool.ComparePpmImages(basePath, brokenPath);
            Require(!regressed.Passed && regressed.PsnrDb < 25.0 && regressed.DiffPixelPercent > 40.0, "corrupted image should fail");
        }
        finally
        {
            if (Directory.Exists(temp))
                Directory.Delete(temp, true);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
            throw new InvalidOperationException("VisualRegressionChecks failed: " + message);
    }
}
