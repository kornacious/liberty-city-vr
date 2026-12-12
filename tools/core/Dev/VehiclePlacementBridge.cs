using System.Globalization;
using System.Text;
using System.Text.RegularExpressions;

namespace LibertyManager;

/// <summary>
/// Pure C# parser, validator, and deterministic serializer for vehicle placement packs
/// (`vehicle_placements.{bundled,template,personal}.ini`), matching the schema and bounds
/// of `tools/vehicle-editor/device_bridge.py` without requiring a Python runtime.
/// </summary>
public static partial class VehiclePlacementBridge
{
    public const int MaxPackBytes = 4 * 1024 * 1024;
    public const string EmptyPack = "[Placement]\nVersion=1\n";

    [GeneratedRegex(@"^(classic|modern|xbox):[0-9]{1,5}$", RegexOptions.CultureInvariant)]
    private static partial Regex SectionPattern();

    [GeneratedRegex(@"^(Dash|Map|Status|Clock|Ammo|Radio|Speedometer)Size$", RegexOptions.CultureInvariant)]
    private static partial Regex SizeKeyPattern();

    [GeneratedRegex(@"^(Wheel|Dash|Map|Status|Clock|Ammo|Radio|Speedometer)(X|Y|Z)$", RegexOptions.CultureInvariant)]
    private static partial Regex PositionKeyPattern();

    [GeneratedRegex(@"^(Wheel|Dash|Map|Status|Clock|Ammo|Radio|Speedometer)(Pitch|Yaw|Roll)$", RegexOptions.CultureInvariant)]
    private static partial Regex RotationKeyPattern();

    [GeneratedRegex(@"^(Default)?Seat(Height|Distance)$", RegexOptions.CultureInvariant)]
    private static partial Regex SeatKeyPattern();

    public static (double Min, double Max) GetFieldLimits(string key)
    {
        if (key == "WheelRadius") return (8, 40);
        if (key is "WheelVisible" or "DashFollowWheel") return (0, 1);
        if (SizeKeyPattern().IsMatch(key)) return (40, 250);
        if (PositionKeyPattern().IsMatch(key)) return (-200, 200);
        if (RotationKeyPattern().IsMatch(key))
            return key.StartsWith("Wheel", StringComparison.Ordinal) ? (-90, 90) : (-180, 180);
        if (SeatKeyPattern().IsMatch(key))
            return key.EndsWith("Height", StringComparison.Ordinal) ? (-200, 250) : (-200, 200);
        throw new InvalidDataException($"Unknown placement field: '{key}'.");
    }

    public static Dictionary<string, Dictionary<string, double>> Parse(string text)
    {
        ArgumentNullException.ThrowIfNull(text);
        if (Encoding.UTF8.GetByteCount(text) > MaxPackBytes)
            throw new InvalidDataException("Placement pack exceeds 4 MiB limit.");

        var result = new Dictionary<string, Dictionary<string, double>>(StringComparer.Ordinal);
        string? currentSection = null;
        var seenSections = new HashSet<string>(StringComparer.Ordinal);
        var hasPlacementVersion = false;

        foreach (var rawLine in text.Split('\n'))
        {
            var line = rawLine.Trim();
            if (line.Length == 0 || line.StartsWith(';') || line.StartsWith('#'))
                continue;

            if (line.StartsWith('[') && line.EndsWith(']'))
            {
                var section = line[1..^1].Trim();
                if (!seenSections.Add(section))
                    throw new InvalidDataException($"Duplicate placement section: '{section}'.");
                if (section != "Placement" && !SectionPattern().IsMatch(section))
                    throw new InvalidDataException($"Invalid placement section: '{section}'.");
                currentSection = section;
                if (section != "Placement")
                    result[section] = new Dictionary<string, double>(StringComparer.Ordinal);
                continue;
            }

            if (currentSection is null)
                throw new InvalidDataException("Placement entry found outside a section.");

            var eq = line.IndexOf('=');
            if (eq <= 0)
                throw new InvalidDataException("Malformed placement key=value line.");

            var key = line[..eq].Trim();
            var valueText = line[(eq + 1)..].Trim();

            if (currentSection == "Placement")
            {
                if (key != "Version" || valueText != "1" || hasPlacementVersion)
                    throw new InvalidDataException("Unsupported placement version.");
                hasPlacementVersion = true;
                continue;
            }

            var (min, max) = GetFieldLimits(key);
            if (!double.TryParse(valueText, NumberStyles.Float, CultureInfo.InvariantCulture, out var num) ||
                !double.IsFinite(num) || num < min || num > max ||
                (key is "WheelVisible" or "DashFollowWheel" && num is not (0.0 or 1.0)))
            {
                throw new InvalidDataException($"Invalid placement value for '{key}': '{valueText}'.");
            }

            if (!result[currentSection].TryAdd(key, num))
                throw new InvalidDataException($"Duplicate placement key '{key}' in section '{currentSection}'.");
        }

        if (!hasPlacementVersion)
            throw new InvalidDataException("Missing [Placement] Version=1 header.");

        return result;
    }

    public static string Serialize(IReadOnlyDictionary<string, Dictionary<string, double>> entries)
    {
        ArgumentNullException.ThrowIfNull(entries);
        var sb = new StringBuilder(EmptyPack);
        foreach (var section in entries.Keys.OrderBy(k => k, StringComparer.Ordinal))
        {
            var values = entries[section];
            if (values.Count == 0) continue;
            sb.Append('\n').Append('[').Append(section).Append("]\n");
            foreach (var key in values.Keys.OrderBy(k => k, StringComparer.Ordinal))
            {
                sb.Append(key).Append('=')
                  .Append(values[key].ToString("G9", CultureInfo.InvariantCulture))
                  .Append('\n');
            }
        }
        var serialized = sb.ToString();
        _ = Parse(serialized);
        return serialized;
    }
}
