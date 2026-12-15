#pragma once
#ifndef LIBERTYVR_VR_CONTROLLER_PROFILES_H
#define LIBERTYVR_VR_CONTROLLER_PROFILES_H

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace VrControllerProfiles {

// Supported VR controller hardware families.
// Order matches ControllerSelectionMode (selectionMode - 1 == ControllerType).
enum ControllerType
{
	CONTROLLER_QUEST_TOUCH     = 0,
	CONTROLLER_VALVE_INDEX     = 1,
	CONTROLLER_PICO_4          = 2,
	CONTROLLER_QUEST_TOUCH_PRO = 3,
	CONTROLLER_VIVE_FOCUS3     = 4,
	CONTROLLER_WMR             = 5,
	CONTROLLER_VIVE_WAND       = 6,
	CONTROLLER_PSVR2_SENSE     = 7,
	CONTROLLER_COUNT           = 8
};

// User preference for active controller selection.
enum ControllerSelectionMode
{
	CONTROLLER_SELECT_AUTO            = 0,
	CONTROLLER_SELECT_QUEST_TOUCH     = 1,
	CONTROLLER_SELECT_VALVE_INDEX     = 2,
	CONTROLLER_SELECT_PICO_4          = 3,
	CONTROLLER_SELECT_QUEST_TOUCH_PRO = 4,
	CONTROLLER_SELECT_VIVE_FOCUS3     = 5,
	CONTROLLER_SELECT_WMR             = 6,
	CONTROLLER_SELECT_VIVE_WAND       = 7,
	CONTROLLER_SELECT_PSVR2_SENSE     = 8,
	CONTROLLER_SELECT_COUNT           = 9
};

// Physical hardware inputs across supported controllers.
// Indices 0..9 intentionally match legacy androidgame::eVrPadSource.
enum InputSource
{
	INPUT_RIGHT_FACE_PRIMARY   = 0, // Quest/Pico: A, Index: Right A
	INPUT_RIGHT_FACE_SECONDARY = 1, // Quest/Pico: B, Index: Right B
	INPUT_LEFT_FACE_PRIMARY    = 2, // Quest/Pico: X, Index: Left A
	INPUT_LEFT_FACE_SECONDARY  = 3, // Quest/Pico: Y, Index: Left B
	INPUT_LEFT_TRIGGER         = 4,
	INPUT_RIGHT_TRIGGER        = 5,
	INPUT_LEFT_GRIP            = 6,
	INPUT_RIGHT_GRIP           = 7,
	INPUT_LEFT_STICK_CLICK     = 8,
	INPUT_RIGHT_STICK_CLICK    = 9,
	INPUT_LEFT_TRACKPAD_CLICK  = 10, // Valve Index Left Trackpad
	INPUT_RIGHT_TRACKPAD_CLICK = 11, // Valve Index Right Trackpad
	INPUT_LEFT_MENU            = 12, // Quest / Pico Left Menu button
	INPUT_SOURCE_COUNT         = 13
};

// Semantic game/system actions assignable to physical inputs.
// Indices 0..10 intentionally match legacy androidgame::eVrPadTarget.
enum ActionTarget
{
	ACTION_NONE        = 0,
	ACTION_SQUARE      = 1,
	ACTION_CROSS       = 2,
	ACTION_CIRCLE      = 3,
	ACTION_TRIANGLE    = 4,
	ACTION_L1          = 5,
	ACTION_R1          = 6,
	ACTION_L2          = 7,
	ACTION_R2          = 8,
	ACTION_L3          = 9,
	ACTION_R3          = 10,
	ACTION_PAUSE_MENU  = 11,
	ACTION_TARGET_COUNT = 12
};

// Semantic gameplay actions decoupled from legacy PS2 button labels.
// Shared across OpenXR action sets, desktop input routing, and profile UI.
enum SemanticAction
{
	SEMANTIC_NONE               = 0,
	SEMANTIC_FIRE               = 1,
	SEMANTIC_RELOAD             = 2,
	SEMANTIC_HOLSTER_GRAB       = 3,
	SEMANTIC_FOREGRIP           = 4,
	SEMANTIC_PDA_TOGGLE         = 5,
	SEMANTIC_ENTER_EXIT_VEHICLE = 6,
	SEMANTIC_ACCELERATE         = 7,
	SEMANTIC_BRAKE              = 8,
	SEMANTIC_HANDBRAKE          = 9,
	SEMANTIC_HORN               = 10,
	SEMANTIC_TURRET_FIRE        = 11,
	SEMANTIC_JUMP               = 12,
	SEMANTIC_SPRINT             = 13,
	SEMANTIC_TARGET             = 14,
	SEMANTIC_PREV_WEAPON        = 15,
	SEMANTIC_NEXT_WEAPON        = 16,
	SEMANTIC_LOOK_BEHIND        = 17,
	SEMANTIC_PAUSE_MENU         = 18,
	SEMANTIC_ACTION_COUNT       = 19
};

inline ActionTarget SemanticActionToPadTarget(SemanticAction semantic, bool inVehicle)
{
	switch(semantic){
	case SEMANTIC_FIRE:               return ACTION_CIRCLE;
	case SEMANTIC_RELOAD:             return ACTION_L2;
	case SEMANTIC_HOLSTER_GRAB:       return ACTION_L1;
	case SEMANTIC_FOREGRIP:           return ACTION_R1;
	case SEMANTIC_PDA_TOGGLE:         return ACTION_L1;
	case SEMANTIC_ENTER_EXIT_VEHICLE: return ACTION_TRIANGLE;
	case SEMANTIC_ACCELERATE:         return ACTION_CROSS;
	case SEMANTIC_BRAKE:              return ACTION_SQUARE;
	case SEMANTIC_HANDBRAKE:          return ACTION_R1;
	case SEMANTIC_HORN:               return ACTION_L3;
	case SEMANTIC_TURRET_FIRE:        return ACTION_CIRCLE;
	case SEMANTIC_JUMP:               return inVehicle ? ACTION_SQUARE : ACTION_SQUARE;
	case SEMANTIC_SPRINT:             return ACTION_CROSS;
	case SEMANTIC_TARGET:             return ACTION_R1;
	case SEMANTIC_PREV_WEAPON:        return ACTION_L2;
	case SEMANTIC_NEXT_WEAPON:        return ACTION_R2;
	case SEMANTIC_LOOK_BEHIND:        return ACTION_R3;
	case SEMANTIC_PAUSE_MENU:         return ACTION_PAUSE_MENU;
	default:                          return ACTION_NONE;
	}
}

inline SemanticAction PadTargetToSemanticAction(int target, bool inVehicle)
{
	switch(target){
	case ACTION_SQUARE:     return inVehicle ? SEMANTIC_BRAKE : SEMANTIC_JUMP;
	case ACTION_CROSS:      return inVehicle ? SEMANTIC_ACCELERATE : SEMANTIC_SPRINT;
	case ACTION_CIRCLE:     return inVehicle ? SEMANTIC_TURRET_FIRE : SEMANTIC_FIRE;
	case ACTION_TRIANGLE:   return SEMANTIC_ENTER_EXIT_VEHICLE;
	case ACTION_L1:         return inVehicle ? SEMANTIC_PDA_TOGGLE : SEMANTIC_HOLSTER_GRAB;
	case ACTION_R1:         return inVehicle ? SEMANTIC_HANDBRAKE : SEMANTIC_TARGET;
	case ACTION_L2:         return SEMANTIC_PREV_WEAPON;
	case ACTION_R2:         return SEMANTIC_NEXT_WEAPON;
	case ACTION_L3:         return SEMANTIC_HORN;
	case ACTION_R3:         return SEMANTIC_LOOK_BEHIND;
	case ACTION_PAUSE_MENU: return SEMANTIC_PAUSE_MENU;
	default:                return SEMANTIC_NONE;
	}
}

inline constexpr int kMaxUserProfilesPerController = 8;

inline constexpr uint32_t InputBit(int source)
{
	return (source >= 0 && source < 32) ? (1u << source) : 0u;
}

struct ControllerDescriptor
{
	ControllerType type;
	const char *id;
	const char *displayName;
	const char *shortName;
	uint32_t supportedInputMask;
	uint32_t remappableInputMask;
	const char *inputLabels[INPUT_SOURCE_COUNT];
	const char *shortInputLabels[INPUT_SOURCE_COUNT];
	bool supportsGripForce;
	float gripPosePitchOffsetDeg;
};

struct InputProfile
{
	std::string id;
	std::string name;
	bool isDefault = false;
	int bindings[INPUT_SOURCE_COUNT] = {};
	int vehicleBindings[INPUT_SOURCE_COUNT] = {};
	bool hasCustomVehicleBindings = false;
	bool stickLookBehind = false;
	bool stickCrouch = false;
	bool gripForceGate = false;
	int gripThresholdPercent = 55;
	int trackpadForceThresholdPercent = 50;
};

inline int GetEffectiveBinding(const InputProfile &profile, int source, bool inVehicle)
{
	if(source < 0 || source >= INPUT_SOURCE_COUNT)
		return ACTION_NONE;
	if(inVehicle && profile.hasCustomVehicleBindings)
		return profile.vehicleBindings[source];
	return profile.bindings[source];
}

inline ControllerType ClampControllerType(int raw)
{
	if(raw < 0 || raw >= CONTROLLER_COUNT)
		return CONTROLLER_QUEST_TOUCH;
	return static_cast<ControllerType>(raw);
}

inline ControllerSelectionMode ClampSelectionMode(int raw)
{
	if(raw < 0 || raw >= CONTROLLER_SELECT_COUNT)
		return CONTROLLER_SELECT_AUTO;
	return static_cast<ControllerSelectionMode>(raw);
}

inline const ControllerDescriptor &GetControllerDescriptor(ControllerType type)
{
	static constexpr uint32_t kCommonHandsMask =
		InputBit(INPUT_RIGHT_FACE_PRIMARY) |
		InputBit(INPUT_RIGHT_FACE_SECONDARY) |
		InputBit(INPUT_LEFT_FACE_PRIMARY) |
		InputBit(INPUT_LEFT_FACE_SECONDARY) |
		InputBit(INPUT_LEFT_TRIGGER) |
		InputBit(INPUT_RIGHT_TRIGGER) |
		InputBit(INPUT_LEFT_GRIP) |
		InputBit(INPUT_RIGHT_GRIP) |
		InputBit(INPUT_LEFT_STICK_CLICK) |
		InputBit(INPUT_RIGHT_STICK_CLICK);

	// Triggers are now remappable alongside all other supported inputs.
	static constexpr uint32_t kQuestSupported = kCommonHandsMask | InputBit(INPUT_LEFT_MENU);
	static constexpr uint32_t kQuestRemappable = kQuestSupported;

	static constexpr uint32_t kIndexSupported =
		kCommonHandsMask |
		InputBit(INPUT_LEFT_TRACKPAD_CLICK) |
		InputBit(INPUT_RIGHT_TRACKPAD_CLICK);
	static constexpr uint32_t kIndexRemappable = kIndexSupported;

	static constexpr uint32_t kWmrSupported =
		kCommonHandsMask | InputBit(INPUT_LEFT_MENU) |
		InputBit(INPUT_LEFT_TRACKPAD_CLICK) | InputBit(INPUT_RIGHT_TRACKPAD_CLICK);
	static constexpr uint32_t kWmrRemappable = kWmrSupported;

	static constexpr uint32_t kViveWandSupported =
		InputBit(INPUT_RIGHT_FACE_SECONDARY) |
		InputBit(INPUT_LEFT_TRIGGER) |
		InputBit(INPUT_RIGHT_TRIGGER) |
		InputBit(INPUT_LEFT_GRIP) |
		InputBit(INPUT_RIGHT_GRIP) |
		InputBit(INPUT_LEFT_STICK_CLICK) |
		InputBit(INPUT_RIGHT_STICK_CLICK) |
		InputBit(INPUT_LEFT_MENU);
	static constexpr uint32_t kViveWandRemappable = kViveWandSupported;

	static const ControllerDescriptor kDescriptors[CONTROLLER_COUNT] = {
		// CONTROLLER_QUEST_TOUCH
		{
			CONTROLLER_QUEST_TOUCH,
			"quest_touch",
			"QUEST 2 / 3",
			"QUEST",
			kQuestSupported,
			kQuestRemappable,
			{
				"A BUTTON",
				"B BUTTON",
				"X BUTTON",
				"Y BUTTON",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT STICK CLICK",
				"RIGHT STICK CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"MENU BUTTON",
			},
			{ "A", "B", "X", "Y", "LT", "RT", "LG", "RG", "L3", "R3", "L-PAD", "R-PAD", "MENU" },
			false,
			0.0f
		},
		// CONTROLLER_VALVE_INDEX
		{
			CONTROLLER_VALVE_INDEX,
			"valve_index",
			"VALVE INDEX",
			"INDEX",
			kIndexSupported,
			kIndexRemappable,
			{
				"RIGHT A",
				"RIGHT B",
				"LEFT A",
				"LEFT B",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT STICK CLICK",
				"RIGHT STICK CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"MENU BUTTON",
			},
			{ "R-A", "R-B", "L-A", "L-B", "LT", "RT", "LG", "RG", "L3", "R3", "L-PAD", "R-PAD", "MENU" },
			true,
			0.0f
		},
		// CONTROLLER_PICO_4
		{
			CONTROLLER_PICO_4,
			"pico_4",
			"PICO 4 / 4 PRO",
			"PICO 4",
			kQuestSupported,
			kQuestRemappable,
			{
				"A BUTTON",
				"B BUTTON",
				"X BUTTON",
				"Y BUTTON",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT STICK CLICK",
				"RIGHT STICK CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"MENU BUTTON",
			},
			{ "A", "B", "X", "Y", "LT", "RT", "LG", "RG", "L3", "R3", "L-PAD", "R-PAD", "MENU" },
			false,
			0.0f
		},
		// CONTROLLER_QUEST_TOUCH_PRO
		{
			CONTROLLER_QUEST_TOUCH_PRO,
			"quest_touch_pro",
			"QUEST TOUCH PRO",
			"TOUCH PRO",
			kQuestSupported,
			kQuestRemappable,
			{
				"A BUTTON",
				"B BUTTON",
				"X BUTTON",
				"Y BUTTON",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT STICK CLICK",
				"RIGHT STICK CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"MENU BUTTON",
			},
			{ "A", "B", "X", "Y", "LT", "RT", "LG", "RG", "L3", "R3", "L-PAD", "R-PAD", "MENU" },
			false,
			0.0f
		},
		// CONTROLLER_VIVE_FOCUS3
		{
			CONTROLLER_VIVE_FOCUS3,
			"vive_focus3",
			"VIVE FOCUS 3 / XR",
			"FOCUS 3",
			kQuestSupported,
			kQuestRemappable,
			{
				"A BUTTON",
				"B BUTTON",
				"X BUTTON",
				"Y BUTTON",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT STICK CLICK",
				"RIGHT STICK CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"MENU BUTTON",
			},
			{ "A", "B", "X", "Y", "LT", "RT", "LG", "RG", "L3", "R3", "L-PAD", "R-PAD", "MENU" },
			false,
			0.0f
		},
		// CONTROLLER_WMR
		{
			CONTROLLER_WMR,
			"wmr_g2",
			"WMR / HP REVERB G2",
			"WMR / G2",
			kWmrSupported,
			kWmrRemappable,
			{
				"A / R-PAD CLICK",
				"B / R-MENU",
				"X / L-PAD CLICK",
				"Y BUTTON",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT STICK CLICK",
				"RIGHT STICK CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"LEFT MENU",
			},
			{ "A/RP", "B/RM", "X/LP", "Y", "LT", "RT", "LG", "RG", "L3", "R3", "L-PAD", "R-PAD", "MENU" },
			false,
			0.0f
		},
		// CONTROLLER_VIVE_WAND
		{
			CONTROLLER_VIVE_WAND,
			"vive_wand",
			"HTC VIVE WAND",
			"VIVE WAND",
			kViveWandSupported,
			kViveWandRemappable,
			{
				"RIGHT PAD CLICK",
				"RIGHT MENU",
				"LEFT PAD CLICK",
				"LEFT AUX",
				"LEFT TRIGGER",
				"RIGHT TRIGGER",
				"LEFT GRIP",
				"RIGHT GRIP",
				"LEFT TRACKPAD CLICK",
				"RIGHT TRACKPAD CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"LEFT MENU",
			},
			{ "R-PAD", "R-MNU", "L-PAD", "L-AUX", "LT", "RT", "LG", "RG", "L-CLK", "R-CLK", "L-PAD", "R-PAD", "MENU" },
			false,
			0.0f
		},
		// CONTROLLER_PSVR2_SENSE (PlayStation VR2 Sense controllers via PC adapter / OpenXR)
		{
			CONTROLLER_PSVR2_SENSE,
			"psvr2_sense",
			"PSVR2 SENSE",
			"PSVR2",
			kQuestSupported,
			kQuestRemappable,
			{
				"CROSS BUTTON",
				"CIRCLE BUTTON",
				"SQUARE BUTTON",
				"TRIANGLE BUTTON",
				"L2 TRIGGER",
				"R2 TRIGGER",
				"L1 GRIP",
				"R1 GRIP",
				"L3 CLICK",
				"R3 CLICK",
				"LEFT TRACKPAD",
				"RIGHT TRACKPAD",
				"CREATE BUTTON",
			},
			{ "X", "O", "SQ", "TRI", "L2", "R2", "L1", "R1", "L3", "R3", "L-PAD", "R-PAD", "CREATE" },
			false,
			0.0f
		}
	};
	return kDescriptors[ClampControllerType(type)];
}

inline bool IsInputSupported(ControllerType type, int source)
{
	if(source < 0 || source >= INPUT_SOURCE_COUNT)
		return false;
	return (GetControllerDescriptor(type).supportedInputMask & InputBit(source)) != 0;
}

inline bool IsInputRemappable(ControllerType type, int source)
{
	if(source < 0 || source >= INPUT_SOURCE_COUNT)
		return false;
	return (GetControllerDescriptor(type).remappableInputMask & InputBit(source)) != 0;
}

inline const char *InputLabel(ControllerType type, int source)
{
	if(source < 0 || source >= INPUT_SOURCE_COUNT)
		return "UNKNOWN";
	return GetControllerDescriptor(type).inputLabels[source];
}

inline const char *InputShortLabel(ControllerType type, int source)
{
	if(source < 0 || source >= INPUT_SOURCE_COUNT)
		return "?";
	return GetControllerDescriptor(type).shortInputLabels[source];
}

inline const char *ActionTargetName(int target)
{
	switch(target){
	case ACTION_SQUARE:     return "JUMP [SQUARE]";
	case ACTION_CROSS:      return "SPRINT [CROSS]";
	case ACTION_CIRCLE:     return "ATTACK [CIRCLE]";
	case ACTION_TRIANGLE:   return "ENTER / EXIT [TRIANGLE]";
	case ACTION_L1:         return "PICK UP / RADIO [L1]";
	case ACTION_R1:         return "TARGET [R1]";
	case ACTION_L2:         return "PREVIOUS WEAPON [L2]";
	case ACTION_R2:         return "NEXT WEAPON [R2]";
	case ACTION_L3:         return "HORN / CROUCH [L3]";
	case ACTION_R3:         return "LOOK BEHIND [R3]";
	case ACTION_PAUSE_MENU: return "PAUSE / MENU";
	default:                return "UNUSED";
	}
}

inline const char *ActionTargetShortName(int target)
{
	switch(target){
	case ACTION_SQUARE:     return "JUMP";
	case ACTION_CROSS:      return "SPRINT";
	case ACTION_CIRCLE:     return "ATTACK";
	case ACTION_TRIANGLE:   return "ENTER/EXIT";
	case ACTION_L1:         return "PICKUP/L1";
	case ACTION_R1:         return "TARGET/R1";
	case ACTION_L2:         return "PREV WPN";
	case ACTION_R2:         return "NEXT WPN";
	case ACTION_L3:         return "HORN/CROUCH";
	case ACTION_R3:         return "LOOK BACK";
	case ACTION_PAUSE_MENU: return "PAUSE/MENU";
	default:                return "UNUSED";
	}
}

namespace detail {

inline std::string ToLowerAscii(const char *raw)
{
	std::string out;
	if(!raw) return out;
	out.reserve(std::strlen(raw));
	for(const char *p = raw; *p; ++p)
		out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(*p))));
	return out;
}

