#include "VrControllerProfiles.h"
#include "VrControllerDiagram.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

void Check(bool cond, const char *msg, int line)
{
	if(!cond){
		std::fprintf(stderr, "FAIL line %d: %s\n", line, msg);
		std::exit(1);
	}
}

#define CHECK(expr) Check((expr), #expr, __LINE__)

uint64_t HashPixels(const std::vector<uint8_t> &rgba)
{
	uint64_t h = 14695981039346656037ull;
	for(uint8_t b : rgba){
		h ^= b;
		h *= 1099511628211ull;
	}
	return h;
}

bool HasNonBgPixels(const std::vector<uint8_t> &rgba, int bufW,
                    int rx, int ry, int rw, int rh,
                    VrControllerDiagram::Color bg)
{
	for(int y = ry; y < ry + rh; ++y){
		for(int x = rx; x < rx + rw; ++x){
			const size_t off = (static_cast<size_t>(y) * bufW + x) * 4u;
			if(rgba[off + 0] != bg.r || rgba[off + 1] != bg.g || rgba[off + 2] != bg.b)
				return true;
		}
	}
	return false;
}

} // namespace

int main()
{
	using namespace VrControllerProfiles;
	using namespace VrControllerDiagram;

	// 1. OpenXR interaction profile classification
	{
		bool known = false;
		CHECK(DetectControllerFromPath("/interaction_profiles/oculus/touch_controller", &known) == CONTROLLER_QUEST_TOUCH && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/meta/touch_controller_plus", &known) == CONTROLLER_QUEST_TOUCH && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/facebook/touch_controller_pro", &known) == CONTROLLER_QUEST_TOUCH_PRO && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/htc/vive_focus3_controller", &known) == CONTROLLER_VIVE_FOCUS3 && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/hp/mixed_reality_controller", &known) == CONTROLLER_WMR && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/microsoft/motion_controller", &known) == CONTROLLER_WMR && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/htc/vive_controller", &known) == CONTROLLER_VIVE_WAND && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/playstation/psvr2_sense_controller", &known) == CONTROLLER_PSVR2_SENSE && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/sony/sense_controller", &known) == CONTROLLER_PSVR2_SENSE && known);
		CHECK(DetectControllerFromSystemName("PlayStation VR2", &known) == CONTROLLER_PSVR2_SENSE && known);
		CHECK(DetectControllerFromSystemName("PSVR2", &known) == CONTROLLER_PSVR2_SENSE && known);
		CHECK(DetectControllerFromSystemName("Oculus Quest 3", &known) == CONTROLLER_QUEST_TOUCH && !known);
		CHECK(DetectControllerFromPath("/interaction_profiles/valve/index_controller", &known) == CONTROLLER_VALVE_INDEX && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/bytedance/pico4_controller", &known) == CONTROLLER_PICO_4 && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/bytedance/pico_neo3_controller", &known) == CONTROLLER_PICO_4 && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/khr/simple_controller", &known) == CONTROLLER_QUEST_TOUCH && !known);
		CHECK(DetectControllerFromPath(nullptr, &known) == CONTROLLER_QUEST_TOUCH && !known);
	}

	// 2. Default profiles & immutable DEFAULT protection
	{
		ProfileStore store;
		for(int c = 0; c < CONTROLLER_COUNT; ++c){
			const auto ct = static_cast<ControllerType>(c);
			CHECK(store.ProfileCount(ct) == 1);
			CHECK(store.ActiveProfileIndex(ct) == 0);
			CHECK(store.ActiveProfile(ct).isDefault);
			CHECK(!store.CanEditActiveProfile(ct));
			CHECK(!store.CanDeleteActiveProfile(ct));
			CHECK(!store.SetBinding(ct, INPUT_RIGHT_FACE_PRIMARY, ACTION_TRIANGLE));
			CHECK(!store.SetStickLookBehind(ct, true));
			CHECK(!store.SetStickCrouch(ct, true));
			CHECK(!store.DeleteActiveProfile(ct));
		}

		// Quest default regression check
		const auto &qd = store.DefaultProfile(CONTROLLER_QUEST_TOUCH);
		CHECK(qd.bindings[INPUT_RIGHT_FACE_PRIMARY] == ACTION_CROSS);
		CHECK(qd.bindings[INPUT_RIGHT_FACE_SECONDARY] == ACTION_CIRCLE);
		CHECK(qd.bindings[INPUT_LEFT_FACE_PRIMARY] == ACTION_SQUARE);
		CHECK(qd.bindings[INPUT_LEFT_FACE_SECONDARY] == ACTION_TRIANGLE);
		CHECK(qd.bindings[INPUT_LEFT_GRIP] == ACTION_L1);
		CHECK(qd.bindings[INPUT_RIGHT_GRIP] == ACTION_R1);
		CHECK(qd.bindings[INPUT_LEFT_MENU] == ACTION_PAUSE_MENU);
		CHECK(!qd.gripForceGate);

		// Valve Index default check
		const auto &id = store.DefaultProfile(CONTROLLER_VALVE_INDEX);
		CHECK(id.bindings[INPUT_RIGHT_FACE_PRIMARY] == ACTION_CROSS);
		CHECK(id.bindings[INPUT_RIGHT_FACE_SECONDARY] == ACTION_CIRCLE);
		CHECK(id.bindings[INPUT_LEFT_FACE_PRIMARY] == ACTION_SQUARE);
		CHECK(id.bindings[INPUT_LEFT_FACE_SECONDARY] == ACTION_TRIANGLE);
		CHECK(id.bindings[INPUT_LEFT_TRACKPAD_CLICK] == ACTION_PAUSE_MENU);
		CHECK(id.bindings[INPUT_RIGHT_TRACKPAD_CLICK] == ACTION_NONE);
		CHECK(id.gripForceGate);
		CHECK(id.gripThresholdPercent == 45);
		CHECK(std::string(InputLabel(CONTROLLER_VALVE_INDEX, INPUT_LEFT_FACE_PRIMARY)) == "LEFT A");
		CHECK(std::string(InputLabel(CONTROLLER_VALVE_INDEX, INPUT_LEFT_TRACKPAD_CLICK)) == "LEFT TRACKPAD");
	}

	// 3. Auto-detect vs manual override selection
	{
		ProfileStore store;
		store.SetDetectedController(CONTROLLER_PICO_4, true);
		CHECK(store.EffectiveController() == CONTROLLER_PICO_4);
		store.SetSelectionMode(CONTROLLER_SELECT_VALVE_INDEX);
		CHECK(store.EffectiveController() == CONTROLLER_VALVE_INDEX);
		store.SetSelectionMode(CONTROLLER_SELECT_AUTO);
		CHECK(store.EffectiveController() == CONTROLLER_PICO_4);
	}

	// 4. Profile CRUD, INI save/reload round-trip, and cap enforcement
	const std::filesystem::path tempDir =
		std::filesystem::temp_directory_path() / "lcvr_input_profile_tests";
	std::filesystem::remove_all(tempDir);
	std::filesystem::create_directories(tempDir);
	const std::string profIni = (tempDir / "vr_input_profiles.ini").string();
	{
		ProfileStore store;
		store.SetSelectionMode(CONTROLLER_SELECT_VALVE_INDEX);
		const int idx1 = store.CreateProfileFromDefault(CONTROLLER_VALVE_INDEX);
		CHECK(idx1 == 1);
		CHECK(store.CanEditActiveProfile(CONTROLLER_VALVE_INDEX));
		CHECK(store.CanDeleteActiveProfile(CONTROLLER_VALVE_INDEX));
		CHECK(store.SetBinding(CONTROLLER_VALVE_INDEX, INPUT_RIGHT_TRACKPAD_CLICK, ACTION_SQUARE));
		CHECK(store.SetBinding(CONTROLLER_VALVE_INDEX, INPUT_LEFT_TRACKPAD_CLICK, ACTION_PAUSE_MENU));
		CHECK(store.SetGripForceGate(CONTROLLER_VALVE_INDEX, false));
		CHECK(store.SetGripThresholdPercent(CONTROLLER_VALVE_INDEX, 65));
		CHECK(store.SetStickCrouch(CONTROLLER_VALVE_INDEX, true));
		// Trigger remapping is now unlocked across supported controllers
		CHECK(store.SetBinding(CONTROLLER_VALVE_INDEX, INPUT_LEFT_TRIGGER, ACTION_CIRCLE));
		// Independent vehicle binding overrides without clobbering on-foot binding
		CHECK(store.SetVehicleBinding(CONTROLLER_VALVE_INDEX, INPUT_LEFT_TRIGGER, ACTION_R1));
		CHECK(GetEffectiveBinding(store.ActiveProfile(CONTROLLER_VALVE_INDEX), INPUT_LEFT_TRIGGER, false) == ACTION_CIRCLE);
		CHECK(GetEffectiveBinding(store.ActiveProfile(CONTROLLER_VALVE_INDEX), INPUT_LEFT_TRIGGER, true) == ACTION_R1);

		const int idx2 = store.CreateProfileFromDefault(CONTROLLER_VALVE_INDEX);
		CHECK(idx2 == 2);
		CHECK(store.Save(profIni));

		ProfileStore reloaded;
		CHECK(reloaded.Load(profIni));
		CHECK(reloaded.SelectionMode() == CONTROLLER_SELECT_VALVE_INDEX);
		CHECK(reloaded.ProfileCount(CONTROLLER_VALVE_INDEX) == 3);
		CHECK(reloaded.ActiveProfileIndex(CONTROLLER_VALVE_INDEX) == 2);
		CHECK(reloaded.SetActiveProfileIndex(CONTROLLER_VALVE_INDEX, 1));
		const auto &p1 = reloaded.ActiveProfile(CONTROLLER_VALVE_INDEX);
		CHECK(p1.name == "CUSTOM 1");
		CHECK(!p1.isDefault);
		CHECK(p1.bindings[INPUT_RIGHT_TRACKPAD_CLICK] == ACTION_SQUARE);
		CHECK(p1.bindings[INPUT_LEFT_TRIGGER] == ACTION_CIRCLE);
		CHECK(p1.hasCustomVehicleBindings);
		CHECK(p1.vehicleBindings[INPUT_LEFT_TRIGGER] == ACTION_R1);
		CHECK(!p1.gripForceGate);
		CHECK(p1.gripThresholdPercent == 65);
		CHECK(p1.stickCrouch);

		// Delete CUSTOM 1 -> falls back to DEFAULT, CUSTOM 2 remains
		CHECK(reloaded.DeleteActiveProfile(CONTROLLER_VALVE_INDEX));
		CHECK(reloaded.ActiveProfileIndex(CONTROLLER_VALVE_INDEX) == 0);
		CHECK(reloaded.ProfileCount(CONTROLLER_VALVE_INDEX) == 2);
		CHECK(!reloaded.DeleteActiveProfile(CONTROLLER_VALVE_INDEX));

		// Fill up to kMaxUserProfilesPerController
		while(reloaded.CanCreateProfile(CONTROLLER_QUEST_TOUCH))
			CHECK(reloaded.CreateProfileFromDefault(CONTROLLER_QUEST_TOUCH) > 0);
		CHECK(reloaded.ProfileCount(CONTROLLER_QUEST_TOUCH) == 1 + kMaxUserProfilesPerController);
		CHECK(reloaded.CreateProfileFromDefault(CONTROLLER_QUEST_TOUCH) == -1);
	}

	// 5. Legacy vr_settings.ini migration
	{
		const std::string legacyUnmod = (tempDir / "legacy_unmod.ini").string();
		const std::string outUnmod = (tempDir / "out_unmod.ini").string();
		{
			std::ofstream f(legacyUnmod);
			f << "[VR]\nBindA = 2\nBindB = 3\nBindX = 1\nBindY = 4\nStickLookBehind = 0\n";
		}
		ProfileStore s1;
		s1.Load(outUnmod, legacyUnmod);
		CHECK(s1.ProfileCount(CONTROLLER_QUEST_TOUCH) == 1);
		CHECK(s1.ActiveProfileIndex(CONTROLLER_QUEST_TOUCH) == 0);

		const std::string legacyCustom = (tempDir / "legacy_custom.ini").string();
		const std::string outCustom = (tempDir / "out_custom.ini").string();
		{
			std::ofstream f(legacyCustom);
			f << "[VR]\nBindA = 1\nBindX = 2\nStickCrouch = 1\n";
		}
		ProfileStore s2;
		s2.Load(outCustom, legacyCustom);
		CHECK(s2.ProfileCount(CONTROLLER_QUEST_TOUCH) == 2);
		CHECK(s2.ActiveProfileIndex(CONTROLLER_QUEST_TOUCH) == 1);
		const auto &mp = s2.ActiveProfile(CONTROLLER_QUEST_TOUCH);
		CHECK(mp.bindings[INPUT_RIGHT_FACE_PRIMARY] == ACTION_SQUARE);
		CHECK(mp.bindings[INPUT_LEFT_FACE_PRIMARY] == ACTION_CROSS);
		CHECK(mp.stickCrouch);
		CHECK(std::filesystem::exists(outCustom));
	}

	// 6. Valve Index grip force-gating & trackpad click hysteresis
	{
		const auto idxProf = MakeDefaultProfile(CONTROLLER_VALVE_INDEX);
		// Finger rest on shell (value high, force 0) must not grab
		CHECK(ComputeEffectiveGrip(idxProf, 0.90f, 0.0f) == 0.0f);
		CHECK(ComputeEffectiveGrip(idxProf, 0.90f, 0.20f) == 0.0f);
		// Deliberate squeeze engages cleanly above grab threshold (0.75+)
		CHECK(ComputeEffectiveGrip(idxProf, 0.95f, 0.75f) >= 0.78f);

		auto unlocked = idxProf;
		unlocked.gripForceGate = false;
		CHECK(ComputeEffectiveGrip(unlocked, 0.80f, 0.0f) > 0.79f);

		bool padDown = false;
		padDown = EvaluateTrackpadClick(padDown, 0.40f, 50);
		CHECK(!padDown);
		padDown = EvaluateTrackpadClick(padDown, 0.55f, 50);
		CHECK(padDown);
		padDown = EvaluateTrackpadClick(padDown, 0.40f, 50);
		CHECK(padDown); // hysteresis keeps held
		padDown = EvaluateTrackpadClick(padDown, 0.25f, 50);
		CHECK(!padDown);
	}

	// 7. Procedural controller diagram rendering & bounds guard check
	{
		const int bufW = 800, bufH = 480;
		const int rx = 8, ry = 116, rw = 784, rh = 282;
		std::vector<uint8_t> buf(static_cast<size_t>(bufW) * bufH * 4u, 0xA5);

		const DiagramPalette palettes[3] = {
			MakeNativeMenuPalette(),
			MakeVrOverlayPalette(),
			MakePdaPalette(158, 168, 132, 148, 158, 122, 138, 148, 112,
			               22, 30, 20, 64, 74, 54, 34, 44, 30,
			               42, 54, 36, 164, 174, 138, 24, 34, 22, 164, 174, 138, true)
		};

		uint64_t hashes[CONTROLLER_COUNT] = {};
		for(int c = 0; c < CONTROLLER_COUNT; ++c){
			const auto ct = static_cast<ControllerType>(c);
			RenderRequest req;
			req.controller = ct;
			req.profile = MakeDefaultProfile(ct);
			req.legendMode = LEGEND_ON_FOOT;
			req.isDetectedController = (c == 0);
			req.showHeader = true;

			std::fill(buf.begin(), buf.end(), 0xA5);
			Render(buf.data(), bufW, bufH, rx, ry, rw, rh, req, palettes[c % 3]);
			CHECK(HasNonBgPixels(buf, bufW, rx, ry, rw, rh, palettes[c % 3].bg));
			// Canary bytes outside sub-rect must remain untouched
			for(int y = 0; y < bufH; ++y){
				for(int x = 0; x < bufW; ++x){
					if(x >= rx && x < rx + rw && y >= ry && y < ry + rh)
						continue;
					const size_t off = (static_cast<size_t>(y) * bufW + x) * 4u;
					CHECK(buf[off] == 0xA5 && buf[off + 1] == 0xA5 &&
					      buf[off + 2] == 0xA5 && buf[off + 3] == 0xA5);
				}
			}

			Render(buf.data(), bufW, bufH, rx, ry, rw, rh, req, palettes[0]);
			hashes[c] = HashPixels(buf);

			// Vehicle mode must render differently from On-Foot mode
			req.legendMode = LEGEND_VEHICLE;
			Render(buf.data(), bufW, bufH, rx, ry, rw, rh, req, palettes[0]);
			CHECK(HashPixels(buf) != hashes[c]);
		}
		// Distinct visual diagrams across controller families including PSVR2 Sense
		CHECK(hashes[0] != hashes[1]);
		CHECK(hashes[1] != hashes[2]);
		CHECK(hashes[0] != hashes[2]);
		CHECK(hashes[0] != hashes[CONTROLLER_PSVR2_SENSE]);

		// Remapping a binding updates rendered pixels
		RenderRequest reqCustom;
		reqCustom.controller = CONTROLLER_QUEST_TOUCH;
		reqCustom.profile = MakeDefaultProfile(CONTROLLER_QUEST_TOUCH);
		reqCustom.legendMode = LEGEND_ON_FOOT;
		Render(buf.data(), bufW, bufH, rx, ry, rw, rh, reqCustom, palettes[0]);
		const uint64_t beforeRemap = HashPixels(buf);
		reqCustom.profile.bindings[INPUT_RIGHT_FACE_PRIMARY] = ACTION_TRIANGLE;
		Render(buf.data(), bufW, bufH, rx, ry, rw, rh, reqCustom, palettes[0]);
		CHECK(HashPixels(buf) != beforeRemap);
	}

	std::filesystem::remove_all(tempDir);
	std::puts("vr-input-profiles-tests: ALL PASSED");
	return 0;
}
