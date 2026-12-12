using System.Diagnostics;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;

namespace LibertyManager;

public sealed class PrivateLog : IDisposable
{
    private readonly Dictionary<string, string> secrets = new(StringComparer.OrdinalIgnoreCase);
    private readonly object gate = new();
    private readonly StreamWriter? writer;
    public event Action<string>? Line;
    public PrivateLog(string? path = null)
    {
        if (path is null) return;
        Directory.CreateDirectory(Path.GetDirectoryName(path)!);
        writer = new StreamWriter(path, append: false) { AutoFlush = true };
        if (!OperatingSystem.IsWindows()) File.SetUnixFileMode(path, UnixFileMode.UserRead | UnixFileMode.UserWrite);
    }
    public void Remember(string secret, string replacement = "personal Quest 3 device")
    {
        if (secret.Length > 0) lock (gate) secrets[secret] = replacement;
    }
    public string Sanitize(string value)
    {
        lock (gate)
            foreach (var entry in secrets.OrderByDescending(s => s.Key.Length))
                value = value.Replace(entry.Key, entry.Value, StringComparison.OrdinalIgnoreCase);
        value = Regex.Replace(value, @"(?<![A-Za-z0-9])2G[A-Z0-9]{12}(?![A-Za-z0-9])", "personal Quest 3 device", RegexOptions.IgnoreCase);
        value = Regex.Replace(value, @"\b[A-Za-z0-9.-]+\.ts\.net\b", "[private host]", RegexOptions.IgnoreCase);
        // Do not allow child tools to inject terminal control sequences.
        return Regex.Replace(value, @"\x1B(?:\[[0-?]*[ -/]*[@-~]|\][^\x07]*(?:\x07|$))|[\x00-\x08\x0B\x0C\x0E-\x1F\x7F]", "");
    }
    public void Write(string value)
    {
        var safe = Sanitize(value);
        lock (gate) writer?.WriteLine(safe);
        Line?.Invoke(safe);
    }
    public void Dispose() => writer?.Dispose();
}

public sealed record CommandResult(int ExitCode, string Output)
{
    // Keep combined diagnostics for existing callers (e.g. java -version),
    // but structured-output consumers must never parse stderr as JSON.
    public string StandardOutput { get; init; } = Output;
}

public interface ICommandRunner
{
    Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
        bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null);
}

public sealed class CommandRunner(PrivateLog log) : ICommandRunner
{
    public TimeSpan CommandTimeout { get; set; } = TimeSpan.FromHours(2);
    public Dictionary<string, string> EnvironmentOverrides { get; } = new(OperatingSystem.IsWindows() ? StringComparer.OrdinalIgnoreCase : StringComparer.Ordinal);
    public async Task<CommandResult> Run(string executable, IEnumerable<string> args, string? workingDirectory = null,
        bool showOutput = true, bool check = true, CancellationToken token = default, string? input = null)
    {
        if (string.IsNullOrWhiteSpace(executable))
            throw new InvalidOperationException("Cannot start external tool: executable path was empty (args: " + string.Join(" ", args.Take(4)) + ").");
        var start = new ProcessStartInfo(executable)
        {
            UseShellExecute = false, RedirectStandardOutput = true, RedirectStandardError = true,
            RedirectStandardInput = true, CreateNoWindow = true, WorkingDirectory = workingDirectory ?? System.Environment.CurrentDirectory
        };
        foreach (var arg in args) start.ArgumentList.Add(arg);
        foreach (var (name, value) in EnvironmentOverrides) start.Environment[name] = value;
        using var timeout = CancellationTokenSource.CreateLinkedTokenSource(token);
        timeout.CancelAfter(CommandTimeout);
        using var process = new Process { StartInfo = start };
        if (!process.Start()) throw new IOException("Could not start the required tool.");
        using var registration = timeout.Token.Register(() => { try { process.Kill(entireProcessTree: true); } catch (InvalidOperationException) { } });
        var output = new StringBuilder();
        var standardOutput = new StringBuilder();
        async Task Drain(StreamReader stream, bool isStandardOutput)
        {
            while (await stream.ReadLineAsync() is { } line)
            {
                lock (output) { if (output.Length < 8 * 1024 * 1024) output.AppendLine(line); }
                if (isStandardOutput && standardOutput.Length < 8 * 1024 * 1024) standardOutput.AppendLine(line);
                if (showOutput) log.Write(line);
            }
        }
        var drain = Task.WhenAll(Drain(process.StandardOutput, true), Drain(process.StandardError, false));
        try
        {
            if (input is not null) await process.StandardInput.WriteAsync(input.AsMemory(), timeout.Token);
            process.StandardInput.Close();
            await process.WaitForExitAsync(timeout.Token);
            await drain;
        }
        catch { try { process.Kill(true); } catch (InvalidOperationException) { } await drain; throw; }
        if (check && process.ExitCode != 0)
            throw new IOException($"{Path.GetFileName(executable)} failed (exit {process.ExitCode}). " +
                (showOutput ? "See the action log." : "Private diagnostics suppressed."));
        return new(process.ExitCode, output.ToString()) { StandardOutput = standardOutput.ToString() };
    }
}