inline std::string TrimAscii(const std::string &in)
{
	size_t first = 0;
	while(first < in.size() &&
	      (in[first] == ' ' || in[first] == '\t' || in[first] == '\r' || in[first] == '\n'))
		++first;
	size_t last = in.size();
	while(last > first &&
	      (in[last - 1] == ' ' || in[last - 1] == '\t' || in[last - 1] == '\r' || in[last - 1] == '\n'))
		--last;
	return in.substr(first, last - first);
}

inline int ClampInt(int v, int lo, int hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

inline float ClampFloat(float v, float lo, float hi)
{
	return v < lo ? lo : (v > hi ? hi : v);
}

inline int ParseIntSafe(const std::string &s, int fallback)
{
	if(s.empty()) return fallback;
	char *end = nullptr;
	const long v = std::strtol(s.c_str(), &end, 10);
	if(end == s.c_str()) return fallback;
	return static_cast<int>(v);
}

inline const char *BindingIniKey(int source)
{
	switch(source){
	case INPUT_RIGHT_FACE_PRIMARY:   return "BindRightFacePrimary";
	case INPUT_RIGHT_FACE_SECONDARY: return "BindRightFaceSecondary";
	case INPUT_LEFT_FACE_PRIMARY:    return "BindLeftFacePrimary";
	case INPUT_LEFT_FACE_SECONDARY:  return "BindLeftFaceSecondary";
	case INPUT_LEFT_TRIGGER:         return "BindLeftTrigger";
	case INPUT_RIGHT_TRIGGER:        return "BindRightTrigger";
	case INPUT_LEFT_GRIP:            return "BindLeftGrip";
	case INPUT_RIGHT_GRIP:           return "BindRightGrip";
	case INPUT_LEFT_STICK_CLICK:     return "BindLeftStickClick";
	case INPUT_RIGHT_STICK_CLICK:    return "BindRightStickClick";
	case INPUT_LEFT_TRACKPAD_CLICK:  return "BindLeftTrackpadClick";
	case INPUT_RIGHT_TRACKPAD_CLICK: return "BindRightTrackpadClick";
	case INPUT_LEFT_MENU:            return "BindLeftMenu";
	default:                         return nullptr;
	}
}

inline const char *VehicleBindingIniKey(int source)
{
	switch(source){
	case INPUT_RIGHT_FACE_PRIMARY:   return "VehBindRightFacePrimary";
	case INPUT_RIGHT_FACE_SECONDARY: return "VehBindRightFaceSecondary";
	case INPUT_LEFT_FACE_PRIMARY:    return "VehBindLeftFacePrimary";
	case INPUT_LEFT_FACE_SECONDARY:  return "VehBindLeftFaceSecondary";
	case INPUT_LEFT_TRIGGER:         return "VehBindLeftTrigger";
	case INPUT_RIGHT_TRIGGER:        return "VehBindRightTrigger";
	case INPUT_LEFT_GRIP:            return "VehBindLeftGrip";
	case INPUT_RIGHT_GRIP:           return "VehBindRightGrip";
	case INPUT_LEFT_STICK_CLICK:     return "VehBindLeftStickClick";
	case INPUT_RIGHT_STICK_CLICK:    return "VehBindRightStickClick";
	case INPUT_LEFT_TRACKPAD_CLICK:  return "VehBindLeftTrackpadClick";
	case INPUT_RIGHT_TRACKPAD_CLICK: return "VehBindRightTrackpadClick";
	case INPUT_LEFT_MENU:            return "VehBindLeftMenu";
	default:                         return nullptr;
	}
}

inline int FindControllerById(const std::string &idLower)
{
	for(int i = 0; i < CONTROLLER_COUNT; ++i){
		if(idLower == GetControllerDescriptor(static_cast<ControllerType>(i)).id)
			return i;
	}
	return -1;
}

} // namespace detail

