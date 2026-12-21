#pragma once
#include "RenderDebugCore.h"
namespace RenderDebug {
struct WorldStepOptions {
    bool multiAnchorMode = false;
    bool allowPedSpawn = true;
    bool allowTrafficSpawn = true;
};
void InitializeWorld();
void ShutdownWorld();
void ResetWorld(const Settings &settings,const Camera &camera);
void UpdateWorld(const Settings &settings,const Camera &camera,double elapsed,double step);
void UpdateWorld(const Settings &settings,const Camera &camera,double elapsed,double step,const WorldStepOptions &options);
void RenderWorld(const Settings &settings);
void SetView(const Camera &camera,const Settings &settings);
float LodDistanceMultiplier();
}