public static class Digests
{
    public static string Sha256(string file) { using var stream = File.OpenRead(file); return Convert.ToHexString(SHA256.HashData(stream)); }
}

public sealed record InstalledApkVersion(int VersionCode, string VersionName);

public sealed class QuestDevice(ICommandRunner runner, PrivateLog log, string executable, string serial)
{
    public const string Package = "com.libertyvr.quest";
    public const string GameData = "/sdcard/Android/data/" + Package + "/files/gamedata";
    public const string SaveUri = "content://" + Package + ".saves";
    public string Model { get; private init; } = "Quest 3";
    public Task<CommandResult> Run(IEnumerable<string> args, CancellationToken token = default, bool check = true, string? input = null)
        => runner.Run(executable, new[] { "-s", serial }.Concat(args), showOutput: false, check: check, token: token, input: input);
    internal Task<CommandResult> RunAuxiliary(string interpreter, IEnumerable<string> args, string directory, CancellationToken token)
        => runner.Run(interpreter, args.Select(a => a == "__LCVR_SELECTED_DEVICE__" ? serial : a), directory, token: token);
    public Task<CommandResult> Shell(string command, CancellationToken token = default, bool check = true, string? input = null)
        => Run(["shell", command], token, check, input);
    public static string Quote(string text) => "'" + text.Replace("'", "'\"'\"'") + "'";