// Maps an OpenXR interaction profile path to a ControllerType.
// Returns CONTROLLER_QUEST_TOUCH with *knownOut = false when unrecognized.
inline ControllerType DetectControllerFromPath(const char *path, bool *knownOut = nullptr)
{
	const std::string lower = detail::ToLowerAscii(path);
	if(lower.find("valve/index") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_VALVE_INDEX;
	}
	if(lower.find("bytedance/pico") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_PICO_4;
	}
	if(lower.find("facebook/touch_controller_pro") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_QUEST_TOUCH_PRO;
	}
	if(lower.find("htc/vive_focus3") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_VIVE_FOCUS3;
	}
	if(lower.find("hp/mixed_reality") != std::string::npos ||
	   lower.find("microsoft/motion_controller") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_WMR;
	}
	if(lower.find("htc/vive_controller") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_VIVE_WAND;
	}
	if(lower.find("psvr2") != std::string::npos ||
	   lower.find("playstation") != std::string::npos ||
	   lower.find("sony/sense") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_PSVR2_SENSE;
	}
	if(lower.find("oculus/touch") != std::string::npos ||
	   lower.find("meta/touch") != std::string::npos ||
	   lower.find("facebook/touch") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_QUEST_TOUCH;
	}
	if(knownOut) *knownOut = false;
	return CONTROLLER_QUEST_TOUCH;
}

