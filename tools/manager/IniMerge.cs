using System.Text;

namespace LibertyManager;

internal static class IniMerge
{
    internal static void MigratePersonalFile(string source, string destination, bool mergeIfBothExist)
    {
        if (!File.Exists(source)) return;
        Paths.NoLinks(source);
        Paths.NoLinks(destination);
        Directory.CreateDirectory(Path.GetDirectoryName(destination)!);

        if (!File.Exists(destination))
        {
            File.Copy(source, destination, overwrite: false);
            return;
        }
        if (!mergeIfBothExist) return;

        var backup = destination + ".pre-merge.bak";
        Paths.NoLinks(backup);
        File.Copy(destination, backup, overwrite: true);

        var preferSourceOnConflict = File.GetLastWriteTimeUtc(source) > File.GetLastWriteTimeUtc(destination);
        var merged = MergeText(File.ReadAllText(destination), File.ReadAllText(source), preferSourceOnConflict);
        var temp = destination + ".merge-" + Guid.NewGuid().ToString("N");
        try
        {
            File.WriteAllText(temp, merged, new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
            File.Move(temp, destination, overwrite: true);
        }
        finally
        {
            if (File.Exists(temp)) File.Delete(temp);
        }
    }

    internal static string MergeText(string baseContent, string incomingContent, bool preferIncomingOnConflict)
    {
        var baseLines = SplitLines(baseContent);
        var incomingEntries = ParseEntries(SplitLines(incomingContent));

        var existingKeys = new Dictionary<(string Section, string Key), int>(SectionKeyComparer.Instance);
        var sectionInsertIndex = new Dictionary<string, int>(StringComparer.OrdinalIgnoreCase);

        var currentSection = "";
        for (var i = 0; i < baseLines.Count; i++)
        {
            var line = baseLines[i];
            if (TryParseSection(line, out var section))
            {
                if (!sectionInsertIndex.ContainsKey(currentSection))
                    sectionInsertIndex[currentSection] = i;
                currentSection = section;
                sectionInsertIndex[currentSection] = i + 1;
                continue;
            }
            if (TryParseKeyValue(line, out var key, out _))
            {
                existingKeys.TryAdd((currentSection, key), i);
                sectionInsertIndex[currentSection] = i + 1;
            }
        }

        var insertions = new Dictionary<string, List<(string Key, string Value)>>(StringComparer.OrdinalIgnoreCase);
        foreach (var (section, key, value) in incomingEntries)
        {
            if (existingKeys.TryGetValue((section, key), out var index))
            {
                if (preferIncomingOnConflict)
                    baseLines[index] = $"{key} = {value}";
                continue;
            }
            if (!insertions.TryGetValue(section, out var list))
                insertions[section] = list = [];
            list.Add((key, value));
        }

        // Apply additions to existing sections from bottom to top to preserve indices.
        var existingAdditions = insertions
            .Where(pair => sectionInsertIndex.ContainsKey(pair.Key))
            .OrderByDescending(pair => sectionInsertIndex[pair.Key])
            .ToList();
        foreach (var (section, items) in existingAdditions)
        {
            var insertAt = sectionInsertIndex[section];
            while (insertAt > 0 && string.IsNullOrWhiteSpace(baseLines[insertAt - 1]) &&
                   !TryParseSection(baseLines[insertAt - 1], out _))
            {
                insertAt--;
            }
            var linesToInsert = items.Select(item => $"{item.Key} = {item.Value}").ToList();
            baseLines.InsertRange(insertAt, linesToInsert);
            insertions.Remove(section);
        }

        // Append brand-new sections at the end.
        foreach (var (section, items) in insertions)
        {
            if (section.Length > 0)
            {
                if (baseLines.Count > 0 && !string.IsNullOrWhiteSpace(baseLines[^1]))
                    baseLines.Add("");
                baseLines.Add($"[{section}]");
            }
            foreach (var (key, value) in items)
                baseLines.Add($"{key} = {value}");
        }

        return baseLines.Count == 0 ? "" : string.Join("\n", baseLines) + "\n";
    }

    private static List<string> SplitLines(string text)
    {
        var normalized = text.Replace("\r\n", "\n").Replace("\r", "\n");
        var lines = normalized.Split('\n').ToList();
        if (lines.Count > 0 && lines[^1].Length == 0)
            lines.RemoveAt(lines.Count - 1);
        return lines;
    }

    private static List<(string Section, string Key, string Value)> ParseEntries(IEnumerable<string> lines)
    {
        var result = new List<(string, string, string)>();
        var section = "";
        foreach (var line in lines)
        {
            if (TryParseSection(line, out var parsedSection))
            {
                section = parsedSection;
                continue;
            }
            if (TryParseKeyValue(line, out var key, out var value))
                result.Add((section, key, value));
        }
        return result;
    }

    private static bool TryParseSection(string line, out string section)
    {
        var trimmed = line.Trim();
        if (trimmed.StartsWith('\uFEFF')) trimmed = trimmed[1..].TrimStart();
        if (trimmed.Length >= 2 && trimmed[0] == '[' && trimmed[^1] == ']')
        {
            section = trimmed[1..^1].Trim();
            return true;
        }
        section = "";
        return false;
    }

    private static bool TryParseKeyValue(string line, out string key, out string value)
    {
        var trimmed = line.Trim();
        if (trimmed.StartsWith('\uFEFF')) trimmed = trimmed[1..].TrimStart();
        if (trimmed.Length == 0 || trimmed[0] is ';' or '#')
        {
            key = "";
            value = "";
            return false;
        }
        var equal = trimmed.IndexOf('=');
        if (equal <= 0)
        {
            key = "";
            value = "";
            return false;
        }
        key = trimmed[..equal].Trim();
        value = trimmed[(equal + 1)..].Trim();
        return key.Length > 0;
    }

    private sealed class SectionKeyComparer : IEqualityComparer<(string Section, string Key)>
    {
        public static readonly SectionKeyComparer Instance = new();
        public bool Equals((string Section, string Key) x, (string Section, string Key) y) =>
            string.Equals(x.Section, y.Section, StringComparison.OrdinalIgnoreCase) &&
            string.Equals(x.Key, y.Key, StringComparison.OrdinalIgnoreCase);
        public int GetHashCode((string Section, string Key) obj) =>
            HashCode.Combine(
                StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Section),
                StringComparer.OrdinalIgnoreCase.GetHashCode(obj.Key));
    }
}
