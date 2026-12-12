// VR menu page renderers: HUD, HUD Notifications, Wrist Radar, Vehicle, Mirrors, Speedometer, Radio, PDA, Vehicle Calibration.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "World.h"
#include "Vehicle.h"
#include "OculusVR.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestSpeedometer.h"
#include "QuestVehicleMirrors.h"
#include "QuestMusic.h"
#include "ModelSets.h"
#include "VehiclePlacement.h"
#include "PlayerPed.h"

namespace androidgame {

void
DrawQuestHudPage(void)
{
	BeginFullVrMenuPage("HUD SETTINGS",
		"HEAD-LOCKED GAMEPLAY INTERFACE");
	char rows[VR_HUD_ITEM_COUNT][112];
	const int preset = CurrentHudPreset();
	snprintf(rows[VR_HUD_PRESET], sizeof(rows[0]),
		"HUD PRESET  < %s >",
		preset == VR_HUD_PRESET_IMMERSIVE ? "IMMERSIVE (EXPERIMENTAL)" :
			(preset == VR_HUD_PRESET_CLASSIC ? "CLASSIC (ON SCREEN)" :
			"CUSTOM"));
	snprintf(rows[VR_HUD_ENABLED], sizeof(rows[0]),
		"GAMEPLAY HUD  < %s >", gGameplayHudEnabled ? "ON" : "OFF");
	snprintf(rows[VR_HUD_HORIZONTAL_SCALE], sizeof(rows[0]),
		"HORIZONTAL WIDTH  < %d%% >", gHudWidthPercent);
	snprintf(rows[VR_HUD_SCALE], sizeof(rows[0]),
		"UNIFORM SCALE  < %d%% >", gHudScalePercent);
	snprintf(rows[VR_HUD_OFFSET_X], sizeof(rows[0]),
		"HORIZONTAL OFFSET  < %+d CM >", gHudOffsetXCm);
	snprintf(rows[VR_HUD_OFFSET_Y], sizeof(rows[0]),
		"VERTICAL OFFSET  < %+d CM >", gHudOffsetYCm);
	const int panel = gVrWristPanelEdit;
	snprintf(rows[VR_HUD_PANEL], sizeof(rows[0]),
		"PANEL  < %s >", WristPanelName(panel));
	snprintf(rows[VR_HUD_PANEL_SHOW], sizeof(rows[0]),
		"%s  < %s >", WristPanelName(panel),
		gWristPanelOn[panel] ? "WORN" : "OFF");
	snprintf(rows[VR_HUD_PANEL_HAND], sizeof(rows[0]),
		"WORN ON  < %s HAND >",
		gWristPanelHand[panel] ? "RIGHT" : "LEFT");
	snprintf(rows[VR_HUD_PANEL_SIDE], sizeof(rows[0]),
		"WORN  < %s >",
		gWristPanelUnderside[panel] ? "UNDER THE WRIST" : "ON TOP");
	snprintf(rows[VR_HUD_PANEL_CALIBRATE], sizeof(rows[0]),
		"PLACE AND SIZE %s  < OPEN >", WristPanelName(panel));
	snprintf(rows[VR_HUD_PANEL_GAZE], sizeof(rows[0]),
		"SHOW PANELS  < %s >",
		gWristPanelGaze ? "WHEN LOOKED AT" : "ALWAYS");
	snprintf(rows[VR_HUD_PANEL_GAZE_RANGE], sizeof(rows[0]),
		"LOOK RANGE  < %d CM >", gWristPanelGazeRangeCm);
	snprintf(rows[VR_HUD_WRIST_IN_VEHICLE], sizeof(rows[0]),
		"WRIST PANELS WHILE DRIVING  < %s >",
		gWristPanelsInVehicle ? "FIRST PERSON" : "OFF");
	snprintf(rows[VR_HUD_WEAPON_PANEL], sizeof(rows[0]),
		"WEAPON ICON AND AMMO  < %s >", gHudWeaponPanel ? "ON" : "OFF");
	snprintf(rows[VR_HUD_CLOCK], sizeof(rows[0]),
		"CLOCK  < %s >", gHudClock ? "ON" : "OFF");
	strcpy(rows[VR_HUD_SPEEDOMETER], "VEHICLE SPEEDOMETER  < OPEN >");
	strcpy(rows[VR_HUD_NOTIFICATIONS], "NOTIFICATIONS  < OPEN >");
	strcpy(rows[VR_HUD_BACK], "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_HUD_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_HUD, item))
			continue;
		DrawFullVrMenuRow(rows[item], 146+visibleRow++*33, 3,
			item == gVrHudSelection);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestHudNotificationsPage(void)
{
	BeginFullVrMenuPage("HUD NOTIFICATIONS");
	for(int item = 0; item < kHudNotificationCount; item++){
		const auto &notification = gHudNotifications[item];
		char row[80];
		snprintf(row, sizeof(row), "%s  < %s >",
			notification.label, notification.enabled ? "ON" : "OFF");
		DrawFullVrMenuRow(row, 172+item*48, 3, item == gVrHudNotificationSelection);
	}
	DrawFullVrMenuRow("BACK TO HUD SETTINGS", 172+kHudNotificationCount*48, 3,
		gVrHudNotificationSelection == kHudNotificationCount);
	DrawVrMenuText("LEFT STICK SELECT   A TOGGLE   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestWristRadarPage(void)
{
	const int panel = gVrWristPanelEdit;
	const int side = gWristPanelUnderside[panel] ?
		WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
	const char *sideName = side == WRIST_SIDE_INNER ? "INNER" : "OUTER";
	const char *otherName = side == WRIST_SIDE_INNER ? "OUTER" : "INNER";
	const char *panelName = WristPanelName(panel);
	const int context = gVrWristContextEdit;
	const int slot = WRIST_SLOT(context, side);
	float display[7]={gWristAlong[panel][slot]*.1f,gWristAcross[panel][slot]*.1f,gWristLift[panel][slot]*.1f,
		gWristPitch[panel][slot]*.1f,gWristYaw[panel][slot]*.1f,gWristRoll[panel][slot]*.1f,(float)gWristSize[panel][slot]};
	CVehicle *vehicle=FindPlayerVehicle();
	if(context!=WRIST_CONTEXT_DEFAULT && vehicle && context==ActiveWristContext()){
		const int set=ModelSets::GetVehiclePlacementSet(vehicle->GetModelIndex());
		const std::string prefix=VehiclePlacement::panelName(panel);
		const char *suffix[]={"Y","X","Z","Pitch","Yaw","Roll","Size"};
		for(int i=0;i<7;i++)display[i]=VehiclePlacement::runtime().value(set,vehicle->GetModelIndex(),prefix+suffix[i],i>=3&&i<=5?0:display[i]);
	}
	char heading[96];
	snprintf(heading, sizeof(heading), "WRIST %s - %s SIDE - %s",
		panelName, sideName, kWristContextName[context]);
	BeginFullVrMenuPage(heading, gVrWristCalibrationTurbo ?
		"Y: STEP 10 CM / DEG - LEFT HAND EDITS MIRROR TO RIGHT" :
		"Y: STEP 0.5 CM / DEG - LEFT HAND EDITS MIRROR TO RIGHT");
	char rows[VR_WRIST_ITEM_COUNT][112];
	snprintf(rows[VR_WRIST_CONTEXT], sizeof(rows[0]),
		"CALIBRATING FOR  < %s%s >", kWristContextName[context],
		context == WRIST_CONTEXT_DEFAULT ? "" :
			(gWristContextOwned[panel][context] ? "" :
				" - SAME AS ON FOOT"));
	snprintf(rows[VR_WRIST_SIDE], sizeof(rows[0]),
		"SIDE  < %s >", side == WRIST_SIDE_INNER ?
			"INNER (UNDER WRIST)" : "OUTER (TOP OF WRIST)");
	snprintf(rows[VR_WRIST_HAND], sizeof(rows[0]),
		"WORN ON  < %s HAND >",
		gWristPanelHand[panel] ? "RIGHT" : "LEFT");
	snprintf(rows[VR_WRIST_ALONG], sizeof(rows[0]),
		"ALONG THE ARM  < %+.1f CM >",
		display[0]);
	snprintf(rows[VR_WRIST_ACROSS], sizeof(rows[0]),
		"ACROSS THE WRIST  < %+.1f CM >",
		display[1]);
	snprintf(rows[VR_WRIST_LIFT], sizeof(rows[0]),
		"OFF THE WRIST  < %+.1f CM >", display[2]);
	snprintf(rows[VR_WRIST_PITCH], sizeof(rows[0]),
		"TILT  < %+.1f DEG >", display[3]);
	snprintf(rows[VR_WRIST_YAW], sizeof(rows[0]),
		"TURN  < %+.1f DEG >", display[4]);
	snprintf(rows[VR_WRIST_ROLL], sizeof(rows[0]),
		"SPIN  < %+.1f DEG >", display[5]);
	snprintf(rows[VR_WRIST_SIZE], sizeof(rows[0]),
		"SIZE  < %.0f%% >", display[6]);
	static const char *const colourName[3] = { "RED", "GREEN", "BLUE" };
	for(int channel = 0; channel < 3; channel++)
		snprintf(rows[VR_WRIST_COLOUR_RED+channel], sizeof(rows[0]),
			"TEXT %s  < %d >", colourName[channel],
			gAmmoColour[channel]);
	snprintf(rows[VR_WRIST_COPY], sizeof(rows[0]),
		"COPY FROM %s SIDE", otherName);
	if(context == WRIST_CONTEXT_DEFAULT)
		snprintf(rows[VR_WRIST_RESET], sizeof(rows[0]),
			"RESET %s SIDE", sideName);
	else
		strcpy(rows[VR_WRIST_RESET], "RESET PERSONAL PLACEMENT TO TEMPLATE");
	strcpy(rows[VR_WRIST_BACK], "BACK TO HUD SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_WRIST_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_WRIST_RADAR, item))
			continue;
		DrawFullVrMenuRow(rows[item], 148+visibleRow++*42, 3,
			item == gVrWristRadarSelection,
			item <= VR_WRIST_HAND || gWristPanelOn[panel]);
	}
	if(!gWristPanelOn[panel])
		DrawVrMenuText("THIS PANEL IS OFF - TURN IT ON IN HUD SETTINGS",
			VR_MENU_WIDTH/2, 690, 2, 245, 205, 90);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestVehiclePage(void)
{
	LoadPersistentBodyIKSettings();
	BeginFullVrMenuPage(gVrVehicleSubpage ? "VEHICLES / CONTROLS (2/2)" : "VEHICLES / VIEW (1/2)",
		"DRIVING CONTROLS AND PER-VEHICLE CALIBRATION");
	char rows[VR_VEHICLE_ITEM_COUNT][112];
	// Third person is a per-kind choice now, so the page reads the one it is
	// showing rather than whatever the player happens to be sitting in.
	const bool thirdPersonView = OculusVR::IsQuestVehicleKindThirdPerson();
	snprintf(rows[VR_VEHICLE_KIND], sizeof(rows[0]),
		"SETTINGS FOR  < %s >", OculusVR::GetQuestVehicleKindName());
	snprintf(rows[VR_VEHICLE_DRIVING_TYPE], sizeof(rows[0]),
		"DRIVING TYPE  < %s >", thirdPersonView ?
			"DEFAULT (THIRD PERSON)" :
			OculusVR::GetQuestVehicleKindDrivingTypeName());
	snprintf(rows[VR_VEHICLE_SITTING_BODY_IK], sizeof(rows[0]),
		"SITTING BODY IK  < %s >",
		gVehicleBodyIKEnabled ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_THIRD_PERSON], sizeof(rows[0]),
		"VIEW  < %s >",
		thirdPersonView ? "THIRD PERSON" : "FIRST PERSON");
	snprintf(rows[VR_VEHICLE_FORWARD_FIRE], sizeof(rows[0]),
		"DEFAULT FORWARD FIRE (B)  < %s >",
		OculusVR::IsQuestVehicleForwardFireEnabled() ? "ON" : "OFF");
	if(OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		snprintf(rows[VR_VEHICLE_DEFAULT_SEAT_HEIGHT], sizeof(rows[0]),
			"DEFAULT %s HEIGHT  < %+d CM >",
			OculusVR::GetQuestDefaultVehicleViewOffsetName(),
			OculusVR::GetQuestDefaultVehicleSeatHeightCm());
		snprintf(rows[VR_VEHICLE_DEFAULT_SEAT_FORWARD], sizeof(rows[0]),
			"DEFAULT %s FORWARD  < %+d CM >",
			OculusVR::GetQuestDefaultVehicleViewOffsetName(),
			OculusVR::GetQuestDefaultVehicleSeatDistanceCm());
	}else{
		strcpy(rows[VR_VEHICLE_DEFAULT_SEAT_HEIGHT],
			"DEFAULT VIEW HEIGHT  < ENTER DEFAULT CAR / BIKE >");
		strcpy(rows[VR_VEHICLE_DEFAULT_SEAT_FORWARD],
			"DEFAULT VIEW FORWARD  < ENTER DEFAULT CAR / BIKE >");
	}
	if(OculusVR::HasQuestVehicleSeatCalibrationTarget() &&
	   !OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		snprintf(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT], sizeof(rows[0]),
			"%s GLOBAL HEIGHT  < %+d CM >", OculusVR::GetQuestVehicleCategoryName(),
			OculusVR::GetQuestVehicleGlobalSeatHeightCm());
		snprintf(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD], sizeof(rows[0]),
			"%s GLOBAL FORWARD  < %+d CM >", OculusVR::GetQuestVehicleCategoryName(),
			OculusVR::GetQuestVehicleGlobalSeatDistanceCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], sizeof(rows[0]),
			"MODEL HEIGHT  < %+d CM >", OculusVR::GetQuestVehicleModelSeatHeightCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], sizeof(rows[0]),
			"MODEL FORWARD  < %+d CM >", OculusVR::GetQuestVehicleModelSeatDistanceCm());
	}else if(OculusVR::HasQuestDefaultVehicleViewOffsetTarget()){
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT],
			"GLOBAL HEIGHT  < IMMERSIVE / MOTION ONLY >");
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD],
			"GLOBAL FORWARD  < IMMERSIVE / MOTION ONLY >");
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], sizeof(rows[0]),
			"MODEL HEIGHT  < %+d CM >",
			OculusVR::GetQuestVehicleModelSeatHeightCm());
		snprintf(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], sizeof(rows[0]),
			"MODEL FORWARD  < %+d CM >",
			OculusVR::GetQuestVehicleModelSeatDistanceCm());
	}else{
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_HEIGHT], "GLOBAL HEIGHT  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_GLOBAL_SEAT_FORWARD], "GLOBAL FORWARD  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_MODEL_SEAT_HEIGHT], "MODEL HEIGHT  < ENTER VEHICLE >");
		strcpy(rows[VR_VEHICLE_MODEL_SEAT_FORWARD], "MODEL FORWARD  < ENTER VEHICLE >");
	}
	snprintf(rows[VR_VEHICLE_WINDOWS_VISIBLE], sizeof(rows[0]),
		"SHOW CAR WINDOWS  < %s >",
		OculusVR::AreQuestCarWindowsVisible() ? "VISIBLE" : "HIDDEN");
	snprintf(rows[VR_VEHICLE_DAMAGED_HOOD], sizeof(rows[0]),
		"DAMAGED HOOD  < %s >",
		OculusVR::GetQuestDamagedHoodModeName());
	snprintf(rows[VR_VEHICLE_PAGE], sizeof(rows[0]),
		"%s  < OPEN >", gVrVehicleSubpage ? "VIEW SETTINGS (1/2)" : "CONTROLS (2/2)");
	snprintf(rows[VR_VEHICLE_MOTION_HAND], sizeof(rows[0]),
		"MOTION STEERING HAND  < %s >",
		OculusVR::GetQuestMotionSteeringHand() == 0 ?
			"LEFT" : "RIGHT");
	snprintf(rows[VR_VEHICLE_WHEEL_VISIBLE], sizeof(rows[0]),
		"ALL CARS VIRTUAL WHEEL  < %s >",
		OculusVR::IsQuestImmersiveCarWheelVisible() ? "VISIBLE" : "HIDDEN");
	snprintf(rows[VR_VEHICLE_MODEL_WHEEL_VISIBLE], sizeof(rows[0]),
		"THIS MODEL VIRTUAL WHEEL  < %s >",
		OculusVR::GetQuestVehicleModelWheelVisibilityName());
	snprintf(rows[VR_VEHICLE_WHEEL_HAND_PULL_BACK], sizeof(rows[0]),
		"WHEEL HAND PULL BACK  < %+d MM >",
		OculusVR::GetQuestWheelHandPullBackMm());
	snprintf(rows[VR_VEHICLE_HANDLE_HIGHLIGHTS], sizeof(rows[0]),
		"GRIP HIGHLIGHTS  < %s >",
		OculusVR::AreQuestVehicleHandleHighlightsEnabled() ?
			"ON" : "OFF");
	snprintf(rows[VR_VEHICLE_CABIN_CONTROLS], sizeof(rows[0]),
		"CABIN HANDBRAKE / DOORS  < %s >",
		OculusVR::IsQuestPhysicalCabinControlsEnabled() ?
			"ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_LOCK_HORIZON], sizeof(rows[0]),
		"BIKE LOCK HORIZON  < %s >",
		OculusVR::IsQuestBikeHorizonLocked() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_THROTTLE], sizeof(rows[0]),
		"BIKE THROTTLE  < %s >",
		OculusVR::IsQuestBikeManualThrottle() ?
			"WRIST TWIST" : "RIGHT TRIGGER");
	snprintf(rows[VR_VEHICLE_BIKE_VISUAL_LEAN], sizeof(rows[0]),
		"BIKE LEAN SHOWN  < %d%% >",
		OculusVR::GetQuestBikeVisualLeanPercent());
	snprintf(rows[VR_VEHICLE_BIKE_VIEW_TILT], sizeof(rows[0]),
		"BIKE VIEW FOLLOWS TILT  < %s >",
		OculusVR::IsQuestBikeViewFollowingTilt() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_BIKE_THROW_RIDER], sizeof(rows[0]),
		"THROWN OFF ON A CRASH  < %s >",
		OculusVR::CanQuestBikeRiderBeThrown() ? "ON" : "OFF");
	snprintf(rows[VR_VEHICLE_CALIBRATION], sizeof(rows[0]),
		"CONTROL CALIBRATION  < %s >",
		OculusVR::IsQuestVehicleCalibrationAvailable() ?
			"OPEN" : "ENTER VEHICLE");
	strcpy(rows[VR_VEHICLE_SPEEDOMETER], "SPEEDOMETER  < OPEN >");
	strcpy(rows[VR_VEHICLE_MIRRORS], "MIRRORS  < OPEN >");
	strcpy(rows[VR_VEHICLE_BACK], gVrVehicleSubpage ? "BACK TO VIEW SETTINGS" : "BACK TO SETTINGS");
	int visibleRow = 0;
	for(int item = 0; item < VR_VEHICLE_ITEM_COUNT; item++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_VEHICLE, item))
			continue;
		// Which control the bike takes its throttle from decides whether the
		// thing moves at all, and it is the first row a new rider comes
		// looking for. It is marked so it can be found without reading.
		DrawFullVrMenuRow(rows[item], 158+visibleRow++*32, 2,
			item == gVrVehicleSelection, true,
			item == VR_VEHICLE_BIKE_THROTTLE);
	}
	DrawVrMenuText("VALUES ARE SAVED IN VR SETTINGS",
		VR_MENU_WIDTH/2, 694, 2, 240, 178, 48);
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 PREVIOUS   R2 OR A NEXT   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}