// Detects controller hardware from XrSystemProperties.systemName when an OpenXR
// runtime (such as SteamVR's PlayStation VR2 PC driver) maps controllers onto a
// compatible Touch or generic interaction profile.
inline ControllerType DetectControllerFromSystemName(const char *systemName, bool *knownOut = nullptr)
{
	const std::string lower = detail::ToLowerAscii(systemName);
	if(lower.find("psvr2") != std::string::npos ||
	   lower.find("ps vr2") != std::string::npos ||
	   lower.find("playstation") != std::string::npos){
		if(knownOut) *knownOut = true;
		return CONTROLLER_PSVR2_SENSE;
	}
	if(knownOut) *knownOut = false;
	return CONTROLLER_QUEST_TOUCH;
}

// Immutable default profile factory per controller type.
// Quest & Pico preserve the shipped Liberty City VR layout exactly.
// Valve Index mirrors face buttons and uses Left Trackpad for Pause/Menu
// plus force-gated grip so resting fingers do not trigger accidental grabs.
inline InputProfile MakeDefaultProfile(ControllerType type)
{
	type = ClampControllerType(type);
	InputProfile p;
	p.id = "default";
	p.name = "DEFAULT";
	p.isDefault = true;

	p.bindings[INPUT_RIGHT_FACE_PRIMARY]   = ACTION_CROSS;
	p.bindings[INPUT_RIGHT_FACE_SECONDARY] = ACTION_CIRCLE;
	p.bindings[INPUT_LEFT_FACE_PRIMARY]    = ACTION_SQUARE;
	p.bindings[INPUT_LEFT_FACE_SECONDARY]  = ACTION_TRIANGLE;
	p.bindings[INPUT_LEFT_TRIGGER]         = ACTION_SQUARE;
	p.bindings[INPUT_RIGHT_TRIGGER]        = ACTION_CROSS;
	p.bindings[INPUT_LEFT_GRIP]            = ACTION_L1;
	p.bindings[INPUT_RIGHT_GRIP]           = ACTION_R1;
	p.bindings[INPUT_LEFT_STICK_CLICK]     = ACTION_L3;
	p.bindings[INPUT_RIGHT_STICK_CLICK]    = ACTION_R3;
	p.bindings[INPUT_LEFT_TRACKPAD_CLICK]  = ACTION_NONE;
	p.bindings[INPUT_RIGHT_TRACKPAD_CLICK] = ACTION_NONE;
	p.bindings[INPUT_LEFT_MENU]            = ACTION_PAUSE_MENU;

	p.stickLookBehind = false;
	p.stickCrouch = false;
	p.trackpadForceThresholdPercent = 50;

	if(type == CONTROLLER_VALVE_INDEX){
		p.bindings[INPUT_LEFT_TRACKPAD_CLICK]  = ACTION_PAUSE_MENU;
		p.bindings[INPUT_RIGHT_TRACKPAD_CLICK] = ACTION_NONE;
		p.bindings[INPUT_LEFT_MENU]            = ACTION_NONE;
		p.gripForceGate = true;
		p.gripThresholdPercent = 45;
	}else{
		p.gripForceGate = false;
		p.gripThresholdPercent = 55;
	}
	for(int s = 0; s < INPUT_SOURCE_COUNT; ++s)
		p.vehicleBindings[s] = p.bindings[s];
	p.hasCustomVehicleBindings = false;
	return p;
}

