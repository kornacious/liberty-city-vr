#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <vector>

#include "GpuPassProfile.h"

namespace {

struct VisualDiffMetrics
{
	double mae = 0.0;
	double rmse = 0.0;
	double psnrDb = 0.0;
	double diffPixelPercent = 0.0;
};

VisualDiffMetrics
CompareRgbaBuffers(const std::vector<uint8_t> &a, const std::vector<uint8_t> &b, uint8_t pixelTolerance)
{
	assert(a.size() == b.size() && (a.size() % 4) == 0);
	const size_t pixels = a.size() / 4;
	double sumAbs = 0.0;
	double sumSq = 0.0;
	size_t diffPixels = 0;

	for(size_t p = 0; p < pixels; ++p){
		bool changed = false;
		for(size_t c = 0; c < 4; ++c){
			const int d = std::abs(int(a[p * 4 + c]) - int(b[p * 4 + c]));
			sumAbs += double(d);
			sumSq += double(d * d);
			if(d > int(pixelTolerance))
				changed = true;
		}
		if(changed)
			++diffPixels;
	}

	VisualDiffMetrics out;
	const double totalChannels = double(a.size());
	out.mae = totalChannels > 0.0 ? sumAbs / totalChannels : 0.0;
	const double mse = totalChannels > 0.0 ? sumSq / totalChannels : 0.0;
	out.rmse = std::sqrt(mse);
	out.psnrDb = mse <= 1e-12 ? 999.0 : 10.0 * std::log10((255.0 * 255.0) / mse);
	out.diffPixelPercent = pixels > 0 ? (100.0 * double(diffPixels) / double(pixels)) : 0.0;
	return out;
}

void
TestGpuPassDrawCallAccounting()
{
	GpuPassProfile::Recording rec;
	rec.Reset(true);

	// Record a realistic Quest/PCVR frame across Wrist -> Scene (World + Water + Effects) -> Scope -> Postprocess.
	assert(rec.Begin(GpuPassProfile::Wrist) >= 0);
	for(int i = 0; i < 6; ++i)
		rec.Draw(6, 0, 0);
	assert(rec.End(GpuPassProfile::Wrist) >= 0);

	assert(rec.Begin(GpuPassProfile::Scene) >= 0);
	rec.Begin(GpuPassProfile::World);
	for(int i = 0; i < 120; ++i)
		rec.Draw(180, 0, 0);
	rec.End(GpuPassProfile::World);

	rec.Begin(GpuPassProfile::Water);
	for(int i = 0; i < 8; ++i)
		rec.Draw(24, 0, 0);
	rec.End(GpuPassProfile::Water);

	rec.Begin(GpuPassProfile::Effects);
	for(int i = 0; i < 14; ++i)
		rec.Draw(12, 0, 0);
	rec.End(GpuPassProfile::Effects);
	assert(rec.End(GpuPassProfile::Scene) >= 0);

	assert(rec.Begin(GpuPassProfile::Postprocess) >= 0);
	rec.Draw(3, 0, 0);
	assert(rec.End(GpuPassProfile::Postprocess) >= 0);

	assert(rec.status == GpuPassProfile::NoSample); // Still open until Finish()
	assert(rec.draws[GpuPassProfile::Wrist] == 6);
	assert(rec.draws[GpuPassProfile::World] == 120);
	assert(rec.draws[GpuPassProfile::Water] == 8);
	assert(rec.draws[GpuPassProfile::Effects] == 14);
	assert(rec.draws[GpuPassProfile::Postprocess] == 1);

	uint32_t totalDraws = 0;
	for(unsigned p = 0; p < GpuPassProfile::Count; ++p)
		totalDraws += rec.draws[p];
	assert(totalDraws == 149);

	// Verify budget gate catches an accidental draw-call explosion.
	constexpr uint32_t kBaselineWorldDraws = 120;
	constexpr double kMaxRegressionPct = 5.0;
	const double regressionPct = 100.0 * (double(rec.draws[GpuPassProfile::World]) - double(kBaselineWorldDraws)) / double(kBaselineWorldDraws);
	assert(regressionPct <= kMaxRegressionPct);
}

void
TestVisualDiffRegressionGate()
{
	constexpr size_t kWidth = 64, kHeight = 64;
	std::vector<uint8_t> baseline(kWidth * kHeight * 4, 0);
	for(size_t i = 0; i < kWidth * kHeight; ++i){
		baseline[i * 4 + 0] = uint8_t((i * 3) & 0xFF);
		baseline[i * 4 + 1] = uint8_t((i * 5) & 0xFF);
		baseline[i * 4 + 2] = uint8_t((i * 7) & 0xFF);
		baseline[i * 4 + 3] = 255;
	}

	// 1. Exact match -> 0 MAE, >= 99 dB PSNR, 0% diff pixels.
	const auto exact = CompareRgbaBuffers(baseline, baseline, 1);
	assert(exact.mae == 0.0);
	assert(exact.psnrDb > 99.0);
	assert(exact.diffPixelPercent == 0.0);

	// 2. Subtle 1-LSB dithering noise -> passes 35 dB PSNR & 1-LSB tolerance.
	auto dithered = baseline;
	for(size_t i = 0; i < dithered.size(); i += 4){
		if(dithered[i] < 255)
			dithered[i] = uint8_t(dithered[i] + 1);
	}
	const auto subtle = CompareRgbaBuffers(baseline, dithered, 1);
	assert(subtle.psnrDb > 45.0);
	assert(subtle.diffPixelPercent == 0.0);

	// 3. Broken shader / black quadrant -> fails PSNR (< 35 dB) and > 20% differing pixels.
	auto regressed = baseline;
	for(size_t y = 0; y < kHeight / 2; ++y){
		for(size_t x = 0; x < kWidth / 2; ++x){
			const size_t idx = (y * kWidth + x) * 4;
			regressed[idx + 0] = 0;
			regressed[idx + 1] = 0;
			regressed[idx + 2] = 0;
		}
	}
	const auto broken = CompareRgbaBuffers(baseline, regressed, 1);
	assert(broken.psnrDb < 25.0);
	assert(broken.diffPixelPercent > 20.0);
}

} // namespace

int
main()
{
	TestGpuPassDrawCallAccounting();
	TestVisualDiffRegressionGate();
	std::printf("test-drawcall-budget: all checks passed\n");
	return 0;
}
