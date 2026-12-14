// VR menu action handlers: Locomotion, Head Calibration, Controls, Diagram, Weapon Calibration, Holsters, Cheats, Missions.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "OculusVR.h"
#include "QuestGameSettings.h"
#include "VrComfortPresets.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "ModelSets.h"
#include "VrBodyIK.h"
#include "VrWeaponCalibrationMenu.h"

namespace androidgame {

bool
HandleVrMenuActionsControls(const VrMenuActionContext &ctx)
{
	const bool selectPulse = ctx.selectPulse;
	const bool increasePulse = ctx.increasePulse;
	const bool decreasePulse = ctx.decreasePulse;
	const bool positivePulse = ctx.positivePulse;
	const int repeatMagnitude = ctx.repeatMagnitude;
	const double now = ctx.now;
	(void)selectPulse; (void)increasePulse; (void)decreasePulse;
	(void)positivePulse; (void)repeatMagnitude; (void)now;

	if(gVrMenuPage == VR_MENU_PAGE_LOCOMOTION &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		switch(gVrLocomotionSelection){
		case VR_LOCOMOTION_COMFORT_PRESET: {
			const int next = (gVrComfortPreset + VrComfortPresets::COMFORT_PRESET_COUNT + direction) %
				VrComfortPresets::COMFORT_PRESET_COUNT;
			ApplyVrComfortPreset(next);
			break;
		}
		case VR_LOCOMOTION_COMFORT_VIGNETTE:
			gComfortVignette = gComfortVignette ? 0 : 1;
			SaveVrInteger("ComfortVignette", gComfortVignette);
			break;
		case VR_LOCOMOTION_VIGNETTE_STRENGTH:
			gComfortVignetteStrength = VrComfortVignette::ClampStrengthPercent(
				gComfortVignetteStrength + direction * 5);
			SaveVrInteger("ComfortVignetteStrength", gComfortVignetteStrength);
			break;
		case VR_LOCOMOTION_SEATED_MODE:
			gSeatedMode = gSeatedMode ? 0 : 1;
			SaveVrInteger("SeatedMode", gSeatedMode);
			break;
		case VR_LOCOMOTION_SEATED_HEIGHT:
			gSeatedHeightOffsetCm = clamp(
				gSeatedHeightOffsetCm + direction * 2, -40, 60);
			SaveVrInteger("SeatedHeightOffsetCm", gSeatedHeightOffsetCm);
			break;
		case VR_LOCOMOTION_PHYSICAL_CROUCH:
			gPhysicalCrouch = gPhysicalCrouch ? 0 : 1;
			SaveVrInteger("PhysicalCrouch", gPhysicalCrouch);
			break;
		case VR_LOCOMOTION_MOVEMENT_ORIENTATION:
			// BODY ignores physical rotation: a standing player who turns
			// around and pushes forward walks the way they used to face.
			// It stays on the page for anyone who wants it, but a brushed
			// stick or trigger steps over it -- only a deliberate press
			// selects it. Leaving BODY works either way.
			if(selectPulse)
				gQuestMovementOrientation =
					(gQuestMovementOrientation+1) %
					QUEST_MOVEMENT_ORIENTATION_COUNT;
			else{
				int next = gQuestMovementOrientation;
				do
					next = (next+
						QUEST_MOVEMENT_ORIENTATION_COUNT+
						direction) %
						QUEST_MOVEMENT_ORIENTATION_COUNT;
				while(next == QUEST_MOVEMENT_ORIENTATION_BODY);
				gQuestMovementOrientation = next;
			}
			SaveVrInteger("MovementOrientation",
				gQuestMovementOrientation);
			break;
		case VR_LOCOMOTION_TELEPORT:
			gTeleportLocomotion = gTeleportLocomotion ? 0 : 1;
			SaveVrInteger("TeleportLocomotion", gTeleportLocomotion);
			break;
		case VR_LOCOMOTION_TURN_MODE:
			gQuestTurnMode =
				(gQuestTurnMode+QUEST_TURN_MODE_COUNT+
				 direction) % QUEST_TURN_MODE_COUNT;
			SaveVrInteger("TurnMode", gQuestTurnMode);
			break;
		case VR_LOCOMOTION_TURN_SENSITIVITY:
			if(gQuestMovementOrientation ==
			   QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL){
				gQuestHeadSteeringSensitivityPercent = Min(Max(
					gQuestHeadSteeringSensitivityPercent+
					 direction*5, 25), 300);
				SaveVrInteger("HeadSteeringSensitivityPercent",
					gQuestHeadSteeringSensitivityPercent);
			}else{
				gQuestTurnSensitivityPercent = Min(Max(
					gQuestTurnSensitivityPercent+
					 direction*5, 25), 300);
				SaveVrInteger("TurnSensitivityPercent",
					gQuestTurnSensitivityPercent);
			}
			break;
		case VR_LOCOMOTION_CUTSCENES:
			// Load first in case game-data storage became ready after startup.
			LoadPersistentCutsceneModeSettings();
			gCutsceneMode = (gCutsceneMode+2+
				(decreasePulse ? -1 : 1))%2;
			SavePersistentCutsceneModeSettings();
			// Keep the legacy INI value updated for older builds too.
			SaveVrInteger("CutsceneMode", gCutsceneMode);
			break;
		case VR_LOCOMOTION_HEAD_BOBBING:
			gQuestHeadBobbing = !gQuestHeadBobbing;
			SaveVrInteger("HeadBobbing", gQuestHeadBobbing);
			break;
		case VR_LOCOMOTION_BORDERS:
			QuestGameSettings::ToggleCinemaBorders();
			break;
		case VR_LOCOMOTION_KNOCKDOWN_TILT:
			if(ModelSets::IsModernActive()){
				LoadXboxHeadFit();
				gXboxHeadFit.Adjust(QuestHeadCalibration::BONE_VIEW,1);
				SaveXboxHeadFit();
			}else androidgame::VrToggleKnockdownTilt();
			break;
		case VR_LOCOMOTION_FALL_VIEW:
			androidgame::VrToggleImmersiveFallView();
			break;
		case VR_LOCOMOTION_BODY_IK:
			LoadPersistentBodyIKSettings();
			gBodyIKEnabled = !gBodyIKEnabled;
			SavePersistentBodyIKSettings();
			// Never reuse body/arm caches across an ownership switch.
			VrBodyIK::Reset();
			break;
		case VR_LOCOMOTION_HEAD_CALIBRATION:
			LoadXboxHeadFit();
			gVrHeadCalibrationSelection=0;
			gXboxHeadFitNotice[0]='\0';
			gVrMenuPage=VR_MENU_PAGE_HEAD_CALIBRATION;
			break;
		case VR_LOCOMOTION_REFRESH_RATE: {
			int rates[16];
			int count = androidgame::GetSupportedRefreshRates(rates, 16);
			if(count <= 0){
				static const int fallbackRates[] = { 72, 80, 90, 120 };
				count = (int)(sizeof(fallbackRates)/sizeof(fallbackRates[0]));
				for(int i = 0; i < count; i++)
					rates[i] = fallbackRates[i];
			}
			int index = 0;
			for(int i = 0; i < count; i++)
				if(rates[i] == gQuestRefreshRateHz)
					index = i;
			index = (index + direction + count) % count;
			gQuestRefreshRateHz = rates[index];
			SaveVrInteger("RefreshRate", gQuestRefreshRateHz);
			androidgame::SetPreferredRefreshRate(
				gQuestRefreshRateHz);
			break;
		}
		case VR_LOCOMOTION_SNAP_ANGLE:
			gQuestSnapTurnAngleDegrees += direction*15;
			if(gQuestSnapTurnAngleDegrees < 15)
				gQuestSnapTurnAngleDegrees = 90;
			if(gQuestSnapTurnAngleDegrees > 90)
				gQuestSnapTurnAngleDegrees = 15;
			SaveVrInteger("SnapTurnAngleDegrees",
				gQuestSnapTurnAngleDegrees);
			break;
		case VR_LOCOMOTION_RECENTER:
			// Same operation as the both-grips chord: drop the anchor and
			// let VrUpdateFirstPersonAnchor latch the pose being held now.
			// A player who sat down to start and then stood up is riding an
			// eye height taken while seated until this runs.
			androidgame::VrRecenterView();
			gVrMenuVisible = false;
			break;
		case VR_LOCOMOTION_BACK:
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			break;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_HEAD_CALIBRATION &&
	         (positivePulse || decreasePulse)){
		using namespace QuestHeadCalibration;
		LoadXboxHeadFit();
		const int row=gVrHeadCalibrationSelection;
		gXboxHeadFitNotice[0]='\0';
		if(row<VALUE_COUNT){
			gXboxHeadFit.Adjust(row,decreasePulse ? -1 : 1);
			SaveXboxHeadFit();
		}else if(positivePulse){
			if(row==SAVE){
				gXboxHeadFit.Save(); SaveXboxHeadFit(true);
				strcpy(gXboxHeadFitNotice,"PERSONAL DEFAULT SAVED - VALUES ALSO SURVIVE RESTART");
			}else if(row==RESTORE){
				gXboxHeadFit.Restore(); SaveXboxHeadFit();
				strcpy(gXboxHeadFitNotice,"PERSONAL DEFAULT RESTORED");
			}else if(row==FACTORY){
				gXboxHeadFit.Reset(); SaveXboxHeadFit();
				strcpy(gXboxHeadFitNotice,"FACTORY FIT RESTORED - PERSONAL DEFAULT KEPT");
			}else if(row==RECENTER){
				androidgame::VrRecenterView(); gVrMenuVisible=false;
			}else if(row==BACK) ReturnFromCurrentMenuPage();
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_CONTROLS &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		std::vector<VrControlsRow> rows;
		BuildVrControlsRows(rows);
		if(gVrControlsSelection >= 0 &&
		   gVrControlsSelection < static_cast<int>(rows.size())){
			const VrControlsRow row = rows[gVrControlsSelection];
			const auto ctrl = gVrProfileStore.EffectiveController();
			const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
			if(row.kind != VR_CTRL_ROW_DELETE_PROFILE)
				gVrControlsDeleteArmed = false;

			switch(row.kind){
			case VR_CTRL_ROW_CONTROLLER: {
				const int cur = static_cast<int>(gVrProfileStore.SelectionMode());
				const int next = (cur + VrControllerProfiles::CONTROLLER_SELECT_COUNT + direction) %
				                 VrControllerProfiles::CONTROLLER_SELECT_COUNT;
				gVrProfileStore.SetSelectionMode(
					static_cast<VrControllerProfiles::ControllerSelectionMode>(next));
				gVrProfileStore.Save(VrProfilesIniPath());
				break;
			}
			case VR_CTRL_ROW_PROFILE:
				if(gVrProfileStore.CycleActiveProfile(ctrl, direction))
					gVrProfileStore.Save(VrProfilesIniPath());
				break;
			case VR_CTRL_ROW_DIAGRAM:
				if(selectPulse || increasePulse){
					gVrMenuPage = VR_MENU_PAGE_CONTROLLER_DIAGRAM;
					gVrDiagramSelection = 0;
				}
				break;
			case VR_CTRL_ROW_NEW_PROFILE:
				if(selectPulse || increasePulse){
					if(gVrProfileStore.CreateProfileFromDefault(ctrl) > 0)
						gVrProfileStore.Save(VrProfilesIniPath());
				}
				break;
			case VR_CTRL_ROW_DELETE_PROFILE:
				if(!decreasePulse && gVrProfileStore.CanDeleteActiveProfile(ctrl)){
					if(!gVrControlsDeleteArmed){
						gVrControlsDeleteArmed = true;
					}else if(gVrProfileStore.DeleteActiveProfile(ctrl)){
						gVrProfileStore.Save(VrProfilesIniPath());
						gVrControlsDeleteArmed = false;
					}
				}else{
					gVrControlsDeleteArmed = false;
				}
				break;
			case VR_CTRL_ROW_BINDING:
				if(gVrProfileStore.CanEditActiveProfile(ctrl) && row.source >= 0){
					int target = profile.bindings[row.source] + direction;
					if(target < VrControllerProfiles::ACTION_NONE)
						target = VrControllerProfiles::ACTION_TARGET_COUNT - 1;
					if(target >= VrControllerProfiles::ACTION_TARGET_COUNT)
						target = VrControllerProfiles::ACTION_NONE;
					if(gVrProfileStore.SetBinding(ctrl, row.source, target))
						gVrProfileStore.Save(VrProfilesIniPath());
				}
				break;
			case VR_CTRL_ROW_LOOK_BEHIND:
				if(gVrProfileStore.SetStickLookBehind(ctrl, !profile.stickLookBehind))
					gVrProfileStore.Save(VrProfilesIniPath());
				break;
			case VR_CTRL_ROW_CROUCH:
				if(gVrProfileStore.SetStickCrouch(ctrl, !profile.stickCrouch))
					gVrProfileStore.Save(VrProfilesIniPath());
				break;
			case VR_CTRL_ROW_GRIP_FORCE_GATE:
				if(gVrProfileStore.SetGripForceGate(ctrl, !profile.gripForceGate))
					gVrProfileStore.Save(VrProfilesIniPath());
				break;
			case VR_CTRL_ROW_GRIP_THRESHOLD:
				if(profile.gripForceGate){
					if(gVrProfileStore.SetGripThresholdPercent(ctrl,
						profile.gripThresholdPercent + direction * 5))
						gVrProfileStore.Save(VrProfilesIniPath());
				}
				break;
			case VR_CTRL_ROW_SOUTHPAW:
				gSouthpawMode = gSouthpawMode ? 0 : 1;
				SaveVrInteger("SouthpawMode", gSouthpawMode);
				break;
			case VR_CTRL_ROW_STICK_DEADZONE:
				gStickDeadzonePercent = clamp(
					gStickDeadzonePercent + direction,
					VrStickResponse::kMinDeadzonePercent,
					VrStickResponse::kMaxDeadzonePercent);
				SaveVrInteger("StickDeadzonePercent", gStickDeadzonePercent);
				break;
			case VR_CTRL_ROW_STICK_CURVE:
				gStickResponseCurvePercent = clamp(
					gStickResponseCurvePercent + direction * 10,
					VrStickResponse::kMinCurvePercent,
					VrStickResponse::kMaxCurvePercent);
				SaveVrInteger("StickResponseCurvePercent",
					gStickResponseCurvePercent);
				break;
			case VR_CTRL_ROW_HAPTIC_STRENGTH:
				gHapticStrengthPercent = clamp(
					gHapticStrengthPercent + direction * 10, 0, 200);
				SaveVrInteger("HapticStrengthPercent", gHapticStrengthPercent);
				androidgame::TriggerHapticPulse(0, 0.45f, 150.0f, 45.0f);
				androidgame::TriggerHapticPulse(1, 0.45f, 150.0f, 45.0f);
				break;
			case VR_CTRL_ROW_DRIVING_GRIP_TOGGLE:
				gDrivingGripToggle = gDrivingGripToggle ? 0 : 1;
				SaveVrInteger("DrivingGripToggle", gDrivingGripToggle);
				break;
			case VR_CTRL_ROW_FOREGRIP_TOGGLE:
				gForegripToggle = gForegripToggle ? 0 : 1;
				SaveVrInteger("ForegripToggle", gForegripToggle);
				break;
			case VR_CTRL_ROW_VEHICLE_REMAPPING:
				gVehicleRemapping = gVehicleRemapping ? 0 : 1;
				SaveVrInteger("VehicleRemapping", gVehicleRemapping);
				break;
			case VR_CTRL_ROW_BACK:
				gVrMenuPage = VR_MENU_PAGE_SETTINGS;
				break;
			}
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_CONTROLLER_DIAGRAM &&
	         (positivePulse || decreasePulse)){
		if(selectPulse)
			androidgame::VrDiagramToggleLegendMode();
		else if(increasePulse)
			androidgame::VrDiagramCycleController(1);
		else if(decreasePulse)
			androidgame::VrDiagramCycleController(-1);
	}else if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION && (positivePulse || decreasePulse)){
		using namespace VrWeaponCalibrationMenu;
		const int row = gVrCalibrationSelection;
		const int weaponType = OculusVR::GetQuestCalibrationWeaponType(gVrCalibrationHand);
		const int item = ValueItem(gVrCalibrationGroup, row);
		gVrCalibrationNotice[0] = '\0';
		if(row == HAND)
			gVrCalibrationHand = 1-gVrCalibrationHand;
		else if(row == STEP)
			gVrCalibrationTurbo = !gVrCalibrationTurbo;
		else if(item >= 0)
			OculusVR::AdjustQuestCalibrationValue(gVrCalibrationHand, weaponType,
				item, (decreasePulse ? -1 : 1)*StepSize(gVrCalibrationTurbo));
		else if(gVrCalibrationGroup >= 0){
			if(row == GROUP_BACK) ReturnFromCurrentMenuPage();
		}else if(row >= AIM_OFFSET && row <= SUPPORT_ROTATION){
			gVrCalibrationGroup = row-AIM_OFFSET;
			gVrCalibrationSelection = 2;
		}else if(row == STYLE)
			OculusVR::AdjustQuestCalibrationValue(gVrCalibrationHand, weaponType, 18,
				decreasePulse ? -1 : 1);
		else if(row == LASER)
			OculusVR::CycleQuestWeaponLaserOverride(weaponType, decreasePulse ? -1 : 1);
		else if(row == DUAL_WIELD)
			OculusVR::ToggleQuestDualWield(weaponType);
		else if(positivePulse){
			if(row == SAVE_DEFAULT){
				OculusVR::SaveQuestCalibrationDefault(gVrCalibrationHand, weaponType);
				strcpy(gVrCalibrationNotice, "DEFAULT SAVED FOR THIS WEAPON AND HAND");
			}else if(row == RESTORE_DEFAULT){
				OculusVR::RestoreQuestCalibrationDefault(gVrCalibrationHand, weaponType);
				strcpy(gVrCalibrationNotice, "DEFAULT RESTORED FOR THIS WEAPON AND HAND");
			}else if(row == COPY_HAND){
				OculusVR::CopyQuestCalibrationToOtherHand(gVrCalibrationHand, weaponType);
				snprintf(gVrCalibrationNotice, sizeof(gVrCalibrationNotice),
					"VALUES COPIED TO %s HAND", gVrCalibrationHand == 0 ? "RIGHT" : "LEFT");
			}else if(row == FACTORY_DEFAULT){
				OculusVR::RestoreQuestCalibrationDefault(gVrCalibrationHand, weaponType, true);
				strcpy(gVrCalibrationNotice, "FACTORY VALUES RESTORED - SAVED DEFAULT KEPT");
			}else if(row == BACK)
				ReturnFromCurrentMenuPage();
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_HOLSTERS){
		const int points = OculusVR::GetQuestHolsterPointCount();
		if(gVrHolsterSelection < points &&
		   (positivePulse || decreasePulse))
			OculusVR::CycleQuestHolsterPointSlot(
				gVrHolsterSelection,
				decreasePulse ? -1 : 1);
		else if(gVrHolsterSelection == points && (positivePulse || decreasePulse))
			OculusVR::CycleQuestHolsterGrabDistance(decreasePulse ? -1 : 1);
		else if(gVrHolsterSelection == points+1 && (positivePulse || decreasePulse))
			OculusVR::ToggleQuestHolsteredWeaponsVisible();
		else if(gVrHolsterSelection == points+2 && positivePulse)
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
	}else if(gVrMenuPage == VR_MENU_PAGE_CHEATS){
		if((increasePulse || decreasePulse) && !selectPulse)
			CycleQuestCheatMenuSelection(decreasePulse ? -1 : 1);
		else if(selectPulse)
			ActivateQuestCheatMenuSelection();
	}else if(gVrMenuPage == VR_MENU_PAGE_MISSIONS && selectPulse){
		if(gVrMissionCategory < 0){
			gVrMissionCategory = gVrMissionCategorySelection;
			gVrMissionSelection = 0;
		}else if(ActivateVrMission(gVrMissionCategory,
		          gVrMissionSelection)){
			gVrMenuVisible = false;
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
		}else{
			snprintf(gVrCheatStatus, sizeof(gVrCheatStatus),
				"MISSION NOT SAFE RIGHT NOW");
			gVrCheatStatusFrames = 120;
		}
	} else {
		return false;
	}
	return true;
}

} // namespace androidgame
