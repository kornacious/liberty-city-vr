#pragma once
#include <openxr/openxr.h>
#include <cstddef>

namespace XrPolicy {

// Selects the primary OpenXR reference space from the runtime's enumerated list.
// Prefer LOCAL_FLOOR (OpenXR 1.1 core or XR_EXT_local_floor) so both standing
// and stationary/seated boundaries report true floor height; fall back to STAGE
// and finally LOCAL.
inline XrReferenceSpaceType
selectPrimaryReferenceSpace(const XrReferenceSpaceType *spaces, size_t count,
                            bool localFloorAllowed)
{
	bool hasLocalFloor = false;
	bool hasStage = false;
	for(size_t i = 0; i < count; ++i){
		if(localFloorAllowed && spaces[i] == XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR)
			hasLocalFloor = true;
		else if(spaces[i] == XR_REFERENCE_SPACE_TYPE_STAGE)
			hasStage = true;
	}
	if(hasLocalFloor)
		return XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR;
	if(hasStage)
		return XR_REFERENCE_SPACE_TYPE_STAGE;
	return XR_REFERENCE_SPACE_TYPE_LOCAL;
}

inline const char *
referenceSpaceName(XrReferenceSpaceType type)
{
	switch(type){
	case XR_REFERENCE_SPACE_TYPE_LOCAL_FLOOR: return "LOCAL_FLOOR";
	case XR_REFERENCE_SPACE_TYPE_STAGE:       return "STAGE";
	case XR_REFERENCE_SPACE_TYPE_LOCAL:       return "LOCAL";
	case XR_REFERENCE_SPACE_TYPE_VIEW:        return "VIEW";
	default:                                  return "OTHER";
	}
}

} // namespace XrPolicy
