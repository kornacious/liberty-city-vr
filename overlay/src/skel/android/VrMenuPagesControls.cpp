// VR menu page renderers: Locomotion, Head Calibration, Controls, Diagram, Weapon Calibration, Holsters, Cheats, Missions, About, Cutscene Anchor, Recording Strip, and page dispatcher.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "OculusVR.h"
#include "VrComfortPresets.h"
#include "VrControllerDiagram.h"
#include "QuestProfiler.h"
#include "ReleaseUpdateCheck.h"
#include "SimulationReplay.h"
#include "ModelSets.h"
#include "Frontend.h"
#include "VrCheatMenu.h"
#include "WeaponType.h"
#include "VrCheatWeapons.h"
#include "VrWeaponCalibrationMenu.h"
#include "NetGameSession.h"
#include "PlayerAvatarModel.h"

namespace androidgame {

static void
DrawQuestLocomotionPage(void)
{
	LoadPersistentBodyIKSettings();
	EnsureXboxHeadFitLoaded();
	BeginFullVrMenuPage("LOCOMOTION",
		"MOVEMENT AND COMFORT TURNING");
	char rows[VR_LOCOMOTION_ITEM_COUNT][112];
	snprintf(rows[VR_LOCOMOTION_COMFORT_PRESET], sizeof(rows[0]),
		"COMFORT PRESET  < %s >",
		VrComfortPresets::ComfortPresetName(VrComfortPresets::ClampPreset(gVrComfortPreset)));
	snprintf(rows[VR_LOCOMOTION_COMFORT_VIGNETTE], sizeof(rows[0]),
		"COMFORT VIGNETTE  < %s >", gComfortVignette ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_VIGNETTE_STRENGTH], sizeof(rows[0]),
		"VIGNETTE STRENGTH  < %d%% >", gComfortVignetteStrength);
	snprintf(rows[VR_LOCOMOTION_SEATED_MODE], sizeof(rows[0]),
		"SEATED MODE (+35 CM)  < %s >", gSeatedMode ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_SEATED_HEIGHT], sizeof(rows[0]),
		"HEIGHT OFFSET  < %+d CM >", gSeatedHeightOffsetCm);
	snprintf(rows[VR_LOCOMOTION_PHYSICAL_CROUCH], sizeof(rows[0]),
		"PHYSICAL IRL CROUCH  < %s >", gPhysicalCrouch ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_MOVEMENT_ORIENTATION], sizeof(rows[0]),
		"MOVEMENT DIRECTION  < %s >",
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_LEFT_HAND ?
			"LEFT HAND" :
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_RIGHT_HAND ?
			"RIGHT HAND" :
		gQuestMovementOrientation ==
			QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL ?
				"HEAD TURN EXP" :
		gQuestMovementOrientation == QUEST_MOVEMENT_ORIENTATION_HEAD ?
			"HEAD" : "BODY");
	snprintf(rows[VR_LOCOMOTION_TELEPORT], sizeof(rows[0]),
		"TELEPORT LOCOMOTION  < %s >", gTeleportLocomotion ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_TURN_MODE], sizeof(rows[0]),
		"TURNING  < %s >",
		gQuestTurnMode == QUEST_TURN_SNAP ? "SNAP" : "SMOOTH");
	if(gQuestMovementOrientation ==
	   QUEST_MOVEMENT_ORIENTATION_HEAD_TURN_EXPERIMENTAL)
		snprintf(rows[VR_LOCOMOTION_TURN_SENSITIVITY], sizeof(rows[0]),
			"HEAD TURN SENSITIVITY  < %d%% >",
			gQuestHeadSteeringSensitivityPercent);
	else
		snprintf(rows[VR_LOCOMOTION_TURN_SENSITIVITY], sizeof(rows[0]),
			"SMOOTH TURN SENSITIVITY  < %d%% >",
			gQuestTurnSensitivityPercent);
	snprintf(rows[VR_LOCOMOTION_SNAP_ANGLE], sizeof(rows[0]),
		"SNAP TURN ANGLE  < %d DEG >", gQuestSnapTurnAngleDegrees);
	snprintf(rows[VR_LOCOMOTION_HEAD_BOBBING], sizeof(rows[0]),
		"WALKING HEAD BOB  < %s >", gQuestHeadBobbing ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_KNOCKDOWN_TILT], sizeof(rows[0]),
		"KNOCKDOWN VIEW  < %s >",
		ModelSets::IsModernActive() ?
			(gXboxHeadFit.value[QuestHeadCalibration::BONE_VIEW] ? "HEAD BONE" : "LEVEL HORIZON") :
			(androidgame::VrKnockdownTiltEnabled() ? "IMMERSIVE TILT" : "LEVEL HORIZON"));
	snprintf(rows[VR_LOCOMOTION_FALL_VIEW], sizeof(rows[0]),
		"FALL VIEW  < %s >",
		androidgame::VrImmersiveFallViewEnabled() ? "IMMERSIVE" : "STANDARD");
	snprintf(rows[VR_LOCOMOTION_COMFORT_CURB_DRAG], sizeof(rows[0]),
		"CURB EJECT / DRAG RECOVERY  < %s >",
		androidgame::VrComfortCurbDragRecoveryEnabled() ? "HORIZON-LOCKED" : "RAW / CLASSIC");
	snprintf(rows[VR_LOCOMOTION_CUTSCENES], sizeof(rows[0]),
		"CUTSCENES  < %s >",
		gCutsceneMode ? "STEREO  R3 CAMERA  L3 KEEP" : "CINEMA SCREEN");
	snprintf(rows[VR_LOCOMOTION_BODY_IK], sizeof(rows[0]),
		"BODY IK  < %s >", gBodyIKEnabled ? "ON" : "OFF");
	snprintf(rows[VR_LOCOMOTION_HAND_TRACKING], sizeof(rows[0]),
		"HAND TRACKING INPUT  < %s >", gHandTrackingInput ? "ON" : "OFF");
	strcpy(rows[VR_LOCOMOTION_HEAD_CALIBRATION],"XBOX HEAD / BODY FIT  < OPEN >");
	strcpy(rows[VR_LOCOMOTION_RECENTER], "RECENTER VIEW");
	snprintf(rows[VR_LOCOMOTION_BORDERS], sizeof(rows[0]), "CINEMA SCREEN BORDERS  < %s >", CMenuManager::m_PrefsCutsceneBorders ? "ON" : "OFF");
	strcpy(rows[VR_LOCOMOTION_BACK], "BACK TO SETTINGS");
	std::vector<int> visibleItems;
	visibleItems.reserve(VR_LOCOMOTION_ITEM_COUNT);
	int selectedVisibleIndex = 0;
	for(int item = 0; item < VR_LOCOMOTION_ITEM_COUNT; item++){
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
		if(!IsMenuItemVisible(VR_MENU_PAGE_LOCOMOTION, item)) continue;
#endif
		if(item == gVrLocomotionSelection)
			selectedVisibleIndex = static_cast<int>(visibleItems.size());
		visibleItems.push_back(item);
	}
	const int total = static_cast<int>(visibleItems.size());
	const int visibleWindow = 12;
	const int first = gNativeSettingsPage ? 0 : (selectedVisibleIndex / visibleWindow) * visibleWindow;
	const int last = gNativeSettingsPage ? total : Min(total, first + visibleWindow);
	for(int idx = first; idx < last; ++idx){
		const int item = visibleItems[idx];
		DrawFullVrMenuRow(rows[item], 154 + (idx - first) * 41, 2,
			item == gVrLocomotionSelection);
	}
	// The one setting a standing player can be hurt by without knowing why.
	if(gVrLocomotionSelection == VR_LOCOMOTION_MOVEMENT_ORIENTATION)
		DrawVrMenuText(
			"BODY IGNORES PHYSICAL TURNS - PRESS A TO REACH IT",
			VR_MENU_WIDTH/2, 668, 2, 255, 205, 90);
	else if(gVrLocomotionSelection == VR_LOCOMOTION_COMFORT_CURB_DRAG)
		DrawVrMenuText(
			"LOCKS HORIZON & EASES CURB EJECT / CARJACK DRAG-OUT RECOVERY",
			VR_MENU_WIDTH/2, 668, 2, 210, 235, 195);
	else if(gVrLocomotionSelection == VR_LOCOMOTION_HAND_TRACKING)
		DrawVrMenuText(
			"ALLOW HAND TRACKING / SIMPLE FALLBACK WHEN CONTROLLERS SLEEP (OFF DEFAULT)",
			VR_MENU_WIDTH/2, 668, 2, 210, 235, 195);
	else if(!gNativeSettingsPage && total > visibleWindow){
		char pageBuf[32];
		snprintf(pageBuf, sizeof(pageBuf), "PAGE %d / %d",
			(first / visibleWindow) + 1,
			(total + visibleWindow - 1) / visibleWindow);
		DrawVrMenuText(pageBuf, VR_MENU_WIDTH/2, 668, 2, 255, 205, 90);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHeadCalibrationPage(void)
{
	using namespace QuestHeadCalibration;
	EnsureXboxHeadFitLoaded();
	BeginFullVrMenuPage("XBOX HEAD / BODY FIT","LIVE ADJUSTMENTS - CENTIMETRES AND DEGREES");
	char rows[COUNT][112];
	snprintf(rows[FORWARD],sizeof(rows[0]),"CAMERA FORWARD  < %+d CM >",gXboxHeadFit.value[FORWARD]);
	snprintf(rows[HEIGHT],sizeof(rows[0]),"CAMERA HEIGHT  < %+d CM >",gXboxHeadFit.value[HEIGHT]);
	snprintf(rows[SIDE],sizeof(rows[0]),"CAMERA RIGHT  < %+d CM >",gXboxHeadFit.value[SIDE]);
	snprintf(rows[BODY_YAW],sizeof(rows[0]),"BODY YAW  < %+d DEG >",gXboxHeadFit.value[BODY_YAW]);
	snprintf(rows[LOCK],sizeof(rows[0]),"KNOCKDOWN MOVEMENT  < %s >",gXboxHeadFit.value[LOCK] ? "HEAD LOCKED" : "ROOMSCALE");
	snprintf(rows[BONE_VIEW],sizeof(rows[0]),"KNOCKDOWN VIEW  < %s >",gXboxHeadFit.value[BONE_VIEW] ? "HEAD BONE" : "LEVEL");
	strcpy(rows[SAVE],"SAVE AS MY DEFAULT"); strcpy(rows[RESTORE],"RESTORE MY DEFAULT");
	strcpy(rows[FACTORY],"RESET FACTORY FIT"); strcpy(rows[RECENTER],"RECENTER VIEW");
	strcpy(rows[BACK],"BACK TO LOCOMOTION");
	for(int row=0;row<COUNT;++row)
		DrawFullVrMenuRow(rows[row],150+row*42,3,row==gVrHeadCalibrationSelection);
	DrawVrMenuText(gXboxHeadFitNotice[0] ? gXboxHeadFitNotice :
		(ModelSets::IsModernActive() ? "XBOX FIT ACTIVE - ADJUSTMENTS ARE SAVED AUTOMATICALLY" : "SELECT ORIGINAL XBOX ASSETS TO PREVIEW THIS FIT"),
		VR_MENU_WIDTH/2,668,2,255,205,90);
	DrawVrMenuText("LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2,718,2,210,190,145);
}

static void
DrawQuestControlsPage(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const bool editable = gVrProfileStore.CanEditActiveProfile(ctrl);

	BeginFullVrMenuPage("CONTROLS",
		profile.isDefault ?
			"DEFAULT PROFILE IS LOCKED - STICKS, GRIP AND HAPTICS STAY EDITABLE" :
			"REMAP BUTTONS, STICKS, GRIP MODES AND HAPTICS");

	std::vector<VrControlsRow> rows;
	BuildVrControlsRows(rows);

	const int total = static_cast<int>(rows.size());
	const int visibleWindow = 12;
	const int first = gNativeSettingsPage ? 0 : (gVrControlsSelection / visibleWindow) * visibleWindow;
	const int last = gNativeSettingsPage ? total : Min(total, first + visibleWindow);

	char ctrlLabel[64];
	FormatControllerSelectorLabel(ctrlLabel, sizeof(ctrlLabel));

	for(int idx = first; idx < last; ++idx){
		const VrControlsRow row = rows[idx];
		char line[112];
		bool available = true;
		switch(row.kind){
		case VR_CTRL_ROW_CONTROLLER:
			snprintf(line, sizeof(line), "CONTROLLER  < %s >", ctrlLabel);
			break;
		case VR_CTRL_ROW_PROFILE:
			if(profile.isDefault)
				snprintf(line, sizeof(line), "PROFILE  < DEFAULT (LOCKED) >");
			else
				snprintf(line, sizeof(line), "PROFILE  < %s >", profile.name.c_str());
			break;
		case VR_CTRL_ROW_DIAGRAM:
			strcpy(line, "CONTROLLER DIAGRAM  < VIEW >");
			break;
		case VR_CTRL_ROW_NEW_PROFILE:
			available = gVrProfileStore.CanCreateProfile(ctrl);
			snprintf(line, sizeof(line), "NEW PROFILE (COPY DEFAULT)  < %s >",
			         available ? "CREATE" : "FULL");
			break;
		case VR_CTRL_ROW_DELETE_PROFILE:
			available = gVrProfileStore.CanDeleteActiveProfile(ctrl);
			if(!available)
				strcpy(line, "DELETE PROFILE");
			else if(gVrControlsDeleteArmed)
				strcpy(line, "DELETE PROFILE  < CONFIRM? >");
			else
				strcpy(line, "DELETE PROFILE");
			break;
		case VR_CTRL_ROW_BINDING:
			available = editable;
			snprintf(line, sizeof(line), "%s  < %s >",
			         VrPadSourceName(row.source),
			         VrPadTargetName(profile.bindings[row.source]));
			break;
		case VR_CTRL_ROW_LOOK_BEHIND:
			available = editable;
			snprintf(line, sizeof(line), "R3 LOOKS BEHIND  < %s >",
			         profile.stickLookBehind ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_CROUCH:
			available = editable;
			snprintf(line, sizeof(line), "L3 CROUCHES  < %s >",
			         profile.stickCrouch ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_GRIP_FORCE_GATE:
			available = editable;
			snprintf(line, sizeof(line), "INDEX GRIP FORCE GATE  < %s >",
			         profile.gripForceGate ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_GRIP_THRESHOLD:
			available = editable && profile.gripForceGate;
			snprintf(line, sizeof(line), "GRIP FORCE THRESHOLD  < %d%% >",
			         profile.gripThresholdPercent);
			break;
		case VR_CTRL_ROW_SOUTHPAW:
			snprintf(line, sizeof(line), "SOUTHPAW (SWAP STICKS)  < %s >",
			         gSouthpawMode ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_STICK_DEADZONE:
			snprintf(line, sizeof(line), "STICK DEADZONE  < %d%% >",
			         gStickDeadzonePercent);
			break;
		case VR_CTRL_ROW_STICK_CURVE:
			snprintf(line, sizeof(line), "STICK RESPONSE CURVE  < %.2f%s >",
			         gStickResponseCurvePercent * 0.01f,
			         gStickResponseCurvePercent == 100 ? " LINEAR" : " EXPO");
			break;
		case VR_CTRL_ROW_HAPTIC_STRENGTH:
			snprintf(line, sizeof(line), "HAPTIC STRENGTH  < %d%% >",
			         gHapticStrengthPercent);
			break;
		case VR_CTRL_ROW_DRIVING_GRIP_TOGGLE:
			snprintf(line, sizeof(line), "STEERING WHEEL GRIP  < %s >",
			         gDrivingGripToggle ? "TOGGLE" : "HOLD");
			break;
		case VR_CTRL_ROW_FOREGRIP_TOGGLE:
			snprintf(line, sizeof(line), "TWO-HAND FOREGRIP  < %s >",
			         gForegripToggle ? "TOGGLE" : "HOLD");
			break;
		case VR_CTRL_ROW_VEHICLE_REMAPPING:
			snprintf(line, sizeof(line), "VEHICLE BUTTON REMAP  < %s >",
			         gVehicleRemapping ? "ON" : "OFF");
			break;
		case VR_CTRL_ROW_BACK:
		default:
			strcpy(line, "BACK TO SETTINGS");
			break;
		}
		DrawFullVrMenuRow(line, 162 + (idx - first) * 42, 2,
		                  idx == gVrControlsSelection, available);
	}
	if(!gNativeSettingsPage && total > visibleWindow){
		char pageBuf[32];
		snprintf(pageBuf, sizeof(pageBuf), "PAGE %d / %d",
		         (first / visibleWindow) + 1,
		         (total + visibleWindow - 1) / visibleWindow);
		DrawVrMenuText(pageBuf, VR_MENU_WIDTH/2, 676, 2, 255, 205, 90);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestControllerDiagramPage(void)
{
	LoadVrSettings();
	const auto ctrl = gVrProfileStore.EffectiveController();
	const auto &profile = gVrProfileStore.ActiveProfile(ctrl);
	const bool isDetected = gVrProfileStore.IsDetectedControllerKnown() &&
	                        ctrl == gVrProfileStore.DetectedController();

	BeginFullVrMenuPage("CONTROLLER DIAGRAM",
		"LIVE BUTTON MAP FOR ACTIVE PROFILE");

#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
	if(gNativeSettingsPage){
		gNativeSettingsPage->controllerDiagram = true;
		gNativeSettingsPage->diagramController = static_cast<int>(ctrl);
		gNativeSettingsPage->diagramLegendMode = gVrDiagramLegendMode;
		gNativeSettingsPage->diagramDetected = isDetected;
		gNativeSettingsPage->diagramProfile = profile;
		return;
	}
#endif
	VrControllerDiagram::RenderRequest req;
	req.controller = ctrl;
	req.profile = profile;
	req.legendMode = VrControllerDiagram::ClampLegendMode(gVrDiagramLegendMode);
	req.isDetectedController = isDetected;
	req.showHeader = true;
	VrControllerDiagram::Render(
		gVrMenuPixels, VR_MENU_WIDTH, VR_MENU_HEIGHT,
		44, 134, VR_MENU_WIDTH - 88, 548,
		req, VrControllerDiagram::MakeVrOverlayPalette());
	DrawVrMenuText(
		"L2 / R2 CONTROLLER   A ON-FOOT / VEHICLE   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestWeaponCalibrationPage(void)
{
	using namespace VrWeaponCalibrationMenu;
	const int weaponType = OculusVR::GetQuestCalibrationWeaponType(gVrCalibrationHand);
	char weaponName[48], heading[128];
	CopyMenuText(weaponName, ARRAY_SIZE(weaponName), GetVrWeaponName(weaponType));
	static const char *groups[GROUP_COUNT] = {
		"AIM OFFSET", "AIM LOCAL ROTATION", "WEAPON OFFSET", "WEAPON LOCAL ROTATION",
		"SUPPORT GRIP OFFSET", "SUPPORT GRIP ROTATION"
	};
	snprintf(heading, sizeof(heading), "CALIBRATION - %s - %s",
		weaponName, gVrCalibrationHand == 0 ? "LEFT" : "RIGHT");
	char subtitle[112];
	snprintf(subtitle, sizeof(subtitle), "%s - EDITS AUTO-SAVE",
		gVrCalibrationGroup < 0 ? "PER-WEAPON / PER-HAND DEFAULTS" : groups[gVrCalibrationGroup]);
	BeginFullVrMenuPage(heading, subtitle);
	for(int rowIndex = 0; rowIndex < Count(gVrCalibrationGroup); ++rowIndex){
		char row[112];
		const int item = ValueItem(gVrCalibrationGroup, rowIndex);
		if(rowIndex == HAND)
			snprintf(row, sizeof(row), "EDIT HAND  < %s >", gVrCalibrationHand == 0 ? "LEFT" : "RIGHT");
		else if(rowIndex == STEP)
			snprintf(row, sizeof(row), "STEP  < %s >", gVrCalibrationTurbo ? "TURBO 10.0" : "NORMAL 0.5");
		else if(item >= 0)
			snprintf(row, sizeof(row), "%s %c  < %+.1f %s >", groups[gVrCalibrationGroup],
				'X'+rowIndex-2, (float)OculusVR::GetQuestCalibrationValue(gVrCalibrationHand, weaponType, item)/2.0f,
				IsRotation(item) ? "DEG" : "CM");
		else if(gVrCalibrationGroup >= 0)
			strcpy(row, "BACK TO WEAPON CALIBRATION");
		else if(rowIndex >= AIM_OFFSET && rowIndex <= SUPPORT_ROTATION)
			snprintf(row, sizeof(row), "%s  < OPEN >", groups[rowIndex-AIM_OFFSET]);
		else if(rowIndex == STYLE)
			snprintf(row, sizeof(row), "SUPPORT GRIP STYLE  < %s >",
				OculusVR::GetQuestCalibrationValue(gVrCalibrationHand, weaponType, 18) == 1 ? "FROM BELOW" : "MAGAZINE");
		else if(rowIndex == LASER){
			const int laser = OculusVR::GetQuestWeaponLaserOverride(weaponType);
			snprintf(row, sizeof(row), "LASER SIGHT  < %s >", laser < 0 ? "FOLLOW WEAPONS PAGE" : laser ? "ON" : "OFF");
		}else if(rowIndex == DUAL_WIELD){
			snprintf(row, sizeof(row), "DUAL WIELD  < %s >",
				OculusVR::IsQuestDualWieldEligible(weaponType) ?
					(OculusVR::IsQuestDualWieldEnabled(weaponType) ? "ON" : "OFF") : "UNAVAILABLE");
		}else if(rowIndex == SAVE_DEFAULT) strcpy(row, "SAVE AS DEFAULT");
		else if(rowIndex == RESTORE_DEFAULT) strcpy(row, "RESTORE DEFAULT");
		else if(rowIndex == COPY_HAND)
			snprintf(row, sizeof(row), "COPY VALUES TO %s HAND", gVrCalibrationHand == 0 ? "RIGHT" : "LEFT");
		else if(rowIndex == FACTORY_DEFAULT) strcpy(row, "RESTORE FACTORY VALUES");
		else strcpy(row, "BACK TO WEAPONS");
		DrawFullVrMenuRow(row, 182+rowIndex*31, 2, rowIndex == gVrCalibrationSelection);
	}
	DrawVrMenuText(gVrCalibrationNotice, VR_MENU_WIDTH/2, 672, 2, 180, 220, 145);
	DrawVrMenuText("LEFT STICK SELECT  L2 MINUS  R2 / A PLUS  Y STEP  B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestHolsterPage(void)
{
	BeginFullVrMenuPage("HOLSTER LOADOUT",
		"SEVEN BODY POINTS - CENTER SELECTS GRENADE OR MOLOTOV");
	const int points = OculusVR::GetQuestHolsterPointCount();
	for(int item = 0; item <= points+2; item++){
		char row[128];
		if(item < points){
			const int slot =
				OculusVR::GetQuestHolsterPointSlot(item);
			const char *slotName = OculusVR::GetVrHolsterSlotName(slot);
			snprintf(row, sizeof(row), "%s  %c %s %c",
				OculusVR::GetQuestHolsterPointName(item),
				'<', slotName, '>');
		}else if(item == points)
			snprintf(row, sizeof(row), "FRONT GRAB DISTANCE  < %s >",
				OculusVR::GetQuestHolsterGrabDistanceName());
		else if(item == points+1)
			snprintf(row, sizeof(row), "HOLSTERED WEAPONS  < %s >",
				OculusVR::AreQuestHolsteredWeaponsVisible() ? "SHOW" : "HIDE");
		else
			strcpy(row, "BACK TO SETTINGS");
		DrawFullVrMenuRow(row, 180+item*48, 3,
			item == gVrHolsterSelection);
	}
	DrawVrMenuText(
		"HIDDEN WEAPONS CAN STILL BE GRABBED AT THEIR BODY POINTS",
		VR_MENU_WIDTH/2, 650, 2, 255, 222, 145);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

static void
DrawQuestCheatPage(void)
{
	if(gVrCheatCategory < 0){
		const bool mpCheatsLocked = NetGameSession::IsActive() && !NetGameSession::AreCheatsAllowed();
		BeginFullVrMenuPage(
			mpCheatsLocked ? "CHEATS (LOCKED)" : "CHEATS",
			mpCheatsLocked ? "CHEATS DISALLOWED BY MULTIPLAYER HOST" : "CHOOSE A CATEGORY");
		for(int item = 0; item < VrCheatMenu::CATEGORY_COUNT+2; ++item){
			char row[96];
			if(item < VrCheatMenu::CATEGORY_COUNT)
				snprintf(row, sizeof(row), "%s  < OPEN >",
					VrCheatMenu::CategoryName(item));
			else
				snprintf(row, sizeof(row), "%s",
					item == VrCheatMenu::CATEGORY_COUNT ?
					"MISSION SELECTOR  < OPEN >" : "BACK TO SETTINGS");
			DrawFullVrMenuRow(row, 158+item*44, 2,
				item == gVrCheatCategorySelection);
		}
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK UP/DOWN SELECT   A ACTIVATE/OPEN   B BACK TO SETTINGS",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	if(gVrCheatCategory == VrCheatMenu::PLAYER_MODEL_SELECTOR){
		BeginFullVrMenuPage("PLAYER MODEL (COSMETIC)",
			"SAVING STAYS ENABLED - ALWAYS SAVES & LOADS AS CLAUDE");
		char activeRow[96];
		snprintf(activeRow, sizeof(activeRow), "RESTORE CLAUDE (ACTIVE: %s)",
			PlayerAvatarModel::GetActiveDisplayName());
		DrawFullVrMenuRow(activeRow, 158, 2,
			gVrCheatSelection == 0, true, false, PlayerAvatarModel::GetCosmeticAvatarId() == 0u);
		const int pageSize = PlayerModelPageSize();
		const uint16_t curId = PlayerAvatarModel::GetCosmeticAvatarId();
		for(int row = 0; row < pageSize; ++row){
			const int rosterIdx = 1 + gVrPlayerModelPage * 10 + row;
			const auto &entry = PlayerAvatar::GetAvatarEntry(rosterIdx);
			const bool avail = PlayerAvatarModel::IsAvatarAvailable(entry.avatarId);
			char label[96];
			snprintf(label, sizeof(label), "[%s] %s%s",
				entry.category, entry.displayName,
				!avail ? " (N/A)" : (entry.avatarId == curId ? "  [ACTIVE]" : ""));
			DrawFullVrMenuRow(label, 198+row*42, 2, gVrCheatSelection == row+1,
				avail, false, entry.avatarId == curId);
		}
		char page[48];
		snprintf(page, sizeof(page), "PAGE %d OF %d", gVrPlayerModelPage+1, PlayerModelPageCount());
		DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2, 240, 178, 48);
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK SELECT   LEFT/RIGHT PAGE   A EQUIP   B BACK",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	if(gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR){
		BeginFullVrMenuPage("CHEATS / VEHICLE SPAWN");
		char spawnToggle[64];
		snprintf(spawnToggle, sizeof(spawnToggle), "SPAWN INSIDE VEHICLE - %s",
			gVrSpawnInsideVehicle ? "ON" : "OFF");
		DrawFullVrMenuRow(spawnToggle, 158, 2,
			gVrCheatSelection == 0, true, !gVrSpawnInsideVehicle, gVrSpawnInsideVehicle);
		const int vehicles = SpawnVehiclePageSize();
		for(int row = 0; row < vehicles; ++row){
			const char *name = GetVrVehicleModelName(GetVrSpawnVehicleModel(gVrSpawnVehiclePage*VR_SPAWN_VEHICLES_PER_PAGE+row));
			DrawFullVrMenuRow(name, 195+row*37, 2, gVrCheatSelection == row+1);
		}
		char page[48];
		snprintf(page, sizeof(page), "PAGE %d OF %d", gVrSpawnVehiclePage+1, SpawnVehiclePageCount());
		DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2, 240, 178, 48);
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK SELECT   LEFT/RIGHT PAGE   A SPAWN/TOGGLE   B BACK",
			VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
		return;
	}
	char heading[96];
	snprintf(heading, sizeof(heading), "CHEATS / %s",
		VrCheatMenu::CategoryName(gVrCheatCategory));
	BeginFullVrMenuPage(heading,
		gVrCheatCategory == VrCheatMenu::GENERAL ? "FLIGHT: STICK MOVE / A UP / B DOWN / R2 BOOST" : nullptr);
	const int cheatCount = VrCheatMenu::Count(gVrCheatCategory,
		GetVrCheatCount());
	const int extraOverlayCount =
		(gVrCheatCategory == VrCheatMenu::GENERAL || gVrCheatCategory == VrCheatMenu::VEHICLE_EFFECTS) ? 1 : 0;
	const int count = gVrCheatCategory == VrCheatMenu::WEAPONS ?
		cheatCount+VrCheatWeapons::Count() : cheatCount+extraOverlayCount;
	const int first = count > 0 ?
		(gVrCheatSelection/VR_CHEAT_ITEMS_PER_PAGE)*
			VR_CHEAT_ITEMS_PER_PAGE : 0;
	for(int row = 0;
	    row < VR_CHEAT_ITEMS_PER_PAGE && first+row < count;
	    row++){
		const int item = first+row;
		const bool isUnlockAllIslandsItem =
			(gVrCheatCategory == VrCheatMenu::GENERAL && item == cheatCount);
		const bool isUnflipCarItem =
			(gVrCheatCategory == VrCheatMenu::VEHICLE_EFFECTS && item == cheatCount);
		const int source = item < cheatCount ?
			VrCheatMenu::SourceIndex(gVrCheatCategory, item, GetVrCheatCount()) : -1;
		const char *name = isUnlockAllIslandsItem ?
			"UNLOCK ALL 3 ISLANDS" :
			(isUnflipCarItem ? "UNFLIP / RESET CAR" :
			(gVrCheatCategory == VrCheatMenu::WEAPONS ?
				(item < cheatCount ?
					(item == 0 ? "GIVE ALL WEAPONS" : GetVrCheatName(source)) :
					VrCheatWeapons::kWeapons[item-cheatCount].name) :
				GetVrCheatName(source)));
		bool toggleEnabled = false;
		const bool isToggle = isUnlockAllIslandsItem
			? (toggleEnabled = NetGameSession::IsSinglePlayerAllIslandsUnlocked(), true)
			: (!isUnflipCarItem && source >= 0 && GetVrCheatToggleState(source, &toggleEnabled));
		char label[128];
		int nameLength = (int)strlen(name);
		// Older backend names already carry a state suffix. Render it once,
		// using the live toggle state for both old and new cheats.
		if(isToggle){
			if(nameLength >= 5 && strcmp(name+nameLength-5, " - ON") == 0)
				nameLength -= 5;
			else if(nameLength >= 6 && strcmp(name+nameLength-6, " - OFF") == 0)
				nameLength -= 6;
		}
		snprintf(label, sizeof(label), isToggle ? "%.*s - %s" : "%.*s",
			nameLength, name, toggleEnabled ? "ON" : "OFF");
		DrawFullVrMenuRow(label, (gVrCheatCategory == VrCheatMenu::GENERAL ? 178 : 158)+row*37, 2,
			item == gVrCheatSelection, true,
			isToggle && !toggleEnabled, isToggle && toggleEnabled);
	}
	char page[48];
	const int pageCount = Max(1,
		(count+VR_CHEAT_ITEMS_PER_PAGE-1)/VR_CHEAT_ITEMS_PER_PAGE);
	snprintf(page, sizeof(page), "PAGE %d OF %d",
		first/VR_CHEAT_ITEMS_PER_PAGE+1, pageCount);
	DrawVrMenuText(page, VR_MENU_WIDTH/2, 680, 2,
		240, 178, 48);
	DrawVrMenuText(
		gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"STICK UP/DOWN SELECT   LEFT/RIGHT MODEL   A ACTIVATE   B BACK",
		VR_MENU_WIDTH/2, 718, 2,
		gVrCheatStatusFrames > 0 ? 255 : 210,
		gVrCheatStatusFrames > 0 ? 220 : 190,
		gVrCheatStatusFrames > 0 ? 80 : 145);
}

static void
DrawQuestMissionPage(void)
{
	if(gVrMissionCategory < 0){
		BeginFullVrMenuPage("CHEATS / MISSIONS",
			"STARTS IN THE CURRENT SAVE STATE");
		const int count = GetVrMissionCategoryCount();
		for(int item = 0; item < count; item++){
			char row[112];
			snprintf(row, sizeof(row), "%s  < OPEN >",
				GetVrMissionCategoryName(item));
			DrawFullVrMenuRow(row, 195+item*85, 3,
				item == gVrMissionCategorySelection);
		}
		DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
			"UP/DOWN SELECT   A OPEN   B BACK TO CHEATS",
			VR_MENU_WIDTH/2, 718, 2,
			gVrCheatStatusFrames > 0 ? 255 : 210,
			gVrCheatStatusFrames > 0 ? 220 : 190,
			gVrCheatStatusFrames > 0 ? 80 : 145);
		return;
	}

	BeginFullVrMenuPage("CHEATS / MISSIONS", GetVrMissionCategoryName(gVrMissionCategory));
	const int count = GetVrMissionCount(gVrMissionCategory);
	const int first = (gVrMissionSelection/VR_CHEAT_ITEMS_PER_PAGE)*
		VR_CHEAT_ITEMS_PER_PAGE;
	for(int row = 0; row < VR_CHEAT_ITEMS_PER_PAGE && first+row < count;
	    row++){
		const int item = first+row;
		DrawFullVrMenuRow(GetVrMissionName(gVrMissionCategory, item),
			180+row*34, 2, item == gVrMissionSelection);
	}
	char page[48];
	const int pageCount = Max(1,
		(count+VR_CHEAT_ITEMS_PER_PAGE-1)/VR_CHEAT_ITEMS_PER_PAGE);
	snprintf(page, sizeof(page), "PAGE %d OF %d",
		first/VR_CHEAT_ITEMS_PER_PAGE+1, pageCount);
	DrawVrMenuText(page, VR_MENU_WIDTH/2, 650, 2, 240, 178, 48);
	DrawVrMenuText(gVrCheatStatusFrames > 0 ? gVrCheatStatus :
		"A STARTS THE MISSION   B RETURNS TO CATEGORIES",
		VR_MENU_WIDTH/2, 718, 2,
		gVrCheatStatusFrames > 0 ? 255 : 210,
		gVrCheatStatusFrames > 0 ? 220 : 190,
		gVrCheatStatusFrames > 0 ? 80 : 145);
}

static void
DrawQuestAboutPage(void)
{
	BeginFullVrMenuPage(gVrWelcomeFirstRun ?
		"WELCOME TO LIBERTY CITY VR" : "ABOUT LIBERTY CITY VR",
		"VERSION " LIBERTYVR_VERSION_TEXT " " LIBERTYVR_RELEASE_STAGE " - NOT FOR SALE");
	ReleaseUpdateCheck::Snapshot updateSnapshot;
	ReleaseUpdateCheck::GetSnapshot(updateSnapshot);
	std::string updateBanner;
	if(updateSnapshot.updateAvailable && !updateSnapshot.latestVersion.empty()){
		updateBanner = "NEW RELEASE AVAILABLE: V" + updateSnapshot.latestVersion +
			" (INSTALLED: V" LIBERTYVR_VERSION_TEXT ")";
	}
	static const char *lines[] = {
		"OPEN THE VR MENU: HOLD BOTH GRIPS + MENU",
		"CHEATS: VR MENU OR BOTH GRIPS + B",
		"CHOOSE IMMERSIVE DRIVING IN VEHICLE SETTINGS",
		"CALIBRATE WEAPONS IF A MODEL OR GRIP IS MISALIGNED",
		"ASSET SOURCE SELECTS VISUALS AND AUDIO TOGETHER",
		"CLASSIC VEGETATION IS RECOMMENDED FOR QUEST PERFORMANCE",
		"MODERN VEHICLES + HIGH TRAFFIC CAN HEAVILY LOAD THE GPU",
		"AUTHORED CULLING HELPS PERFORMANCE BUT MAY SHOW RARE ARTIFACTS",
		"IF EYES DISAGREE: GRAPHICS > OCCLUSION > STEREO SAFE OR OFF",
		"PHYSICS DIRECTOR V2 IS EXPERIMENTAL",
		"IF TRAFFIC MISBEHAVES: TRAFFIC > PHYSICS DIRECTOR > ORIGINAL",
		"THE FULL CAMPAIGN IS PLAYABLE, BUT THE MOD IS STILL IN DEVELOPMENT",
		"DISCUSSION: FLAT2VR DISCORD",
		"discord.com/channels/747967102895390741/1574137259706548284",
		"PRESS X FOR INTERACTIVE VR TUTORIAL  /  ANY OTHER BUTTON TO CLOSE"
	};
	const bool hasUpdate = !updateBanner.empty();
	const int rowPitch = hasUpdate ? 29 : 32;
	int y = 170;
	if(hasUpdate){
		DrawVrMenuText(updateBanner.c_str(), VR_MENU_WIDTH/2, y, 2, 145, 235, 145);
		y += rowPitch;
		DrawVrMenuText(ReleaseUpdateCheck::kDisplayReleaseUrl, VR_MENU_WIDTH/2, y, 2, 145, 235, 145);
		y += rowPitch;
	}
	for(int index = 0; index < (int)ARRAY_SIZE(lines); index++){
		const bool warning = index >= 6 && index <= 10;
		const bool close = index == (int)ARRAY_SIZE(lines)-1;
		DrawVrMenuText(lines[index], VR_MENU_WIDTH/2, y + index * rowPitch,
			2, close ? 255 : (warning ? 255 : 240),
			close ? 205 : (warning ? 145 : 178),
			close ? 80 : (warning ? 70 : 48));
	}
}

const char *
SpawnDenyReasonName(int reason)
{
	static const char *const names[16] = {
		"MODEL", "COORS", "DICE", "COLLIDE", "CLOSE", "LANES",
		"NOWHERE", "GROUND", "FAR", "VIEW", "APPROACH", "COPS",
		"OK", "CELL", "POOL", "DEMAND"
	};
	return reason >= 0 && reason < 16 ? names[reason] : "NONE";
}

void
DrawCutsceneCameraAnchorCalibrationPage(void)
{
	// This is a head-locked translucent status card, not a full-screen menu:
	// keep the cutscene visible so the player can judge the anchor live.
	FillVrMenuRect(0, 0, VR_MENU_WIDTH, VR_MENU_HEIGHT, 0, 0, 0, 0);
	FillVrMenuRect(120, 28, VR_MENU_WIDTH-120, 258,
		50, 49, 65, 220);
	FillVrMenuRect(120, 28, VR_MENU_WIDTH-120, 34,
		240, 178, 48, 235);
	DrawVrMenuText("CUTSCENE CAMERA ANCHOR", VR_MENU_WIDTH/2, 48, 3,
		240, 178, 48);
	char modelName[48];
	float sideCm = 0.0f, forwardCm = 0.0f, heightCm = 0.0f;
	int modelIndex = -1;
	androidgame::VrGetCutsceneCameraAnchorCalibrationStatus(modelName,
		sizeof(modelName), &sideCm, &forwardCm, &heightCm, &modelIndex);
	char line[160];
	snprintf(line, sizeof(line), "MODEL %s  INDEX %d", modelName,
		modelIndex);
	DrawVrMenuText(line, VR_MENU_WIDTH/2, 88, 2, 240, 178, 48);
	snprintf(line, sizeof(line), "SIDE %+05.1f CM  FORWARD %+05.1f CM  HEIGHT %+05.1f CM",
		sideCm, forwardCm, heightCm);
	DrawVrMenuText(line, VR_MENU_WIDTH/2, 120, 2, 240, 178, 48);
	DrawVrMenuText("LEFT STICK X SIDE  LEFT STICK Y HEIGHT",
		VR_MENU_WIDTH/2, 158, 2, 210, 190, 145);
	DrawVrMenuText("RIGHT STICK Y FORWARD BACK",
		VR_MENU_WIDTH/2, 186, 2, 210, 190, 145);
	DrawVrMenuText("A SAVE AND EXIT   B OR L3+R3 CANCEL",
		VR_MENU_WIDTH/2, 216, 2, 255, 222, 145);
}

void
DrawCutsceneCameraAnchorNotice(void)
{
	FillVrMenuRect(0, 0, VR_MENU_WIDTH, VR_MENU_HEIGHT, 0, 0, 0, 0);
	FillVrMenuRect(180, 48, VR_MENU_WIDTH-180, 136,
		50, 49, 65, 220);
	DrawVrMenuText(gCutsceneAnchorNotice, VR_MENU_WIDTH/2, 82, 3,
		255, 222, 145);
}

// Fills the same 1024x768 menu surface as desktop. Compact diagnostics use
// 512x64 for minimal FPS/frame time, 512x128 for the legacy FPS line,
// and 512x482 for the full profiler.
const unsigned char *
VrSimulationRecordingPixels(void)
{
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return nil;
	char text[80];
	const bool recording = SimulationReplayRecordingText(text,sizeof(text));
	const bool playback = !recording && !gVrMenuVisible &&
		QuestProfilerGetDisplayMode() == 2 && SimulationReplayPlaybackText(text,sizeof(text));
	if(!recording && !playback) return nil;
	// Reuse the bitmap font, then retain a separate strip before the profiler
	// paints its own surface. Recording is independent of profiling; playback
	// adds one line below the minimal profiler through the same stereo-safe strip.
	static uint8 pixels[VR_DEBUG_WIDTH*64*4];
	for(int i=0;i<VR_DEBUG_WIDTH*64;++i){
		gDebugPixels[i*4+0]=5;gDebugPixels[i*4+1]=4;
		gDebugPixels[i*4+2]=12;gDebugPixels[i*4+3]=225;
	}
	if(recording){
		DrawDebugText("RECORDING",VR_DEBUG_WIDTH/2,8,3,255,170,80);
		DrawDebugText(text,VR_DEBUG_WIDTH/2,36,3,255,230,145);
	}else{
		DrawDebugText(text,VR_DEBUG_WIDTH/2,22,3,255,230,145);
	}
	memcpy(pixels,gDebugPixels,sizeof(pixels));
	return pixels;
}

void
DrawSharedSettingsPage()
{
		switch(gVrMenuPage){
		case VR_MENU_PAGE_AUDIO:
			DrawQuestGameSettingsPage(true);
			break;
		case VR_MENU_PAGE_LANGUAGE:
			DrawQuestGameSettingsPage(false);
			break;
		case VR_MENU_PAGE_OPTIMIZATIONS:
			DrawQuestOptimizationsPage();
			break;
		case VR_MENU_PAGE_VISUALIZATION:
			DrawQuestVisualizationPage();
			break;
		case VR_MENU_PAGE_GRAPHICS:
			DrawQuestGraphicsPage();
			break;
		case VR_MENU_PAGE_LIGHTING:
			DrawQuestLightingPage();
			break;
		case VR_MENU_PAGE_WATER:
			DrawQuestWaterPage();
			break;
		case VR_MENU_PAGE_WEAPONS:
			DrawQuestWeaponsPage();
			break;
		case VR_MENU_PAGE_HUD:
			DrawQuestHudPage();
			break;
		case VR_MENU_PAGE_HUD_NOTIFICATIONS:
			DrawQuestHudNotificationsPage();
			break;
		case VR_MENU_PAGE_WRIST_RADAR:
			DrawQuestWristRadarPage();
			break;
		case VR_MENU_PAGE_TRAFFIC:
			DrawQuestTrafficPage();
			break;
		case VR_MENU_PAGE_RAGDOLL:
			DrawQuestRagdollPage();
			break;
		case VR_MENU_PAGE_DEFORMATION:
			DrawQuestDeformationPage();
			break;
		case VR_MENU_PAGE_MODEL_ASSETS:
			DrawQuestModelAssetsPage();
			break;
		case VR_MENU_PAGE_TRI_PACK:
			DrawQuestTriPackPage();
			break;
		case VR_MENU_PAGE_MIRRORS:
			DrawQuestMirrorsPage();
			break;
		case VR_MENU_PAGE_SPEEDOMETER:
			DrawQuestSpeedometerPage();
			break;
		case VR_MENU_PAGE_RADIO:
			DrawQuestRadioPage();
			break;
		case VR_MENU_PAGE_PDA:
			DrawQuestPdaPage();
			break;
		case VR_MENU_PAGE_VEHICLE:
			DrawQuestVehiclePage();
			break;
		case VR_MENU_PAGE_VEHICLE_CALIBRATION:
			DrawQuestVehicleCalibrationPage();
			break;
		case VR_MENU_PAGE_LOCOMOTION:
			DrawQuestLocomotionPage();
			break;
		case VR_MENU_PAGE_HEAD_CALIBRATION:
			DrawQuestHeadCalibrationPage();
			break;
		case VR_MENU_PAGE_CONTROLS:
			DrawQuestControlsPage();
			break;
		case VR_MENU_PAGE_CONTROLLER_DIAGRAM:
			DrawQuestControllerDiagramPage();
			break;
		case VR_MENU_PAGE_CALIBRATION:
			DrawQuestWeaponCalibrationPage();
			break;
		case VR_MENU_PAGE_HOLSTERS:
			DrawQuestHolsterPage();
			break;
		case VR_MENU_PAGE_CHEATS:
			DrawQuestCheatPage();
			break;
		case VR_MENU_PAGE_MISSIONS:
			DrawQuestMissionPage();
			break;
		case VR_MENU_PAGE_ABOUT:
			DrawQuestAboutPage();
			break;
		case VR_MENU_PAGE_SIMULATION:
			DrawQuestSimulationPage();
			break;
		case VR_MENU_PAGE_PERFORMANCE:
			DrawQuestPerformancePage();
			break;
		case VR_MENU_PAGE_DIAGNOSTICS:
			DrawQuestDiagnosticsPage();
			break;
		default:
			DrawQuestSettingsPage();
			break;
		}
}



} // namespace androidgame
