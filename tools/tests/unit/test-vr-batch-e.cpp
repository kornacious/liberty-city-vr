#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include "QuestBc7Cache.h"
#include "VrLuaVm.h"
#include "VrModLoader.h"
#include "VrRuntimePools.h"
#include "VrSettingsStore.h"

namespace {

int gFailures = 0;

void Check(bool cond, const char *expr, int line)
{
	if(!cond){
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		++gFailures;
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

std::filesystem::path MakeTempDir(const char *tag)
{
	const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
	auto dir = std::filesystem::temp_directory_path() / (std::string("lcvr-batch-e-") + tag + "-" + std::to_string(stamp));
	std::filesystem::create_directories(dir);
	return dir;
}

void WriteFile(const std::filesystem::path &p, const std::string &content)
{
	std::filesystem::create_directories(p.parent_path());
	std::ofstream f(p, std::ios::binary);
	f.write(content.data(), std::streamsize(content.size()));
}

void TestVrSettingsStoreMigrationAndObservers()
{
	auto dir = MakeTempDir("settings");
	WriteFile(dir / "vr_settings.ini", "[VR]\nTurnSpeed=75\nDashboardRadio3D=1\n");
	WriteFile(dir / "radio_board.ini", "[Global]\nXmm=12\nScalePercent=105\n");
	WriteFile(dir / "vr_cutscene_camera_anchors.cfg", "# header\nCSPLAY 109 -1.5 9.2 3.1\n");
	WriteFile(dir / "vr_cutscene_mode.cfg", "CutsceneMode=1\n");
	WriteFile(dir / "vr_body_ik.cfg", "BodyIK=1\nVehicleBodyIK=0\n");

	VrSettingsStore::Store store;
	VrSettingsStore::Store::MigrationReport rep{};
	CHECK(store.Initialize(dir.u8string(), &rep));
	CHECK(rep.migrated);
	CHECK(rep.importedVrSettingsKeys == 2);
	CHECK(rep.importedRadioBoardKeys == 2);
	CHECK(rep.importedCutsceneAnchors == 1);
	CHECK(rep.importedPersistentModes == 3);
	CHECK(store.SchemaVersion() == VrSettingsStore::kCurrentSchemaVersion);
	CHECK(store.GetInt("VR", "TurnSpeed", 0) == 75);
	CHECK(store.GetBool("VR", "DashboardRadio3D", false));
	CHECK(store.GetInt("RadioBoard.Global", "ScalePercent", 0) == 105);
	CHECK(store.HasKey("CutsceneAnchors", "CSPLAY"));
	CHECK(store.GetInt("CutsceneMode", "CutsceneMode", 0) == 1);
	CHECK(store.GetInt("BodyIK", "VehicleBodyIK", 1) == 0);

	// Observer + batch write test.
	int observedCount = 0;
	std::string lastVal;
	const uint64_t sub = store.Subscribe("VR", "TurnSpeed", [&](const std::string &, const std::string &, const std::string &v) {
		++observedCount;
		lastVal = v;
	});
	{
		VrSettingsStore::BatchGuard batch(store);
		CHECK(store.SetInt("VR", "TurnSpeed", 90));
		CHECK(store.SetFloat("VR", "CustomFloat", 2.75f));
	}
	CHECK(observedCount == 1 && lastVal == "90");
	store.Unsubscribe(sub);

	// Reload from disk and verify migrated store persists without re-migrating.
	VrSettingsStore::Store reloaded;
	VrSettingsStore::Store::MigrationReport rep2{};
	CHECK(reloaded.Initialize(dir.u8string(), &rep2));
	CHECK(!rep2.migrated);
	CHECK(reloaded.GetInt("VR", "TurnSpeed", 0) == 90);
	CHECK(std::fabs(reloaded.GetFloat("VR", "CustomFloat", 0.0f) - 2.75f) < 1e-4f);

	std::filesystem::remove_all(dir);
}

void TestRuntimePoolsConfig()
{
	auto dir = MakeTempDir("pools");
	VrSettingsStore::Store store;
	store.Initialize(dir.u8string());
	store.SetInt("Pools", "Vehicles", 220);
	store.SetInt("Pools", "Objects", 999999); // exceeds clamp -> clamped to kMaxObjects
	store.SetInt("Pools", "PtrNodes", 10);    // below default -> clamped up to default

	VrRuntimePools::PoolLimits defaults{};
	defaults.vehicles = 110;
	defaults.ptrNodes = 50000;
	defaults.objects = 460;

	const auto pcvr = VrRuntimePools::LoadFromStore(store, defaults, true);
	CHECK(pcvr.vehicles == 220);
	CHECK(pcvr.objects == VrRuntimePools::Clamps::kMaxObjects);
	CHECK(pcvr.ptrNodes == 50000);

	// Default PCVR store without overrides raises vehicles from 110 -> 160.
	VrSettingsStore::Store emptyStore;
	const auto defaultPcvr = VrRuntimePools::LoadFromStore(emptyStore, defaults, true);
	CHECK(defaultPcvr.vehicles == 160);
	const auto defaultQuest = VrRuntimePools::LoadFromStore(emptyStore, defaults, false);
	CHECK(defaultQuest.vehicles == 110);
	// Authoritative PC dedicated server scales pools for N x single-player clusters.
	const auto defaultServer = VrRuntimePools::LoadFromStore(emptyStore, defaults, true, true);
	CHECK(defaultServer.vehicles == VrRuntimePools::Clamps::kServerMaxVehicles);
	CHECK(defaultServer.peds == VrRuntimePools::Clamps::kServerMaxPeds);
	CHECK(defaultServer.ptrNodes == 200000);
	CHECK(defaultServer.entryInfos == 60000);
	CHECK(defaultServer.objects == 4096);

	std::filesystem::remove_all(dir);
}

void TestBc7CacheAndDds()
{
	// Build a valid 1-entry LCVBC7_1 container in memory (8x8, 2 mips: 64 + 16 = 80 bytes).
	std::vector<uint8_t> buf;
	auto pushLE = [&](uint64_t v, size_t n) {
		for(size_t i = 0; i < n; ++i) buf.push_back(uint8_t((v >> (i * 8u)) & 0xFFu));
	};
	const uint64_t indexOffset = QuestBc7Cache::HeaderSize + 80u;
	buf.insert(buf.end(), { 'L','C','V','B','C','7','_','1' });
	pushLE(indexOffset, 8);
	pushLE(1, 4);
	buf.resize(buf.size() + 80u, 0xAB); // BC7 block payload

	const std::string key(64, 'A');
	buf.insert(buf.end(), key.begin(), key.end());
	pushLE(QuestBc7Cache::HeaderSize, 8);
	pushLE(8, 2); // width
	pushLE(8, 2); // height
	buf.push_back(2); // levels
	buf.push_back(1); // alpha
	buf.push_back(QuestBc7Cache::FlagAlphaRangeValid | QuestBc7Cache::FlagAlphaWeightedMips);
	buf.push_back(12);  // minAlpha
	buf.push_back(240); // maxAlpha

	QuestBc7Cache::Index idx;
	std::unordered_map<std::string, QuestBc7Cache::Entry> loaded;
	CHECK(idx.ParseFromBuffer(buf.data(), buf.size(), loaded));
	CHECK(loaded.size() == 1);
	CHECK(loaded[key].size == 80u);
	CHECK(loaded[key].levelSizes[0] == 64u && loaded[key].levelSizes[1] == 16u);
	CHECK(loaded[key].HasAlphaRange() && loaded[key].HasAlphaWeightedMips());

	// Valid DX10 BC7 DDS header + 16-byte 4x4 block.
	std::vector<uint8_t> dds(148 + 16, 0);
	std::memcpy(dds.data(), "DDS ", 4);
	dds[4] = 124;
	dds[12] = 4; // height = 4
	dds[16] = 4; // width = 4
	dds[28] = 1; // mipCount = 1
	std::memcpy(dds.data() + 84, "DX10", 4);
	dds[128] = 98; // DXGI_FORMAT_BC7_UNORM
	dds[132] = 3;  // D3D10_RESOURCE_DIMENSION_TEXTURE2D
	QuestBc7Cache::DdsBc7Image img;
	CHECK(QuestBc7Cache::ParseDdsBc7(dds.data(), dds.size(), img));
	CHECK(img.width == 4 && img.height == 4 && img.levels == 1 && img.blocks.size() == 16);
}

void TestGenericModLoader()
{
	auto root = MakeTempDir("mods");
	WriteFile(root / "mods" / "alpha" / "mod.json",
		"{\"id\":\"alpha\",\"name\":\"Alpha Mod\",\"priority\":50,\"saveTag\":\"alpha\","
		"\"overrides\":\"files\",\"images\":[\"models/a.img\"],\"fxt\":[\"text/a.fxt\"],"
		"\"cleo\":[\"cleo\"],\"lua\":[\"scripts\"]}");
	WriteFile(root / "mods" / "alpha" / "files" / "data" / "handling.cfg", "ALPHA_HANDLING");
	WriteFile(root / "mods" / "alpha" / "models" / "a.img", "IMG_A");
	WriteFile(root / "mods" / "alpha" / "text" / "a.fxt", "MY_KEY Hello From Alpha\n");
	WriteFile(root / "mods" / "alpha" / "cleo" / "demo.cs", "CS");
	WriteFile(root / "mods" / "alpha" / "scripts" / "init.lua", "x = 1");

	WriteFile(root / "mods" / "beta" / "mod.json",
		"{\"id\":\"beta\",\"name\":\"Beta Mod\",\"priority\":200,\"saveTag\":\"beta\","
		"\"overrides\":\"files\",\"fxt\":[\"text/b.fxt\"]}");
	WriteFile(root / "mods" / "beta" / "files" / "data" / "handling.cfg", "BETA_HANDLING");
	WriteFile(root / "mods" / "beta" / "text" / "b.fxt", "MY_KEY Hello From Beta\n");

	// Disabled mod must be skipped.
	WriteFile(root / "mods" / "disabled" / "mod.json", "{\"id\":\"disabled\",\"enabled\":false,\"priority\":999}");

	VrModLoader::Registry reg;
	CHECK(reg.Initialize(root.u8string()));
	CHECK(reg.Mods().size() == 2);
	CHECK(reg.Mods()[0].id == "beta");  // higher priority wins
	CHECK(reg.Mods()[1].id == "alpha");
	CHECK(reg.ActiveSaveTag() == "alpha+beta");

	// Loose override resolves to beta (priority 200 > 50).
	char resolved[512] = {};
	CHECK(reg.ResolveLooseOverride("data\\handling.cfg", resolved, sizeof(resolved)));
	CHECK(std::string(resolved).find("beta") != std::string::npos);

	// Path traversal must be rejected.
	CHECK(!reg.ResolveLooseOverride("../secret.txt", resolved, sizeof(resolved)));

	// FXT text lookup prefers higher-priority beta.
	const uint16_t *txt = reg.LookupText("my_key");
	CHECK(txt != nullptr);
	if(txt){
		std::string ascii;
		for(size_t i = 0; txt[i] != 0; ++i) ascii.push_back(char(txt[i]));
		CHECK(ascii == "Hello From Beta");
	}

	std::vector<std::string> imgs, cleos, luas;
	reg.CollectImages(imgs);
	reg.CollectCleoScripts(cleos);
	reg.CollectLuaScripts(luas);
	CHECK(imgs.size() == 1);
	CHECK(cleos.size() == 1);
	CHECK(luas.size() == 1);
	CHECK(reg.IsModAssetPath(imgs[0].c_str()));

	std::filesystem::remove_all(root);
}

void TestLuaVmExecutionAndWatchdog()
{
	VrLuaVm::Vm vm;
	std::vector<std::string> logs;
	vm.SetPrintHandler([&](const std::string &s) { logs.push_back(s); });

	const char *script = R"(
		local function makeCounter(start)
			local n = start
			return function(delta)
				n = n + delta
				return n
			end
		end
		local c = makeCounter(10)
		local r1 = c(5)
		local r2 = c(7)

		local t = { 2, 4, 6 }
		table.insert(t, 8)
		local sum = 0
		for i, v in ipairs(t) do
			sum = sum + v
		end
		local ok, err = pcall(function() error("boom") end)
		print("sum=" .. tostring(sum) .. " ok=" .. tostring(ok) .. " err=" .. err)
		return r1, r2, sum, #t, math.floor(math.sqrt(81))
	)";
	std::vector<VrLuaVm::Value> ret;
	CHECK(vm.Exec(script, &ret));
	CHECK(ret.size() == 5);
	CHECK(ret[0].AsNumber() == 15.0);
	CHECK(ret[1].AsNumber() == 22.0);
	CHECK(ret[2].AsNumber() == 20.0);
	CHECK(ret[3].AsNumber() == 4.0);
	CHECK(ret[4].AsNumber() == 9.0);
	CHECK(logs.size() == 1 && logs[0] == "sum=20 ok=false err=boom");

	// Infinite loop must be stopped cleanly by the instruction watchdog without hanging.
	vm.SetInstructionBudget(1000);
	CHECK(!vm.Exec("while true do end"));
	CHECK(vm.LastError().find("budget") != std::string::npos);

	// Cyclic local closures and self-referential tables must be reclaimed without leaks,
	// while externally held callbacks (such as VrScriptingRuntime onTick closures) stay alive.
	vm.SetInstructionBudget(50000);
	{
		std::vector<VrLuaVm::Value> out;
		CHECK(vm.Exec(R"(
			local n = 10
			local function bump(d)
				n = n + d
				return n
			end
			local t = {}
			t.self = t
			return bump, t
		)", &out));
		CHECK(out.size() == 2 && out[0].closure && out[1].tbl);
		std::weak_ptr<VrLuaVm::Closure> weakFn = out[0].closure;
		std::weak_ptr<VrLuaVm::Table> weakTbl = out[1].tbl;

		// External C++ references must keep captured closures/tables alive across GC.
		vm.CollectGarbage();
		CHECK(!weakFn.expired());
		CHECK(!weakTbl.expired());
		std::vector<VrLuaVm::Value> callRet;
		CHECK(vm.Call(out[0], { VrLuaVm::Value::Number(5) }, &callRet));
		CHECK(callRet.size() == 1 && callRet[0].AsNumber() == 15.0);

		// Once external handles are released, cycles must be broken and reclaimed.
		out.clear();
		vm.CollectGarbage();
		CHECK(weakFn.expired());
		CHECK(weakTbl.expired());
	}
	{
		std::weak_ptr<VrLuaVm::Closure> weakGlobalFn;
		std::weak_ptr<VrLuaVm::Table> weakGlobalTbl;
		{
			VrLuaVm::Vm scopedVm;
			CHECK(scopedVm.Exec(R"(
				local x = 1
				local function helper() return x end
				function globalFn() return helper() end
				globalTbl = {}
				globalTbl.self = globalTbl
			)"));
			weakGlobalFn = scopedVm.GetGlobal("globalFn").closure;
			weakGlobalTbl = scopedVm.GetGlobal("globalTbl").tbl;
			CHECK(!weakGlobalFn.expired());
			CHECK(!weakGlobalTbl.expired());
		}
		CHECK(weakGlobalFn.expired());
		CHECK(weakGlobalTbl.expired());
	}
}

} // namespace

int main()
{
	TestVrSettingsStoreMigrationAndObservers();
	TestRuntimePoolsConfig();
	TestBc7CacheAndDds();
	TestGenericModLoader();
	TestLuaVmExecutionAndWatchdog();

	if(gFailures != 0){
		std::fprintf(stderr, "test-vr-batch-e: %d failure(s)\n", gFailures);
		return 1;
	}
	std::printf("test-vr-batch-e: all Batch E checks passed\n");
	return 0;
}
