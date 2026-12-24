#pragma once

class CVector;

namespace androidgame {
struct PadInput;
}

namespace QuestPda {
enum { MenuRows = 21, BackRow = 20 };

bool IsActive();
bool IsHeldInHand(int hand = -1);
bool IsPointingHand(int hand);
void GetHoldHandRotationDeg(int hand, float &pitchDeg, float &yawDeg, float &rollDeg);
void GetPointHandRotationDeg(int hand, float &pitchDeg, float &yawDeg, float &rollDeg);
bool Interacting();
unsigned InteractingHands();
bool ConsumesOnFootA();
bool ConsumesHandheldCameraControls(int hand = -1);
bool RayHitDistance(int hand, float &distanceOut);

bool IsLockModeActive();
bool IsInSettingsApp();
bool HasModalDialog();
bool IsCameraAppActive();
bool HasPendingGameTransition();
bool ConsumePendingGameTransition(bool &isLoadOut, int &slotOut);
void OpenApp(int appId);
bool ApplyFingerCollision(int hand, CVector &handPos, const CVector &rawTipPos);
void UpdateLockedInput(const androidgame::PadInput &in, double now,
                       bool &allowSettingsFallbackOut, bool &settingsHomeReturnOut);
void SyncSettingsSelection(int visibleRowIndex);

void OnMenuOpened();
void OnMenuClosed();
void ForceCloseAll();
void Update(bool blocked);
void Render();
void Shutdown();

void MenuRow(int row, char *text, int length);
void MenuAction(int row, int direction);
const char *MenuStatus();
}