// Computes effective 0..1 grip engagement.
// When gripForceGate is enabled (Valve Index default), resting fingers on the
// capacitive shell (squeezeValue high, squeezeForce ~0) produce 0.0, while a
// deliberate squeeze above gripThresholdPercent ramps cleanly above 0.78.
inline float ComputeEffectiveGrip(const InputProfile &profile,
                                  float squeezeValue, float squeezeForce)
{
	const float val = detail::ClampFloat(squeezeValue, 0.0f, 1.0f);
	if(!profile.gripForceGate)
		return val;

	if(val < 0.35f)
		return 0.0f;

	const float force = detail::ClampFloat(squeezeForce, 0.0f, 1.0f);
	const float thr = detail::ClampInt(profile.gripThresholdPercent, 20, 95) / 100.0f;
	const float release = thr * 0.55f;
	if(force <= release)
		return 0.0f;

	const float fullScale = (std::max)(release + 0.12f, (std::min)(1.0f, thr + 0.12f));
	const float t = detail::ClampFloat((force - release) / (fullScale - release), 0.0f, 1.0f);
	return t;
}

// Hysteresis click evaluation for pressure-sensitive trackpads (e.g. Valve Index).
inline bool EvaluateTrackpadClick(bool wasDown, float force, int thresholdPercent)
{
	const float engage = detail::ClampInt(thresholdPercent, 20, 90) / 100.0f;
	const float release = engage * 0.65f;
	const float clamped = detail::ClampFloat(force, 0.0f, 1.0f);
	return wasDown ? (clamped >= release) : (clamped >= engage);
}

class ProfileStore
{
public:
	ProfileStore() { ResetToFactory(); }

	void ResetToFactory()
	{
		selectionMode_ = CONTROLLER_SELECT_AUTO;
		detectedController_ = CONTROLLER_QUEST_TOUCH;
		detectedKnown_ = false;
		for(int i = 0; i < CONTROLLER_COUNT; ++i){
			const ControllerType c = static_cast<ControllerType>(i);
			profiles_[i].clear();
			profiles_[i].push_back(MakeDefaultProfile(c));
			activeIndex_[i] = 0;
		}
		++revision_;
	}

	void SetDetectedController(ControllerType type, bool known)
	{
		type = ClampControllerType(type);
		if(detectedController_ == type && detectedKnown_ == known)
			return;
		detectedController_ = type;
		detectedKnown_ = known;
		++revision_;
	}

	ControllerType DetectedController() const { return detectedController_; }
	bool IsDetectedControllerKnown() const { return detectedKnown_; }
	ControllerSelectionMode SelectionMode() const { return selectionMode_; }

	void SetSelectionMode(ControllerSelectionMode mode)
	{
		mode = ClampSelectionMode(mode);
		if(selectionMode_ == mode) return;
		selectionMode_ = mode;
		++revision_;
	}

	ControllerType EffectiveController() const
	{
		if(selectionMode_ == CONTROLLER_SELECT_AUTO)
			return detectedController_;
		return ClampControllerType(static_cast<int>(selectionMode_) - 1);
	}

	int ProfileCount(ControllerType c) const
	{
		return static_cast<int>(profiles_[ClampControllerType(c)].size());
	}

