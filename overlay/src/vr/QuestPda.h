#pragma once

namespace QuestPda {
enum { MenuRows = 19, BackRow = 18 };

bool IsActive();
bool IsHeldInHand(int hand = -1);
bool IsPointingHand(int hand);
void GetHoldHandRotationDeg(int hand, float &pitchDeg, float &yawDeg, float &rollDeg);
void GetPointHandRotationDeg(int hand, float &pitchDeg, float &yawDeg, float &rollDeg);
bool Interacting();
unsigned InteractingHands();
bool ConsumesOnFootA();
bool RayHitDistance(int hand, float &distanceOut);

void OnMenuOpened();
void OnMenuClosed();
void Update(bool blocked);
void Render();
void Shutdown();

void MenuRow(int row, char *text, int length);
void MenuAction(int row, int direction);
const char *MenuStatus();
}
