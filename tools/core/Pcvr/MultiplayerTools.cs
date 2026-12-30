using System.Globalization;
using System.Text;

namespace LibertyManager;

public sealed record MultiplayerConfig
{
    public const int DefaultGamePort = 23314;
    public const int DefaultBrokerPort = 23316;

    public string PlayerName { get; init; } = "";
    public string DirectHostIp { get; init; } = "127.0.0.1";
    public int DirectPort { get; init; } = DefaultGamePort;
    public string BrokerIp { get; init; } = "";
    public int BrokerPort { get; init; } = DefaultBrokerPort;
    public string LobbyPassword { get; init; } = "";
    public bool InviteOnly { get; init; }
    public int MaxPlayers { get; init; } = 4;
}

public static class MultiplayerConfigStore
{
    public const string ConfigFileName = "lcvr_mp_config.ini";
    public const string FavoritesFileName = "lcvr_mp_favorites.ini";

    public static string ResolveConfigPath(string userDirectory) =>
        Path.Combine(userDirectory, ConfigFileName);

    public static MultiplayerConfig Load(string path)
    {
        var cfg = new MultiplayerConfig();
        if (string.IsNullOrWhiteSpace(path) || !File.Exists(path))
            return cfg;

        string playerName = cfg.PlayerName;
        string directHostIp = cfg.DirectHostIp;
        int directPort = cfg.DirectPort;
        string brokerIp = cfg.BrokerIp;
        int brokerPort = cfg.BrokerPort;
        string lobbyPassword = cfg.LobbyPassword;
        bool inviteOnly = cfg.InviteOnly;
        int maxPlayers = cfg.MaxPlayers;

        foreach (var rawLine in File.ReadAllLines(path))
        {
            var line = rawLine.TrimEnd('\r', '\n');
            if (line.Length == 0 || line[0] == '#') continue;
            var eq = line.IndexOf('=');
            if (eq <= 0) continue;
            var key = line[..eq];
            var val = line[(eq + 1)..];
            switch (key)
            {
                case "player_name":
                    playerName = CleanValue(val, 23);
                    break;
                case "direct_host_ip":
                    var cleanedIp = CleanValue(val, 63);
                    if (!string.IsNullOrWhiteSpace(cleanedIp)) directHostIp = cleanedIp;
                    break;
                case "direct_port":
                    if (int.TryParse(val, NumberStyles.Integer, CultureInfo.InvariantCulture, out var dp))
                        directPort = Math.Clamp(dp, 1, 65535);
                    break;
                case "broker_ip":
                    brokerIp = CleanValue(val, 63);
                    break;
                case "broker_port":
                    if (int.TryParse(val, NumberStyles.Integer, CultureInfo.InvariantCulture, out var bp))
                        brokerPort = Math.Clamp(bp, 1, 65535);
                    break;
                case "lobby_password":
                    lobbyPassword = CleanValue(val, 32);
                    break;
                case "invite_only":
                    if (int.TryParse(val, NumberStyles.Integer, CultureInfo.InvariantCulture, out var io))
                        inviteOnly = io != 0;
                    break;
                case "max_players":
                    if (int.TryParse(val, NumberStyles.Integer, CultureInfo.InvariantCulture, out var mp))
                        maxPlayers = Math.Clamp(mp, 2, 32);
                    break;
            }
        }

        return new MultiplayerConfig
        {
            PlayerName = playerName,
            DirectHostIp = directHostIp,
            DirectPort = directPort,
            BrokerIp = brokerIp,
            BrokerPort = brokerPort,
            LobbyPassword = lobbyPassword,
            InviteOnly = inviteOnly,
            MaxPlayers = maxPlayers
        };
    }

