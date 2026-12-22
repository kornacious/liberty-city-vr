#pragma once
#ifndef LIBERTYVR_SERVER_WORLD_RUNTIME_H
#define LIBERTYVR_SERVER_WORLD_RUNTIME_H

#include "RenderDebugCore.h"

#include <cstddef>
#include <cstdint>

namespace ServerWorldRuntime {

struct EnvironmentConfig {
	double hour = 12.0;
	bool clock = false;
	int weather = 0;
	int nextWeather = 0;
	double weatherBlend = 0.0;
	bool paused = false;
	bool traffic = true;
	bool pedestrians = true;
};

struct ObserverRenderConfig {
	int width = 1280;
	int height = 720;
	double nearClip = 0.1;
	double farClip = 1500.0;
};

struct SimClusterAnchor {
	float x = 0.0f;
	float y = 0.0f;
	float z = 0.0f;
	bool allowTrafficSpawn = true;
	bool allowPedSpawn = true;
	uint16_t vehicleDeficit = 0;
	uint16_t pedDeficit = 0;
};

// Lifecycle of the authoritative dedicated multiplayer re3 world (decoupled from DebugWorld).
void Initialize();
void Reset(const EnvironmentConfig &env, const RenderDebug::Camera &initialView);
void Shutdown();

// Flush all dynamic entities (ambient/police/emergency/helis/fires/accidents) back to 0 when
// the server transitions to dormant idle (0 players connected) or stops hosting.
void FlushDynamicWorldToDormant();

// Advance authoritative server simulation strictly around active player clusters.
// When clusterCount == 0 (no connected players), the world remains dormant (0 spawning, 0 physics)
// so observer camera movement never influences the world.
void StepSimulation(const EnvironmentConfig &env,
                    double elapsedSec,
                    double stepSec,
                    const SimClusterAnchor *clusters,
                    size_t clusterCount);

// Strictly read-only 3D observer render pass: temporarily binds TheCamera to observerCam for
// Vulkan rendering, then restores the previous simulation anchor camera state immediately.
void RenderObserverView(const RenderDebug::Camera &observerCam,
                        const ObserverRenderConfig &rc);

bool IsWorldDormant();

} // namespace ServerWorldRuntime

#endif // LIBERTYVR_SERVER_WORLD_RUNTIME_H
