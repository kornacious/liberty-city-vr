#pragma once

#include "VehiclePlacement.h"
#include <cmath>

namespace VehicleViewPlacement {

template<class CategoryCal, class ViewCal, class DefaultOffset>
inline void RefreshCalibration(
	int set,
	int model,
	ViewCal &calibration,
	const CategoryCal *category,
	const DefaultOffset &defaultOffset,
	VehiclePlacement::Store &store = VehiclePlacement::runtime())
{
	const std::string section = VehiclePlacement::section(set, model);
	if(set != VehiclePlacement::TriPackSet &&
	   !store.personal.entries.count(section) &&
	   !store.templates.entries.count(section) &&
	   !store.bundled.entries.count(section))
		return;
	if(!category)
		return;

	int *fields[] = {
		&calibration.wheelCenterXCm, &calibration.wheelCenterYCm, &calibration.wheelCenterZCm,
		&calibration.carWheelPitchHalfDeg, &calibration.carWheelYawHalfDeg, &calibration.carWheelRollHalfDeg,
		&calibration.seatHeightCm, &calibration.seatDistanceCm
	};
	const int base[] = {
		category->wheelCenterXCm, category->wheelCenterYCm, category->wheelCenterZCm,
		category->carWheelPitchHalfDeg, category->carWheelYawHalfDeg, category->carWheelRollHalfDeg,
		category->seatHeightCm, category->seatDistanceCm
	};
	const char *keys[] = {
		"WheelX", "WheelY", "WheelZ", "WheelPitch", "WheelYaw", "WheelRoll", "SeatHeight", "SeatDistance"
	};
	for(int i = 0; i < 8; i++){
		const float scale = (i >= 3 && i <= 5) ? 0.5f : 1.0f;
		int source = 0;
		const float value = store.value(set, model, keys[i], 0.0f, &source);
		if(source)
			*fields[i] = (int)std::roundf(value / scale) - base[i];
	}
	int source = 0;
	float value = store.value(set, model, "WheelRadius", 0.0f, &source);
	if(source)
		calibration.carWheelRadiusCm = (int)std::roundf(value);
	value = store.value(set, model, "WheelVisible", 0.0f, &source);
	if(source)
		calibration.carWheelVisibilityOverride = (value == 0.0f) ? 0 : -1;

	const float defaultHeightFallback =
		(float)(defaultOffset.seatHeightCm + calibration.defaultSeatHeightCm);
	const float defaultDistFallback =
		(float)(defaultOffset.seatDistanceCm + calibration.defaultSeatDistanceCm);
	calibration.defaultSeatHeightCm =
		(int)std::roundf(store.value(set, model, "DefaultSeatHeight", defaultHeightFallback)) -
		defaultOffset.seatHeightCm;
	calibration.defaultSeatDistanceCm =
		(int)std::roundf(store.value(set, model, "DefaultSeatDistance", defaultDistFallback)) -
		defaultOffset.seatDistanceCm;
}

template<class MatrixT, class VecT, class DefaultOffset, class ViewCal, class CategoryCal>
inline void ApplySeatOffset(
	MatrixT *eyeCamera,
	const VecT &vehicleForward,
	int set,
	int modelId,
	bool useDefaultView,
	const DefaultOffset *defaultOffset,
	const CategoryCal *category,
	const ViewCal *calibration,
	const VehiclePlacement::Store &store = VehiclePlacement::runtime())
{
	if(!eyeCamera)
		return;
	if(useDefaultView && defaultOffset){
		const float fallbackHeight =
			(float)(defaultOffset->seatHeightCm + (calibration ? calibration->defaultSeatHeightCm : 0));
		const float fallbackDistance =
			(float)(defaultOffset->seatDistanceCm + (calibration ? calibration->defaultSeatDistanceCm : 0));
		eyeCamera->GetPosition().z +=
			store.value(set, modelId, "DefaultSeatHeight", fallbackHeight) / 100.0f;
		eyeCamera->GetPosition() += vehicleForward *
			(store.value(set, modelId, "DefaultSeatDistance", fallbackDistance) / 100.0f);
		return;
	}
	if(category && calibration){
		eyeCamera->GetPosition().z +=
			store.value(set, modelId, "SeatHeight",
				(float)(category->seatHeightCm + calibration->seatHeightCm)) / 100.0f;
		eyeCamera->GetPosition() += vehicleForward *
			(store.value(set, modelId, "SeatDistance",
				(float)(category->seatDistanceCm + calibration->seatDistanceCm)) / 100.0f);
	}
}

} // namespace VehicleViewPlacement
