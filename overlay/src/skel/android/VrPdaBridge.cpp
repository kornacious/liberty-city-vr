// Native frontend settings and LovePad 2001 PDA bridge.
#include "common.h"
#include "VrDebugInternal.h"
#include "VrPersistentModes.h"
#include "World.h"
#include "Vehicle.h"
#include "OculusVR.h"
#include "QuestRadio.h"
#include "QuestPda.h"
#include "QuestGameSettings.h"
#include "QuestNativeSettings.h"
#include "VrComfortPresets.h"
#include "VrComfortVignette.h"
#include "VrStickResponse.h"
#include "QuestProfiler.h"
#include "SimulationReplay.h"
#include "xr_vulkan_session.h"
#include "ModelSets.h"
#include "QuestUpstate.h"
#include "QuestNeoEffects.h"
#include "VehiclePlacement.h"
#include "vulkan/rwvk.h"
#include "Frontend.h"
#include "WorldSession.h"
#include "PointLights.h"
#include "Timecycle.h"
#include "VrCheatMenu.h"
#include "Camera.h"
#include "PlayerPed.h"
#include "Timer.h"

namespace androidgame {

bool
VrCollectNativeSettings(QuestNativeSettings::Page &page)
{
	if(!gSettingsFromFrontend || !gVrMenuVisible) return false;
	NormalizeMenuSelection();
	gNativeSettingsPage = &page;
	DrawSharedSettingsPage();
	page.categories = gVrMenuPage == VR_MENU_PAGE_SETTINGS;
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) {
		page.radioStation = QuestGameSettings::RadioStation();
		page.customRadioAvailable = QuestGameSettings::CustomRadioAvailable();
	}
	gNativeSettingsPage = nil;
	return true;
}

bool
VrCollectPdaSettingsPage(QuestNativeSettings::Page &page)
{
	if(!gVrMenuVisible) return false;
	NormalizeMenuSelection();
	gNativeSettingsPage = &page;
	DrawSharedSettingsPage();
	page.categories = gVrMenuPage == VR_MENU_PAGE_SETTINGS;
	if(gVrMenuPage == VR_MENU_PAGE_AUDIO) {
		page.radioStation = QuestGameSettings::RadioStation();
		page.customRadioAvailable = QuestGameSettings::CustomRadioAvailable();
	}
	gNativeSettingsPage = nil;
	return true;
}

bool
VrIsMenuVisible(void)
{
	return gVrMenuVisible;
}

bool
VrIsMenuFromFrontend(void)
{
	return gSettingsFromFrontend;
}

bool
VrIsWelcomeFirstRunActive(void)
{
	return gVrMenuVisible && gVrMenuPage == VR_MENU_PAGE_ABOUT && gVrWelcomeFirstRun;
}

int
VrGetMenuPage(void)
{
	return gVrMenuPage;
}

void
VrSelectPdaPage(int page)
{
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION &&
	   page != VR_MENU_PAGE_VEHICLE_CALIBRATION)
		OculusVR::SetQuestVehicleCalibrationPreview(false);
	gVrMenuPage = page;
	if(gVrMenuPage == VR_MENU_PAGE_MODEL_ASSETS){
		const char *root = platform::gameDataRoot();
		gVrUpstateAvailable = !WorldSession::IsViewer() && QuestUpstate::Available(root);
		gVrUpstateRequested = gVrUpstateAvailable && QuestUpstate::Requested(root);
		gVrUpstateSaveFailed = false;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS) OpenCheatMenu();
	if(gVrMenuPage == VR_MENU_PAGE_MISSIONS) {
		gVrMissionCategory = -1;
		gVrMissionCategorySelection = 0;
		gVrMissionSelection = 0;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CALIBRATION) {
		gVrCalibrationGroup = -1;
		gVrCalibrationNotice[0] = '\0';
	}
	if(gVrMenuPage == VR_MENU_PAGE_SIMULATION) SimulationReplayMenuAction(-1, 0);
	if(gVrMenuPage == VR_MENU_PAGE_ABOUT) {
		gVrWelcomeFirstRun = false;
		gVrWelcomePending = false;
		gVrAboutDismissArmed = false;
	}
	*CurrentMenuSelection() = 0;
	NormalizeMenuSelection();
}

