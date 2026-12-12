// VR menu action handlers: HUD, HUD Notifications, Wrist Radar, Mirrors, Speedometer, Radio, PDA, Vehicle.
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
#include "ModelSets.h"
#include "VehiclePlacement.h"
#include "VrBodyIK.h"
#include "PlayerPed.h"

namespace androidgame {

bool
HandleVrMenuActionsHudVehicle(const VrMenuActionContext &ctx)
{
	const bool selectPulse = ctx.selectPulse;
	const bool increasePulse = ctx.increasePulse;
	const bool decreasePulse = ctx.decreasePulse;
	const bool positivePulse = ctx.positivePulse;
	const int repeatMagnitude = ctx.repeatMagnitude;
	const double now = ctx.now;
	(void)selectPulse; (void)increasePulse; (void)decreasePulse;
	(void)positivePulse; (void)repeatMagnitude; (void)now;

	if(gVrMenuPage == VR_MENU_PAGE_HUD &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		switch(gVrHudSelection){
		case VR_HUD_PRESET:
			// From anything custom the switch lands on immersive.
			ApplyHudPreset(
				CurrentHudPreset() == VR_HUD_PRESET_IMMERSIVE ?
					VR_HUD_PRESET_CLASSIC :
					VR_HUD_PRESET_IMMERSIVE);
			break;
		case VR_HUD_ENABLED:
			gGameplayHudEnabled = !gGameplayHudEnabled;
			SaveGameplayHud();
			break;
		case VR_HUD_HORIZONTAL_SCALE:
			gHudWidthPercent = Min(Max(
				gHudWidthPercent+direction*5, 50), 200);
			SaveVrInteger("HudWidthPercent", gHudWidthPercent);
			break;
		case VR_HUD_SCALE:
			gHudScalePercent = Min(Max(
				gHudScalePercent+direction*5, 50), 200);
			SaveVrInteger("HudScalePercent", gHudScalePercent);
			break;
		case VR_HUD_OFFSET_X:
			gHudOffsetXCm = Min(Max(
				gHudOffsetXCm+direction, -100), 100);
			SaveVrInteger("HudOffsetXCm", gHudOffsetXCm);
			break;
		case VR_HUD_OFFSET_Y:
			gHudOffsetYCm = Min(Max(
				gHudOffsetYCm+direction, -100), 100);
			SaveVrInteger("HudOffsetYCm", gHudOffsetYCm);
			break;
		case VR_HUD_PANEL:
			gVrWristPanelEdit = (gVrWristPanelEdit+
				WRIST_PANEL_COUNT+direction)%WRIST_PANEL_COUNT;
			break;
		case VR_HUD_PANEL_SHOW:
			gWristPanelOn[gVrWristPanelEdit] =
				!gWristPanelOn[gVrWristPanelEdit];
			SaveWristPanels();
			break;
		case VR_HUD_PANEL_HAND:
			gWristPanelHand[gVrWristPanelEdit] =
				gWristPanelHand[gVrWristPanelEdit] ? 0 : 1;
			SaveWristPanels();
			break;
		case VR_HUD_PANEL_SIDE:
			gWristPanelUnderside[gVrWristPanelEdit] =
				!gWristPanelUnderside[gVrWristPanelEdit];
			SaveWristPanels();
			break;
		case VR_HUD_PANEL_GAZE:
			gWristPanelGaze = !gWristPanelGaze;
			SaveWristPanels();
			break;
		case VR_HUD_PANEL_GAZE_RANGE:
			gWristPanelGazeRangeCm = clamp(
				gWristPanelGazeRangeCm+direction, 20, 200);
			SaveWristPanels();
			break;
		case VR_HUD_PANEL_CALIBRATE:
			gVrMenuPage = VR_MENU_PAGE_WRIST_RADAR;
			gVrWristRadarSelection = 0;
			break;
		case VR_HUD_WRIST_IN_VEHICLE:
			gWristPanelsInVehicle = !gWristPanelsInVehicle;
			SaveWristPanels();
			break;
		case VR_HUD_WEAPON_PANEL:
			gHudWeaponPanel = !gHudWeaponPanel;
			SaveVrInteger("HudWeaponPanel",
				gHudWeaponPanel ? 1 : 0);
			break;
		case VR_HUD_CLOCK:
			gHudClock = !gHudClock;
			SaveVrInteger("HudClock", gHudClock ? 1 : 0);
			break;
		case VR_HUD_SPEEDOMETER:
			gVrSpeedometerReturnPage = VR_MENU_PAGE_HUD;
			gVrMenuPage = VR_MENU_PAGE_SPEEDOMETER;
			break;
		case VR_HUD_NOTIFICATIONS:
			gVrMenuPage = VR_MENU_PAGE_HUD_NOTIFICATIONS;
			break;
		case VR_HUD_BACK:
			gVrMenuPage = VR_MENU_PAGE_SETTINGS;
			break;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_HUD_NOTIFICATIONS &&
	         (positivePulse || decreasePulse)){
		if(gVrHudNotificationSelection == kHudNotificationCount)
			gVrMenuPage = VR_MENU_PAGE_HUD;
		else{
			auto &notification = gHudNotifications[gVrHudNotificationSelection];
			notification.enabled = !notification.enabled;
			SaveVrInteger(notification.key, notification.enabled ? 1 : 0);
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_WRIST_RADAR &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		const int step = direction*repeatMagnitude;
		const int placementStep = direction*(gVrWristCalibrationTurbo ? 100 : 5);
		const int panel = gVrWristPanelEdit;
		const int side = gWristPanelUnderside[panel] ?
			WRIST_SIDE_INNER : WRIST_SIDE_OUTER;
		const int other = side == WRIST_SIDE_INNER ?
			WRIST_SIDE_OUTER : WRIST_SIDE_INNER;
		const int context = gVrWristContextEdit;
		const int slot = WRIST_SLOT(context, side);
		const int otherSlot = WRIST_SLOT(context, other);
		CVehicle *placementVehicle=FindPlayerVehicle();
		bool placementHandled=false;
		if(context!=WRIST_CONTEXT_DEFAULT && placementVehicle &&
		   context==ActiveWristContext() && (placementVehicle->IsCar() || placementVehicle->IsBoat())){
			const int model=placementVehicle->GetModelIndex();
			const int set=ModelSets::GetVehiclePlacementSet(model);
			const std::string prefix=VehiclePlacement::panelName(panel);
			const char *suffix=nil;float fallback=0,increment=placementStep*.1f;
			switch(gVrWristRadarSelection){
			case VR_WRIST_ACROSS:suffix="X";fallback=gWristAcross[panel][slot]*.1f;break;
			case VR_WRIST_ALONG:suffix="Y";fallback=gWristAlong[panel][slot]*.1f;break;
			case VR_WRIST_LIFT:suffix="Z";fallback=gWristLift[panel][slot]*.1f;break;
			case VR_WRIST_PITCH:suffix="Pitch";break;
			case VR_WRIST_YAW:suffix="Yaw";break;
			case VR_WRIST_ROLL:suffix="Roll";break;
			case VR_WRIST_SIZE:suffix="Size";fallback=gWristSize[panel][slot];increment=step;break;
			case VR_WRIST_RESET:{
				VehiclePlacement::Store &s=VehiclePlacement::runtime();VehiclePlacement::Pack next=s.personal;
				auto &entry=next.entries[VehiclePlacement::section(set,model)];
				const char *keys[]={"X","Y","Z","Pitch","Yaw","Roll","Size"};for(auto key:keys)entry.erase(prefix+key);
				std::string error;if(next.save(VehiclePlacement::personalPath(),error))s.personal=next;
				placementHandled=true;break;}
			}
			if(suffix){std::string key=prefix+suffix;float lo,hi;VehiclePlacement::limits(key,lo,hi);
				float value=VehiclePlacement::runtime().value(set,model,key,fallback);
				VehiclePlacement::savePersonal(set,model,key,std::max(lo,std::min(hi,value+increment)));placementHandled=true;}
		}
		// Any placement change claims the context being edited; the two
		// rows above it belong to the panel itself and do not.
		if(gVrWristRadarSelection > VR_WRIST_HAND &&
		   gVrWristRadarSelection < VR_WRIST_BACK)
			OwnWristContext(panel, context);
		if(!placementHandled) switch(gVrWristRadarSelection){
		case VR_WRIST_CONTEXT:
			gVrWristContextEdit =
				(gVrWristContextEdit+WRIST_CONTEXT_COUNT+
				 (step > 0 ? 1 : -1)) % WRIST_CONTEXT_COUNT;
			break;
		case VR_WRIST_SIDE:
			// The same setting the HUD page shows: switching it here both
			// moves the panel and picks the values being edited.
			gWristPanelUnderside[panel] = !gWristPanelUnderside[panel];
			SaveWristPanels();
			break;
		case VR_WRIST_HAND:
			gWristPanelHand[panel] = 1-gWristPanelHand[panel];
			SaveWristPanels();
			break;
		case VR_WRIST_ALONG:
			gWristAlong[panel][slot] = Min(Max(
				gWristAlong[panel][slot]+placementStep, -300), 300);
			SaveWristPanels();
			break;
		case VR_WRIST_ACROSS:
			gWristAcross[panel][slot] = Min(Max(
				gWristAcross[panel][slot]+placementStep, -300), 300);
			SaveWristPanels();
			break;
		case VR_WRIST_LIFT:
			gWristLift[panel][slot] = Min(Max(
				gWristLift[panel][slot]+placementStep, -300), 300);
			SaveWristPanels();
			break;
		case VR_WRIST_PITCH:
			gWristPitch[panel][slot] = WrapWristAngle(
				gWristPitch[panel][slot]+placementStep);
			SaveWristPanels();
			break;
		case VR_WRIST_YAW:
			gWristYaw[panel][slot] = WrapWristAngle(
				gWristYaw[panel][slot]+placementStep);
			SaveWristPanels();
			break;
		case VR_WRIST_ROLL:
			gWristRoll[panel][slot] = WrapWristAngle(
				gWristRoll[panel][slot]+placementStep);
			SaveWristPanels();
			break;
		case VR_WRIST_COLOUR_RED:
		case VR_WRIST_COLOUR_GREEN:
		case VR_WRIST_COLOUR_BLUE: {
			static const char *const key[3] = {
				"AmmoColourRed", "AmmoColourGreen",
				"AmmoColourBlue"
			};
			const int channel =
				gVrWristRadarSelection-VR_WRIST_COLOUR_RED;
			gAmmoColour[channel] = Min(Max(
				gAmmoColour[channel]+step*5, 0), 255);
			SaveVrInteger(key[channel], gAmmoColour[channel]);
			break;
		}
		case VR_WRIST_SIZE:
			gWristSize[panel][slot] = Min(Max(
				gWristSize[panel][slot]+step, 40), 250);
			SaveWristPanels();
			break;
		case VR_WRIST_COPY:
			// A starting point, not a result: the other side is
			// usually close enough to calibrate from.
			gWristAlong[panel][slot] = gWristAlong[panel][otherSlot];
			gWristAcross[panel][slot] = gWristAcross[panel][otherSlot];
			gWristLift[panel][slot] = gWristLift[panel][otherSlot];
			gWristPitch[panel][slot] = gWristPitch[panel][otherSlot];
			gWristYaw[panel][slot] = gWristYaw[panel][otherSlot];
			gWristRoll[panel][slot] = gWristRoll[panel][otherSlot];
			gWristSize[panel][slot] = gWristSize[panel][otherSlot];
			SaveWristPanels();
			break;
		case VR_WRIST_RESET: {
			// A vehicle context resets by going back to inheriting the
			// on-foot placement, which is more useful than zeroes.
			if(context != WRIST_CONTEXT_DEFAULT){
				gWristContextOwned[panel][context] = false;
				SaveWristPanels();
				break;
			}
			const WristPlacement &shipped = kWristDefault[panel][side];
			gWristAlong[panel][slot] = shipped.along;
			gWristAcross[panel][slot] = shipped.across;
			gWristLift[panel][slot] = shipped.lift;
			gWristPitch[panel][slot] = shipped.pitch;
			gWristYaw[panel][slot] = shipped.yaw;
			gWristRoll[panel][slot] = shipped.roll;
			gWristSize[panel][slot] = shipped.size;
			SaveWristPanels();
			break;
		}
		case VR_WRIST_BACK:
			gVrMenuPage = VR_MENU_PAGE_HUD;
			break;
		}
	}else if(gVrMenuPage == VR_MENU_PAGE_MIRRORS && (positivePulse || decreasePulse)){
		if(*CurrentMenuSelection() == QuestVehicleMirrors::BackRow) ReturnFromCurrentMenuPage();
		else QuestVehicleMirrors::MenuAction(*CurrentMenuSelection(), (decreasePulse ? -1 : 1)*repeatMagnitude);
	}else if(gVrMenuPage == VR_MENU_PAGE_SPEEDOMETER && (positivePulse || decreasePulse)){
		if(*CurrentMenuSelection() == QuestSpeedometer::BackRow) ReturnFromCurrentMenuPage();
		else QuestSpeedometer::MenuAction(*CurrentMenuSelection(), (decreasePulse ? -1 : 1)*repeatMagnitude);
	}else if(gVrMenuPage == VR_MENU_PAGE_RADIO && (positivePulse || decreasePulse)){
            if(gVrRadioSelection == QuestRadio::BackRow) ReturnFromCurrentMenuPage();
            else QuestRadio::MenuAction(gVrRadioSelection, (decreasePulse ? -1 : 1)*repeatMagnitude);
	}else if(gVrMenuPage == VR_MENU_PAGE_PDA && (positivePulse || decreasePulse)){
		if(gVrPdaSelection == QuestPda::BackRow) ReturnFromCurrentMenuPage();
		else QuestPda::MenuAction(gVrPdaSelection, (decreasePulse ? -1 : 1)*repeatMagnitude);
	}else if(gVrMenuPage == VR_MENU_PAGE_VEHICLE &&
	         (positivePulse || decreasePulse)){
		const int direction = decreasePulse ? -1 : 1;
		// Forward button fire also applies to the third-person fallback.
		const bool cockpitLocked =
			OculusVR::IsQuestVehicleThirdPerson() &&
			gVrVehicleSelection != VR_VEHICLE_KIND &&
			gVrVehicleSelection != VR_VEHICLE_PAGE &&
			gVrVehicleSelection != VR_VEHICLE_THIRD_PERSON &&
			gVrVehicleSelection != VR_VEHICLE_SITTING_BODY_IK &&
			gVrVehicleSelection != VR_VEHICLE_FORWARD_FIRE &&
			gVrVehicleSelection != VR_VEHICLE_BACK;
		if(!cockpitLocked)
		switch(gVrVehicleSelection){
		case VR_VEHICLE_THIRD_PERSON:
			OculusVR::ToggleQuestVehicleThirdPerson();
			break;
		case VR_VEHICLE_KIND:
			OculusVR::CycleQuestVehicleKind(direction);
			break;
		case VR_VEHICLE_DRIVING_TYPE:
			OculusVR::CycleQuestVehicleKindDrivingType(direction);
			break;
		case VR_VEHICLE_SITTING_BODY_IK:
			LoadPersistentBodyIKSettings();
			gVehicleBodyIKEnabled = !gVehicleBodyIKEnabled;
			SavePersistentBodyIKSettings();
			VrBodyIK::Reset();
			break;
		case VR_VEHICLE_FORWARD_FIRE:
			OculusVR::SetQuestVehicleForwardFireEnabled(
				!OculusVR::IsQuestVehicleForwardFireEnabled());
			break;
		case VR_VEHICLE_DEFAULT_SEAT_HEIGHT:
			OculusVR::AdjustQuestDefaultVehicleSeatHeightCm(
				direction*repeatMagnitude);
			break;
		case VR_VEHICLE_DEFAULT_SEAT_FORWARD:
			OculusVR::AdjustQuestDefaultVehicleSeatDistanceCm(
				direction*repeatMagnitude);
			break;
		case VR_VEHICLE_GLOBAL_SEAT_HEIGHT:
			if(!OculusVR::HasQuestDefaultVehicleViewOffsetTarget())
				OculusVR::AdjustQuestVehicleGlobalSeatHeightCm(
					direction*repeatMagnitude);
			break;
		case VR_VEHICLE_GLOBAL_SEAT_FORWARD:
			if(!OculusVR::HasQuestDefaultVehicleViewOffsetTarget())
				OculusVR::AdjustQuestVehicleGlobalSeatDistanceCm(
					direction*repeatMagnitude);
			break;
		case VR_VEHICLE_MODEL_SEAT_HEIGHT:
			OculusVR::AdjustQuestVehicleModelSeatHeightCm(
				direction*repeatMagnitude);
			break;
		case VR_VEHICLE_MODEL_SEAT_FORWARD:
			OculusVR::AdjustQuestVehicleModelSeatDistanceCm(
				direction*repeatMagnitude);
			break;
		case VR_VEHICLE_WINDOWS_VISIBLE:
			OculusVR::ToggleQuestCarWindowsVisible();
			break;
		case VR_VEHICLE_DAMAGED_HOOD:
			OculusVR::CycleQuestDamagedHoodMode(direction);
			break;
		case VR_VEHICLE_PAGE:
			gVrVehicleSubpage = 1-gVrVehicleSubpage;
			break;
		case VR_VEHICLE_MOTION_HAND:
			OculusVR::ToggleQuestMotionSteeringHand();
			break;
		case VR_VEHICLE_WHEEL_VISIBLE:
			OculusVR::ToggleQuestImmersiveCarWheelVisible();
			break;
		case VR_VEHICLE_MODEL_WHEEL_VISIBLE:
			OculusVR::ToggleQuestVehicleModelWheelVisibility();
			break;
		case VR_VEHICLE_WHEEL_HAND_PULL_BACK:
			OculusVR::AdjustQuestWheelHandPullBackMm(direction);
			break;
		case VR_VEHICLE_HANDLE_HIGHLIGHTS:
			OculusVR::ToggleQuestVehicleHandleHighlights();
			break;
		case VR_VEHICLE_CABIN_CONTROLS:
			OculusVR::ToggleQuestPhysicalCabinControls();
			break;
		case VR_VEHICLE_BIKE_LOCK_HORIZON:
			OculusVR::ToggleQuestBikeHorizonLock();
			break;
		case VR_VEHICLE_BIKE_THROTTLE:
			OculusVR::ToggleQuestBikeManualThrottle();
			break;
		case VR_VEHICLE_BIKE_VISUAL_LEAN:
			OculusVR::AdjustQuestBikeVisualLeanPercent(direction);
			break;
		case VR_VEHICLE_BIKE_VIEW_TILT:
			OculusVR::ToggleQuestBikeViewFollowsTilt();
			break;
		case VR_VEHICLE_BIKE_THROW_RIDER:
			OculusVR::ToggleQuestBikeRiderCanBeThrown();
			break;
		case VR_VEHICLE_SPEEDOMETER:
			gVrSpeedometerReturnPage = VR_MENU_PAGE_VEHICLE;
			gVrMenuPage = VR_MENU_PAGE_SPEEDOMETER;
			break;
		case VR_VEHICLE_MIRRORS:
			gVrMenuPage = VR_MENU_PAGE_MIRRORS;
			*CurrentMenuSelection() = 0;
			break;
		case VR_VEHICLE_CALIBRATION:
			if(OculusVR::IsQuestVehicleCalibrationAvailable()){
				gVrMenuPage =
					VR_MENU_PAGE_VEHICLE_CALIBRATION;
				gVrVehicleCalibrationSelection = 0;
				gVrVehicleCalibrationHand = 0;
				OculusVR::SetQuestVehicleCalibrationPreview(
					true);
			}
			break;
		case VR_VEHICLE_BACK:
			ReturnFromCurrentMenuPage();
			break;
		}
	}else if(gVrMenuPage ==
	         VR_MENU_PAGE_VEHICLE_CALIBRATION &&
	         (positivePulse || decreasePulse)){
		const int valueCount =
			OculusVR::GetQuestVehicleCalibrationItemCount();
		const int direction = decreasePulse ? -1 : 1;
		const int item = OculusVR::GetQuestVehicleCalibrationItemForRow(
			gVrVehicleCalibrationSelection);
		if(item == OculusVR::QUEST_VEHICLE_CAL_HAND)
			gVrVehicleCalibrationHand =
				1-gVrVehicleCalibrationHand;
		else if(gVrVehicleCalibrationSelection < valueCount)
			OculusVR::AdjustQuestVehicleCalibrationValue(
				gVrVehicleCalibrationHand,
				item,
				direction*repeatMagnitude);
		else{
			OculusVR::SetQuestVehicleCalibrationPreview(
				false);
			gVrMenuPage = VR_MENU_PAGE_VEHICLE;
		}
	} else {
		return false;
	}
	return true;
}

} // namespace androidgame
