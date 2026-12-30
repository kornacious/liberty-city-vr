#include "NetCoordinator.h"
#include "NetDiscovery.h"
#include "NetManifest.h"
#include "NetObjectiveModes.h"
#include "NetProtocol.h"
#include "NetRoomBroker.h"
#include "NetStudioConfig.h"
#include "NetTransport.h"
#include "NetVoiceChat.h"
#include "NetVrRigCodec.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>

namespace {

std::atomic<bool> gStopRequested{ false };

void HandleSignal(int)
{
	gStopRequested.store(true, std::memory_order_relaxed);
}

void PrintHelp()
{
	std::printf(
		"Liberty City VR — Data-Free Headless Dedicated Server & Room-Code Broker (Phase 3)\n"
		"Requires ZERO GTA III game files, zero Vulkan/OpenXR libraries.\n\n"
		"Usage: libertyvr-server [options]\n"
		"  --help                         Show this help and exit\n"
		"  --self-test                    Run in-memory coordinator/codec/handshake self-test and exit\n"
		"  --port <1..65535>              UDP listen port (default: %u; 0 = ephemeral)\n"
		"  --broker-port <1..65535>       Also run LC-XXXX STUN/Registry/Relay broker on UDP port\n"
		"  --broker-only                  Run standalone LC-XXXX STUN/Registry/Relay broker only (default port %u)\n"
		"  --max-players <1..32>          Max connected players (default: 16, max: 32)\n"
		"  --engine <classic|upstate>     Required world engine variant (default: classic)\n"
		"  --weapons <stock|tripack>      Required weapon table variant (default: stock)\n"
		"  --mode <name>                  freeroam|coop|story-coop|dm|stealth-dm|tdm|stealth-tdm|\n"
		"                                 stash-cash|ctf|rat-race|domination|survival|race|cnc\n"
		"  --coop-difficulty <name>       classic|balanced|hard|nightmare (Story Co-op, default: balanced)\n"
		"  --coop-lives <0..10>           Shared mission lives for Story Co-op (default: 3)\n"
		"  --arena <name>                 liberty-city|portland|staunton|shoreside\n"
		"  --traffic <off|low|normal>     Ambient pedestrian/traffic density (default: normal)\n"
		"  --wanted <off|per-player|shared> Police wanted policy (default: per-player)\n"
		"  --max-wanted <1..6>            Maximum police wanted stars when wanted enabled (default: 6)\n"
		"  --high-star-decay <on|off>     Allow 2*-6* evasion decay (default: off = strict GTA3)\n"
		"  --cheats <allow|disallow>      Allow or disallow VR/game cheats in session (default: disallow)\n"
		"  --password <string>            Require AEAD-encrypted lobby password (default: none)\n"
		"  --invite-only                  Suppress LAN discovery beacons (join via room code / IP only)\n"
		"  --idle-timeout <sec>           Kick idle players after N seconds (default: 0 = disabled)\n"
		"  --rate-limit <pps>             Per-peer packet flood cap per second (default: 240, 0 = off)\n"
		"  --ban-ip <ipv4>                Pre-ban IPv4 address (repeatable)\n"
		"  --log-file <path>              Append structured JSONL ops log to file\n"
		"  --config <ini-path>            Load server INI settings before CLI overrides\n"
		"  --broker-ip <ipv4>             Register LC-XXXX room code with external WAN broker\n"
		"  --status-interval <sec>        Print periodic player/entity status line (default: 0 = off)\n"
		"  --name <string>                Server display name for LAN discovery beacons\n"
		"  --ticks <N>                    Run N ticks at 30 Hz then exit cleanly (0 = run until signal)\n",
		static_cast<unsigned>(lcvr::net::kDefaultGamePort),
		static_cast<unsigned>(lcvr::net::kDefaultBrokerPort));
}

bool ParseMode(const std::string &s, lcvr::net::GameModeId &out)
{
	using lcvr::net::GameModeId;
	if(s == "freeroam")    { out = GameModeId::FreeRoamNoTraffic; return true; }
	if(s == "coop")        { out = GameModeId::FreeRoamCoop; return true; }
	if(s == "dm")          { out = GameModeId::FenTy0_Deathmatch; return true; }
	if(s == "stealth-dm")  { out = GameModeId::FenTy1_DeathmatchStealth; return true; }
	if(s == "tdm")         { out = GameModeId::FenTy2_TeamDeathmatch; return true; }
	if(s == "stealth-tdm") { out = GameModeId::FenTy3_TeamDeathmatchStealth; return true; }
	if(s == "stash-cash")  { out = GameModeId::FenTy4_StashTheCash; return true; }
	if(s == "ctf")         { out = GameModeId::FenTy5_CaptureTheFlag; return true; }
	if(s == "rat-race")    { out = GameModeId::FenTy6_RatRace; return true; }
	if(s == "domination")  { out = GameModeId::FenTy7_Domination; return true; }
	if(s == "survival")    { out = GameModeId::WaveSurvival; return true; }
	if(s == "race")        { out = GameModeId::GtaRace; return true; }
	if(s == "cnc")         { out = GameModeId::CopsAndCrooks; return true; }
	if(s == "story-coop" || s == "story") { out = GameModeId::StoryCoop; return true; }
	return false;
}

bool ParseArena(const std::string &s, lcvr::net::ArenaMapId &out)
{
	using lcvr::net::ArenaMapId;
	if(s == "liberty-city") { out = ArenaMapId::LibertyCity; return true; }
	if(s == "portland")     { out = ArenaMapId::Portland; return true; }
	if(s == "staunton")     { out = ArenaMapId::Staunton; return true; }
	if(s == "shoreside")    { out = ArenaMapId::Shoreside; return true; }
	if(s == "chinatown")    { out = ArenaMapId::Chinatown; return true; }
	if(s == "tower")        { out = ArenaMapId::TheTower; return true; }
	if(s == "sewer")        { out = ArenaMapId::TheSewer; return true; }
	if(s == "industrial")   { out = ArenaMapId::IndustrialPark; return true; }
	if(s == "docks")        { out = ArenaMapId::TheDocks; return true; }
	return false;
}

int RunSelfTest()
{
	using namespace lcvr::net;

	auto hub = std::make_shared<LoopbackNetworkHub>(LoopbackSimConfig{ 25, 5, 0, 0x4242u });

	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.engine = EngineVariant::Classic;
	cfg.manifest.weapons = WeaponTableVariant::StockGta3;
	cfg.manifest.mode = GameModeId::FreeRoamCoop;
	cfg.manifest.arena = ArenaMapId::LibertyCity;
	cfg.manifest.maxPlayers = 16;
	cfg.port = kDefaultGamePort;
	cfg.deterministicCryptoSeed = 0x1001u;

	NetCoordinator server(cfg, std::make_unique<LoopbackSimTransport>(hub));
	if(!server.Start()){
		std::fprintf(stderr, "self-test FAIL: coordinator failed to start\n");
		return 1;
	}

	// Client 0: Standalone Quest with PC Classic Rigid assets.
	SessionManifest m0 = cfg.manifest;
	m0.hostTier = HostTier::StandaloneHeadset;
	m0.assetPack = AssetPackVariant::PcClassicRigid;
	NetClientSession c0(m0, "QuestPlayer", std::make_unique<LoopbackSimTransport>(hub), 0x2001u);

	// Client 1: Desktop PCVR with Original Xbox Skinned assets.
	SessionManifest m1 = cfg.manifest;
	m1.hostTier = HostTier::DesktopPcvr;
	m1.assetPack = AssetPackVariant::OriginalXboxSkinned;
	NetClientSession c1(m1, "PcvrPlayer", std::make_unique<LoopbackSimTransport>(hub), 0x3001u);

	if(!c0.Connect("127.0.0.1", server.BoundPort()) || !c1.Connect("127.0.0.1", server.BoundPort())){
		std::fprintf(stderr, "self-test FAIL: client connect failed\n");
		return 1;
	}

	uint32_t nowMs = 0;
	for(int tick = 0; tick < 20; ++tick){
		nowMs += 33;
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
	}

	if(c0.GetState() != NetClientSession::State::Connected ||
	   c1.GetState() != NetClientSession::State::Connected ||
	   server.ConnectedPlayerCount() != 2){
		std::fprintf(stderr, "self-test FAIL: handshake did not complete (connected=%zu)\n",
			server.ConnectedPlayerCount());
		return 1;
	}

	// Verify 48-byte VR rig replication between mixed PC-rigid and Xbox-skinned clients.
	NetVrRigSnapshot rig0{};
	rig0.rootPos = { 940.0f, -430.0f, 15.0f };
	rig0.headLocalOffset = { 0.12f, 0.05f, -0.02f };
	rig0.rightHand.propKind = VrHandPropKind::Weapon;
	rig0.rightHand.weaponType = 2;

	NetVrRigSnapshot rig1{};
	rig1.rootPos = { 948.0f, -430.0f, 15.0f };
	rig1.leftHand.propKind = VrHandPropKind::LovePadPda;

	for(int tick = 0; tick < 10; ++tick){
		nowMs += 33;
		rig0.tickSeq = static_cast<uint16_t>(tick);
		rig1.tickSeq = static_cast<uint16_t>(tick);
		c0.SendVrRigSnapshot(rig0);
		c1.SendVrRigSnapshot(rig1);
		server.Step(nowMs);
		c0.Step(nowMs);
		c1.Step(nowMs);
	}

	NetVrRigSnapshot sampled{};
	if(!c0.SampleRemoteRig(c1.LocalPlayerId(), nowMs, sampled) ||
	   !c1.SampleRemoteRig(c0.LocalPlayerId(), nowMs, sampled)){
		std::fprintf(stderr, "self-test FAIL: VR rig snapshot did not replicate\n");
		return 1;
	}

	// Smoke-test Phase 3 ObjectiveModeController & ImaAdpcmCodec.
	ObjectiveModeController obj;
	obj.Reset(GameModeId::FenTy5_CaptureTheFlag, ArenaMapId::Portland);
	int16_t pcmIn[kVoiceFrameSamples]{};
	for(size_t i = 0; i < kVoiceFrameSamples; ++i)
		pcmIn[i] = static_cast<int16_t>(8000.0 * std::sin(2.0 * 3.14159265 * 440.0 * double(i) / double(kVoiceSampleRateHz)));
	std::vector<uint8_t> adpcm;
	ImaAdpcmCodec::Encode20ms(pcmIn, adpcm);
	int16_t pcmOut[kVoiceFrameSamples]{};
	if(adpcm.size() != kVoiceAdpcmPayloadBytes || !ImaAdpcmCodec::Decode20ms(adpcm.data(), adpcm.size(), pcmOut)){
		std::fprintf(stderr, "self-test FAIL: voice ADPCM codec round-trip failed\n");
		return 1;
	}

	std::printf("libertyvr-server self-test PASS (room=%s, players=%zu, lowestTier=%s, rigBytes=%zu, voiceBytes=%zu)\n",
		server.RoomCode().c_str(),
		server.ConnectedPlayerCount(),
		HostTierName(server.LowestConnectedTier()),
		kVrRigSnapshotWireBytes,
		adpcm.size());
	return 0;
}

} // namespace

