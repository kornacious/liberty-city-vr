#include "common.h"
#include "VrScriptingRuntime.h"
#include "NetGameSession.h"
#include "NetScriptHash.h"
#include "VrModLoader.h"
#include "VrLuaVm.h"
#include "VrSettingsStore.h"
#include "Script.h"
#include "ScriptCommands.h"
#include "Timer.h"
#include "World.h"
#include "PlayerPed.h"
#include "PlayerInfo.h"
#include "Ped.h"
#include "Wanted.h"
#include "Vehicle.h"
#include "Pools.h"
#include "Weather.h"
#include "Clock.h"
#include "Hud.h"
#include "Text.h"
#include "Pad.h"
#include "platform_android.h"
#include "android.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#ifdef __ANDROID__
#include <android/log.h>
#define SLOG(...)  __android_log_print(ANDROID_LOG_INFO,  "LibertyVR", __VA_ARGS__)
#define SLOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LibertyVR", __VA_ARGS__)
#else
#define SLOG(...)  do { std::fprintf(stderr, "[VrScripting] "); std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while(0)
#define SLOGE(...) do { std::fprintf(stderr, "[VrScripting][ERR] "); std::fprintf(stderr, __VA_ARGS__); std::fprintf(stderr, "\n"); } while(0)
#endif

