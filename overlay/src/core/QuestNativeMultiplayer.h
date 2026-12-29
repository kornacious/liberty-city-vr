#pragma once
#ifndef LIBERTYVR_QUEST_NATIVE_MULTIPLAYER_H
#define LIBERTYVR_QUEST_NATIVE_MULTIPLAYER_H

namespace androidgame {

void VrOpenNativeMultiplayer(bool fromMainMenu);
void VrCloseNativeMultiplayer();
bool VrIsNativeMultiplayerOpen();
void VrDrawNativeMultiplayer();
// Desktop keyboard / gamepad frontend input handler (called from CMenuManager::Process).
void VrProcessNativeMultiplayerFrontend();
// VR controller input handler (called from VrDebugUpdate -> ServiceFrontendMultiplayer).
void VrHandleNativeMultiplayerVrInput(bool navUp, bool navDown,
                                      bool adjustLeft, bool adjustRight,
                                      bool tabPrev, bool tabNext,
                                      bool selectPulse, bool backPulse);

} // namespace androidgame

#endif // LIBERTYVR_QUEST_NATIVE_MULTIPLAYER_H
