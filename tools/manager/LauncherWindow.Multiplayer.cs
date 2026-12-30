using System.Diagnostics;
using System.Globalization;
using Avalonia;
using Avalonia.Controls;
using Avalonia.Layout;

namespace LibertyManager;

public sealed partial class LauncherWindow
{
    private MultiplayerConfig? mpDraft;
    private string? mpLoadedConfigPath;
    private string? mpStatusBanner;

    private (string? AppDir, string? UserDir) ResolveActiveMultiplayerDirs()
    {
        var selected = discoveredBuilds.FirstOrDefault(b => b.Error is null && string.Equals(b.Directory, selectedBuildDir, Paths.Comparison))
            ?? discoveredBuilds.FirstOrDefault(b => b.Error is null);
        if (selected is not null)
            return (selected.Directory, selected.User);

        try
        {
            var paths = PreLaunchAssets.ResolvePcvrPaths(settings, PcvrWorkflow.HostTarget, selectedBuildDir);
            return (paths.Install, paths.User);
        }
        catch (Exception)
        {
            return (null, null);
        }
    }

    private void EnsureMultiplayerDraftLoaded(string? userDir)
    {
        var cfgPath = !string.IsNullOrWhiteSpace(userDir)
            ? MultiplayerConfigStore.ResolveConfigPath(userDir)
            : null;
        if (mpDraft is not null && string.Equals(mpLoadedConfigPath, cfgPath, Paths.Comparison))
            return;
        mpLoadedConfigPath = cfgPath;
        mpDraft = cfgPath is not null ? MultiplayerConfigStore.Load(cfgPath) : new MultiplayerConfig();
    }

