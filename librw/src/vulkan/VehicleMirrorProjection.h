#pragma once

#include "PhysicalScopeMath.h"

namespace VehicleMirrorProjection {
inline void transform(float out[3], const float fold[16], const float value[3], bool point)
{
	for(int i = 0; i < 3; i++)
		out[i] = fold[i]*value[0] + fold[4+i]*value[1] + fold[8+i]*value[2] +
			(point ? fold[12+i] : 0.0f);
}

inline bool build(float out[16], float eye[3], float forward[3], const float fold[16],
    const float centre[3], const float right[3], const float up[3], const float normal[3],
    float halfWidth, float halfHeight, const float head[3], float drawDistance = 100.0f)
{
	using PhysicalScopeMath::dot;
	using PhysicalScopeMath::normalise;
	float delta[3], reflected[3], r[3], u[3];
	for(int i = 0; i < 3; i++) delta[i] = head[i]-centre[i];
	const float distance = dot(delta, normal);
	if(!isfinite(distance) || distance < 0.025f || distance > 4.0f ||
	   !isfinite(drawDistance) || drawDistance < 1.0f || !isfinite(halfWidth) || !isfinite(halfHeight) || halfWidth < 0.005f || halfHeight < 0.005f)
		return false;
	for(int i = 0; i < 3; i++) reflected[i] = head[i]-2.0f*distance*normal[i];
	transform(eye, fold, reflected, true);
	transform(r, fold, right, false);
	transform(u, fold, up, false);
	transform(forward, fold, normal, false);
	if(!normalise(r) || !normalise(u) || !normalise(forward)) return false;
	const float x = dot(delta, right), y = dot(delta, up);
	const float nearZ = distance + 0.001f;
	const float farZ = distance + drawDistance;
	const float depthScale = farZ/(farZ-nearZ);
	// Reverse U in the mirror surface to keep the ordinary scene winding.
	for(int i = 0; i < 3; i++){
		out[4*i] = -(distance*r[i]+x*forward[i])/halfWidth;
		out[4*i+1] = -(distance*u[i]+y*forward[i])/halfHeight;
		out[4*i+2] = depthScale*forward[i];
		out[4*i+3] = forward[i];
	}
	for(int row = 0; row < 4; row++)
		out[12+row] = -(out[row]*eye[0]+out[4+row]*eye[1]+out[8+row]*eye[2]);
	out[14] -= depthScale*nearZ;
	return true;
}

inline bool sphereVisible(const float m[16], const float sphere[4])
{
	if(!PhysicalScopeMath::sphereVisible(m, sphere)) return false;
	const float farPlane[3] = {m[3]-m[2], m[7]-m[6], m[11]-m[10]};
	return PhysicalScopeMath::dot(farPlane, sphere)+m[15]-m[14] >=
		-sphere[3]*sqrtf(PhysicalScopeMath::dot(farPlane, farPlane));
}
}
