#pragma once
class CControllerState;
namespace QuestRadio {
enum { MenuRows=15, BackRow=14, FirstPlacementRow=2, LastPlacementRow=8 };
bool Update(bool blocked); // true for a short X release, preserving station tap
void SetBlockedHands(unsigned hands); // hands currently claimed by higher-priority 3D UI
bool Interacting();
unsigned InteractingHands(); // dashboard ownership; excludes hands gripping the wheel
bool IsPointingHand(int hand);
bool TouchEnabled();
bool RayHitDistance(int hand, float &distanceOut);
void SuppressDriving(CControllerState *state);
void Render();
void Shutdown();
void MenuRow(int row,char *text,int length);
void MenuAction(int row,int direction);
void CloseEditor();
const char *MenuStatus();
}