    public static async Task<QuestDevice?> Connect(ICommandRunner runner, PrivateLog log, string adb,
        Func<IReadOnlyList<string>, Task<int?>>? choose, CancellationToken token, bool allowQuest2 = false, bool allowPico4 = false)
    {
        using var discovery = CancellationTokenSource.CreateLinkedTokenSource(token);
        discovery.CancelAfter(TimeSpan.FromSeconds(15));
        var result = await runner.Run(adb, ["devices", "-l"], showOutput: false, token: discovery.Token);
        var all = result.Output.Split('\n').Select(l => Regex.Match(l, @"^(\S+)\s+(device|offline|unauthorized)(?:\s|$)"))
            .Where(m => m.Success).ToList();
        foreach (var item in all) log.Remember(item.Groups[1].Value);
        var eligible = new List<(string Id, string Model)>();
        foreach (var match in all.Where(m => m.Groups[2].Value == "device"))
        {
            var id = match.Groups[1].Value;
            using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
            limit.CancelAfter(TimeSpan.FromSeconds(10));
            CommandResult model;
            try { model = await runner.Run(adb, ["-s", id, "shell", "getprop", "ro.product.model"], showOutput: false, check: false, token: limit.Token); }
            catch (OperationCanceledException) when (!token.IsCancellationRequested) { continue; }
            if (model.ExitCode != 0) continue;
            var name = model.StandardOutput.Trim();
            string? classified = null;
            if (name.Equals("Quest 3", StringComparison.OrdinalIgnoreCase))
                classified = "Quest 3";
            else if (allowQuest2 && name.Equals("Quest 2", StringComparison.OrdinalIgnoreCase))
                classified = "Quest 2";
            else if (allowPico4 && (name.Equals("A8110", StringComparison.OrdinalIgnoreCase) ||
                                    name.Equals("A8150", StringComparison.OrdinalIgnoreCase) ||
                                    name.Equals("PICO 4", StringComparison.OrdinalIgnoreCase) ||
                                    name.Equals("PICO 4 Pro", StringComparison.OrdinalIgnoreCase)))
            {
                CommandResult manufacturer;
                try { manufacturer = await runner.Run(adb, ["-s", id, "shell", "getprop", "ro.product.manufacturer"], showOutput: false, check: false, token: limit.Token); }
                catch (OperationCanceledException) when (!token.IsCancellationRequested) { continue; }
                if (manufacturer.ExitCode == 0 && manufacturer.StandardOutput.Trim().Equals("Pico", StringComparison.OrdinalIgnoreCase))
                    classified = name.Equals("A8150", StringComparison.OrdinalIgnoreCase) || name.Equals("PICO 4 Pro", StringComparison.OrdinalIgnoreCase)
                        ? "Pico 4 Pro" : "Pico 4";
            }
            if (classified is not null)
            {
                log.Remember(id, $"personal {classified} device");
                eligible.Add((id, classified));
            }
        }
        var models = (allowQuest2, allowPico4) switch
        {
            (false, false) => "Quest 3",
            (true, false) => "Quest 2 or Quest 3",
            (false, true) => "Quest 3 or Pico 4 / 4 Pro",
            (true, true) => "Quest 3, Quest 2 or Pico 4 / 4 Pro"
        };
        if (eligible.Count == 0) { log.Write($"No authorized, responsive {models} found. Device deployment skipped."); return null; }
        var selected = eligible.Count == 1 ? 0 : choose is null ? null : await choose(eligible.Select(device => device.Model).ToArray());
        if (selected is null || selected < 0 || selected >= eligible.Count)
            throw new InvalidOperationException("Choose one of the connected eligible standalone headsets before continuing.");
        var target = eligible[selected.Value];
        log.Write($"Using personal {target.Model} device.");
        return new(runner, log, adb, target.Id) { Model = target.Model };
    }

    public async Task Bootstrap(CancellationToken token)
    {
        var result = await Run(["shell", "content", "query", "--uri", SaveUri + "/slot/1", "--projection", "_display_name:_size"], token);
        if (!result.Output.Contains("_display_name=GTA3sf1.b")) throw new IOException("Safe application storage bootstrap failed.");
    }

    public async Task<InstalledApkVersion?> GetInstalledApkVersionAsync(CancellationToken token)
    {
        using var limit = CancellationTokenSource.CreateLinkedTokenSource(token);
        limit.CancelAfter(TimeSpan.FromSeconds(10));
        try
        {
            var result = await Run(["shell", "dumpsys", "package", Package], limit.Token, check: false);
            return result.ExitCode == 0 ? ParseDumpsysPackageVersion(result.StandardOutput) : null;
        }
        catch (OperationCanceledException) when (!token.IsCancellationRequested) { return null; }
        catch (IOException) { return null; }
    }