void
VrDispatchPdaRowAction(int visibleRowIndex, int actionMode)
{
	if(!gVrMenuVisible || visibleRowIndex < 0) return;
	const int itemCount = CurrentMenuItemCount();
	int visibleIdx = 0;
	int targetItem = -1;
	for(int item = 0; item < itemCount; ++item) {
		if(!IsMenuItemVisible(gVrMenuPage, item)) continue;
		if(visibleIdx == visibleRowIndex) {
			targetItem = item;
			break;
		}
		++visibleIdx;
	}
	if(targetItem < 0) return;
	*CurrentMenuSelection() = targetItem;
	gPdaPendingAction = true;
	gPdaPendingMode = actionMode;
}

bool
VrPdaNavigateBack(void)
{
	if(!gVrMenuVisible) return false;
	const int prevPage = gVrMenuPage;
	ReturnFromCurrentMenuPage();
	// In the tabbed LovePad UI, popping a nested sub-screen returns true.
	// Reaching the hidden flat root page means we're ready to return to Home.
	if(!gVrMenuVisible || gVrMenuPage == VR_MENU_PAGE_SETTINGS) {
		gVrMenuVisible = true;
		gVrMenuPage = prevPage;
		NormalizeMenuSelection();
		return false;
	}
	NormalizeMenuSelection();
	return true;
}

bool
VrPdaCyclePage(int direction)
{
	if(!gVrMenuVisible || direction == 0) return false;
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   (gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR ||
	    gVrCheatCategory == VrCheatMenu::PLAYER_MODEL_SELECTOR)) {
		const bool ok = CycleQuestCheatMenuSelection(direction);
		NormalizeMenuSelection();
		return ok;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE) {
		gVrVehicleSubpage = 1 - gVrVehicleSubpage;
		*CurrentMenuSelection() = 0;
		NormalizeMenuSelection();
		return true;
	}
	return false;
}

bool
VrPdaCanCyclePage(int *curPageOut, int *totalPagesOut)
{
	if(!gVrMenuVisible) return false;
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   gVrCheatCategory == VrCheatMenu::VEHICLE_SELECTOR) {
		const int total = SpawnVehiclePageCount();
		if(curPageOut) *curPageOut = gVrSpawnVehiclePage + 1;
		if(totalPagesOut) *totalPagesOut = total;
		return total > 1;
	}
	if(gVrMenuPage == VR_MENU_PAGE_CHEATS &&
	   gVrCheatCategory == VrCheatMenu::PLAYER_MODEL_SELECTOR) {
		const int total = PlayerModelPageCount();
		if(curPageOut) *curPageOut = gVrPlayerModelPage + 1;
		if(totalPagesOut) *totalPagesOut = total;
		return total > 1;
	}
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE) {
		if(curPageOut) *curPageOut = gVrVehicleSubpage + 1;
		if(totalPagesOut) *totalPagesOut = 2;
		return true;
	}
	return false;
}

void
VrOpenPdaMenu(void)
{
	if(FrontEndMenuManager.m_bMenuActive || FrontEndMenuManager.m_bGameNotLoaded) return;
	if(!gVrMenuVisible) {
		gVrMenuVisible = true;
		OculusVR::InvalidateQuestWeaponLaserOverrides();
		if(gVrMenuPage == VR_MENU_PAGE_SETTINGS)
			gVrMenuPage = VR_MENU_PAGE_GRAPHICS;
		*CurrentMenuSelection() = 0;
		NormalizeMenuSelection();
	}
}

void
VrClosePdaMenu(void)
{
	if(gVrMenuPage == VR_MENU_PAGE_VEHICLE_CALIBRATION)
		OculusVR::SetQuestVehicleCalibrationPreview(false);
	QuestRadio::CloseEditor();
	gVrMenuVisible = false;
	gPdaPendingAction = false;
	gPdaPendingMode = 0;
}


} // namespace androidgame
