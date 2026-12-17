#include "VrDynamicResolution.h"
#include "VrEyeGaze.h"
#include "VrLateLatch.h"
#include "VrControllerProfiles.h"
#include "QuestCdStream.h"
#include "vulkan/SunShadowCsm.h"

#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

int gFailures = 0;

void Check(bool cond, const char *expr, int line)
{
	if(!cond){
		std::fprintf(stderr, "FAIL line %d: %s\n", line, expr);
		++gFailures;
	}
}

#define CHECK(x) Check((x), #x, __LINE__)

struct MockStreamCtx {
	std::atomic<int> totalReads{0};
	bool failFd = false;
};

bool MockRead(int fd, void *buf, std::size_t bytes, std::uint64_t offset, void *ctx)
{
	auto *m = static_cast<MockStreamCtx *>(ctx);
	m->totalReads.fetch_add(1, std::memory_order_relaxed);
	if(m->failFd && fd == 99)
		return false;
	auto *out = static_cast<uint8_t *>(buf);
	for(std::size_t i = 0; i < bytes; ++i)
		out[i] = static_cast<uint8_t>((fd * 31u + offset + i) & 0xFFu);
	return true;
}

} // namespace

int main()
{
	// 1. Dynamic Resolution Scaling (DRS) hysteresis & 16px alignment
	{
		VrDynamicResolution::State s;
		VrDynamicResolution::Reset(s, 2064, 2208);
		CHECK(s.currentScale == 1.0f);
		CHECK(s.activeWidth == 2064 && s.activeHeight == 2208);

		// At 90 Hz, budget is 11.11ms; sustained 10.6ms (>90%) steps down cleanly.
		float scale = 1.0f;
		for(int i = 0; i < 6; ++i)
			scale = VrDynamicResolution::Update(s, true, 10.6f, 90.0f, 2064, 2208);
		CHECK(scale < 1.0f && scale >= 0.65f);
		CHECK((s.activeWidth % 16u) == 0u && (s.activeHeight % 16u) == 0u);
		CHECK(s.activeWidth < 2064u && s.activeHeight < 2208u);

		// Sustained headroom (<72% budget) steps back up smoothly without overshoot.
		const float lowScale = scale;
		for(int i = 0; i < 40; ++i)
			scale = VrDynamicResolution::Update(s, true, 5.5f, 90.0f, 2064, 2208);
		CHECK(scale > lowScale && scale <= 1.0f);

		// Disabling DRS immediately restores full native extent.
		scale = VrDynamicResolution::Update(s, false, 12.0f, 90.0f, 2064, 2208);
		CHECK(scale == 1.0f);
		CHECK(s.activeWidth == 2064u && s.activeHeight == 2208u);
	}

	// 2. XR_EXT_eye_gaze_interaction UV projection & smoothing
	{
		const float idQ[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		float dir[3] = {};
		CHECK(VrEyeGaze::DirectionFromQuat(idQ, dir));
		CHECK(std::fabs(dir[0]) < 1e-4f && std::fabs(dir[1]) < 1e-4f && std::fabs(dir[2] + 1.0f) < 1e-4f);

		const float symTan[2][4] = {
			{ -1.0f, 1.0f, 1.0f, -1.0f },
			{ -1.0f, 1.0f, 1.0f, -1.0f }
		};
		float uv[2][2] = {};
		CHECK(VrEyeGaze::ProjectGazeQuatToStereoUv(idQ, symTan, uv));
		CHECK(std::fabs(uv[0][0] - 0.5f) < 1e-4f && std::fabs(uv[0][1] - 0.5f) < 1e-4f);

		// Looking up (+Y) should map to top of screen (V < 0.5).
		const float upDir[3] = { 0.0f, 0.5f, -0.8660254f };
		float upUv[2] = {};
		CHECK(VrEyeGaze::ProjectDirectionToEyeUv(upDir, symTan[0], upUv));
		CHECK(upUv[1] < 0.30f && std::fabs(upUv[0] - 0.5f) < 1e-4f);

		// Backward gaze ray must be rejected.
		const float backDir[3] = { 0.0f, 0.0f, 1.0f };
		CHECK(!VrEyeGaze::ProjectDirectionToEyeUv(backDir, symTan[0], upUv));

		// Saccade jump snaps immediately; smooth pursuit interpolates.
		float cur[2] = { 0.5f, 0.5f };
		const float nearTgt[2] = { 0.52f, 0.50f };
		VrEyeGaze::SmoothUv(cur, nearTgt, 0.5f, 0.08f);
		CHECK(cur[0] > 0.505f && cur[0] < 0.515f);
		const float farTgt[2] = { 0.80f, 0.20f };
		VrEyeGaze::SmoothUv(cur, farTgt, 0.5f, 0.08f);
		CHECK(std::fabs(cur[0] - 0.80f) < 1e-5f && std::fabs(cur[1] - 0.20f) < 1e-5f);
	}

	// 3. Pose Late-Latching delta guard
	{
		const float p0[3] = { 0.0f, 1.6f, 0.0f };
		const float q0[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
		const float pSmall[3] = { 0.01f, 1.605f, -0.02f };
		const float qSmall[4] = { 0.0f, 0.05f, 0.0f, 0.998749f }; // ~5.7 deg yaw
		CHECK(VrLateLatch::ValidatePoseDelta(p0, q0, pSmall, qSmall));

		// Reject sudden tracking reset (>0.35m) or 90-degree flip.
		const float pJump[3] = { 1.5f, 1.6f, 0.0f };
		CHECK(!VrLateLatch::ValidatePoseDelta(p0, q0, pJump, q0));
		const float qFlip[4] = { 0.0f, 0.70710678f, 0.0f, 0.70710678f };
		CHECK(!VrLateLatch::ValidatePoseDelta(p0, q0, p0, qFlip));
	}

	// 4. Multi-Cascade Sun Shadow CSM math
	{
		using namespace rw::vulkan::SunShadowCsm;
		const CascadeConfig desk = DesktopConfig(false);
		const CascadeConfig deskBldg = DesktopConfig(true);
		const CascadeConfig mob = MobileConfig();
		CHECK(desk.cascadeCount == 2u && desk.mapSize == 2048u);
		CHECK(desk.halfExtents[0] == 10.0f && desk.halfExtents[1] == 26.0f);
		CHECK(std::fabs(ActiveFadeDistance(desk) - 22.0f) < 1e-3f);
		CHECK(deskBldg.cascadeCount == 3u && deskBldg.mapSize == 2048u);
		CHECK(deskBldg.halfExtents[2] == 96.0f);
		CHECK(std::fabs(ActiveFadeDistance(deskBldg) - 92.0f) < 1e-3f);
		CHECK(mob.cascadeCount == 1u && mob.mapSize == 1024u);

		const float sunDir[3] = { 0.35f, 0.78f, 0.52f };
		const float focus[3] = { 12.3f, 2.0f, -45.7f };
		float vp[kMaxCascades][16] = {};
		CHECK(BuildCascades(vp, sunDir, focus, deskBldg));
		// Cascade 0 covers tighter area (10m) => larger reciprocal scale than cascade 2 (96m).
		const float scale0 = std::hypot(vp[0][0], vp[0][4], vp[0][8]);
		const float scale2 = std::hypot(vp[2][0], vp[2][4], vp[2][8]);
		CHECK(scale0 > scale2 * 8.0f);

		// Horizon/underground sun must be rejected.
		const float lowSun[3] = { 1.0f, 0.02f, 0.0f };
		CHECK(!BuildCascades(vp, lowSun, focus, desk));

		CHECK(SelectCascadeByDistance(5.0f, desk) == 0u);
		CHECK(SelectCascadeByDistance(18.0f, desk) == 1u);
		CHECK(SelectCascadeByDistance(18.0f, deskBldg) == 1u);
		CHECK(SelectCascadeByDistance(60.0f, deskBldg) == 2u);
		CHECK(SelectCascadeByDistance(120.0f, mob) == 0u);

		// Packed root screen motion in W row (push.model[3,7,11,15]) must be
		// restored to [0, 0, 0, 1] before lightVp * model multiplication.
		float packedModel[16] = {
			1,0,0, 0.25f,
			0,1,0, -0.5f,
			0,0,1, 0.75f,
			3,4,5, 0.0f
		};
		float cleanModel[16] = {};
		SanitizeAffineModel(cleanModel, packedModel);
		CHECK(cleanModel[3] == 0.0f && cleanModel[7] == 0.0f &&
		      cleanModel[11] == 0.0f && cleanModel[15] == 1.0f);
		CHECK(cleanModel[12] == 3.0f && cleanModel[13] == 4.0f && cleanModel[14] == 5.0f);
	}

	// 5. Semantic Action & Split Vehicle Remapping
	{
		using namespace VrControllerProfiles;
		CHECK(SemanticActionToPadTarget(SEMANTIC_FIRE, false) == ACTION_CIRCLE);
		CHECK(SemanticActionToPadTarget(SEMANTIC_ACCELERATE, true) == ACTION_CROSS);
		CHECK(SemanticActionToPadTarget(SEMANTIC_BRAKE, true) == ACTION_SQUARE);
		CHECK(SemanticActionToPadTarget(SEMANTIC_HANDBRAKE, true) == ACTION_R1);
		CHECK(PadTargetToSemanticAction(ACTION_CROSS, true) == SEMANTIC_ACCELERATE);
		CHECK(PadTargetToSemanticAction(ACTION_CROSS, false) == SEMANTIC_SPRINT);

		bool known = false;
		CHECK(DetectControllerFromPath("/interaction_profiles/htc/vive_focus3_controller", &known) == CONTROLLER_VIVE_FOCUS3 && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/facebook/touch_controller_pro", &known) == CONTROLLER_QUEST_TOUCH_PRO && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/hp/mixed_reality_controller", &known) == CONTROLLER_WMR && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/htc/vive_controller", &known) == CONTROLLER_VIVE_WAND && known);
		CHECK(DetectControllerFromPath("/interaction_profiles/playstation/psvr2_sense_controller", &known) == CONTROLLER_PSVR2_SENSE && known);
		CHECK(DetectControllerFromSystemName("PlayStation VR2", &known) == CONTROLLER_PSVR2_SENSE && known);
	}

	// 6. Multi-Worker QuestCdStream concurrent I/O pool
	{
		MockStreamCtx ctx;
		ctx.failFd = true;
		queststream::Queue q;
		q.Start(8, MockRead, &ctx, 3);
		CHECK(q.WorkerCount() == 3);

		std::vector<std::vector<uint8_t>> bufs(8, std::vector<uint8_t>(2048, 0));
		for(int ch = 0; ch < 7; ++ch)
			CHECK(q.Submit(ch, ch + 1, bufs[ch].data(), static_cast<uint64_t>(ch * 2048), 2048) == queststream::Queue::Accepted);
		CHECK(q.Submit(7, 99, bufs[7].data(), 0, 2048) == queststream::Queue::Accepted);

		for(int ch = 0; ch < 7; ++ch){
			CHECK(q.Sync(ch) == queststream::Queue::Idle);
			CHECK(bufs[ch][0] == static_cast<uint8_t>(((ch + 1) * 31u + ch * 2048u) & 0xFFu));
			CHECK(bufs[ch][2047] == static_cast<uint8_t>(((ch + 1) * 31u + ch * 2048u + 2047u) & 0xFFu));
		}
		CHECK(q.Sync(7) == queststream::Queue::Error);
		CHECK(ctx.totalReads.load() == 8);
		q.Stop();
		CHECK(q.WorkerCount() == 0);
	}

	if(gFailures != 0){
		std::fprintf(stderr, "test-vr-batch-c: %d failure(s)\n", gFailures);
		return 1;
	}
	std::puts("test-vr-batch-c: ALL PASSED");
	return 0;
}
