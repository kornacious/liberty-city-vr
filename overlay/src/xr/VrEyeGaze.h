#pragma once
#ifndef LIBERTYVR_VR_EYE_GAZE_H
#define LIBERTYVR_VR_EYE_GAZE_H

#include <algorithm>
#include <cmath>

namespace VrEyeGaze {

// Rotates VIEW-space forward (0, 0, -1) by an OpenXR gaze quaternion (x,y,z,w)
// and returns the unit gaze ray direction in VIEW space (+X right, +Y up, -Z forward).
inline bool DirectionFromQuat(const float q[4], float outDir[3])
{
	if(!q || !outDir)
		return false;
	const float x = q[0], y = q[1], z = q[2], w = q[3];
	const float len2 = x * x + y * y + z * z + w * w;
	if(len2 < 1e-6f)
		return false;
	const float inv = 1.0f / std::sqrt(len2);
	const float nx = x * inv, ny = y * inv, nz = z * inv, nw = w * inv;

	// Column 2 of rotation matrix (direction of +Z), negated for -Z forward.
	const float fx = -(2.0f * (nx * nz + nw * ny));
	const float fy = -(2.0f * (ny * nz - nw * nx));
	const float fz = -(1.0f - 2.0f * (nx * nx + ny * ny));
	const float flen = std::sqrt(fx * fx + fy * fy + fz * fz);
	if(flen < 1e-6f)
		return false;
	outDir[0] = fx / flen;
	outDir[1] = fy / flen;
	outDir[2] = fz / flen;
	return true;
}

// Projects a VIEW-space gaze direction (with dir[2] < 0 pointing forward) into
// normalized [0, 1] x [0, 1] UV coordinates (U: left->right, V: top->bottom)
// using an eye's asymmetric tangent bounds: tanLrtb = { tan(left), tan(right), tan(up), tan(down) }.
// Note OpenXR angles: angleLeft < 0, angleRight > 0, angleUp > 0, angleDown < 0.
inline bool ProjectDirectionToEyeUv(const float dir[3],
                                    const float tanLrtb[4],
                                    float outUv[2])
{
	if(!dir || !tanLrtb || !outUv)
		return false;
	if(dir[2] >= -0.05f) // looking backward or > ~87 deg off axis
		return false;

	const float invNegZ = 1.0f / (-dir[2]);
	const float tx = dir[0] * invNegZ;
	const float ty = dir[1] * invNegZ;

	const float tanLeft  = tanLrtb[0];
	const float tanRight = tanLrtb[1];
	const float tanUp    = tanLrtb[2];
	const float tanDown  = tanLrtb[3];

	const float width  = tanRight - tanLeft;
	const float height = tanUp - tanDown;
	if(width <= 1e-4f || height <= 1e-4f)
		return false;

	const float u = (tx - tanLeft) / width;
	// Top of image is tanUp -> V = 0; bottom is tanDown -> V = 1.
	const float v = (tanUp - ty) / height;

	outUv[0] = std::clamp(u, 0.05f, 0.95f);
	outUv[1] = std::clamp(v, 0.05f, 0.95f);
	return true;
}

inline bool ProjectGazeQuatToStereoUv(const float q[4],
                                      const float eyeTanLrtb[2][4],
                                      float outUv[2][2])
{
	float dir[3] = { 0.0f, 0.0f, -1.0f };
	if(!DirectionFromQuat(q, dir))
		return false;
	for(int eye = 0; eye < 2; ++eye){
		if(!ProjectDirectionToEyeUv(dir, eyeTanLrtb[eye], outUv[eye]))
			return false;
	}
	return true;
}

// Smooths gaze UV with fast saccade snap when eye jumps > saccadeThreshold.
inline void SmoothUv(float current[2], const float target[2],
                     float alpha = 0.45f, float saccadeThreshold = 0.08f)
{
	const float dx = target[0] - current[0];
	const float dy = target[1] - current[1];
	const float dist2 = dx * dx + dy * dy;
	if(dist2 >= saccadeThreshold * saccadeThreshold){
		current[0] = target[0];
		current[1] = target[1];
		return;
	}
	const float a = std::clamp(alpha, 0.05f, 1.0f);
	current[0] += dx * a;
	current[1] += dy * a;
}

} // namespace VrEyeGaze
#endif // LIBERTYVR_VR_EYE_GAZE_H
