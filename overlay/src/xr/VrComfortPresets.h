#pragma once
#ifndef LIBERTYVR_VR_COMFORT_PRESETS_H
#define LIBERTYVR_VR_COMFORT_PRESETS_H

namespace VrComfortPresets {

enum ComfortPresetId
{
	COMFORT_PRESET_SEATED        = 0, // Comfort / Seated (snap turn, vignette, stick driving)
	COMFORT_PRESET_STANDARD      = 1, // Standard Immersive (balanced defaults)
	COMFORT_PRESET_FULL_PHYSICAL = 2, // Full Physical (smooth turn, no vignette, physical driving)
	COMFORT_PRESET_COUNT         = 3
};

struct ComfortPresetValues
{
	bool seatedMode;
	bool snapTurn;
	int snapTurnDegrees;
	int smoothTurnSpeed;
	bool vignetteEnabled;
	int vignetteStrengthPercent;
	bool physicalDriving;
	bool bodyRelativeMovement;
	bool immersiveCutscenes;

	bool operator==(const ComfortPresetValues &other) const
	{
		return seatedMode == other.seatedMode &&
		       snapTurn == other.snapTurn &&
		       snapTurnDegrees == other.snapTurnDegrees &&
		       smoothTurnSpeed == other.smoothTurnSpeed &&
		       vignetteEnabled == other.vignetteEnabled &&
		       vignetteStrengthPercent == other.vignetteStrengthPercent &&
		       physicalDriving == other.physicalDriving &&
		       bodyRelativeMovement == other.bodyRelativeMovement &&
		       immersiveCutscenes == other.immersiveCutscenes;
	}
};

inline ComfortPresetId ClampPreset(int raw)
{
	if(raw < 0 || raw >= COMFORT_PRESET_COUNT)
		return COMFORT_PRESET_STANDARD;
	return static_cast<ComfortPresetId>(raw);
}

inline const char *ComfortPresetName(ComfortPresetId id)
{
	switch(ClampPreset(id)){
	case COMFORT_PRESET_SEATED:        return "COMFORT / SEATED";
	case COMFORT_PRESET_STANDARD:      return "STANDARD IMMERSIVE";
	case COMFORT_PRESET_FULL_PHYSICAL: return "FULL PHYSICAL";
	default:                           return "STANDARD IMMERSIVE";
	}
}

inline ComfortPresetValues GetComfortPreset(ComfortPresetId id)
{
	switch(ClampPreset(id)){
	case COMFORT_PRESET_SEATED:
		return {
			/* seatedMode              */ true,
			/* snapTurn                */ true,
			/* snapTurnDegrees         */ 45,
			/* smoothTurnSpeed         */ 0,
			/* vignetteEnabled         */ true,
			/* vignetteStrengthPercent */ 65,
			/* physicalDriving         */ false,
			/* bodyRelativeMovement    */ false,
			/* immersiveCutscenes      */ false
		};
	case COMFORT_PRESET_FULL_PHYSICAL:
		return {
			/* seatedMode              */ false,
			/* snapTurn                */ false,
			/* snapTurnDegrees         */ 0,
			/* smoothTurnSpeed         */ 70,
			/* vignetteEnabled         */ false,
			/* vignetteStrengthPercent */ 0,
			/* physicalDriving         */ true,
			/* bodyRelativeMovement    */ false,
			/* immersiveCutscenes      */ true
		};
	case COMFORT_PRESET_STANDARD:
	default:
		return {
			/* seatedMode              */ false,
			/* snapTurn                */ true,
			/* snapTurnDegrees         */ 30,
			/* smoothTurnSpeed         */ 50,
			/* vignetteEnabled         */ true,
			/* vignetteStrengthPercent */ 30,
			/* physicalDriving         */ true,
			/* bodyRelativeMovement    */ false,
			/* immersiveCutscenes      */ true
		};
	}
}

// Returns the matching preset ID, or -1 if the user customized individual settings.
inline int MatchComfortPreset(const ComfortPresetValues &values)
{
	for(int i = 0; i < COMFORT_PRESET_COUNT; ++i){
		if(values == GetComfortPreset(static_cast<ComfortPresetId>(i)))
			return i;
	}
	return -1;
}

} // namespace VrComfortPresets

#endif