	int ActiveProfileIndex(ControllerType c) const
	{
		return activeIndex_[ClampControllerType(c)];
	}

	const InputProfile &DefaultProfile(ControllerType c) const
	{
		return profiles_[ClampControllerType(c)][0];
	}

	const InputProfile &ActiveProfile(ControllerType c) const
	{
		const int ci = ClampControllerType(c);
		const int idx = detail::ClampInt(activeIndex_[ci], 0, static_cast<int>(profiles_[ci].size()) - 1);
		return profiles_[ci][idx];
	}

	const InputProfile &ProfileAt(ControllerType c, int index) const
	{
		const int ci = ClampControllerType(c);
		const int idx = detail::ClampInt(index, 0, static_cast<int>(profiles_[ci].size()) - 1);
		return profiles_[ci][idx];
	}

	bool SetActiveProfileIndex(ControllerType c, int index)
	{
		const int ci = ClampControllerType(c);
		if(index < 0 || index >= static_cast<int>(profiles_[ci].size()))
			return false;
		if(activeIndex_[ci] != index){
			activeIndex_[ci] = index;
			++revision_;
		}
		return true;
	}

	bool CycleActiveProfile(ControllerType c, int direction)
	{
		const int ci = ClampControllerType(c);
		const int count = static_cast<int>(profiles_[ci].size());
		if(count <= 1) return false;
		const int step = direction < 0 ? -1 : 1;
		activeIndex_[ci] = (activeIndex_[ci] + count + step) % count;
		++revision_;
		return true;
	}

	bool CanEditActiveProfile(ControllerType c) const
	{
		return ActiveProfileIndex(c) > 0;
	}

	bool CanDeleteActiveProfile(ControllerType c) const
	{
		return ActiveProfileIndex(c) > 0;
	}

	bool CanCreateProfile(ControllerType c) const
	{
		return ProfileCount(c) < 1 + kMaxUserProfilesPerController;
	}

	// Clones the controller's immutable DEFAULT profile into a new editable user
	// profile ("CUSTOM N") and makes it active. Returns the new index or -1 if full.
	int CreateProfileFromDefault(ControllerType c)
	{
		const int ci = ClampControllerType(c);
		if(!CanCreateProfile(static_cast<ControllerType>(ci)))
			return -1;

		int num = 1;
		for(;;){
			const std::string candidate = "custom_" + std::to_string(num);
			bool exists = false;
			for(const auto &p : profiles_[ci]){
				if(p.id == candidate){ exists = true; break; }
			}
			if(!exists) break;
			++num;
		}

		InputProfile cloned = MakeDefaultProfile(static_cast<ControllerType>(ci));
		cloned.id = "custom_" + std::to_string(num);
		cloned.name = "CUSTOM " + std::to_string(num);
		cloned.isDefault = false;
		profiles_[ci].push_back(cloned);
		activeIndex_[ci] = static_cast<int>(profiles_[ci].size()) - 1;
		++revision_;
		return activeIndex_[ci];
	}

	// Deletes the currently active user profile and falls back to DEFAULT (0).
	// Immutable DEFAULT (index 0) cannot be deleted.
	bool DeleteActiveProfile(ControllerType c)
	{
		const int ci = ClampControllerType(c);
		const int idx = activeIndex_[ci];
		if(idx <= 0 || idx >= static_cast<int>(profiles_[ci].size()))
			return false;
		profiles_[ci].erase(profiles_[ci].begin() + idx);
		activeIndex_[ci] = 0;
		++revision_;
		return true;
	}

