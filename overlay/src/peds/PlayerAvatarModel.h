#pragma once

#include "PlayerAvatarCatalog.h"
#include <cstdint>

class CPlayerPed;

namespace PlayerAvatarModel {

// Registers WorldSession save/load hooks so cosmetic model overrides NEVER persist into
// GTA III save files and loaded saves always start back as Claude (MI_PLAYER).
void InitializeHooks();

// Singleplayer / Free-Roam cosmetic model selection (0 = Claude default).
// Purely cosmetic: does not set CPad::bMissionCheatUsed or block saving.
uint16_t GetCosmeticAvatarId();
bool SetCosmeticAvatarId(uint16_t avatarId);
uint16_t CycleCosmeticAvatar(int direction);
const char *GetActiveDisplayName();

// Multiplayer team/role mode enforcement (e.g. Cops 'n' Crooks Cop/SWAT/Mafia/Salvatore,
// Red Diablos vs Blue Triads). Overrides cosmeticAvatarId while active without erasing it.
void SetModeForcedModel(int32_t modelIndex, const char *specialName = nullptr);
void ClearModeForcedModel();
bool HasModeForcedModel();

// Resolves a roster avatarId into a loaded GTA III modelIndex (including special characters
// via extraObjectsDir when allowSpecialSlots is true). Returns MI_PLAYER if unavailable.
int32_t ResolveAndLoadModelForAvatarId(uint16_t avatarId, bool allowSpecialSlots,
                                       uint8_t preferredSpecialSlot = 3u);

// Returns true if the avatar entry's model exists in the active game data (always true for
// standard MI_* peds; checks extraObjectsDir for story special characters).
bool IsAvatarAvailable(uint16_t avatarId);

// Per-frame tick (called from VrScripting::OnGameTick in both SP and MP).
// Applies or restores FindPlayerPed()'s model safely outside cutscenes/saves/death.
void Tick(bool multiplayerActive);

// Called by WorldSession::ScopedSaveAvatarGuard around GenericSave() and on GenericLoad().
void BeginSaveRestoreClaude();
void EndSaveRestoreClaude();
void OnAfterGameLoad();

// Resets all session model state on hard SP <-> MP reload / shutdown.
void ResetForWorldReload(bool preserveCosmeticChoice);

// Resolves live VR hand appearance for FindPlayerPed()'s actual current model.
PlayerAvatar::VrHandAppearance GetActiveLocalHandAppearance();

} // namespace PlayerAvatarModel