namespace {

static constexpr int kCleoVarCount = 1024;
int32_t gCleoVars[kCleoVarCount] = {};

struct CleoThread {
	std::string path;
	std::string name;
	std::vector<uint8_t> bytecode;
	CRunningScript script;
	bool active = false;
	bool loggedUnsupportedMem = false;
};

struct LuaTimer {
	uint32_t fireAtMs = 0;
	VrLuaVm::Value callback;
};

struct LuaScriptInstance {
	std::string path;
	std::string name;
	std::unique_ptr<VrLuaVm::Vm> vm;
	std::vector<VrLuaVm::Value> tickCallbacks;
	std::vector<VrLuaVm::Value> saveLoadedCallbacks;
	std::vector<VrLuaVm::Value> netEventCallbacks;
	std::vector<LuaTimer> timers;
	bool active = false;
};

std::vector<std::unique_ptr<CleoThread>> gCleoThreads;
std::vector<std::unique_ptr<LuaScriptInstance>> gLuaScripts;
CleoThread *gCurrentCleoThread = nullptr;
uint32_t gLastTickMs = 0;
uint32_t gLoadedScriptManifestHash = 0;
bool gInitialized = false;

std::string BaseFileName(const std::string &path)
{
	const size_t slash = path.find_last_of("/\\");
	return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

bool ReadBinaryFile(const std::string &path, std::vector<uint8_t> &out)
{
	out.clear();
	std::FILE *fp = std::fopen(path.c_str(), "rb");
	if(!fp) return false;
	if(std::fseek(fp, 0, SEEK_END) != 0){ std::fclose(fp); return false; }
	const long sz = std::ftell(fp);
	if(sz <= 0 || sz > 4L * 1024L * 1024L || std::fseek(fp, 0, SEEK_SET) != 0){
		std::fclose(fp);
		return false;
	}
	out.resize(static_cast<size_t>(sz));
	const bool ok = std::fread(out.data(), 1, out.size(), fp) == out.size();
	std::fclose(fp);
	return ok;
}

std::string SanitizeCleoIniPath(const std::string &raw)
{
	const char *cfgRoot = platform::configurationRoot();
	if(!cfgRoot || !cfgRoot[0])
		return {};
	std::string leaf = BaseFileName(raw);
	if(leaf.empty()) leaf = "cleo.ini";
	std::string clean;
	for(char c : leaf){
		if(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')
			clean.push_back(c);
		else
			clean.push_back('_');
	}
	return VrSettingsStore::JoinPath(cfgRoot, ("cleo_" + clean).c_str());
}

std::string ReadCleoStringParam(uint32 &ip)
{
	// Reads either a GTA III 8-byte text label or a CLEO length-prefixed/null-terminated string.
	if(!CTheScripts::ActiveScriptBase || ip >= CTheScripts::ActiveScriptSize)
		return {};
	const uint8_t tag = CTheScripts::ActiveScriptBase[ip];
	if(tag == 0x0E && ip + 2 <= CTheScripts::ActiveScriptSize){
		// CLEO variable-length string (tag 0x0E + uint8 len + chars)
		++ip;
		const uint8_t len = CTheScripts::ActiveScriptBase[ip++];
		const uint32_t avail = CTheScripts::ActiveScriptSize - ip;
		const uint32_t take = std::min<uint32_t>(len, avail);
		std::string s(reinterpret_cast<const char *>(CTheScripts::ActiveScriptBase + ip), take);
		ip += take;
		return s;
	}
	if(tag == 0x09 && ip + 9 <= CTheScripts::ActiveScriptSize){
		++ip;
		char buf[9] = {};
		std::memcpy(buf, CTheScripts::ActiveScriptBase + ip, 8);
		ip += 8;
		return std::string(buf);
	}
	if(tag == 0x0F && ip + 17 <= CTheScripts::ActiveScriptSize){
		++ip;
		char buf[17] = {};
		std::memcpy(buf, CTheScripts::ActiveScriptBase + ip, 16);
		ip += 16;
		return std::string(buf);
	}
	char buf[KEY_LENGTH_IN_SCRIPT + 1] = {};
	CTheScripts::ReadTextLabelFromScript(&ip, buf);
	ip += KEY_LENGTH_IN_SCRIPT;
	return std::string(buf);
}

void ShowHelpMessageAscii(const std::string &msg)
{
	static wchar gHelpBuf[256];
	const size_t n = std::min<size_t>(msg.size(), 255u);
	for(size_t i = 0; i < n; ++i)
		gHelpBuf[i] = static_cast<uint8_t>(msg[i]);
	gHelpBuf[n] = 0;
	CHud::SetHelpMessage(gHelpBuf, true);
}

void BindLuaApis(LuaScriptInstance &inst)
{
	auto &vm = *inst.vm;
	vm.SetInstructionBudget(50000);
	const std::string scriptName = inst.name;
	vm.SetPrintHandler([scriptName](const std::string &line) {
		SLOG("[Lua:%s] %s", scriptName.c_str(), line.c_str());
	});

	// --- lcvr.* (VR & lifecycle API) ---
	auto lcvr = vm.EnsureTable("lcvr");
	lcvr->SetField("log", VrLuaVm::Value::MakeNative([scriptName](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty())
			SLOG("[Lua:%s] %s", scriptName.c_str(), a[0].ToString().c_str());
		return {};
	}));
	lcvr->SetField("onTick", VrLuaVm::Value::MakeNative([&inst](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty() && (a[0].type == VrLuaVm::Value::Type::Closure || a[0].type == VrLuaVm::Value::Type::Native))
			inst.tickCallbacks.push_back(a[0]);
		return {};
	}));
	lcvr->SetField("onSaveLoaded", VrLuaVm::Value::MakeNative([&inst](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty() && (a[0].type == VrLuaVm::Value::Type::Closure || a[0].type == VrLuaVm::Value::Type::Native))
			inst.saveLoadedCallbacks.push_back(a[0]);
		return {};
	}));
	lcvr->SetField("setTimer", VrLuaVm::Value::MakeNative([&inst](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.size() >= 2 && (a[1].type == VrLuaVm::Value::Type::Closure || a[1].type == VrLuaVm::Value::Type::Native)){
			const uint32_t delayMs = static_cast<uint32_t>(std::max(0.0, a[0].AsNumber(0.0)));
			inst.timers.push_back({ CTimer::GetTimeInMilliseconds() + delayMs, a[1] });
		}
		return {};
	}));
	lcvr->SetField("haptic", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.size() >= 2){
			const int hand = std::clamp(int(a[0].AsNumber(1.0)), 0, 1);
			const float amp = std::clamp(float(a[1].AsNumber(0.4)), 0.0f, 1.0f);
			const float freq = a.size() >= 3 ? std::clamp(float(a[2].AsNumber(120.0)), 30.0f, 320.0f) : 120.0f;
			const float dur = a.size() >= 4 ? std::clamp(float(a[3].AsNumber(40.0)), 10.0f, 500.0f) : 40.0f;
			androidgame::TriggerHapticPulse(hand, amp, freq, dur);
		}
		return {};
	}));
	lcvr->SetField("getButton", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.empty()) return { VrLuaVm::Value::Bool(false) };
		const auto &in = androidgame::GetPadInput();
		const std::string name = VrModLoader::LowerAscii(a[0].ToString());
		if(name == "a") return { VrLuaVm::Value::Bool(in.a) };
		if(name == "b") return { VrLuaVm::Value::Bool(in.b) };
		if(name == "x") return { VrLuaVm::Value::Bool(in.x) };
		if(name == "y") return { VrLuaVm::Value::Bool(in.y) };
		if(name == "left_trigger") return { VrLuaVm::Value::Bool(in.leftTrigger > 0.5f) };
		if(name == "right_trigger") return { VrLuaVm::Value::Bool(in.rightTrigger > 0.5f) };
		if(name == "left_grip") return { VrLuaVm::Value::Bool(in.leftGrip > 0.5f) };
		if(name == "right_grip") return { VrLuaVm::Value::Bool(in.rightGrip > 0.5f) };
		return { VrLuaVm::Value::Bool(false) };
	}));
	lcvr->SetField("getModSaveTag", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::String(VrModLoader::Global().ActiveSaveTag()) };
	}));

	// --- lcvr.net.* (safe read-only + ping/event multiplayer hooks) ---
	auto lcvrNet = std::make_shared<VrLuaVm::Table>();
	lcvrNet->SetField("isActive", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::Bool(NetGameSession::IsActive()) };
	}));
	lcvrNet->SetField("isHost", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::Bool(NetGameSession::Role() == NetGameSession::SessionRole::HostListenServer) };
	}));
	lcvrNet->SetField("getMode", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::String(lcvr::net::GameModeDisplayName(NetGameSession::SelectedMode())) };
	}));
	lcvrNet->SetField("getArena", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::String(lcvr::net::ArenaDisplayName(NetGameSession::SelectedArena())) };
	}));
	lcvrNet->SetField("getRoomCode", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::String(NetGameSession::GetUiSnapshot().roomCode) };
	}));
	lcvrNet->SetField("getPlayerCount", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::Number(double(NetGameSession::GetUiSnapshot().activePlayers)) };
	}));
	lcvrNet->SetField("getObjectiveSummary", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::String(NetGameSession::GetObjectiveSummary()) };
	}));
	lcvrNet->SetField("sendPing", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.size() >= 3){
			return { VrLuaVm::Value::Bool(NetGameSession::SendTacticalPingAt(
				float(a[0].AsNumber()), float(a[1].AsNumber()), float(a[2].AsNumber()))) };
		}
		return { VrLuaVm::Value::Bool(false) };
	}));
	lcvrNet->SetField("onEvent", VrLuaVm::Value::MakeNative([&inst](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty() && (a[0].type == VrLuaVm::Value::Type::Closure || a[0].type == VrLuaVm::Value::Type::Native))
			inst.netEventCallbacks.push_back(a[0]);
		return {};
	}));
	lcvr->SetField("net", VrLuaVm::Value::MakeTable(lcvrNet));

	// --- gta.* (safe gameplay facade using CPools / FindPlayerPed) ---
	auto gta = vm.EnsureTable("gta");
	gta->SetField("getTimeMs", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::Number(double(CTimer::GetTimeInMilliseconds())) };
	}));
	gta->SetField("getPlayerPos", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		if(!p) return { VrLuaVm::Value::Number(0), VrLuaVm::Value::Number(0), VrLuaVm::Value::Number(0) };
		const CVector pos = p->GetPosition();
		return { VrLuaVm::Value::Number(pos.x), VrLuaVm::Value::Number(pos.y), VrLuaVm::Value::Number(pos.z) };
	}));
	gta->SetField("setPlayerPos", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		if(p && a.size() >= 3)
			p->Teleport(CVector(float(a[0].AsNumber()), float(a[1].AsNumber()), float(a[2].AsNumber())));
		return {};
	}));
	gta->SetField("getPlayerHealth", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		return { VrLuaVm::Value::Number(p ? double(p->m_fHealth) : 0.0) };
	}));
	gta->SetField("setPlayerHealth", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		if(p && !a.empty())
			p->m_fHealth = std::clamp(float(a[0].AsNumber(100.0)), 0.0f, 200.0f);
		return {};
	}));
	gta->SetField("getPlayerArmor", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		return { VrLuaVm::Value::Number(p ? double(p->m_fArmour) : 0.0) };
	}));
	gta->SetField("setPlayerArmor", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		if(p && !a.empty())
			p->m_fArmour = std::clamp(float(a[0].AsNumber(100.0)), 0.0f, 200.0f);
		return {};
	}));
	gta->SetField("getPlayerMoney", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::Number(double(CWorld::Players[CWorld::PlayerInFocus].m_nMoney)) };
	}));
	gta->SetField("addPlayerMoney", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty())
			CWorld::Players[CWorld::PlayerInFocus].m_nMoney += int32(a[0].AsNumber(0.0));
		return {};
	}));
	gta->SetField("getWantedLevel", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		return { VrLuaVm::Value::Number((p && p->m_pWanted) ? double(p->m_pWanted->GetWantedLevel()) : 0.0) };
	}));
	gta->SetField("setWantedLevel", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		if(p && p->m_pWanted && !a.empty())
			p->m_pWanted->SetWantedLevel(std::clamp(int(a[0].AsNumber(0.0)), 0, 6));
		return {};
	}));
	gta->SetField("isInVehicle", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		return { VrLuaVm::Value::Bool(p != nil && p->InVehicle()) };
	}));
	gta->SetField("giveWeapon", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		CPlayerPed *p = FindPlayerPed();
		if(p && a.size() >= 2){
			const int wt = int(a[0].AsNumber(0.0));
			const int ammo = std::max(0, int(a[1].AsNumber(50.0)));
			if(wt >= WEAPONTYPE_UNARMED && wt < WEAPONTYPE_TOTALWEAPONS)
				p->GiveWeapon(eWeaponType(wt), ammo);
		}
		return {};
	}));
	gta->SetField("setWeather", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty())
			CWeather::ForceWeatherNow(int16(std::clamp(int(a[0].AsNumber(0.0)), 0, 3)));
		return {};
	}));
	gta->SetField("setTime", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.size() >= 2)
			CClock::SetGameClock(uint8(std::clamp(int(a[0].AsNumber(12.0)), 0, 23)),
			                     uint8(std::clamp(int(a[1].AsNumber(0.0)), 0, 59)));
		return {};
	}));
	gta->SetField("showHelp", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(!a.empty())
			ShowHelpMessageAscii(a[0].ToString());
		return {};
	}));
	gta->SetField("registerText", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.size() >= 2)
			VrModLoader::Global().RegisterDynamicText(a[0].ToString(), a[1].ToString());
		return {};
	}));

	// --- cleo.* (CLEO <-> Lua shared variable interop) ---
	auto cleo = vm.EnsureTable("cleo");
	cleo->SetField("getVar", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		return { VrLuaVm::Value::Number(double(VrScripting::GetCleoVar(a.empty() ? 0 : int(a[0].AsNumber(0.0))))) };
	}));
	cleo->SetField("setVar", VrLuaVm::Value::MakeNative([](VrLuaVm::Vm &, const std::vector<VrLuaVm::Value> &a) -> std::vector<VrLuaVm::Value> {
		if(a.size() >= 2)
			VrScripting::SetCleoVar(int(a[0].AsNumber(0.0)), int32_t(a[1].AsNumber(0.0)));
		return {};
	}));
}