int main(int argc, char **argv)
{
	using namespace lcvr::net;

	CoordinatorConfig cfg{};
	cfg.manifest.hostTier = HostTier::DedicatedServer;
	cfg.manifest.maxPlayers = 16;
	cfg.port = kDefaultGamePort;
	uint64_t maxTicks = 0;
	bool brokerOnly = false;
	bool enableBroker = false;
	bool portExplicit = false;
	uint16_t brokerPort = kDefaultBrokerPort;
	std::string brokerIp;
	std::vector<std::string> initialBans;
	uint32_t statusIntervalSec = 0u;

	for(int i = 1; i < argc; ++i){
		const std::string arg = argv[i];
		auto needValue = [&](const char *flag) -> const char * {
			if(i + 1 >= argc){
				std::fprintf(stderr, "Missing value for %s\n", flag);
				return nullptr;
			}
			return argv[++i];
		};

		if(arg == "--help" || arg == "-h"){
			PrintHelp();
			return 0;
		}else if(arg == "--self-test"){
			return RunSelfTest();
		}else if(arg == "--port"){
			const char *v = needValue("--port");
			if(!v) return 2;
			cfg.port = static_cast<uint16_t>(std::strtoul(v, nullptr, 10));
			portExplicit = true;
		}else if(arg == "--broker-port"){
			const char *v = needValue("--broker-port");
			if(!v) return 2;
			brokerPort = static_cast<uint16_t>(std::strtoul(v, nullptr, 10));
			enableBroker = true;
		}else if(arg == "--broker-only"){
			brokerOnly = true;
			enableBroker = true;
		}else if(arg == "--max-players"){
			const char *v = needValue("--max-players");
			if(!v) return 2;
			const unsigned long n = std::strtoul(v, nullptr, 10);
			cfg.manifest.maxPlayers = static_cast<uint8_t>(std::clamp<unsigned long>(n, 1, 32));
		}else if(arg == "--engine"){
			const char *v = needValue("--engine");
			if(!v) return 2;
			if(std::strcmp(v, "classic") == 0) cfg.manifest.engine = EngineVariant::Classic;
			else if(std::strcmp(v, "upstate") == 0) cfg.manifest.engine = EngineVariant::Upstate;
			else { std::fprintf(stderr, "Unknown engine '%s'\n", v); return 2; }
		}else if(arg == "--weapons"){
			const char *v = needValue("--weapons");
			if(!v) return 2;
			if(std::strcmp(v, "stock") == 0) cfg.manifest.weapons = WeaponTableVariant::StockGta3;
			else if(std::strcmp(v, "tripack") == 0) cfg.manifest.weapons = WeaponTableVariant::TriPack3;
			else { std::fprintf(stderr, "Unknown weapons '%s'\n", v); return 2; }
		}else if(arg == "--mode"){
			const char *v = needValue("--mode");
			if(!v || !ParseMode(v, cfg.manifest.mode)){
				std::fprintf(stderr, "Unknown mode '%s'\n", v ? v : "");
				return 2;
			}
		}else if(arg == "--coop-difficulty"){
			const char *v = needValue("--coop-difficulty");
			if(!v) return 2;
			if(std::strcmp(v, "classic") == 0) cfg.manifest.coopDifficulty = CoopDifficultyPreset::Classic;
			else if(std::strcmp(v, "balanced") == 0) cfg.manifest.coopDifficulty = CoopDifficultyPreset::CoopBalanced;
			else if(std::strcmp(v, "hard") == 0) cfg.manifest.coopDifficulty = CoopDifficultyPreset::Hard;
			else if(std::strcmp(v, "nightmare") == 0) cfg.manifest.coopDifficulty = CoopDifficultyPreset::LibertyNightmare;
			else { std::fprintf(stderr, "Unknown coop-difficulty '%s'\n", v); return 2; }
		}else if(arg == "--coop-lives"){
			const char *v = needValue("--coop-lives");
			if(!v) return 2;
			const int lives = std::atoi(v);
			if(lives < 0 || lives > 10){ std::fprintf(stderr, "Invalid --coop-lives '%s' (0..10)\n", v); return 2; }
			cfg.manifest.coopSharedLives = static_cast<uint8_t>(lives);
		}else if(arg == "--arena"){
			const char *v = needValue("--arena");
			if(!v || !ParseArena(v, cfg.manifest.arena)){
				std::fprintf(stderr, "Unknown arena '%s'\n", v ? v : "");
				return 2;
			}
		}else if(arg == "--traffic"){
			const char *v = needValue("--traffic");
			if(!v) return 2;
			if(std::strcmp(v, "off") == 0) cfg.manifest.traffic = TrafficDensityMode::Off;
			else if(std::strcmp(v, "low") == 0) cfg.manifest.traffic = TrafficDensityMode::Low;
			else if(std::strcmp(v, "normal") == 0) cfg.manifest.traffic = TrafficDensityMode::Normal;
			else { std::fprintf(stderr, "Unknown traffic mode '%s'\n", v); return 2; }
		}else if(arg == "--wanted"){
			const char *v = needValue("--wanted");
			if(!v) return 2;
			if(std::strcmp(v, "off") == 0) cfg.manifest.wanted = WantedPolicy::Disabled;
			else if(std::strcmp(v, "per-player") == 0) cfg.manifest.wanted = WantedPolicy::PerPlayer;
			else if(std::strcmp(v, "shared") == 0) cfg.manifest.wanted = WantedPolicy::SharedCoop;
			else { std::fprintf(stderr, "Unknown wanted policy '%s'\n", v); return 2; }
		}else if(arg == "--max-wanted"){
			const char *v = needValue("--max-wanted");
			if(!v) return 2;
			const unsigned long n = std::strtoul(v, nullptr, 10);
			cfg.manifest.maxWantedStars = static_cast<uint8_t>(std::clamp<unsigned long>(n, 1, 6));
		}else if(arg == "--high-star-decay"){
			const char *v = needValue("--high-star-decay");
			if(!v) return 2;
			if(std::strcmp(v, "on") == 0) cfg.manifest.highStarEvasionDecay = true;
			else if(std::strcmp(v, "off") == 0) cfg.manifest.highStarEvasionDecay = false;
			else { std::fprintf(stderr, "Unknown high-star-decay '%s' (expected on|off)\n", v); return 2; }
		}else if(arg == "--cheats"){
			const char *v = needValue("--cheats");
			if(!v) return 2;
			if(std::strcmp(v, "allow") == 0) cfg.manifest.allowCheats = true;
			else if(std::strcmp(v, "disallow") == 0) cfg.manifest.allowCheats = false;
			else { std::fprintf(stderr, "Unknown cheats policy '%s'\n", v); return 2; }
		}else if(arg == "--lock-islands"){
			cfg.manifest.unlockAllIslands = false;
		}else if(arg == "--unlock-islands"){
			cfg.manifest.unlockAllIslands = true;
		}else if(arg == "--password"){
			const char *v = needValue("--password");
			if(!v) return 2;
			cfg.lobbyPassword = v;
		}else if(arg == "--invite-only"){
			cfg.inviteOnly = true;
		}else if(arg == "--idle-timeout"){
			const char *v = needValue("--idle-timeout");
			if(!v) return 2;
			cfg.idleTimeoutSec = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
		}else if(arg == "--rate-limit"){
			const char *v = needValue("--rate-limit");
			if(!v) return 2;
			cfg.maxPacketsPerSec = static_cast<uint16_t>(std::clamp<unsigned long>(std::strtoul(v, nullptr, 10), 0, 2000));
		}else if(arg == "--ban-ip"){
			const char *v = needValue("--ban-ip");
			if(!v) return 2;
			initialBans.emplace_back(v);
		}else if(arg == "--log-file"){
			const char *v = needValue("--log-file");
			if(!v) return 2;
			cfg.adminLogFile = v;
		}else if(arg == "--identity-key"){
			const char *v = needValue("--identity-key");
			if(!v) return 2;
			cfg.identityKeyFile = v;
		}else if(arg == "--broker-ip"){
			const char *v = needValue("--broker-ip");
			if(!v) return 2;
			brokerIp = v;
		}else if(arg == "--status-interval"){
			const char *v = needValue("--status-interval");
			if(!v) return 2;
			statusIntervalSec = static_cast<uint32_t>(std::strtoul(v, nullptr, 10));
		}else if(arg == "--config"){
			const char *v = needValue("--config");
			if(!v) return 2;
			NetStudioSavedConfig ini{};
			if(LoadNetStudioConfigFile(v, ini)){
				cfg.serverName = ini.serverName;
				if(!portExplicit) cfg.port = ini.port;
				cfg.manifest.maxPlayers = ini.maxPlayers;
				cfg.manifest.allowCheats = ini.allowCheats;
				cfg.manifest.unlockAllIslands = ini.unlockAllIslands;
				cfg.manifest.friendlyFire = ini.friendlyFire;
				cfg.manifest.highStarEvasionDecay = ini.highStarEvasionDecay;
				cfg.manifest.maxWantedStars = static_cast<uint8_t>(std::clamp(ini.maxWantedStars, 1, 6));
				cfg.manifest.minPlayersToStart = static_cast<uint8_t>(std::clamp(ini.minPlayersToStart, 1, 16));
				cfg.manifest.matchKillLimit = static_cast<uint16_t>(std::clamp(ini.matchKillLimit, 5, 100));
				cfg.manifest.matchTimeLimitSec = static_cast<uint16_t>(std::clamp(ini.matchTimeLimitMin, 1, 30) * 60);
				cfg.lobbyPassword = ini.lobbyPassword;
				cfg.inviteOnly = ini.inviteOnly;
				cfg.idleTimeoutSec = ini.idleTimeoutSec;
				cfg.maxPacketsPerSec = ini.maxPacketsPerSec;
				cfg.adminLogFile = ini.adminLogFile;
				if(!ini.brokerIp.empty()) brokerIp = ini.brokerIp;
				brokerPort = ini.brokerPort;
			}
		}else if(arg == "--name"){
			const char *v = needValue("--name");
			if(!v) return 2;
			cfg.serverName = v;
		}else if(arg == "--ticks"){
			const char *v = needValue("--ticks");
			if(!v) return 2;
			maxTicks = std::strtoull(v, nullptr, 10);
		}else{
			std::fprintf(stderr, "Unknown argument: %s (use --help)\n", arg.c_str());
			return 2;
		}
	}

	std::signal(SIGINT, HandleSignal);
	std::signal(SIGTERM, HandleSignal);

	NetRoomBroker broker;
	if(enableBroker){
		const uint16_t useBrokerPort = (brokerOnly && portExplicit) ? cfg.port : brokerPort;
		if(!broker.Start(useBrokerPort)){
			std::fprintf(stderr, "Failed to bind LC-XXXX Room Broker on UDP %u\n", static_cast<unsigned>(useBrokerPort));
			return 1;
		}
		std::printf("libertyvr-server room broker listening on UDP %u (STUN + LC-XXXX Registry + Encrypted Relay)\n",
			static_cast<unsigned>(broker.BoundPort()));
	}

	if(brokerOnly){
		const auto startClock = std::chrono::steady_clock::now();
		uint64_t ticks = 0;
		while(!gStopRequested.load(std::memory_order_relaxed)){
			const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
				std::chrono::steady_clock::now() - startClock).count();
			broker.Poll(static_cast<uint32_t>(elapsed));
			++ticks;
			if(maxTicks > 0 && ticks >= maxTicks)
				break;
			std::this_thread::sleep_for(std::chrono::milliseconds(16));
		}
		broker.Stop();
		return 0;
	}

	std::array<uint8_t, 16> brokerToken{};
	std::unique_ptr<INetTransport> srvTransport = CreateEnetUdpTransport();
	if(!brokerIp.empty()){
		FillSecureRandom(brokerToken.data(), brokerToken.size(), 0);
		LanDiscoveryBeacon preBeacon{};
		preBeacon.gamePort = cfg.port ? cfg.port : kDefaultGamePort;
		preBeacon.maxPlayers = cfg.manifest.maxPlayers;
		preBeacon.hostTier = cfg.manifest.hostTier;
		preBeacon.mode = cfg.manifest.mode;
		preBeacon.arena = cfg.manifest.arena;
		preBeacon.serverName = cfg.serverName;
		preBeacon.engine = cfg.manifest.engine;
		preBeacon.weapons = cfg.manifest.weapons;
		srvTransport = CreateHybridEnetRelayTransport(
			std::move(srvTransport), brokerIp, brokerPort, "", preBeacon, brokerToken);
	}
	NetCoordinator server(cfg, std::move(srvTransport));
	for(const auto &ip : initialBans)
		server.BanIp(ip);
	if(!server.Start()){
		std::fprintf(stderr, "Failed to bind ENet UDP server on port %u\n", static_cast<unsigned>(cfg.port));
		broker.Stop();
		return 1;
	}

	LanDiscoveryResponder lanResponder;
	if(!cfg.inviteOnly)
		lanResponder.Start(kDefaultDiscoveryPort);

	NetRoomBrokerClient brokerClient;
	if(!brokerIp.empty()){
		brokerClient.SetRawSender([&server](const std::string &ip, uint16_t p, const uint8_t *data, size_t len) {
			return server.SendRawDatagram(ip, p, data, len);
		});
	}

	std::printf("libertyvr-server listening on UDP %u (room=%s, fp=%s, maxPlayers=%u, arena=%s%s%s)\n",
		static_cast<unsigned>(server.BoundPort()),
		server.RoomCode().c_str(),
		FormatKeyFingerprintHex(server.ServerKeyFingerprint()).c_str(),
		static_cast<unsigned>(server.Manifest().maxPlayers),
		GetArenaBounds(server.Manifest().arena).name,
		cfg.lobbyPassword.empty() ? "" : ", passworded",
		cfg.inviteOnly ? ", invite-only" : "");

	const auto startClock = std::chrono::steady_clock::now();
	uint64_t ticks = 0;
	uint32_t lastEnvMs = 0u;
	uint32_t lastLanBeaconMs = 0u;
	uint32_t lastBrokerRegMs = 0u;
	uint32_t lastStatusMs = 0u;
	float clockHours = 12.0f;
	while(!gStopRequested.load(std::memory_order_relaxed)){
		const uint32_t nowMs = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
			std::chrono::steady_clock::now() - startClock).count());
		if(enableBroker)
			broker.Poll(nowMs);
		server.Step(nowMs);
		if(lanResponder.IsRunning() && !server.IsInviteOnly()){
			const LanDiscoveryBeacon b = server.BuildDiscoveryBeacon();
			lanResponder.PollAndRespond(b);
			if(lastLanBeaconMs == 0u || nowMs - lastLanBeaconMs >= 1500u){
				lastLanBeaconMs = nowMs;
				lanResponder.BroadcastBeacon(b);
			}
		}
		if(brokerClient.IsRunning()){
			RawDatagram raw{};
			while(server.PopInterceptedRawDatagram(raw))
				brokerClient.ProcessIncomingDatagram(raw.data.data(), raw.data.size());
			brokerClient.Poll(nowMs);
			RoomPunchHintInfo hint{};
			while(brokerClient.PopPunchHint(hint)){
				for(int p = 0; p < 3; ++p)
					server.SendNatPunchTo(hint.clientPublicIp, hint.clientPublicPort);
			}
			if(!brokerIp.empty() && (lastBrokerRegMs == 0u || nowMs - lastBrokerRegMs >= 5000u)){
				lastBrokerRegMs = nowMs;
				brokerClient.SendRegister(
					brokerIp, brokerPort, server.BuildDiscoveryBeacon(), brokerToken,
					/*publicListed=*/!server.IsInviteOnly(),
					/*hasPassword=*/server.HasLobbyPassword());
			}
		}
		if(statusIntervalSec > 0u && (lastStatusMs == 0u || nowMs - lastStatusMs >= statusIntervalSec * 1000u)){
			lastStatusMs = nowMs;
			const auto ts = server.GetTransportStats();
			std::printf("[STATUS] room=%s players=%zu/%u entities=%zu tx=%llu rx=%llu\n",
				server.RoomCode().c_str(), server.ConnectedPlayerCount(),
				unsigned(server.Manifest().maxPlayers), server.Ownership().ActiveCount(),
				static_cast<unsigned long long>(ts.packetsSent),
				static_cast<unsigned long long>(ts.packetsReceived));
			std::fflush(stdout);
		}
		if(lastEnvMs == 0u || nowMs - lastEnvMs >= 1000u){
			const uint32_t dtMs = (lastEnvMs == 0u) ? 0u : (nowMs - lastEnvMs);
			lastEnvMs = nowMs;
			clockHours = std::fmod(clockHours + (static_cast<float>(dtMs) / 1000.0f) / 60.0f, 24.0f);
			NetWorldEnvironmentSnapshot env{};
			const int totalMins = static_cast<int>(clockHours * 60.0f) % (24 * 60);
			env.gameHour = static_cast<uint8_t>(totalMins / 60);
			env.gameMinute = static_cast<uint8_t>(totalMins % 60);
			env.msPerGameMinute = 1000u;
			env.trafficLightPhaseMs = static_cast<uint16_t>(nowMs & 16383u);
			env.worldCyclePhaseMs = nowMs & 0x3FFFFu;
			if(cfg.manifest.unlockAllIslands){
				env.bridgePhaseMs = static_cast<uint16_t>(std::min<uint32_t>(nowMs & 0xFFFFu, 65534u));
				ComputeBridgeStateAndLiftFromPhase(env.bridgePhaseMs, env.bridgeState, env.bridgeLiftQ);
			}
			server.ServerUpdateWorldEnvironment(env, nowMs);
		}
		++ticks;
		if(maxTicks > 0 && ticks >= maxTicks)
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(33));
	}

	server.Stop();
	broker.Stop();
	return 0;
}
