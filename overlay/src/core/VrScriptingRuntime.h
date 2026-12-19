#pragma once
#ifndef LIBERTYVR_VR_SCRIPTING_RUNTIME_H
#define LIBERTYVR_VR_SCRIPTING_RUNTIME_H

#include <cstdint>

class CRunningScript;

namespace VrScripting {

// Lifecycle hooks called from CTheScripts / CGame (main game thread only).
void OnGameInit();
void OnGameTick();
void OnSaveLoaded();
void OnGameShutdown();

// Called inside CRunningScript::ProcessOneCommand() when CTheScripts::ActiveScriptBase != nullptr.
// Returns >= 0 if the opcode was handled (0 = continue executing commands this tick,
// 1 = yield script until next tick/wait), or -1 to fall through to stock GTA III opcodes.
int8_t HandleCleoOpcode(CRunningScript *script, int32_t opcode);

// Shared CLEO global variable bank (0..1023), also exposed to Lua as cleo.getVar/setVar.
int32_t GetCleoVar(int index);
void SetCleoVar(int index, int32_t value);

// Diagnostics / status for UI & tests.
int ActiveCleoScriptCount();
int ActiveLuaScriptCount();

// Deterministic manifest hash of loaded CLEO/Lua scripts (0 when vanilla / none loaded).
uint32_t GetLoadedScriptManifestHash();

// Safe multiplayer event dispatch to authorized Lua lcvr.net.onEvent callbacks.
void NotifyMultiplayerEvent(const char *eventName, int arg0 = 0, int arg1 = 0);

} // namespace VrScripting

#endif // LIBERTYVR_VR_SCRIPTING_RUNTIME_H