void LoadAllScripts()
{
	gCleoThreads.clear();
	gLuaScripts.clear();
	gLoadedScriptManifestHash = 0;
	std::memset(gCleoVars, 0, sizeof(gCleoVars));
	std::vector<std::pair<std::string, std::string>> manifestEntries;

	const auto &mods = VrModLoader::Global();
	std::vector<std::string> cleoPaths;
	mods.CollectCleoScripts(cleoPaths);
	for(const std::string &path : cleoPaths){
		auto thr = std::make_unique<CleoThread>();
		thr->path = path;
		thr->name = BaseFileName(path);
		if(!ReadBinaryFile(path, thr->bytecode) || thr->bytecode.size() < 2){
			SLOGE("CLEO: failed to load %s", path.c_str());
			continue;
		}
		manifestEntries.emplace_back(
			"cleo/" + thr->name,
			std::string(reinterpret_cast<const char *>(thr->bytecode.data()), thr->bytecode.size()));
		thr->script.Init();
		std::snprintf(thr->script.m_abScriptName, sizeof(thr->script.m_abScriptName), "%.7s", thr->name.c_str());
		thr->script.m_nIp = 0;
		thr->active = true;
		SLOG("CLEO: loaded %s (%zu bytes)", thr->name.c_str(), thr->bytecode.size());
		gCleoThreads.push_back(std::move(thr));
	}

	std::vector<std::string> luaPaths;
	mods.CollectLuaScripts(luaPaths);
	for(const std::string &path : luaPaths){
		std::string src;
		if(!VrSettingsStore::ReadWholeTextFile(path, src)){
			SLOGE("Lua: cannot read %s", path.c_str());
			continue;
		}
		auto inst = std::make_unique<LuaScriptInstance>();
		inst->path = path;
		inst->name = BaseFileName(path);
		inst->vm = std::make_unique<VrLuaVm::Vm>();
		BindLuaApis(*inst);
		if(!inst->vm->Exec(src)){
			SLOGE("Lua:%s init error: %s", inst->name.c_str(), inst->vm->LastError().c_str());
			continue;
		}
		manifestEntries.emplace_back("lua/" + inst->name, src);
		inst->active = true;
		SLOG("Lua: loaded %s (%zu onTick, %zu timers)",
			inst->name.c_str(), inst->tickCallbacks.size(), inst->timers.size());
		gLuaScripts.push_back(std::move(inst));
	}
	gLoadedScriptManifestHash = lcvr::net::ComputeScriptManifestHash(std::move(manifestEntries));
}

} // namespace

