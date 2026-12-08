namespace LibertyManager;

public sealed record GameAssetValidationResult(string? PcError, string? XboxError)
{
    public bool IsValid => PcError is null && XboxError is null;
}

/// <summary>
/// Pre-flight validation for enabled PC and Original Xbox game asset paths before
/// starting Build &amp; Install, enabling automatic redirection to Settings with per-field errors.
/// </summary>
public static class GameAssetValidator
{
    public static GameAssetValidationResult ValidateForBuild(ManagerSettings settings, ActionOptions options)
    {
        var isPcvr = options.Target is GameTarget.WindowsPcvr or GameTarget.LinuxPcvr;
        if (isPcvr ? options.PcvrBuildOnly : options.BuildOnly)
            return new(null, null);

        var wantsPc = VariantInstaller.WantsPc(options);
        var wantsXbox = options.InstallXboxVariant;

        if (!wantsPc && !wantsXbox)
        {
            // Application-only updates are valid once prepared PCVR data already exists.
            // If this is a brand-new PCVR install with no prepared data yet, guide the user
            // to configure valid Game Assets in Settings.
            if (isPcvr)
            {
                try
                {
                    var paths = PcvrPaths.From(settings, options.Target);
                    PcvrWorkflow.ValidatePreparedData(paths.Data);
                    return new(null, null);
                }
                catch (Exception)
                {
                    return new(
                        "No game variant was selected and no prepared PCVR data exists yet. Provide a valid GTA III PC folder or Original Xbox ISO and enable a variant.",
                        "No game variant was selected and no prepared PCVR data exists yet. Provide a valid Original Xbox US GTA III .iso or GTA III PC folder and enable a variant.");
                }
            }
            return new(null, null);
        }

        string? pcError = wantsPc ? ValidatePcFolder(settings.GameDirectory) : null;
        var isoPath = !string.IsNullOrWhiteSpace(settings.XboxIsoPath) ? settings.XboxIsoPath : options.XboxIsoPath;
        string? xboxError = wantsXbox ? ValidateXboxIso(isoPath) : null;
        return new(pcError, xboxError);
    }

    public static string? ValidatePcFolder(string? directory)
    {
        if (string.IsNullOrWhiteSpace(directory))
            return "A valid GTA III PC installation folder must be provided (path is missing).";
        if (!Directory.Exists(directory))
            return "The selected GTA III PC folder does not exist. Provide a valid installation folder.";
        try
        {
            Workflows.ValidateGameDirectory(directory);
            return null;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            return "Invalid GTA III PC folder: " + ex.Message;
        }
    }

    public static string? ValidateXboxIso(string? isoPath)
    {
        if (string.IsNullOrWhiteSpace(isoPath))
            return "A valid Original Xbox US GTA III .iso path must be provided (path is missing).";
        if (!File.Exists(isoPath))
            return "The selected Original Xbox ISO file does not exist. Provide a valid .iso file.";
        try
        {
            using var iso = new XboxIso(isoPath);
            if (!iso.Files.ContainsKey("default.xbe"))
                return "Invalid Original Xbox ISO: missing default.xbe.";
            return null;
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or UnauthorizedAccessException or ArgumentException)
        {
            return "Invalid Original Xbox ISO: " + ex.Message;
        }
    }
}