void
DrawQuestMirrorsPage(void)
{
	BeginFullVrMenuPage("VEHICLE MIRRORS");
	for(int row = 0; row < QuestVehicleMirrors::MenuRows; row++){
		if(!IsMenuItemVisible(VR_MENU_PAGE_MIRRORS, row)) continue;
		char text[112];
		QuestVehicleMirrors::MenuRow(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 145+row*33, 2, row == *CurrentMenuSelection(), true);
	}
	DrawVrMenuText(QuestVehicleMirrors::Status(), VR_MENU_WIDTH/2, 640, 2, 240, 178, 48);
}

void
DrawQuestSpeedometerPage(void)
{
	BeginFullVrMenuPage("VEHICLE SPEEDOMETER");
	for(int row=0; row<QuestSpeedometer::MenuRows; ++row) {
		if(!IsMenuItemVisible(VR_MENU_PAGE_SPEEDOMETER, row)) continue;
		char text[112]; QuestSpeedometer::MenuRow(row,text,sizeof(text));
		DrawFullVrMenuRow(text,158+row*36,2,row==*CurrentMenuSelection(),true);
	}
	DrawVrMenuText(QuestSpeedometer::Status(),VR_MENU_WIDTH/2,640,2,240,178,48);
	DrawVrMenuText("PLACEMENT SAVES PER MODEL / MODELSET - BOTH STYLES SHARE IT",VR_MENU_WIDTH/2,678,2,210,190,145);
}