	bool SetBinding(ControllerType c, int source, int target)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct) || !IsInputRemappable(ct, source))
			return false;
		if(target < ACTION_NONE || target >= ACTION_TARGET_COUNT)
			return false;
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(p.bindings[source] == target)
			return true;
		p.bindings[source] = target;
		if(!p.hasCustomVehicleBindings)
			p.vehicleBindings[source] = target;
		++revision_;
		return true;
	}

	bool SetVehicleBinding(ControllerType c, int source, int target)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct) || !IsInputRemappable(ct, source))
			return false;
		if(target < ACTION_NONE || target >= ACTION_TARGET_COUNT)
			return false;
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(!p.hasCustomVehicleBindings){
			for(int s = 0; s < INPUT_SOURCE_COUNT; ++s)
				p.vehicleBindings[s] = p.bindings[s];
			p.hasCustomVehicleBindings = true;
		}
		if(p.vehicleBindings[source] == target)
			return true;
		p.vehicleBindings[source] = target;
		++revision_;
		return true;
	}

	bool SetStickLookBehind(ControllerType c, bool enabled)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct)) return false;
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(p.stickLookBehind != enabled){
			p.stickLookBehind = enabled;
			++revision_;
		}
		return true;
	}

	bool SetStickCrouch(ControllerType c, bool enabled)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct)) return false;
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(p.stickCrouch != enabled){
			p.stickCrouch = enabled;
			++revision_;
		}
		return true;
	}

	bool SetGripForceGate(ControllerType c, bool enabled)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct) || !GetControllerDescriptor(ct).supportsGripForce)
			return false;
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(p.gripForceGate != enabled){
			p.gripForceGate = enabled;
			++revision_;
		}
		return true;
	}

	bool SetGripThresholdPercent(ControllerType c, int percent)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct) || !GetControllerDescriptor(ct).supportsGripForce)
			return false;
		const int clamped = detail::ClampInt(percent, 20, 95);
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(p.gripThresholdPercent != clamped){
			p.gripThresholdPercent = clamped;
			++revision_;
		}
		return true;
	}

	bool SetTrackpadForceThresholdPercent(ControllerType c, int percent)
	{
		const ControllerType ct = ClampControllerType(c);
		if(!CanEditActiveProfile(ct)) return false;
		const int clamped = detail::ClampInt(percent, 20, 90);
		InputProfile &p = profiles_[ct][activeIndex_[ct]];
		if(p.trackpadForceThresholdPercent != clamped){
			p.trackpadForceThresholdPercent = clamped;
			++revision_;
		}
		return true;
	}

	uint64_t Revision() const { return revision_; }

	bool Save(const std::string &profilesIniPath) const
	{
		if(profilesIniPath.empty()) return false;
		std::ostringstream out;
		out << "[ControllerInput]\n";
		out << "Version = 1\n";
		out << "SelectionMode = " << static_cast<int>(selectionMode_) << "\n";
		for(int i = 0; i < CONTROLLER_COUNT; ++i){
			const ControllerDescriptor &d = GetControllerDescriptor(static_cast<ControllerType>(i));
			out << "ActiveProfile_" << d.id << " = " << ActiveProfile(static_cast<ControllerType>(i)).id << "\n";
		}
		for(int i = 0; i < CONTROLLER_COUNT; ++i){
			const ControllerType ct = static_cast<ControllerType>(i);
			const ControllerDescriptor &d = GetControllerDescriptor(ct);
			for(size_t pi = 1; pi < profiles_[i].size(); ++pi){
				const InputProfile &p = profiles_[i][pi];
				out << "\n[Profile." << d.id << "." << p.id << "]\n";
				out << "Name = " << p.name << "\n";
				for(int s = 0; s < INPUT_SOURCE_COUNT; ++s){
					if(!IsInputSupported(ct, s)) continue;
					const char *key = detail::BindingIniKey(s);
					if(key) out << key << " = " << p.bindings[s] << "\n";
				}
				if(p.hasCustomVehicleBindings){
					for(int s = 0; s < INPUT_SOURCE_COUNT; ++s){
						if(!IsInputSupported(ct, s)) continue;
						const char *vkey = detail::VehicleBindingIniKey(s);
						if(vkey) out << vkey << " = " << p.vehicleBindings[s] << "\n";
					}
				}
				out << "StickLookBehind = " << (p.stickLookBehind ? 1 : 0) << "\n";
				out << "StickCrouch = " << (p.stickCrouch ? 1 : 0) << "\n";
				out << "GripForceGate = " << (p.gripForceGate ? 1 : 0) << "\n";
				out << "GripThresholdPercent = " << p.gripThresholdPercent << "\n";
				out << "TrackpadForceThresholdPercent = " << p.trackpadForceThresholdPercent << "\n";
			}
		}

		const std::string tmpPath = profilesIniPath + ".tmp";
		{
			std::ofstream f(tmpPath, std::ios::binary | std::ios::trunc);
			if(!f.is_open()) return false;
			const std::string data = out.str();
			f.write(data.data(), static_cast<std::streamsize>(data.size()));
			f.flush();
			if(!f.good()) return false;
		}
		std::remove(profilesIniPath.c_str());
		if(std::rename(tmpPath.c_str(), profilesIniPath.c_str()) != 0){
			// Fallback direct overwrite if rename across filesystems fails
			std::remove(tmpPath.c_str());
			std::ofstream f(profilesIniPath, std::ios::binary | std::ios::trunc);
			if(!f.is_open()) return false;
			const std::string data = out.str();
			f.write(data.data(), static_cast<std::streamsize>(data.size()));
			return f.good();
		}
		return true;
	}

	bool Load(const std::string &profilesIniPath, const std::string &legacySettingsIniPath = "")
	{
		ResetToFactory();
		std::ifstream in(profilesIniPath, std::ios::binary);
		if(!in.is_open()){
			if(!legacySettingsIniPath.empty())
				MigrateLegacySettings(legacySettingsIniPath, profilesIniPath);
			return false;
		}

		std::string desiredActiveId[CONTROLLER_COUNT];
		for(int i = 0; i < CONTROLLER_COUNT; ++i)
			desiredActiveId[i] = "default";

		enum SectionKind { SEC_NONE, SEC_ROOT, SEC_PROFILE };
		SectionKind secKind = SEC_NONE;
		int secCtrl = -1;
		int secProfileIndex = -1;

		std::string line;
		while(std::getline(in, line)){
			const std::string t = detail::TrimAscii(line);
			if(t.empty() || t[0] == ';' || t[0] == '#') continue;
			if(t.front() == '[' && t.back() == ']'){
				const std::string sec = detail::TrimAscii(t.substr(1, t.size() - 2));
				const std::string secLower = detail::ToLowerAscii(sec.c_str());
				secKind = SEC_NONE;
				secCtrl = -1;
				secProfileIndex = -1;
				if(secLower == "controllerinput"){
					secKind = SEC_ROOT;
				}else if(secLower.compare(0, 8, "profile.") == 0){
					const size_t dot2 = sec.find('.', 8);
					if(dot2 != std::string::npos){
						const std::string ctrlId = detail::ToLowerAscii(sec.substr(8, dot2 - 8).c_str());
						const std::string profId = detail::ToLowerAscii(sec.substr(dot2 + 1).c_str());
						const int ci = detail::FindControllerById(ctrlId);
						if(ci >= 0 && !profId.empty() && profId != "default" &&
						   profiles_[ci].size() < static_cast<size_t>(1 + kMaxUserProfilesPerController)){
							// Deduplicate profile IDs if repeated
							int existing = -1;
							for(size_t k = 1; k < profiles_[ci].size(); ++k){
								if(profiles_[ci][k].id == profId){ existing = static_cast<int>(k); break; }
							}
							if(existing >= 0){
								secProfileIndex = existing;
							}else{
								InputProfile p = MakeDefaultProfile(static_cast<ControllerType>(ci));
								p.id = profId;
								p.name = profId;
								for(char &ch : p.name)
									ch = (ch == '_') ? ' ' : static_cast<char>(std::toupper(static_cast<unsigned char>(ch)));
								p.isDefault = false;
								profiles_[ci].push_back(p);
								secProfileIndex = static_cast<int>(profiles_[ci].size()) - 1;
							}
							secKind = SEC_PROFILE;
							secCtrl = ci;
						}
					}
				}
				continue;
			}

			const size_t eq = t.find('=');
			if(eq == std::string::npos) continue;
			const std::string key = detail::TrimAscii(t.substr(0, eq));
			const std::string keyLower = detail::ToLowerAscii(key.c_str());
			const std::string val = detail::TrimAscii(t.substr(eq + 1));

			if(secKind == SEC_ROOT){
				if(keyLower == "selectionmode"){
					selectionMode_ = ClampSelectionMode(detail::ParseIntSafe(val, 0));
				}else if(keyLower.compare(0, 14, "activeprofile_") == 0){
					const int ci = detail::FindControllerById(keyLower.substr(14));
					if(ci >= 0 && !val.empty())
						desiredActiveId[ci] = detail::ToLowerAscii(val.c_str());
				}
			}else if(secKind == SEC_PROFILE && secCtrl >= 0 && secProfileIndex >= 1){
				InputProfile &p = profiles_[secCtrl][secProfileIndex];
				const ControllerType ct = static_cast<ControllerType>(secCtrl);
				if(keyLower == "name" && !val.empty()){
					p.name = val.substr(0, 28);
				}else if(keyLower == "sticklookbehind"){
					p.stickLookBehind = detail::ParseIntSafe(val, 0) != 0;
				}else if(keyLower == "stickcrouch"){
					p.stickCrouch = detail::ParseIntSafe(val, 0) != 0;
				}else if(keyLower == "gripforcegate"){
					p.gripForceGate = GetControllerDescriptor(ct).supportsGripForce &&
					                  (detail::ParseIntSafe(val, 0) != 0);
				}else if(keyLower == "gripthresholdpercent"){
					p.gripThresholdPercent = detail::ClampInt(detail::ParseIntSafe(val, p.gripThresholdPercent), 20, 95);
				}else if(keyLower == "trackpadforcethresholdpercent"){
					p.trackpadForceThresholdPercent = detail::ClampInt(detail::ParseIntSafe(val, p.trackpadForceThresholdPercent), 20, 90);
				}else{
					bool matched = false;
					for(int s = 0; s < INPUT_SOURCE_COUNT; ++s){
						const char *iniKey = detail::BindingIniKey(s);
						if(iniKey && keyLower == detail::ToLowerAscii(iniKey)){
							if(IsInputRemappable(ct, s)){
								const int parsed = detail::ParseIntSafe(val, p.bindings[s]);
								if(parsed >= ACTION_NONE && parsed < ACTION_TARGET_COUNT){
									p.bindings[s] = parsed;
									if(!p.hasCustomVehicleBindings)
										p.vehicleBindings[s] = parsed;
								}
							}
							matched = true;
							break;
						}
					}
					if(!matched){
						for(int s = 0; s < INPUT_SOURCE_COUNT; ++s){
							const char *vkey = detail::VehicleBindingIniKey(s);
							if(vkey && keyLower == detail::ToLowerAscii(vkey)){
								if(IsInputRemappable(ct, s)){
									const int parsed = detail::ParseIntSafe(val, p.vehicleBindings[s]);
									if(parsed >= ACTION_NONE && parsed < ACTION_TARGET_COUNT){
										if(!p.hasCustomVehicleBindings){
											for(int k = 0; k < INPUT_SOURCE_COUNT; ++k)
												p.vehicleBindings[k] = p.bindings[k];
											p.hasCustomVehicleBindings = true;
										}
										p.vehicleBindings[s] = parsed;
									}
								}
								break;
							}
						}
					}
				}
			}
		}

		for(int i = 0; i < CONTROLLER_COUNT; ++i){
			activeIndex_[i] = 0;
			for(size_t k = 0; k < profiles_[i].size(); ++k){
				if(profiles_[i][k].id == desiredActiveId[i]){
					activeIndex_[i] = static_cast<int>(k);
					break;
				}
			}
		}
		++revision_;
		return true;
	}

