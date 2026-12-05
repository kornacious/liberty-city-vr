#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <cassert>
#include "../rwbase.h"
#include "../rwerror.h"
#include "../rwplg.h"
#include "../rwrender.h"
#include "../rwpipeline.h"
#include "../rwobjects.h"
#include "../rwengine.h"
#include "../rwanim.h"
#include "../rwplugins.h"
#include "rwvk.h"
#include "rwvkimpl.h"
#include "NeoRim.h"

#ifdef RW_VULKAN
namespace rw { namespace vulkan {
namespace {
constexpr unsigned HizSize = 64;
constexpr unsigned HizLevels = 7; // 64, 32, 16, 8, 4, 2, 1
constexpr unsigned HizTotalTexels = 4096 + 1024 + 256 + 64 + 16 + 4 + 1;
constexpr unsigned HizLevelOffsets[HizLevels] = { 0, 4096, 5120, 5376, 5440, 5456, 5460 };
constexpr unsigned HizLevelDims[HizLevels] = { 64, 32, 16, 8, 4, 2, 1 };

bool enabled = false;
bool gpuHizReady = false;
uint32 gpuHizViews = 0;
float gpuHizPyramid[2][HizTotalTexels];
float gpuHizClip[2][16];
float gpuHizMotionPad = 1.0f;
bool gpuHizAllowEdgeClamp = true;
WorldOcclusion::Stats stats;
WorldOcclusion::AdaptiveGate adaptiveGate;
bool wantGpuHizNextFrame = false;
uint32 observedCandidates = 0;

void multiply4x4(const float a[16], const float b[16], float out[16])
{
	for(unsigned col = 0; col < 4; ++col){
		for(unsigned row = 0; row < 4; ++row){
			out[col * 4 + row] =
				a[0 * 4 + row] * b[col * 4 + 0] +
				a[1 * 4 + row] * b[col * 4 + 1] +
				a[2 * 4 + row] * b[col * 4 + 2] +
				a[3 * 4 + row] * b[col * 4 + 3];
		}
	}
}

void multiply4x4Affine(const float a[16], const Matrix *ltm, float out[16])
{
	const float col0[3] = { ltm->right.x, ltm->right.y, ltm->right.z };
	const float col1[3] = { ltm->up.x,    ltm->up.y,    ltm->up.z    };
	const float col2[3] = { ltm->at.x,    ltm->at.y,    ltm->at.z    };
	const float col3[3] = { ltm->pos.x,   ltm->pos.y,   ltm->pos.z   };
	for(unsigned row = 0; row < 4; ++row){
		const float a0 = a[0 + row], a1 = a[4 + row], a2 = a[8 + row], a3 = a[12 + row];
		out[0 + row]  = a0 * col0[0] + a1 * col0[1] + a2 * col0[2];
		out[4 + row]  = a0 * col1[0] + a1 * col1[1] + a2 * col1[2];
		out[8 + row]  = a0 * col2[0] + a1 * col2[1] + a2 * col2[2];
		out[12 + row] = a0 * col3[0] + a1 * col3[1] + a2 * col3[2] + a3;
	}
}

void playToWorldPoint(const float m[16], const float p[3], float out[3])
{
	const float tx = p[0] - m[12];
	const float ty = p[1] - m[13];
	const float tz = p[2] - m[14];
	out[0] = m[0] * tx + m[1] * ty + m[2] * tz;
	out[1] = m[4] * tx + m[5] * ty + m[6] * tz;
	out[2] = m[8] * tx + m[9] * ty + m[10] * tz;
}

WorldOcclusion::AdaptiveGate::Pose currentWorldGatePose(void)
{
	WorldOcclusion::AdaptiveGate::Pose pose;
	const float *m = gvk.worldToPlay;
	if(m[15] == 0.0f)
		return pose;
	playToWorldPoint(m, gvk.headPosition, pose.pos);
	if(!std::isfinite(pose.pos[0]) || !std::isfinite(pose.pos[1]) || !std::isfinite(pose.pos[2]))
		return {};
	float pf[4] = {};
	NeoRim::CameraForward(gvk.headQuat, pf);
	const float fx = m[0] * pf[0] + m[1] * pf[1] + m[2] * pf[2];
	const float fy = m[4] * pf[0] + m[5] * pf[1] + m[6] * pf[2];
	const float fz = m[8] * pf[0] + m[9] * pf[1] + m[10] * pf[2];
	const float lenSq = fx * fx + fy * fy + fz * fz;
	if(!std::isfinite(lenSq) || lenSq < 1e-6f)
		return {};
	const float invLen = 1.0f / std::sqrt(lenSq);
	pose.forward[0] = fx * invLen;
	pose.forward[1] = fy * invLen;
	pose.forward[2] = fz * invLen;
	pose.valid = true;
	return pose;
}

bool mainViewForOcclusion(void)
{
	return gvk.inFrame && gvk.firstPersonActive &&
		!gvk.wristPanelOffscreen && !fullSceneAuxiliaryCaptureActive() &&
		!gvk.im3dWaterDraw && gvk.sgsrMode == SGSR_OFF;
}

bool hizBoxHiddenEye(unsigned eye, float left, float right, float bottom, float top, float nearDepth)
{
	if(!std::isfinite(nearDepth) || nearDepth <= 0.0f || nearDepth >= 1.0f)
		return false;
	if(!std::isfinite(left) || !std::isfinite(right) || !std::isfinite(bottom) || !std::isfinite(top))
		return false;
	left -= gpuHizMotionPad;
	right += gpuHizMotionPad;
	bottom -= gpuHizMotionPad;
	top += gpuHizMotionPad;
	if(left >= right || bottom >= top)
		return false;
	// If the camera is rotating noticeably, fail open if the box spills off-edge.
	if(!gpuHizAllowEdgeClamp && (left < 0.0f || bottom < 0.0f || right > float(HizSize) || top > float(HizSize)))
		return false;
	if(right <= 0.0f || top <= 0.0f || left >= float(HizSize) || bottom >= float(HizSize))
		return false;

	const int x0 = std::max(0, std::min(int(HizSize) - 1, int(std::floor(left))));
	const int y0 = std::max(0, std::min(int(HizSize) - 1, int(std::floor(bottom))));
	const int x1 = std::max(x0, std::min(int(HizSize) - 1, int(std::ceil(right)) - 1));
	const int y1 = std::max(y0, std::min(int(HizSize) - 1, int(std::ceil(top)) - 1));

	const int span = std::max(x1 - x0 + 1, y1 - y0 + 1);
	unsigned mip = 0;
	while(mip + 1 < HizLevels && (span >> mip) > 2)
		++mip;

	const int mx0 = x0 >> mip;
	const int my0 = y0 >> mip;
	const int mx1 = x1 >> mip;
	const int my1 = y1 >> mip;
	const unsigned dim = HizLevelDims[mip];
	const float *level = gpuHizPyramid[eye] + HizLevelOffsets[mip];

	for(int y = my0; y <= my1; ++y){
		const unsigned rowOff = unsigned(y) * dim;
		for(int x = mx0; x <= mx1; ++x){
			++stats.queryTests;
			const float d = level[rowOff + unsigned(x)];
			if(d >= 0.99999f || nearDepth <= d + WorldOcclusion::HizDepthGuard(d))
				return false;
		}
	}
	return true;
}

bool testAabbEye(unsigned eye, const float mat[16], const float minP[3], const float maxP[3])
{
	const float sx = maxP[0] - minP[0];
	const float sy = maxP[1] - minP[1];
	const float sz = maxP[2] - minP[2];
	const float halfHiz = float(HizSize) * 0.5f;
	float b[4], dx[4], dy[4], dz[4];
	for(unsigned r = 0; r < 4; ++r){
		b[r] = mat[r] * minP[0] + mat[4 + r] * minP[1] + mat[8 + r] * minP[2] + mat[12 + r];
		dx[r] = mat[r] * sx;
		dy[r] = mat[4 + r] * sy;
		dz[r] = mat[8 + r] * sz;
	}
	float left = 1e30f, right = -1e30f, bottom = 1e30f, top = -1e30f, nearDepth = 1.0f;
	for(unsigned c = 0; c < 8; ++c){
		const float cx = b[0] + ((c & 1) ? dx[0] : 0.0f) + ((c & 2) ? dy[0] : 0.0f) + ((c & 4) ? dz[0] : 0.0f);
		const float cy = b[1] + ((c & 1) ? dx[1] : 0.0f) + ((c & 2) ? dy[1] : 0.0f) + ((c & 4) ? dz[1] : 0.0f);
		const float cz = b[2] + ((c & 1) ? dx[2] : 0.0f) + ((c & 2) ? dy[2] : 0.0f) + ((c & 4) ? dz[2] : 0.0f);
		const float cw = b[3] + ((c & 1) ? dx[3] : 0.0f) + ((c & 2) ? dy[3] : 0.0f) + ((c & 4) ? dz[3] : 0.0f);
		// Fail open conservatively if any AABB corner crosses behind the near plane.
		if(!std::isfinite(cw) || cw <= 0.05f || !std::isfinite(cz) || cz <= 0.0f || cz >= cw){
			++stats.invalid;
			++stats.queryInvalid;
			return false;
		}
		const float invW = 1.0f / cw;
		const float sxp = (cx * invW + 1.0f) * halfHiz;
		const float syp = (cy * invW + 1.0f) * halfHiz;
		const float szp = cz * invW;
		if(sxp < left) left = sxp;
		if(sxp > right) right = sxp;
		if(syp < bottom) bottom = syp;
		if(syp > top) top = syp;
		if(szp < nearDepth) nearDepth = szp;
	}
	return hizBoxHiddenEye(eye, left, right, bottom, top, nearDepth);
}

bool testAabbWithMatrix(const float m[2][16], const float minP[3], const float maxP[3])
{
	const unsigned views = gpuHizViews > 1 ? 2u : 1u;
	for(unsigned e = 0; e < views; ++e){
		if(!testAabbEye(e, m[e], minP, maxP))
			return false;
	}
	return true;
}
} // namespace

void setWorldOcclusionEnabled(bool32 value)
{
	if(enabled != (value != 0)){
		flushStaticInstances();
		enabled = value != 0;
		adaptiveGate.Reset();
		wantGpuHizNextFrame = false;
		observedCandidates = 0;
		if(!enabled)
			gpuHizReady = false;
	}
}

bool32 getWorldOcclusionEnabled(void)
{
	return enabled ? 1 : 0;
}

void clearGpuWorldOcclusion(void)
{
	gpuHizReady = false;
}

bool32 isGpuWorldOcclusionActive(void)
{
	return (enabled && gpuHizReady) ? 1 : 0;
}

bool32 shouldRecordGpuWorldOcclusion(void)
{
	return (enabled && wantGpuHizNextFrame) ? 1 : 0;
}

void resetWorldOcclusion(void)
{
	if(enabled && gvk.firstPersonActive)
		wantGpuHizNextFrame = adaptiveGate.Step(
			observedCandidates, stats.rejected, stats.indices,
			gpuHizReady, currentWorldGatePose());
	else{
		adaptiveGate.Reset();
		wantGpuHizNextFrame = false;
	}
	observedCandidates = 0;
	stats = {};
}

WorldOcclusion::Stats getWorldOcclusionStats(void)
{
	return stats;
}

WorldOcclusion::Preview getWorldOcclusionPreview(void)
{
	WorldOcclusion::Preview out;
	out.valid = enabled && gpuHizReady;
	if(!out.valid)
		return out;
	const unsigned views = gpuHizViews > 1 ? 2u : 1u;
	for(unsigned e = 0; e < 2; ++e){
		const float *mip0 = gpuHizPyramid[e < views ? e : 0];
		for(unsigned y = 0; y < WorldOcclusion::Size; ++y){
			const unsigned sy = (y * HizSize) / WorldOcclusion::Size;
			for(unsigned x = 0; x < WorldOcclusion::Size; ++x){
				const unsigned sx = (x * HizSize) / WorldOcclusion::Size;
				out.eye[e][y * WorldOcclusion::Size + x] =
					WorldOcclusion::PreviewValue(double(mip0[sy * HizSize + sx]));
			}
		}
	}
	return out;
}

void ingestGpuWorldOcclusion(const float32 *cells64x64, uint32 viewCount,
                             const float32 viewProj[2][16],
                             const float32 worldToPlay[16],
                             const float32 headPos[3],
                             const float32 headQuat[4])
{
	gpuHizReady = false;
	if(!enabled || cells64x64 == nil || viewCount == 0 || viewCount > 2)
		return;
	const auto started = std::chrono::steady_clock::now();

	// Guard against teleports, cutscenes, or violent head whips, measuring both
	// play-space head movement and world-space travel (e.g. riding a train or fast car).
	const float dx = gvk.headPosition[0] - headPos[0];
	const float dy = gvk.headPosition[1] - headPos[1];
	const float dz = gvk.headPosition[2] - headPos[2];
	const float localMoveDist = std::sqrt(dx * dx + dy * dy + dz * dz);
	float currWorldHead[3], prevWorldHead[3];
	playToWorldPoint(gvk.worldToPlay, gvk.headPosition, currWorldHead);
	playToWorldPoint(worldToPlay, headPos, prevWorldHead);
	const float wdx = currWorldHead[0] - prevWorldHead[0];
	const float wdy = currWorldHead[1] - prevWorldHead[1];
	const float wdz = currWorldHead[2] - prevWorldHead[2];
	const float worldMoveDist = std::sqrt(wdx * wdx + wdy * wdy + wdz * wdz);
	const float moveDist = std::max(localMoveDist, worldMoveDist);
	float qdot = std::abs(
		gvk.headQuat[0] * headQuat[0] +
		gvk.headQuat[1] * headQuat[1] +
		gvk.headQuat[2] * headQuat[2] +
		gvk.headQuat[3] * headQuat[3]);
	if(qdot > 1.0f) qdot = 1.0f;
	const float angleDeg = 2.0f * std::acos(qdot) * 57.2957795f;
	if(!std::isfinite(moveDist) || !std::isfinite(angleDeg) ||
	   moveDist > 4.0f || angleDeg > 20.0f){
		++stats.invalid;
		return;
	}
	gpuHizMotionPad = WorldOcclusion::HizMotionPad(angleDeg, moveDist);
	gpuHizAllowEdgeClamp = WorldOcclusion::HizAllowEdgeClamp(angleDeg, moveDist);

	gpuHizViews = viewCount;
	for(unsigned e = 0; e < viewCount; ++e)
		multiply4x4(viewProj[e], worldToPlay, gpuHizClip[e]);

	uint32 covered[2] = { 0, 0 };
	for(unsigned e = 0; e < viewCount; ++e){
		const float *src = cells64x64 + e * (HizSize * HizSize);
		float *dst0 = gpuHizPyramid[e];
		// Conservative 3x3 clamped max-depth dilation: erodes thin poles/hands
		// without creating any edge border gap on full-screen walls.
		for(int y = 0; y < int(HizSize); ++y){
			const int ym = std::max(0, y - 1);
			const int yp = std::min(int(HizSize) - 1, y + 1);
			for(int x = 0; x < int(HizSize); ++x){
				const int xm = std::max(0, x - 1);
				const int xp = std::min(int(HizSize) - 1, x + 1);
				float d = src[y * int(HizSize) + x];
				d = std::max(d, src[ym * int(HizSize) + x]);
				d = std::max(d, src[yp * int(HizSize) + x]);
				d = std::max(d, src[y * int(HizSize) + xm]);
				d = std::max(d, src[y * int(HizSize) + xp]);
				d = std::max(d, src[ym * int(HizSize) + xm]);
				d = std::max(d, src[ym * int(HizSize) + xp]);
				d = std::max(d, src[yp * int(HizSize) + xm]);
				d = std::max(d, src[yp * int(HizSize) + xp]);
				if(!std::isfinite(d) || d <= 0.0f || d >= 1.0f)
					d = 1.0f;
				else
					++covered[e];
				dst0[y * int(HizSize) + x] = d;
			}
		}
		// Build Hi-Z mip levels 1..6 (32x32 down to 1x1) using 2x2 max-depth.
		for(unsigned lvl = 1; lvl < HizLevels; ++lvl){
			const unsigned prevDim = HizLevelDims[lvl - 1];
			const unsigned dim = HizLevelDims[lvl];
			const float *prev = gpuHizPyramid[e] + HizLevelOffsets[lvl - 1];
			float *curr = gpuHizPyramid[e] + HizLevelOffsets[lvl];
			for(unsigned y = 0; y < dim; ++y){
				const unsigned py = y * 2;
				for(unsigned x = 0; x < dim; ++x){
					const unsigned px = x * 2;
					const float d00 = prev[py * prevDim + px];
					const float d10 = prev[py * prevDim + px + 1];
					const float d01 = prev[(py + 1) * prevDim + px];
					const float d11 = prev[(py + 1) * prevDim + px + 1];
					curr[y * dim + x] = std::max(std::max(d00, d10), std::max(d01, d11));
				}
			}
		}
	}
	if(viewCount == 1)
		covered[1] = covered[0];
	const unsigned scaleNum = WorldOcclusion::Size * WorldOcclusion::Size;
	const unsigned scaleDen = HizSize * HizSize;
	stats.builds = 1;
	stats.occluders = 1;
	stats.leftCells = (covered[0] * scaleNum + scaleDen / 2) / scaleDen;
	stats.rightCells = (covered[1] * scaleNum + scaleDen / 2) / scaleDen;
	stats.cells = stats.leftCells + stats.rightCells;
	gpuHizReady = covered[0] > 0 && covered[1] > 0;
	const auto finished = std::chrono::steady_clock::now();
	stats.buildMs += std::chrono::duration<double, std::milli>(finished - started).count();
}

bool32 beginWorldOcclusion(void)
{
	// GPU Hi-Z builds directly from the previous frame's completed depth buffer
	// in beginFrame(); skip the legacy CPU triangle rasterizer completely.
	return 0;
}

void addWorldOccluder(Atomic *, int32) {}
void finishWorldOcclusion(void) {}

bool32 isWorldBoundsOccluded(const float32 minWorld[3], const float32 maxWorld[3],
                             float32 expandMeters)
{
	if(!enabled || !gpuHizReady || !mainViewForOcclusion())
		return 0;
	if(physicalScopeCaptureActive()){
		const float32 centre[3] = {
			(minWorld[0] + maxWorld[0]) * 0.5f,
			(minWorld[1] + maxWorld[1]) * 0.5f,
			(minWorld[2] + maxWorld[2]) * 0.5f
		};
		const float32 dx = maxWorld[0] - minWorld[0];
		const float32 dy = maxWorld[1] - minWorld[1];
		const float32 dz = maxWorld[2] - minWorld[2];
		const float32 radius = 0.5f * std::sqrt(dx * dx + dy * dy + dz * dz) +
			std::max(0.0f, expandMeters);
		if(isVehicleMirrorWorldSphereVisible(centre, radius))
			return 0;
	}
	const bool measure = gvk.frameTimestampEnabled != 0;
	const auto started = measure ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
	++stats.candidates;
	const float minP[3] = {
		minWorld[0] - expandMeters,
		minWorld[1] - expandMeters,
		minWorld[2] - expandMeters
	};
	const float maxP[3] = {
		maxWorld[0] + expandMeters,
		maxWorld[1] + expandMeters,
		maxWorld[2] + expandMeters
	};
	const bool hidden = testAabbWithMatrix(gpuHizClip, minP, maxP);
	if(hidden)
		++stats.rejected;
	else
		++stats.visible;
	if(measure)
		stats.queryMs += std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - started).count();
	return hidden ? 1 : 0;
}

bool32 isWorldOccludedNoAuxCheck(Atomic *a)
{
	if(!enabled || !mainViewForOcclusion() || !gstate.zTestEnabled)
		return 0;
	++observedCandidates;
	if(!gpuHizReady)
		return 0;
	if(!a || !a->getFrame() || !a->geometry || !a->geometry->instData ||
	   a->geometry->instData->platform != PLATFORM_VULKAN)
		return 0;
	auto *h = (InstanceDataHeader *)a->geometry->instData;
	if(!h->orderBoundsValid)
		return 0;
	const bool measure = gvk.frameTimestampEnabled != 0;
	const auto started = measure ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
	++stats.candidates;
	const Matrix *ltm = a->getFrame()->getLTM();
	float mat[16];
	multiply4x4Affine(gpuHizClip[0], ltm, mat);
	bool hidden = testAabbEye(0, mat, h->orderMin, h->orderMax);
	if(hidden && gpuHizViews > 1){
		multiply4x4Affine(gpuHizClip[1], ltm, mat);
		hidden = testAabbEye(1, mat, h->orderMin, h->orderMax);
	}
	if(hidden){
		++stats.rejected;
		stats.indices += h->totalNumIndex;
		stats.vertices += h->totalNumVertex;
	}else{
		++stats.visible;
	}
	if(measure)
		stats.queryMs += std::chrono::duration<double, std::milli>(
			std::chrono::steady_clock::now() - started).count();
	return hidden ? 1 : 0;
}

bool32 isWorldOccluded(Atomic *a)
{
	if(!enabled || !gpuHizReady || !mainViewForOcclusion() || !gstate.zTestEnabled)
		return 0;
	if(auxiliaryCaptureNeedsAtomic(a))
		return 0;
	return isWorldOccludedNoAuxCheck(a);
}
} }
#endif