void
DrawQuestRadioPage(void)
{
    BeginFullVrMenuPage("RADIO AND CUSTOM MUSIC");
    for(int row=0;row<QuestRadio::MenuRows;++row) {
		if(!IsMenuItemVisible(VR_MENU_PAGE_RADIO, row)) continue;
        char text[112]; QuestRadio::MenuRow(row,text,sizeof(text));
        DrawFullVrMenuRow(text,158+row*28,2,row==gVrRadioSelection,true);
    }
    DrawVrMenuText(QuestMusic::Status(),VR_MENU_WIDTH/2,626,2,110,230,170);
    DrawVrMenuText(QuestRadio::MenuStatus(),VR_MENU_WIDTH/2,654,2,240,178,48);
    DrawVrMenuText("POSITION CHANGES ARE PREVIEWS UNTIL SAVED",VR_MENU_WIDTH/2,686,2,210,190,145);
    DrawVrMenuText("LEFT STICK SELECT   L2 / R2 ADJUST   A SELECT   B BACK",VR_MENU_WIDTH/2,718,2,210,190,145);
}

void
DrawQuestPdaPage(void)
{
	BeginFullVrMenuPage("LOVEPAD 2001 SETTINGS");
	for(int row = 0; row < QuestPda::MenuRows; ++row) {
		char text[112];
		QuestPda::MenuRow(row, text, sizeof(text));
		DrawFullVrMenuRow(text, 158 + row * 40, 2, row == gVrPdaSelection, true);
	}
	DrawVrMenuText(QuestPda::MenuStatus(), VR_MENU_WIDTH / 2, 654, 2, 240, 178, 48);
}

