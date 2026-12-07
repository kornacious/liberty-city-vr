using System.Buffers.Binary;
using System.Text;

namespace LibertyManager;

public sealed record HrirValidationResult(
    string Path,
    uint Version,
    uint SampleRate,
    uint ResponseCount,
    uint Taps,
    long ByteSize,
    float PeakAmplitude,
    float RmsAmplitude);

/// <summary>
/// Native .NET 10 validator and converter launcher for Liberty City VR's
/// custom_hrtf.hrir binary format (LCVRHRIR v1, 48 kHz, 368 x 2 x 144 Q15).
/// </summary>
public static class HrirTool
{
    public const int HeaderBytes = 32;
    public const uint ExpectedVersion = 1;
    public const uint ExpectedSampleRate = 48000;
    public const uint ExpectedResponses = 368;
    public const uint ExpectedTaps = 144;
    public const int PayloadSamples = (int)(ExpectedResponses * 2 * ExpectedTaps);
    public const int ExpectedFileBytes = HeaderBytes + PayloadSamples * sizeof(short);

    private static readonly byte[] LcvrMagic = Encoding.ASCII.GetBytes("LCVRHRIR");
    private static readonly byte[] Hdf5Magic = [0x89, (byte)'H', (byte)'D', (byte)'F', (byte)'\r', (byte)'\n', 0x1A, (byte)'\n'];

    public static HrirValidationResult Validate(string path)
    {
        if (string.IsNullOrWhiteSpace(path))
            throw new ArgumentException("HRIR path is empty.", nameof(path));
        if (!File.Exists(path))
            throw new FileNotFoundException("HRIR file not found.", path);

        var bytes = File.ReadAllBytes(path);
        if (bytes.Length >= 8 && bytes.AsSpan(0, 8).SequenceEqual(Hdf5Magic))
            throw new InvalidDataException(
                "Raw HDF5/SOFA file detected. Convert it first using: --hrtf convert INPUT.sofa OUTPUT.hrir");

        if (bytes.Length < HeaderBytes)
            throw new InvalidDataException($"HRIR file is truncated ({bytes.Length} bytes; expected {ExpectedFileBytes}).");

        if (!bytes.AsSpan(0, 8).SequenceEqual(LcvrMagic))
            throw new InvalidDataException("Invalid HRIR magic header (expected 'LCVRHRIR').");

        var version = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(8, 4));
        var sampleRate = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(12, 4));
        var responses = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(16, 4));
        var taps = BinaryPrimitives.ReadUInt32LittleEndian(bytes.AsSpan(20, 4));

        if (version != ExpectedVersion || sampleRate != ExpectedSampleRate ||
            responses != ExpectedResponses || taps != ExpectedTaps)
        {
            throw new InvalidDataException(
                $"Unsupported HRIR header (v{version}, {sampleRate} Hz, {responses}x2x{taps}; " +
                $"expected v{ExpectedVersion}, {ExpectedSampleRate} Hz, {ExpectedResponses}x2x{ExpectedTaps}).");
        }

        if (bytes.Length != ExpectedFileBytes)
            throw new InvalidDataException($"HRIR payload size mismatch ({bytes.Length} bytes; expected {ExpectedFileBytes}).");

        int maxAbs = 0;
        double sumSq = 0.0;
        var span = bytes.AsSpan(HeaderBytes);
        for (int i = 0; i < PayloadSamples; i++)
        {
            short sample = BinaryPrimitives.ReadInt16LittleEndian(span.Slice(i * 2, 2));
            int abs = sample == short.MinValue ? 32768 : Math.Abs((int)sample);
            if (abs > maxAbs) maxAbs = abs;
            sumSq += (double)sample * sample;
        }

        var peak = maxAbs / 32768.0f;
        var rms = (float)(Math.Sqrt(sumSq / PayloadSamples) / 32768.0);
        return new HrirValidationResult(path, version, sampleRate, responses, taps, bytes.Length, peak, rms);
    }

    public static void WriteTestHrir(string path, short fillSample = 0)
    {
        var bytes = new byte[ExpectedFileBytes];
        LcvrMagic.CopyTo(bytes, 0);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(8, 4), ExpectedVersion);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(12, 4), ExpectedSampleRate);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(16, 4), ExpectedResponses);
        BinaryPrimitives.WriteUInt32LittleEndian(bytes.AsSpan(20, 4), ExpectedTaps);
        if (fillSample != 0)
        {
            var span = bytes.AsSpan(HeaderBytes);
            for (int i = 0; i < PayloadSamples; i++)
                BinaryPrimitives.WriteInt16LittleEndian(span.Slice(i * 2, 2), fillSample);
        }
        File.WriteAllBytes(path, bytes);
    }
}
