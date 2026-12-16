#pragma once

namespace androidgame {

// Bridges OpenXR predicted display time (XrTime, whose epoch is
// implementation-defined and may differ arbitrarily from CLOCK_MONOTONIC)
// with the monotonic wall clock used during startup and blocking loads.
struct VrFrameClock {
	static constexpr double kInitialBaseMs = 1000.0;
	static constexpr double kFreezeGraceMs = 50.0;
	static constexpr double kReanchorThresholdMs = 100.0;

	bool hasWallStart = false;
	double wallStartMs = 0.0;

	bool hasXrEpoch = false;
	double xrEpochOffsetMs = 0.0;
	long long lastSeenFrameNs = 0;
	double wallAtFrameChangeMs = 0.0;

	double maxReturnedMs = 0.0;

	double Sample(double wallNowMs, long long vrFrameTimeNs)
	{
		if(!hasWallStart){
			hasWallStart = true;
			wallStartMs = wallNowMs;
		}
		const double wallElapsedMs = kInitialBaseMs +
			(wallNowMs >= wallStartMs ? (wallNowMs - wallStartMs) : 0.0);

		double result = 0.0;
		if(vrFrameTimeNs != 0){
			const double frameMs = vrFrameTimeNs / 1000000.0;
			if(!hasXrEpoch){
				// Align the XR clock epoch seamlessly to the current monotonic
				// game time so XrTime < CLOCK_MONOTONIC never freezes psTimer(),
				// and XrTime >> CLOCK_MONOTONIC never causes a huge forward jump
				// or 32-bit RwUInt32 wrap.
				const double baseMs =
					wallElapsedMs > maxReturnedMs ? wallElapsedMs : maxReturnedMs;
				xrEpochOffsetMs = baseMs - frameMs;
				hasXrEpoch = true;
				lastSeenFrameNs = vrFrameTimeNs;
				wallAtFrameChangeMs = wallNowMs;
			}else if(vrFrameTimeNs != lastSeenFrameNs){
				lastSeenFrameNs = vrFrameTimeNs;
				wallAtFrameChangeMs = wallNowMs;
				// If the runtime paused or reset XrTime across a long stall so
				// the aligned time now lags well behind maxReturnedMs, re-anchor
				// instead of freezing until XrTime catches up.
				if(frameMs + xrEpochOffsetMs + kReanchorThresholdMs < maxReturnedMs)
					xrEpochOffsetMs = maxReturnedMs - frameMs;
			}

			const double frozenForMs =
				wallNowMs >= wallAtFrameChangeMs ? (wallNowMs - wallAtFrameChangeMs) : 0.0;
			result = frameMs + xrEpochOffsetMs;
			if(frozenForMs > kFreezeGraceMs)
				result += frozenForMs - kFreezeGraceMs;
		}else{
			hasXrEpoch = false;
			result = wallElapsedMs;
		}

		if(result < maxReturnedMs)
			result = maxReturnedMs;
		maxReturnedMs = result;
		return result;
	}
};

} // namespace androidgame