void
DrawQuestVehicleCalibrationPage(void)
{
	char heading[128];
	snprintf(heading, sizeof(heading), "VEHICLE CONTROLS - %s",
		OculusVR::GetQuestActiveVehicleName());
	BeginFullVrMenuPage(heading,
		"VALUES ARE SAVED FOR THIS VEHICLE MODEL");
	const int valueCount =
		OculusVR::GetQuestVehicleCalibrationItemCount();
	for(int rowIndex = 0; rowIndex <= valueCount; rowIndex++){
		char row[112];
		const int item = OculusVR::GetQuestVehicleCalibrationItemForRow(rowIndex);
		const char *label = OculusVR::GetQuestVehicleCalibrationItemName(item);
		if(item == OculusVR::QUEST_VEHICLE_CAL_HAND)
			snprintf(row, sizeof(row), "%s  < %s >", label,
				gVrVehicleCalibrationHand == 0 ?
					"LEFT" : "RIGHT");
		else if(rowIndex < valueCount){
			const int value =
				OculusVR::GetQuestVehicleCalibrationValue(
					gVrVehicleCalibrationHand, item);
			if(OculusVR::IsQuestVehicleCalibrationRotation(item))
				snprintf(row, sizeof(row),
					"%s  < %+.1f DEG >", label,
					(float)value/2.0f);
			else if(OculusVR::IsQuestVehicleCalibrationWholeCentimeters(item))
				snprintf(row, sizeof(row), "%s  < %d CM >",
					label, value);
			else
				snprintf(row, sizeof(row),
					"%s  < %+.1f CM >", label,
					(float)value/2.0f);
		}else
			strcpy(row, "BACK TO VEHICLE SETTINGS");
		DrawFullVrMenuRow(row, 166+rowIndex*29, 2,
			rowIndex == gVrVehicleCalibrationSelection,
			true);
	}
	DrawVrMenuText(
		"LEFT STICK SELECT   L2 MINUS   R2 OR A PLUS   B BACK",
		VR_MENU_WIDTH/2, 718, 2, 210, 190, 145);
}


} // namespace androidgame
