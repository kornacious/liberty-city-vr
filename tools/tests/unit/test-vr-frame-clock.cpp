#include "VrFrameClock.h"

#include <cmath>
#include <cstdio>

namespace {

bool approx(double a, double b, double eps = 1e-4)
{
	return std::fabs(a - b) <= eps;
}

int gFailures = 0;

void expect(bool condition, const char *message)
{
	if(!condition){
		std::fprintf(stderr, "FAIL: %s\n", message);
		++gFailures;
	}
}

void testXrBehindWallClockDoesNotFreeze()
{
	// Exact Linux/WiVRn failure mode: CLOCK_MONOTONIC (~10.15M ms) is ahead of
	// XrTime (~4.49M ms) by ~94 minutes.
	androidgame::VrFrameClock clock;
	const double t0 = clock.Sample(10153605.0, 0);
	expect(approx(t0, 1000.0), "startup begins at initial positive base");

	const double t1 = clock.Sample(10154105.0, 0);
	expect(approx(t1, 1500.0), "startup advances with wall clock before XR frames");

	const long long xr0 = 4489252488590LL;
	const double t2 = clock.Sample(10154115.0, xr0);
	expect(approx(t2, 1510.0), "first XR frame aligns seamlessly despite XrTime < CLOCK_MONOTONIC");

	const long long step120HzNs = 8333333LL;
	const double t3 = clock.Sample(10154124.0, xr0 + step120HzNs);
	expect(approx(t3, 1510.0 + 8.333333, 1e-3), "second XR frame advances by exact display interval");

	const double t4 = clock.Sample(10154132.0, xr0 + 2 * step120HzNs);
	expect(approx(t4, 1510.0 + 16.666666, 1e-3), "third XR frame continues advancing smoothly");
}

void testXrFarAheadOfWallClockDoesNotJump()
{
	androidgame::VrFrameClock clock;
	const double t0 = clock.Sample(5000.0, 0);
	expect(approx(t0, 1000.0), "startup base with small wall clock");

	// 10 days in nanoseconds.
	const long long xrHuge = 10LL * 24 * 3600 * 1000000000LL;
	const double t1 = clock.Sample(5200.0, xrHuge);
	expect(approx(t1, 1200.0), "huge XrTime aligns without multi-day jump or 32-bit wrap");

	const double t2 = clock.Sample(5211.0, xrHuge + 11111111LL);
	expect(approx(t2, 1200.0 + 11.111111, 1e-3), "huge XrTime advances by display interval");
}

void testBlockingLoadWallFallbackAndSmoothResume()
{
	androidgame::VrFrameClock clock;
	const long long xr0 = 1000000000LL;
	const double t0 = clock.Sample(10000.0, xr0);
	expect(approx(t0, 1000.0), "initial XR sample");

	// Within 50 ms grace window, frozen XrTime does not jitter with wall clock.
	const double tGrace = clock.Sample(10030.0, xr0);
	expect(approx(tGrace, 1000.0), "within freeze grace window stays at display time");

	// During a 2-second blocking load, wall fallback advances game time.
	const double tLoad = clock.Sample(12000.0, xr0);
	expect(approx(tLoad, 2950.0), "blocking load advances via wall fallback after grace");

	// When frames resume with XrTime advanced by 2000 ms, game time resumes cleanly.
	const double tResume = clock.Sample(12008.0, xr0 + 2000000000LL);
	expect(approx(tResume, 3000.0), "resume after blocking load continues without stall");
}

void testRuntimePausedXrTimeReanchors()
{
	androidgame::VrFrameClock clock;
	const long long xr0 = 5000000000LL;
	(void)clock.Sample(20000.0, xr0);

	// 10-second pause where runtime stops advancing XrTime; wall fallback advances maxReturned.
	const double tPaused = clock.Sample(30000.0, xr0);
	expect(approx(tPaused, 10950.0), "long pause advances via wall fallback");

	// Runtime resumes XrTime from xr0 + 8.33 ms (far behind maxReturned): must re-anchor.
	const long long xr1 = xr0 + 8333333LL;
	const double tReanchor = clock.Sample(30008.0, xr1);
	expect(approx(tReanchor, 10950.0), "re-anchor preserves monotonicity");

	const double tNext = clock.Sample(30016.0, xr1 + 8333333LL);
	expect(approx(tNext, 10950.0 + 8.333333, 1e-3), "frame after re-anchor advances immediately");
}

void testSmallJitterDoesNotReanchor()
{
	androidgame::VrFrameClock clock;
	const long long xr0 = 2000000000LL;
	(void)clock.Sample(10000.0, xr0);

	// Brief 60 ms hitch: wall fallback advances by 10 ms.
	const double tHitch = clock.Sample(10060.0, xr0);
	expect(approx(tHitch, 1010.0), "brief hitch advances 10 ms past grace");

	// Next frame arrives only 8 ms ahead of xr0 (2 ms behind maxReturned <= 100 ms threshold).
	const double tClamp = clock.Sample(10068.0, xr0 + 8000000LL);
	expect(approx(tClamp, 1010.0), "tiny lag clamps monotonically without re-anchor");

	// Following frame at +16 ms catches up cleanly to original XR phase.
	const double tCatchup = clock.Sample(10076.0, xr0 + 16000000LL);
	expect(approx(tCatchup, 1016.0), "subsequent frame catches up cleanly");
}

} // namespace

int main()
{
	testXrBehindWallClockDoesNotFreeze();
	testXrFarAheadOfWallClockDoesNotJump();
	testBlockingLoadWallFallbackAndSmoothResume();
	testRuntimePausedXrTimeReanchors();
	testSmallJitterDoesNotReanchor();

	if(gFailures != 0){
		std::fprintf(stderr, "test-vr-frame-clock: %d failure(s)\n", gFailures);
		return 1;
	}
	std::printf("test-vr-frame-clock: PASS\n");
	return 0;
}