private:
	void MigrateLegacySettings(const std::string &legacySettingsIniPath,
	                           const std::string &profilesIniPath)
	{
		std::ifstream in(legacySettingsIniPath, std::ios::binary);
		if(!in.is_open()) return;

		static const struct { const char *legacyKey; int source; } kLegacyKeys[] = {
			{ "binda",               INPUT_RIGHT_FACE_PRIMARY },
			{ "bindb",               INPUT_RIGHT_FACE_SECONDARY },
			{ "bindx",               INPUT_LEFT_FACE_PRIMARY },
			{ "bindy",               INPUT_LEFT_FACE_SECONDARY },
			{ "bindlefttrigger",     INPUT_LEFT_TRIGGER },
			{ "bindrighttrigger",    INPUT_RIGHT_TRIGGER },
			{ "bindleftgrip",        INPUT_LEFT_GRIP },
			{ "bindrightgrip",       INPUT_RIGHT_GRIP },
			{ "bindleftstickclick",  INPUT_LEFT_STICK_CLICK },
			{ "bindrightstickclick", INPUT_RIGHT_STICK_CLICK },
		};

		InputProfile migrated = MakeDefaultProfile(CONTROLLER_QUEST_TOUCH);
		bool inVrSection = false;
		bool anyDiff = false;
		std::string line;
		while(std::getline(in, line)){
			const std::string t = detail::TrimAscii(line);
			if(t.empty() || t[0] == ';' || t[0] == '#') continue;
			if(t.front() == '[' && t.back() == ']'){
				const std::string sec = detail::ToLowerAscii(detail::TrimAscii(t.substr(1, t.size() - 2)).c_str());
				inVrSection = (sec == "vr");
				continue;
			}
			if(!inVrSection) continue;
			const size_t eq = t.find('=');
			if(eq == std::string::npos) continue;
			const std::string keyLower = detail::ToLowerAscii(detail::TrimAscii(t.substr(0, eq)).c_str());
			const std::string val = detail::TrimAscii(t.substr(eq + 1));

			if(keyLower == "sticklookbehind"){
				const bool b = detail::ParseIntSafe(val, 0) != 0;
				if(b != migrated.stickLookBehind){ migrated.stickLookBehind = b; anyDiff = true; }
			}else if(keyLower == "stickcrouch"){
				const bool b = detail::ParseIntSafe(val, 0) != 0;
				if(b != migrated.stickCrouch){ migrated.stickCrouch = b; anyDiff = true; }
			}else{
				for(const auto &lk : kLegacyKeys){
					if(keyLower == lk.legacyKey){
						const int target = detail::ParseIntSafe(val, migrated.bindings[lk.source]);
						if(IsInputRemappable(CONTROLLER_QUEST_TOUCH, lk.source) &&
						   target >= ACTION_NONE && target < ACTION_TARGET_COUNT &&
						   target != migrated.bindings[lk.source]){
							migrated.bindings[lk.source] = target;
							anyDiff = true;
						}
						break;
					}
				}
			}
		}

		if(anyDiff){
			migrated.id = "custom_1";
			migrated.name = "CUSTOM 1";
			migrated.isDefault = false;
			profiles_[CONTROLLER_QUEST_TOUCH].push_back(migrated);
			activeIndex_[CONTROLLER_QUEST_TOUCH] = 1;
			++revision_;
			Save(profilesIniPath);
		}
	}

	ControllerSelectionMode selectionMode_ = CONTROLLER_SELECT_AUTO;
	ControllerType detectedController_ = CONTROLLER_QUEST_TOUCH;
	bool detectedKnown_ = false;
	std::vector<InputProfile> profiles_[CONTROLLER_COUNT];
	int activeIndex_[CONTROLLER_COUNT] = {};
	uint64_t revision_ = 1;
};

} // namespace VrControllerProfiles
#endif // LIBERTYVR_VR_CONTROLLER_PROFILES_H
