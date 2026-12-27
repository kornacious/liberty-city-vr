#pragma once

#include <algorithm>
#include <cmath>

namespace DesktopIm2D {

// Pure math helper matching android_main.cpp's OpenXR play-space Im2D screen-plane
// transform. Maps screen pixel coordinates [0..screenWidth] x [0..screenHeight]
// onto a plane at z = -distance in camera/play space (+X right, +Y up, -Z forward),
// matching Scene.camera's viewWindow (tanHalfFovX, tanHalfFovY) so rw_im2d.vert
// reconstructs world-space sprites (particles, coronas, clouds, rain, weapon FX)
// at their true camera depth instead of dividing by panel == 0.0 -> NaN.
inline void BuildTransformFromViewWindow(float viewWindowX, float viewWindowY,
                                         int screenWidth, int screenHeight,
                                         float im2dWorldOut[16],
                                         float originOut[3],
                                         float &distanceOut,
                                         float distance = 2.0f)
{
	for(int i = 0; i < 16; ++i)
		im2dWorldOut[i] = 0.0f;
	const float safeDist = distance > 0.01f ? distance : 2.0f;
	const float safeScreenW = screenWidth > 0 ? float(screenWidth) : 1.0f;
	const float safeScreenH = screenHeight > 0 ? float(screenHeight) : 1.0f;
	const float planeWidth = 2.0f * safeDist * viewWindowX;
	const float planeHeight = 2.0f * safeDist * viewWindowY;

	im2dWorldOut[0] = planeWidth / safeScreenW;
	im2dWorldOut[5] = -planeHeight / safeScreenH;
	im2dWorldOut[10] = 1.0f;
	im2dWorldOut[12] = -planeWidth * 0.5f;
	im2dWorldOut[13] = planeHeight * 0.5f;
	im2dWorldOut[14] = -safeDist;
	im2dWorldOut[15] = 1.0f;

	originOut[0] = 0.0f;
	originOut[1] = 0.0f;
	originOut[2] = 0.0f;
	distanceOut = safeDist;
}

inline void BuildTransformFromFov(float horizontalFovDeg,
                                  int viewportWidth, int viewportHeight,
                                  int screenWidth, int screenHeight,
                                  float im2dWorldOut[16],
                                  float originOut[3],
                                  float &distanceOut,
                                  float distance = 2.0f)
{
	const float clampedFov = std::clamp(horizontalFovDeg, 10.0f, 170.0f);
	const double halfRad = double(clampedFov) * 3.141592653589793 / 360.0;
	const float vwX = float(std::tan(halfRad));
	const float vwY = float(double(vwX) * double(std::max(1, viewportHeight)) / double(std::max(1, viewportWidth)));
	BuildTransformFromViewWindow(vwX, vwY, screenWidth, screenHeight,
	                             im2dWorldOut, originOut, distanceOut, distance);
}

#ifdef RW_VULKAN
inline void ApplyFromViewWindow(float viewWindowX, float viewWindowY,
                                int screenWidth, int screenHeight,
                                float distance = 2.0f)
{
	float im2dWorld[16];
	float origin[3];
	float outDist = 2.0f;
	BuildTransformFromViewWindow(viewWindowX, viewWindowY, screenWidth, screenHeight,
	                             im2dWorld, origin, outDist, distance);
	rw::vulkan::setIm2DTransform(im2dWorld, outDist, origin);
}
#endif

} // namespace DesktopIm2D
