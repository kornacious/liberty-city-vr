#pragma once

#include <atomic>
#include <cstring>

// Missionless multiplayer hook: when active, story/mission script threads yield
// cleanly before executing opcodes so single-player main.scm cannot trigger
// cutscenes, fades, or mission state corruption during multiplayer sessions.
inline std::atomic<bool> &QuestMultiplayerMissionlessFlag()
{
	static std::atomic<bool> flag{ false };
	return flag;
}

inline void QuestSetMultiplayerMissionless(bool enabled)
{
	QuestMultiplayerMissionlessFlag().store(enabled, std::memory_order_relaxed);
}

inline bool QuestIsMultiplayerMissionless()
{
	return QuestMultiplayerMissionlessFlag().load(std::memory_order_relaxed);
}

// The retail ambient "camera" thread only stages Belleville Park's bathroom:
// fixed hallway views, fades, control freezes and entrance/exit repositioning.
// Yield before each opcode so both newly named and restored threads stay inert.
// The ambient thread is launched with m_bIsMissionScript set in retail saves.
// That flag describes its launch mechanism, not ownership by a story mission.
// Keep the thread/save layout and actual mission-flagged scripts unchanged.
inline bool QuestSkipAmbientCameraScript(const char *name, bool missionScript,
    bool missionFlag)
{
    (void)missionScript;
    if(QuestIsMultiplayerMissionless())
        return true;
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
    return !missionFlag && std::strncmp(name, "camera", 8) == 0;
#else
    return false;
#endif
}

// Ammu-Nation threads also create the shopkeeper and maintain shop state.
// Run those threads normally, but keep their fixed overview and fades out of VR.
inline bool QuestKeepShopPlayerCamera(const char *name, bool missionFlag)
{
#if defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP))
    return !missionFlag && (std::strncmp(name, "i_ammu", 8) == 0 ||
        std::strncmp(name, "c_ammu", 8) == 0);
#else
    return false;
#endif
}