    private Control BuildMultiplayerPage()
    {
        var (appDir, userDir) = ResolveActiveMultiplayerDirs();
        EnsureMultiplayerDraftLoaded(userDir);
        var cfg = mpDraft ?? new MultiplayerConfig();
        var cfgPath = !string.IsNullOrWhiteSpace(userDir)
            ? MultiplayerConfigStore.ResolveConfigPath(userDir)
            : null;

        var target = PcvrWorkflow.HostTarget;
        var serverExe = MultiplayerTools.FindCompanionExecutable(appDir, MultiplayerTools.DedicatedServerBaseName, target);
        var flatClassicExe = MultiplayerTools.FindCompanionExecutable(appDir, MultiplayerTools.FlatClientClassicBaseName, target);
        var flatUpstateExe = MultiplayerTools.FindCompanionExecutable(appDir, MultiplayerTools.FlatClientUpstateBaseName, target);

        var header = new Grid { ColumnDefinitions = new ColumnDefinitions("*,Auto"), ColumnSpacing = 12 };
        header.Children.Add(VStack(4,
            Copy("Multiplayer & Dedicated Server", "heading"),
            Copy("Configure your VR multiplayer profile, WAN room broker, and direct-connect defaults, or launch the data-free dedicated server and flatscreen test client.", "caption")));

        var reloadBtn = MakeButton("↻ Reload Config", () =>
        {
            mpDraft = null;
            mpStatusBanner = "Reloaded multiplayer configuration from disk.";
            Render();
        });
        reloadBtn.VerticalAlignment = VerticalAlignment.Center;
        reloadBtn.IsEnabled = !IsBusy;
        Grid.SetColumn(reloadBtn, 1);
        header.Children.Add(reloadBtn);

        // Editable controls backed by lcvr_mp_config.ini
        var playerNameBox = new TextBox { Text = cfg.PlayerName, PlaceholderText = "Default VR Name (e.g. ClaudeVR)", MaxLength = 23 };
        var directIpBox = new TextBox { Text = cfg.DirectHostIp, PlaceholderText = "127.0.0.1 or host IP / DNS", MaxLength = 63 };
        var directPortBox = new TextBox { Text = cfg.DirectPort.ToString(CultureInfo.InvariantCulture), PlaceholderText = "23314", MaxLength = 5 };
        var brokerIpBox = new TextBox { Text = cfg.BrokerIp, PlaceholderText = "Optional WAN broker IP / hostname", MaxLength = 63 };
        var brokerPortBox = new TextBox { Text = cfg.BrokerPort.ToString(CultureInfo.InvariantCulture), PlaceholderText = "23316", MaxLength = 5 };
        var passwordBox = new TextBox { Text = cfg.LobbyPassword, PlaceholderText = "Optional lobby password (empty = open)", MaxLength = 32 };
        var maxPlayersBox = new TextBox { Text = cfg.MaxPlayers.ToString(CultureInfo.InvariantCulture), PlaceholderText = "2 - 32", MaxLength = 2 };
        var inviteOnlyBox = new CheckBox
        {
            Content = "Invite-only (suppresses public LAN discovery beacons; join via room code or direct IP)",
            IsChecked = cfg.InviteOnly
        };

        MultiplayerConfig CaptureDraft()
        {
            var directPort = int.TryParse(directPortBox.Text?.Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out var dp)
                ? Math.Clamp(dp, 1, 65535)
                : cfg.DirectPort;
            var brokerPort = int.TryParse(brokerPortBox.Text?.Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out var bp)
                ? Math.Clamp(bp, 1, 65535)
                : cfg.BrokerPort;
            var maxPlayers = int.TryParse(maxPlayersBox.Text?.Trim(), NumberStyles.Integer, CultureInfo.InvariantCulture, out var mp)
                ? Math.Clamp(mp, 2, 32)
                : cfg.MaxPlayers;
            return new MultiplayerConfig
            {
                PlayerName = playerNameBox.Text?.Trim() ?? "",
                DirectHostIp = string.IsNullOrWhiteSpace(directIpBox.Text) ? "127.0.0.1" : directIpBox.Text.Trim(),
                DirectPort = directPort,
                BrokerIp = brokerIpBox.Text?.Trim() ?? "",
                BrokerPort = brokerPort,
                LobbyPassword = passwordBox.Text?.Trim() ?? "",
                InviteOnly = inviteOnlyBox.IsChecked == true,
                MaxPlayers = maxPlayers
            };
        }

        var saveBtn = MakeButton("Save Multiplayer Config", () =>
        {
            var updated = CaptureDraft();
            mpDraft = updated;
            if (string.IsNullOrWhiteSpace(cfgPath))
            {
                mpStatusBanner = "No PCVR installation user directory found yet — install or select a PCVR build first.";
                Render();
                return;
            }
            try
            {
                MultiplayerConfigStore.Save(cfgPath, updated);
                mpStatusBanner = "Saved multiplayer defaults to " + cfgPath;
                ShowQuickNotice("Multiplayer Config", "Saved to " + cfgPath, isError: false);
            }
            catch (Exception ex)
            {
                mpStatusBanner = "Failed to save multiplayer config: " + ex.Message;
                ShowQuickNotice("Multiplayer Config", ex.Message, isError: true);
            }
            Render();
        }, "accent");
        saveBtn.IsEnabled = !IsBusy && !string.IsNullOrWhiteSpace(cfgPath);

        Control MakeLabeledField(string label, Control input) => VStack(4, Copy(label, "dim"), input);

        var row1 = new Grid { ColumnDefinitions = new ColumnDefinitions("*,120"), ColumnSpacing = 12 };
        row1.Children.Add(MakeLabeledField("PLAYER NAME", playerNameBox));
        var maxPlayersCol = MakeLabeledField("MAX PLAYERS", maxPlayersBox);
        Grid.SetColumn(maxPlayersCol, 1);
        row1.Children.Add(maxPlayersCol);

        var row2 = new Grid { ColumnDefinitions = new ColumnDefinitions("*,120"), ColumnSpacing = 12 };
        row2.Children.Add(MakeLabeledField("DIRECT HOST IP / HOSTNAME", directIpBox));
        var directPortCol = MakeLabeledField("UDP PORT", directPortBox);
        Grid.SetColumn(directPortCol, 1);
        row2.Children.Add(directPortCol);

        var row3 = new Grid { ColumnDefinitions = new ColumnDefinitions("*,120"), ColumnSpacing = 12 };
        row3.Children.Add(MakeLabeledField("WAN ROOM BROKER HOST (OPTIONAL)", brokerIpBox));
        var brokerPortCol = MakeLabeledField("BROKER PORT", brokerPortBox);
        Grid.SetColumn(brokerPortCol, 1);
        row3.Children.Add(brokerPortCol);

        var profileCard = Card(VStack(12,
            Copy("PROFILE & CONNECTION DEFAULTS", "section"),
            Copy(cfgPath is not null
                ? $"Reads and writes {cfgPath} while preserving all in-VR mode, voice, and Story Co-op rules."
                : "Install or select a PCVR build to edit lcvr_mp_config.ini for that installation.", "caption"),
            row1,
            row2,
            row3,
            MakeLabeledField("DEFAULT LOBBY PASSWORD (OPTIONAL)", passwordBox),
            inviteOnlyBox,
            HStack(10, saveBtn)));

        // Companion binaries card
        void LaunchCompanion(string exePath, IReadOnlyList<string> args, string label)
        {
            try
            {
                var psi = new ProcessStartInfo(exePath)
                {
                    WorkingDirectory = !string.IsNullOrWhiteSpace(userDir) && Directory.Exists(userDir)
                        ? userDir
                        : (Path.GetDirectoryName(exePath) ?? Environment.CurrentDirectory),
                    UseShellExecute = false
                };
                foreach (var a in args)
                    psi.ArgumentList.Add(a);
                Process.Start(psi);
                mpStatusBanner = $"Started {label} ({Path.GetFileName(exePath)}).";
                ShowQuickNotice("Multiplayer", mpStatusBanner, isError: false);
            }
            catch (Exception ex)
            {
                mpStatusBanner = $"Could not start {label}: {ex.Message}";
                ShowQuickNotice("Multiplayer", mpStatusBanner, isError: true);
            }
            Render();
        }

        var launchServerGuiBtn = MakeButton("Launch Dedicated Server Panel", () =>
        {
            var latest = CaptureDraft();
            mpDraft = latest;
            if (serverExe is not null)
                LaunchCompanion(serverExe, MultiplayerTools.BuildServerLaunchArgs(latest, headless: false), "Dedicated Server Panel");
        }, "accent");
        launchServerGuiBtn.IsEnabled = !IsBusy && serverExe is not null;

        var launchServerHeadlessBtn = MakeButton("Start Headless Server", () =>
        {
            var latest = CaptureDraft();
            mpDraft = latest;
            if (serverExe is not null)
                LaunchCompanion(serverExe, MultiplayerTools.BuildServerLaunchArgs(latest, headless: true), "Headless Dedicated Server");
        });
        launchServerHeadlessBtn.IsEnabled = !IsBusy && serverExe is not null;

        var launchFlatBtn = MakeButton("Launch Flatscreen Test Client", () =>
        {
            var latest = CaptureDraft();
            mpDraft = latest;
            if (flatClassicExe is not null)
                LaunchCompanion(flatClassicExe, MultiplayerTools.BuildFlatClientLaunchArgs(latest), "Flatscreen Client (Classic)");
        });
        launchFlatBtn.IsEnabled = !IsBusy && flatClassicExe is not null;

        var launchFlatUpstateBtn = MakeButton("Launch Flatscreen (Upstate)", () =>
        {
            var latest = CaptureDraft();
            mpDraft = latest;
            if (flatUpstateExe is not null)
                LaunchCompanion(flatUpstateExe, MultiplayerTools.BuildFlatClientLaunchArgs(latest), "Flatscreen Client (Upstate)");
        });
        launchFlatUpstateBtn.IsEnabled = !IsBusy && flatUpstateExe is not null;

        var serverCard = Card(VStack(12,
            Copy("DEDICATED SERVER & COMPANION TOOLS", "section"),
            Copy("The dedicated server runs data-free (zero GTA III files required) with live ImGui admin panel or --headless CLI mode, TOFU key pinning, and LAN + WAN room-broker support.", "caption"),
            HStack(8,
                Pill(serverExe is not null ? "Dedicated Server: Ready" : "Dedicated Server: Not found", serverExe is not null ? "pill-green" : "pill-muted"),
                Pill(flatClassicExe is not null ? "Flat Client: Ready" : "Flat Client: Full builds only", flatClassicExe is not null ? "pill-cyan" : "pill-muted")),
            HStack(10, launchServerGuiBtn, launchServerHeadlessBtn, launchFlatBtn, launchFlatUpstateBtn)));

        var page = VStack(14, header, profileCard, serverCard);
        if (!string.IsNullOrWhiteSpace(mpStatusBanner))
            page.Children.Add(Card(Copy(mpStatusBanner, "caption"), "card-subtle"));
        return page;
    }
}
