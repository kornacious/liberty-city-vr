namespace LibertyManager;

public static class HrirToolChecks
{
    public static void Run()
    {
        var tempDir = Path.Combine(Path.GetTempPath(), "lcvr-hrir-test-" + Guid.NewGuid().ToString("N")[..8]);
        Directory.CreateDirectory(tempDir);
        try
        {
            // 1. Valid synthetic LCVRHRIR file passes validation with accurate peak/RMS.
            var validPath = Path.Combine(tempDir, "valid.hrir");
            HrirTool.WriteTestHrir(validPath, 16384); // 0.50 Q15
            var result = HrirTool.Validate(validPath);
            Require(result.Version == 1, "version == 1");
            Require(result.SampleRate == 48000, "sampleRate == 48000");
            Require(result.ResponseCount == 368, "responseCount == 368");
            Require(result.Taps == 144, "taps == 144");
            Require(result.ByteSize == HrirTool.ExpectedFileBytes, "exact byte size");
            Require(Math.Abs(result.PeakAmplitude - 0.5f) < 1e-4f, "peak == 0.5");
            Require(Math.Abs(result.RmsAmplitude - 0.5f) < 1e-4f, "rms == 0.5");

            // 2. Raw HDF5/SOFA container is rejected with a clear conversion hint.
            var sofaPath = Path.Combine(tempDir, "raw.sofa");
            File.WriteAllBytes(sofaPath, [0x89, (byte)'H', (byte)'D', (byte)'F', (byte)'\r', (byte)'\n', 0x1A, (byte)'\n', 0, 0]);
            RequireThrows<InvalidDataException>(() => HrirTool.Validate(sofaPath), "SOFA");

            // 3. Truncated LCVRHRIR file is rejected.
            var truncPath = Path.Combine(tempDir, "truncated.hrir");
            File.WriteAllBytes(truncPath, File.ReadAllBytes(validPath)[..64]);
            RequireThrows<InvalidDataException>(() => HrirTool.Validate(truncPath), "payload size");
        }
        finally
        {
            if (Directory.Exists(tempDir))
                Directory.Delete(tempDir, true);
        }
    }

    private static void Require(bool condition, string message)
    {
        if (!condition)
            throw new InvalidOperationException("HrirToolChecks failed: " + message);
    }

    private static void RequireThrows<T>(Action action, string expectedSubstring) where T : Exception
    {
        try
        {
            action();
        }
        catch (T ex) when (ex.Message.Contains(expectedSubstring, StringComparison.OrdinalIgnoreCase))
        {
            return;
        }
        throw new InvalidOperationException($"Expected {typeof(T).Name} containing '{expectedSubstring}'.");
    }
}