namespace VrScripting {

void OnGameInit()
{
	gLastTickMs = CTimer::GetTimeInMilliseconds();
	LoadAllScripts();
	gInitialized = true;
}

void OnSaveLoaded()
{
	// Restart custom CLEO threads cleanly so they never carry stale handles across saves.
	for(auto &thr : gCleoThreads){
		if(!thr) continue;
		thr->script.Init();
		std::snprintf(thr->script.m_abScriptName, sizeof(thr->script.m_abScriptName), "%.7s", thr->name.c_str());
		thr->script.m_nIp = 0;
		thr->active = true;
	}
	for(auto &inst : gLuaScripts){
		if(!inst || !inst->active || !inst->vm) continue;
		for(const auto &cb : inst->saveLoadedCallbacks){
			if(!inst->vm->Call(cb, {}))
				SLOGE("Lua:%s onSaveLoaded error: %s", inst->name.c_str(), inst->vm->LastError().c_str());
		}
	}
}

void OnGameTick()
{
	if(!gInitialized)
		return;
	const uint32_t nowMs = CTimer::GetTimeInMilliseconds();
	const float dtSec = (gLastTickMs > 0 && nowMs >= gLastTickMs)
		? std::min(0.1f, float(nowMs - gLastTickMs) * 0.001f) : (1.0f / 30.0f);
	gLastTickMs = nowMs;

	const bool suppressLocalMods = NetGameSession::IsActive() && !NetGameSession::AreLocalScriptsAuthorized();
	if(!suppressLocalMods){
		// 1. Tick isolated CLEO custom scripts (.cs / .cm).
		for(auto &thr : gCleoThreads){
			if(!thr || !thr->active || thr->bytecode.empty())
				continue;
			CTheScripts::ActiveScriptBase = thr->bytecode.data();
			CTheScripts::ActiveScriptSize = static_cast<uint32>(thr->bytecode.size());
			gCurrentCleoThread = thr.get();
			thr->script.UpdateTimers(CTimer::GetTimeStepInMilliseconds());
			if(nowMs >= thr->script.m_nWakeTime){
				int safetyOps = 0;
				while(thr->active && thr->script.m_nIp < CTheScripts::ActiveScriptSize && safetyOps < 4096){
					if(thr->script.ProcessOneCommand() != 0)
						break;
					++safetyOps;
				}
				if(thr->script.m_nIp >= CTheScripts::ActiveScriptSize)
					thr->active = false;
			}
			gCurrentCleoThread = nullptr;
			CTheScripts::ActiveScriptBase = nullptr;
			CTheScripts::ActiveScriptSize = 0;
		}

		// 2. Tick Lua scripts (timers + onTick callbacks with 50k step watchdog per script).
		for(auto &inst : gLuaScripts){
			if(!inst || !inst->active || !inst->vm)
				continue;
			if(!inst->timers.empty()){
				std::vector<LuaTimer> remaining;
				std::vector<VrLuaVm::Value> ready;
				for(auto &t : inst->timers){
					if(nowMs >= t.fireAtMs) ready.push_back(t.callback);
					else remaining.push_back(std::move(t));
				}
				inst->timers = std::move(remaining);
				for(const auto &cb : ready){
					if(!inst->vm->Call(cb, {}))
						SLOGE("Lua:%s timer error: %s", inst->name.c_str(), inst->vm->LastError().c_str());
				}
			}
			for(const auto &cb : inst->tickCallbacks){
				if(!inst->vm->Call(cb, { VrLuaVm::Value::Number(double(dtSec)) })){
					SLOGE("Lua:%s onTick error (disabling script): %s",
						inst->name.c_str(), inst->vm->LastError().c_str());
					inst->active = false;
					break;
				}
			}
		}
	}
	NetGameSession::Tick();
}

void OnGameShutdown()
{
	NetGameSession::Shutdown();
	gInitialized = false;
	gCurrentCleoThread = nullptr;
	CTheScripts::ActiveScriptBase = nullptr;
	CTheScripts::ActiveScriptSize = 0;
	gCleoThreads.clear();
	gLuaScripts.clear();
	std::memset(gCleoVars, 0, sizeof(gCleoVars));
}

int8_t HandleCleoOpcode(CRunningScript *script, int32_t opcode)
{
	if(!script || !gCurrentCleoThread)
		return -1;

	auto resolveCleoJump = [](int32 offset) -> uint32 {
		return offset < 0 ? uint32(-offset) : uint32(offset);
	};

	// CLEO relative negative-offset jumps & clean custom-thread termination.
	switch(opcode){
	case COMMAND_GOTO: {
		script->CollectParameters(&script->m_nIp, 1);
		script->SetIP(resolveCleoJump(ScriptParams[0]));
		return 0;
	}
	case COMMAND_GOTO_IF_FALSE: {
		script->CollectParameters(&script->m_nIp, 1);
		if(!script->m_bCondResult)
			script->SetIP(resolveCleoJump(ScriptParams[0]));
		return 0;
	}
	case COMMAND_GOSUB: {
		script->CollectParameters(&script->m_nIp, 1);
		if(script->m_nStackPointer < MAX_STACK_DEPTH)
			script->m_anStack[script->m_nStackPointer++] = script->m_nIp;
		script->SetIP(resolveCleoJump(ScriptParams[0]));
		return 0;
	}
	case COMMAND_TERMINATE_THIS_SCRIPT:
	case 0x0A93: // end_custom_thread
		gCurrentCleoThread->active = false;
		return 1;
	case 0x0A8E: // int_add (dst = a + b)
		script->CollectParameters(&script->m_nIp, 2);
		ScriptParams[0] = ScriptParams[0] + ScriptParams[1];
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	case 0x0A8F: // int_sub
		script->CollectParameters(&script->m_nIp, 2);
		ScriptParams[0] = ScriptParams[0] - ScriptParams[1];
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	case 0x0A90: // int_mul
		script->CollectParameters(&script->m_nIp, 2);
		ScriptParams[0] = ScriptParams[0] * ScriptParams[1];
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	case 0x0A91: // int_div
		script->CollectParameters(&script->m_nIp, 2);
		ScriptParams[0] = ScriptParams[1] != 0 ? (ScriptParams[0] / ScriptParams[1]) : 0;
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	case 0x0A95: // enable_thread_saving (no-op: CLEO threads stay isolated from vanilla saves)
		return 0;
	case 0x0A96: // get_ped_pointer -> safe opaque pool handle on 64-bit/ARM64
	case 0x0A97: // get_vehicle_pointer
	case 0x0A98: // get_object_pointer
		script->CollectParameters(&script->m_nIp, 1);
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	case 0x0AA0: // gosub_if_false
		script->CollectParameters(&script->m_nIp, 1);
		if(!script->m_bCondResult){
			if(script->m_nStackPointer < MAX_STACK_DEPTH)
				script->m_anStack[script->m_nStackPointer++] = script->m_nIp;
			script->SetIP(resolveCleoJump(ScriptParams[0]));
		}
		return 0;
	case 0x0AA1: // return_if_false
		if(!script->m_bCondResult && script->m_nStackPointer > 0)
			script->SetIP(script->m_anStack[--script->m_nStackPointer]);
		return 0;
	case 0x0AB0: { // is_key_pressed(vk)
		script->CollectParameters(&script->m_nIp, 1);
		const int vk = ScriptParams[0];
		const auto &in = androidgame::GetPadInput();
		bool pressed = false;
		// Map common VK codes to VR buttons so legacy hotkey scripts remain usable in VR.
		if(vk == 0x20 || vk == 'E') pressed = in.a;
		else if(vk == 'Q' || vk == 0x1B) pressed = in.b;
		else if(vk == 'R') pressed = in.x;
		else if(vk == 'F') pressed = in.y;
		script->UpdateCompareFlag(pressed);
		return 0;
	}
	case 0x0AB3: { // cleo_shared_var_set(idx, val)
		script->CollectParameters(&script->m_nIp, 2);
		SetCleoVar(ScriptParams[0], ScriptParams[1]);
		return 0;
	}
	case 0x0AB4: { // cleo_shared_var_get(idx -> dst)
		script->CollectParameters(&script->m_nIp, 1);
		ScriptParams[0] = GetCleoVar(ScriptParams[0]);
		script->StoreParameters(&script->m_nIp, 1);
		return 0;
	}
	case 0x0ACD: { // show_text_highpriority(str, timeMs)
		const std::string text = ReadCleoStringParam(script->m_nIp);
		script->CollectParameters(&script->m_nIp, 1);
		ShowHelpMessageAscii(text);
		return 0;
	}
	case 0x0AF0: { // read_int_from_ini_file(path, section, key -> dst)
		const std::string path = SanitizeCleoIniPath(ReadCleoStringParam(script->m_nIp));
		const std::string sec = ReadCleoStringParam(script->m_nIp);
		const std::string key = ReadCleoStringParam(script->m_nIp);
		int val = 0;
		bool ok = false;
		if(!path.empty()){
			val = GetPrivateProfileIntA(sec.c_str(), key.c_str(), 0, path.c_str());
			ok = true;
		}
		ScriptParams[0] = val;
		script->StoreParameters(&script->m_nIp, 1);
		script->UpdateCompareFlag(ok);
		return 0;
	}
	case 0x0AF1: { // write_int_to_ini_file(val, path, section, key)
		script->CollectParameters(&script->m_nIp, 1);
		const int val = ScriptParams[0];
		const std::string path = SanitizeCleoIniPath(ReadCleoStringParam(script->m_nIp));
		const std::string sec = ReadCleoStringParam(script->m_nIp);
		const std::string key = ReadCleoStringParam(script->m_nIp);
		bool ok = false;
		if(!path.empty()){
			char buf[32];
			std::snprintf(buf, sizeof(buf), "%d", val);
			ok = WritePrivateProfileStringA(sec.c_str(), key.c_str(), buf, path.c_str()) != 0;
		}
		script->UpdateCompareFlag(ok);
		return 0;
	}
	default:
		break;
	}

	// Safely reject raw x86 memory/DLL opcodes (0x0A8C..0x0AFF unhandled) without crashing 64-bit/ARM64.
	if(opcode >= 0x0A8C && opcode <= 0x0AFF){
		if(!gCurrentCleoThread->loggedUnsupportedMem){
			gCurrentCleoThread->loggedUnsupportedMem = true;
			SLOG("CLEO:%s skipped non-portable opcode 0x%04X (terminating thread safely)",
				gCurrentCleoThread->name.c_str(), unsigned(opcode));
		}
		gCurrentCleoThread->active = false;
		return 1;
	}

	return -1; // Fall through to standard GTA III SCM opcodes!
}

int32_t GetCleoVar(int index)
{
	return (index >= 0 && index < kCleoVarCount) ? gCleoVars[index] : 0;
}

void SetCleoVar(int index, int32_t value)
{
	if(index >= 0 && index < kCleoVarCount)
		gCleoVars[index] = value;
}

int ActiveCleoScriptCount()
{
	int count = 0;
	for(const auto &t : gCleoThreads) if(t && t->active) ++count;
	return count;
}

int ActiveLuaScriptCount()
{
	int count = 0;
	for(const auto &l : gLuaScripts) if(l && l->active) ++count;
	return count;
}

uint32_t GetLoadedScriptManifestHash()
{
	return gLoadedScriptManifestHash;
}

void NotifyMultiplayerEvent(const char *eventName, int arg0, int arg1)
{
	if(!gInitialized || !eventName || !NetGameSession::AreLocalScriptsAuthorized())
		return;
	const std::vector<VrLuaVm::Value> args = {
		VrLuaVm::Value::String(eventName),
		VrLuaVm::Value::Number(double(arg0)),
		VrLuaVm::Value::Number(double(arg1))
	};
	for(auto &inst : gLuaScripts){
		if(!inst || !inst->active || !inst->vm || inst->netEventCallbacks.empty())
			continue;
		for(const auto &cb : inst->netEventCallbacks){
			if(!inst->vm->Call(cb, args))
				SLOGE("Lua:%s net.onEvent error: %s", inst->name.c_str(), inst->vm->LastError().c_str());
		}
	}
}

} // namespace VrScripting
