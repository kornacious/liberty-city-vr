#include "../../../librw/src/vulkan/PostFxPolicy.h"
#include "../../../overlay/src/xr/BenchmarkIdentity.h"

#include <assert.h>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <stdio.h>

namespace {

static float clamp01(float v)
{
	return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

static float referenceFiveStepFilter(float src, float blur, float alpha)
{
	float dst = src;
	for(int i = 0; i < 5; ++i)
		dst = clamp01(src * (1.0f - alpha) + dst * blur * alpha);
	return dst;
}

static bool approx(float a, float b, float eps = 1e-5f)
{
	return std::fabs(a - b) <= eps;
}

static void testFactorPostFxChannelGain()
{
	const float samples[] = { 0.0f, 0.15f, 0.4f, 0.72f, 1.0f };
	for(float src : samples){
		for(float blur : samples){
			for(float alpha : samples){
				const float expected = referenceFiveStepFilter(src, blur, alpha);
				const float factored = src * rw::vulkan::factorPostFxChannelGain(blur, alpha);
				assert(approx(expected, factored, 1e-5f));
			}
		}
	}
}

static void testComputeLocalPostFxParams()
{
	using rw::vulkan::computeLocalPostFxParams;
	const float neutralBlur[4] = { 0.8f, 0.7f, 0.6f, 0.4f };
	const float noFade[4] = { 0.0f, 0.0f, 0.0f, 0.0f };

	// 1. Complete passthrough.
	{
		const auto p = computeLocalPostFxParams(0u, neutralBlur, noFade, 0.0f, true, false);
		assert(!p.needMul && !p.needAdd);
		assert(approx(p.mulRgb[0], 1.0f) && approx(p.mulRgb[1], 1.0f) && approx(p.mulRgb[2], 1.0f));
		assert(approx(p.addRgb[0], 0.0f) && approx(p.addRgb[1], 0.0f) && approx(p.addRgb[2], 0.0f));
		assert(approx(p.vignetteStrength, 0.0f));
	}

	// 2. GTA III colour filter (mode 1) factors cleanly into mulRgb, zero add pass.
	{
		const auto p = computeLocalPostFxParams(1u, neutralBlur, noFade, 0.0f, true, false);
		assert(p.needMul && !p.needAdd);
		for(int i = 0; i < 3; ++i){
			const float g = rw::vulkan::factorPostFxChannelGain(neutralBlur[i], neutralBlur[3]);
			assert(approx(p.mulRgb[i], g));
			assert(approx(p.addRgb[i], 0.0f));
		}
	}

	// 3. meshDebug bypasses GTA III colour filter.
	{
		const auto p = computeLocalPostFxParams(1u, neutralBlur, noFade, 0.0f, true, true);
		assert(!p.needMul && !p.needAdd);
	}

	// 4. Blackout (mode 2) zeroes mulRgb and still allows colored fade add.
	{
		const float orangeFade[4] = { 1.0f, 0.5f, 0.0f, 0.4f };
		const auto p = computeLocalPostFxParams(2u, neutralBlur, orangeFade, 0.0f, true, false);
		assert(p.needMul && p.needAdd);
		assert(approx(p.mulRgb[0], 0.0f) && approx(p.mulRgb[1], 0.0f) && approx(p.mulRgb[2], 0.0f));
		assert(approx(p.addRgb[0], 0.4f) && approx(p.addRgb[1], 0.2f) && approx(p.addRgb[2], 0.0f));
	}

	// 5. Comfort vignette requires firstPersonActive.
	{
		const auto fp = computeLocalPostFxParams(0u, neutralBlur, noFade, 0.6f, true, false);
		assert(fp.needMul && !fp.needAdd);
		assert(approx(fp.vignetteStrength, 0.6f));
		const auto tp = computeLocalPostFxParams(0u, neutralBlur, noFade, 0.6f, false, false);
		assert(!tp.needMul && !tp.needAdd);
		assert(approx(tp.vignetteStrength, 0.0f));
	}

	// 6. Black screen fade needs only the multiplicative blend pass.
	{
		const float blackFade[4] = { 0.0f, 0.0f, 0.0f, 0.5f };
		const auto p = computeLocalPostFxParams(0u, neutralBlur, blackFade, 0.0f, true, false);
		assert(p.needMul && !p.needAdd);
		assert(approx(p.mulRgb[0], 0.5f) && approx(p.mulRgb[1], 0.5f) && approx(p.mulRgb[2], 0.5f));
	}

	// 7. Combined GTA III colour filter + colored screen fade matches mix(dst*gain, fadeRgb, fadeA).
	{
		const float warmFade[4] = { 0.8f, 0.2f, 0.1f, 0.35f };
		const auto p = computeLocalPostFxParams(1u, neutralBlur, warmFade, 0.0f, true, false);
		assert(p.needMul && p.needAdd);
		const float src[3] = { 0.9f, 0.5f, 0.25f };
		for(int i = 0; i < 3; ++i){
			const float filtered = referenceFiveStepFilter(src[i], neutralBlur[i], neutralBlur[3]);
			const float expected = filtered * (1.0f - warmFade[3]) + warmFade[i] * warmFade[3];
			const float actual = src[i] * p.mulRgb[i] + p.addRgb[i];
			assert(approx(expected, actual, 1e-5f));
		}
	}

	// 8. Non-finite / out-of-range inputs are safely clamped or ignored.
	{
		const float nanVal = std::numeric_limits<float>::quiet_NaN();
		const float infVal = std::numeric_limits<float>::infinity();
		const float badFade[4] = { nanVal, infVal, -1.0f, 2.0f };
		const auto p = computeLocalPostFxParams(0u, neutralBlur, badFade, infVal, true, false);
		assert(p.needMul && !p.needAdd);
		assert(approx(p.mulRgb[0], 0.0f) && approx(p.mulRgb[1], 0.0f) && approx(p.mulRgb[2], 0.0f));
		assert(approx(p.addRgb[0], 0.0f) && approx(p.addRgb[1], 0.0f) && approx(p.addRgb[2], 0.0f));
		assert(approx(p.vignetteStrength, 0.0f));
	}
}

static void testBenchmarkIdentityAssetsCaseAndVariantRoot()
{
	namespace fs = std::filesystem;
	const fs::path base = fs::temp_directory_path() / "lcvr_test_benchmark_identity_phase2";
	std::error_code ec;
	fs::remove_all(base, ec);

	const fs::path lowerRoot = base / "lower";
	const fs::path upperRoot = base / "upper";
	const fs::path variantParent = base / "gamedata";
	const fs::path variantPc = variantParent / "variants" / "pc";

	fs::create_directories(lowerRoot / "data");
	fs::create_directories(lowerRoot / "models");
	fs::create_directories(upperRoot / "DATA");
	fs::create_directories(upperRoot / "Models");
	fs::create_directories(variantPc / "data");
	fs::create_directories(variantPc / "models");

	auto writeFile = [](const fs::path &p, const char *text) {
		std::ofstream out(p, std::ios::binary);
		assert(out.good());
		out << text;
	};
	writeFile(lowerRoot / "data" / "handling.cfg", "car-data");
	writeFile(lowerRoot / "models" / "gta3.dir", "dir-bytes");
	writeFile(upperRoot / "DATA" / "HANDLING.CFG", "car-data");
	writeFile(upperRoot / "Models" / "GTA3.DIR", "dir-bytes");
	writeFile(variantPc / "data" / "handling.cfg", "car-data");
	writeFile(variantPc / "models" / "gta3.dir", "dir-bytes");

	const std::string lowerHash = BenchmarkIdentity::Assets(lowerRoot.generic_u8string());
	const std::string upperHash = BenchmarkIdentity::Assets(upperRoot.generic_u8string());
	const std::string variantHash = BenchmarkIdentity::Assets(variantPc.generic_u8string());
	assert(!lowerHash.empty());
	assert(lowerHash == upperHash);
	assert(lowerHash == variantHash);

	// Parent gamedata root with only variants/pc must throw when queried directly.
	bool parentThrew = false;
	try {
		(void)BenchmarkIdentity::Assets(variantParent.generic_u8string());
	} catch(const std::exception &) {
		parentThrew = true;
	}
	assert(parentThrew);

	fs::remove_all(base, ec);
}

} // namespace

int main()
{
	testFactorPostFxChannelGain();
	testComputeLocalPostFxParams();
	testBenchmarkIdentityAssetsCaseAndVariantRoot();
	puts("PASS: Phase 2 local GMEM PostFX and BenchmarkIdentity variant/case-insensitive roots.");
	return 0;
}