    public static void Save(string path, MultiplayerConfig cfg)
    {
        var dir = Path.GetDirectoryName(path);
        if (!string.IsNullOrWhiteSpace(dir))
            Directory.CreateDirectory(dir);

        var updates = new Dictionary<string, string>(StringComparer.Ordinal)
        {
            ["player_name"] = CleanValue(cfg.PlayerName, 23),
            ["direct_host_ip"] = string.IsNullOrWhiteSpace(cfg.DirectHostIp) ? "127.0.0.1" : CleanValue(cfg.DirectHostIp, 63),
            ["direct_port"] = Math.Clamp(cfg.DirectPort, 1, 65535).ToString(CultureInfo.InvariantCulture),
            ["broker_ip"] = CleanValue(cfg.BrokerIp, 63),
            ["broker_port"] = Math.Clamp(cfg.BrokerPort, 1, 65535).ToString(CultureInfo.InvariantCulture),
            ["lobby_password"] = CleanValue(cfg.LobbyPassword, 32),
            ["invite_only"] = cfg.InviteOnly ? "1" : "0",
            ["max_players"] = Math.Clamp(cfg.MaxPlayers, 2, 32).ToString(CultureInfo.InvariantCulture)
        };

        var lines = new List<string>();
        var written = new HashSet<string>(StringComparer.Ordinal);
        if (File.Exists(path))
        {
            foreach (var rawLine in File.ReadAllLines(path))
            {
                var line = rawLine.TrimEnd('\r', '\n');
                var eq = line.IndexOf('=');
                if (eq > 0 && line[0] != '#')
                {
                    var key = line[..eq];
                    if (updates.TryGetValue(key, out var replacement))
                    {
                        if (written.Add(key))
                            lines.Add($"{key}={replacement}");
                        continue;
                    }
                }
                lines.Add(line);
            }
        }
        else
        {
            lines.Add("# Liberty City VR Multiplayer Configuration (auto-saved)");
            lines.Add("version=1");
        }

        foreach (var (key, value) in updates)
        {
            if (written.Add(key))
                lines.Add($"{key}={value}");
        }

        File.WriteAllText(path, string.Join("\n", lines) + "\n", new UTF8Encoding(encoderShouldEmitUTF8Identifier: false));
    }

    private static string CleanValue(string? value, int maxLen)
    {
        if (string.IsNullOrEmpty(value)) return "";
        var sb = new StringBuilder(Math.Min(value.Length, maxLen));
        foreach (var ch in value)
        {
            if (sb.Length >= maxLen) break;
            if (ch is '\r' or '\n') continue;
            sb.Append(ch);
        }
        return sb.ToString().Trim();
    }
}

public static class MultiplayerTools
{
    public const string DedicatedServerBaseName = "libertyvr-server";
    public const string FlatClientClassicBaseName = "libertyvr-flat-client";
    public const string FlatClientUpstateBaseName = "libertyvr-flat-client-upstate";

    public static string ExecutableName(string baseName, GameTarget target) =>
        target == GameTarget.WindowsPcvr ? baseName + ".exe" : baseName;

    public static string[] OptionalCompanionExecutables(GameTarget target) =>
    [
        ExecutableName(DedicatedServerBaseName, target),
        ExecutableName(FlatClientClassicBaseName, target),
        ExecutableName(FlatClientUpstateBaseName, target)
    ];

    public static string? FindCompanionExecutable(string? appDirectory, string baseName, GameTarget target)
    {
        if (string.IsNullOrWhiteSpace(appDirectory) || !Directory.Exists(appDirectory))
            return null;
        var exeName = ExecutableName(baseName, target);
        var direct = Path.Combine(appDirectory, exeName);
        if (File.Exists(direct))
            return direct;
        var current = Path.Combine(appDirectory, "current", exeName);
        if (File.Exists(current))
            return current;
        return null;
    }

    public static IReadOnlyList<string> BuildServerLaunchArgs(MultiplayerConfig cfg, bool headless)
    {
        var args = new List<string>();
        if (headless)
        {
            args.Add("--headless");
            args.Add("--port");
            args.Add(Math.Clamp(cfg.DirectPort, 1, 65535).ToString(CultureInfo.InvariantCulture));
            args.Add("--max-players");
            args.Add(Math.Clamp(cfg.MaxPlayers, 2, 32).ToString(CultureInfo.InvariantCulture));
            if (!string.IsNullOrWhiteSpace(cfg.LobbyPassword))
            {
                args.Add("--password");
                args.Add(cfg.LobbyPassword);
            }
            if (cfg.InviteOnly)
                args.Add("--invite-only");
            if (!string.IsNullOrWhiteSpace(cfg.BrokerIp))
            {
                args.Add("--broker-ip");
                args.Add(cfg.BrokerIp);
                args.Add("--broker-port");
                args.Add(Math.Clamp(cfg.BrokerPort, 1, 65535).ToString(CultureInfo.InvariantCulture));
            }
        }
        return args;
    }

    public static IReadOnlyList<string> BuildFlatClientLaunchArgs(MultiplayerConfig cfg)
    {
        var args = new List<string>();
        if (!string.IsNullOrWhiteSpace(cfg.DirectHostIp))
        {
            args.Add("--connect");
            args.Add(cfg.DirectHostIp);
            args.Add("--port");
            args.Add(Math.Clamp(cfg.DirectPort, 1, 65535).ToString(CultureInfo.InvariantCulture));
        }
        if (!string.IsNullOrWhiteSpace(cfg.PlayerName))
        {
            args.Add("--name");
            args.Add(cfg.PlayerName);
        }
        if (!string.IsNullOrWhiteSpace(cfg.LobbyPassword))
        {
            args.Add("--password");
            args.Add(cfg.LobbyPassword);
        }
        return args;
    }
}