    public static InstalledApkVersion? ParseDumpsysPackageVersion(string dumpsysOutput)
    {
        if (string.IsNullOrWhiteSpace(dumpsysOutput) ||
            dumpsysOutput.Contains("Unable to find package", StringComparison.OrdinalIgnoreCase))
            return null;
        var codeMatch = Regex.Match(dumpsysOutput, @"\bversionCode=(\d+)\b", RegexOptions.CultureInvariant);
        if (!codeMatch.Success || !int.TryParse(codeMatch.Groups[1].Value, out var versionCode))
            return null;
        var nameMatch = Regex.Match(dumpsysOutput, @"\bversionName=([^\s\r\n]+)", RegexOptions.CultureInvariant);
        var versionName = nameMatch.Success ? nameMatch.Groups[1].Value.Trim() : versionCode.ToString();
        return new InstalledApkVersion(versionCode, versionName);
    }
    public async Task Push(string file, string remote, CancellationToken token, string? expectedHash = null)
    {
        var hash = Digests.Sha256(file);
        if (expectedHash is not null && !hash.Equals(expectedHash, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Local source changed after validation. Revalidate before transferring.");
        await Run(["push", file, remote], token);
        var result = await Shell("sha256sum " + Quote(remote), token);
        if (!string.Equals(result.Output.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries).FirstOrDefault(),
            hash, StringComparison.OrdinalIgnoreCase))
            throw new IOException("Transferred file SHA256 verification failed.");
        log.Write("Verified " + Path.GetFileName(file));
    }

    public async Task<string?> TryReadRemoteFile(string remotePath, CancellationToken token)
    {
        var check = await Shell("test ! -L " + Quote(remotePath) + " && test -f " + Quote(remotePath) + " && echo EXISTS", token, check: false);
        if (!check.StandardOutput.Contains("EXISTS", StringComparison.Ordinal)) return null;
        var read = await Shell("cat " + Quote(remotePath), token, check: false);
        return read.ExitCode == 0 ? read.StandardOutput : null;
    }

    public async Task<IReadOnlyList<string>> VerifyRemoteHashes(string remoteDir, IReadOnlyDictionary<string, string> expected, CancellationToken token)
    {
        if (expected.Count == 0) return [];
        var ordered = expected.Keys.Order(StringComparer.Ordinal).ToArray();
        var stdin = string.Join('\n', ordered) + "\n";
        var dirCheck = await Shell("test ! -L " + Quote(remoteDir) + " && test -d " + Quote(remoteDir) + " && echo OK", token, check: false);
        if (!dirCheck.StandardOutput.Contains("OK", StringComparison.Ordinal)) return ordered;
        var script = "cd " + Quote(remoteDir) + " && while IFS= read -r p; do [ -z \"$p\" ] && continue; " +
            "if [ ! -L \"$p\" ] && [ -f \"$p\" ]; then sha256sum -- \"$p\" || printf 'MISSING  %s\\n' \"$p\"; " +
            "else printf 'MISSING  %s\\n' \"$p\"; fi; done";
        var result = await Shell(script, token, check: false, input: stdin);
        return ParseRemoteVerifyOutput(expected, result.StandardOutput);
    }

    public static IReadOnlyList<string> ParseRemoteVerifyOutput(IReadOnlyDictionary<string, string> expected, string output)
    {
        var actual = new Dictionary<string, string>(StringComparer.Ordinal);
        foreach (var raw in output.Replace("\r", "").Split('\n', StringSplitOptions.RemoveEmptyEntries))
        {
            var split = raw.Split("  ", 2, StringSplitOptions.None);
            if (split.Length != 2) continue;
            var hash = split[0].Trim();
            var path = split[1].Trim();
            if (path.StartsWith("./", StringComparison.Ordinal)) path = path[2..];
            actual[path] = hash;
        }
        var mismatches = new List<string>();
        foreach (var (relative, expectedHash) in expected.OrderBy(p => p.Key, StringComparer.Ordinal))
        {
            if (!actual.TryGetValue(relative, out var foundHash) ||
                !foundHash.Equals(expectedHash, StringComparison.OrdinalIgnoreCase))
                mismatches.Add(relative);
        }
        return mismatches;
    }
}
