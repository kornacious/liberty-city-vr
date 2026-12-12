namespace LibertySetup;

internal static class SetupDesktopEntry
{
    internal const string AppId = "org.libertycityvr.Setup";

    internal static void Register() =>
        Register(AppContext.BaseDirectory, Environment.GetEnvironmentVariable("XDG_DATA_HOME"));

    internal static string BuildEntryContent(string executable, string icon)
    {
        if (executable.Any(char.IsControl) || executable.Contains('=') || icon.Any(char.IsControl))
            throw new IOException("Move the Setup kit to a folder whose path contains no control characters or equals signs.");

        // Exec quoting is applied after the desktop entry's value escaping.
        var command = executable.Replace("\\", "\\\\").Replace("\"", "\\\"").Replace("`", "\\`").Replace("$", "\\$").Replace("%", "%%");
        command = command.Replace("\\", "\\\\");
        var iconValue = icon.Replace("\\", "\\\\");
        var entry = $"""
            [Desktop Entry]
            Type=Application
            Name=Liberty City VR Setup
            Comment=Install Liberty City VR
            Exec="{command}"
            Icon={iconValue}
            StartupWMClass={AppId}
            Terminal=false
            Categories=Game;
            """;
        return entry.ReplaceLineEndings("\n") + "\n";
    }

    internal static string Register(string baseDirectory, string? xdgDataHome)
    {
        var executable = Path.Combine(baseDirectory, "LibertySetup");
        var icon = Path.Combine(baseDirectory, "Assets", "StreetMarker.png");
        if (!File.Exists(executable) || !File.Exists(icon))
            throw new IOException("Open Setup from the extracted Linux kit and try again.");

        var content = BuildEntryContent(executable, icon);
        var data = xdgDataHome;
        if (string.IsNullOrWhiteSpace(data) || !Path.IsPathFullyQualified(data))
            data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.UserProfile), ".local", "share");
        var applications = Path.Combine(data, "applications");
        Directory.CreateDirectory(applications);

        var targetPath = Path.Combine(applications, AppId + ".desktop");
        var temporary = Path.Combine(applications, $".{AppId}-{Guid.NewGuid():N}");
        try
        {
            File.WriteAllText(temporary, content);
            File.Move(temporary, targetPath, overwrite: true);
        }
        finally
        {
            if (File.Exists(temporary)) File.Delete(temporary);
        }
        return targetPath;
    }
}
