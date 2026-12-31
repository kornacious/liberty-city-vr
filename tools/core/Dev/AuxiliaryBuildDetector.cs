namespace LibertyManager;

public sealed record AuxiliaryBuildInfo(bool IsBuilt, string? ExecutablePath, string? WorkingDirectory, string? Detail = null);

/// <summary>
/// Checks whether auxiliary desktop tools (Vehicle Editor and Renderer Debug Viewer)
/// are already built so the Launcher can start them immediately or offer a Yes/No build prompt.
/// </summary>
public static class AuxiliaryBuildDetector
{
    public static AuxiliaryBuildInfo DetectVehicleEditor(ManagerSettings settings, ActionOptions? editorOptions = null, string? selectedInstallDirectory = null)
    {
        var desktopTarget = PcvrWorkflow.HostTarget;
        var exeName = desktopTarget == GameTarget.LinuxPcvr ? "liberty-vehicle-editor" : "liberty-vehicle-editor.exe";

        // Prefer the unified Vulkan/SDL3 liberty-vehicle-editor installed alongside libertyvr-common in PCVR.
        if (string.IsNullOrWhiteSpace(editorOptions?.EditorOutput))
        {
            try
            {
                var paths = PcvrPaths.From(settings, desktopTarget);
                var root = !string.IsNullOrWhiteSpace(selectedInstallDirectory) ? selectedInstallDirectory : paths.Install;
                var resolvedDir = PcvrWorkflow.ResolveInstallation(root, desktopTarget, viewer: false);
                var pcvrCandidate = Paths.Child(resolvedDir, exeName);
                if (File.Exists(pcvrCandidate))
                    return new(true, Path.GetFullPath(pcvrCandidate), resolvedDir);
            }
            catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException)
            {
            }
        }

        var output = !string.IsNullOrWhiteSpace(editorOptions?.EditorOutput)
            ? Path.GetFullPath(editorOptions.EditorOutput)
            : Path.Combine(settings.Workplace, "vehicle-editor");

        foreach (var candidate in new[]
        {
            Path.Combine(output, exeName),
            Path.Combine(output, "bin", exeName)
        })
        {
            if (File.Exists(candidate))
                return new(true, Path.GetFullPath(candidate), Path.GetDirectoryName(Path.GetFullPath(candidate)));
        }

        return new(false, null, output, "Not built yet in PCVR install or " + output);
    }

    public static AuxiliaryBuildInfo DetectRenderDebug(ManagerSettings settings, GameTarget target, string? selectedInstallDirectory = null)
    {
        var desktopTarget = target == GameTarget.Quest ? PcvrWorkflow.HostTarget : target;
        try
        {
            var paths = PcvrPaths.From(settings, desktopTarget);
            var root = !string.IsNullOrWhiteSpace(selectedInstallDirectory) ? selectedInstallDirectory : paths.Install;
            var resolvedDir = PcvrWorkflow.ResolveInstallation(root, desktopTarget, viewer: true);
            var exeName = desktopTarget == GameTarget.LinuxPcvr ? "libertyvr-render-debug" : "libertyvr-render-debug.exe";
            var exePath = Paths.Child(resolvedDir, exeName);
            if (File.Exists(exePath))
                return new(true, exePath, resolvedDir);
            return new(false, null, resolvedDir, "Renderer Debug Viewer binary not found.");
        }
        catch (Exception ex) when (ex is IOException or InvalidDataException or ArgumentException or UnauthorizedAccessException)
        {
            return new(false, null, null, ex.Message);
        }
    }
}
