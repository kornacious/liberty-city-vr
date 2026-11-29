#pragma once

#include "VehiclePlacement.h"

namespace VehicleMirrors {
using VehiclePlacement::Basis;
using VehiclePlacement::Values;
using VehiclePlacement::Vec;

enum { Left, Centre, Right, Count };
inline constexpr const char *names[] = {"Left mirror", "Rear-view mirror", "Right mirror"};
inline constexpr const char *frames[] = {"door_lf_hi_ok", "chassis_hi", "door_rf_hi_ok"};
inline int mountIndex(int model, int mirror, int set = 0)
{
    const bool bodyMounted = model == 101 ||
        (set == VehiclePlacement::TriPackSet &&
         (model == 93 || model == 96 || model == 97 || model == 121 || model == 127 ||
          model == 151 || model == 153));
    return bodyMounted ? Centre : mirror;
}
inline const char *mountName(int model, int mirror) { return frames[mountIndex(model, mirror)]; }
inline constexpr const char *prefixes[] = {"MirrorLeft", "MirrorCentre", "MirrorRight"};
enum Field { Enabled, X, Y, Z, Pitch, Yaw, Roll, Width, Height,
             AimPitch, AimYaw, AimRoll, DrawDistance, Resolution, UpdateInterval, FieldCount };
inline constexpr const char *fields[] = {"Enabled", "X", "Y", "Z", "Pitch", "Yaw", "Roll", "Width", "Height",
    "AimPitch", "AimYaw", "AimRoll", "DrawDistance", "Resolution", "UpdateInterval"};
inline constexpr const char *labels[] = {"Enabled", "Right", "Forward", "Up", "Pitch", "Yaw", "Roll", "Width", "Height",
    "Aim pitch", "Aim yaw", "Aim roll", "Draw distance", "Resolution", "Update rate"};
inline constexpr const char *resolutionNames[] = {"Low", "Standard", "High"};

struct Fit {
    int variant, model, mirror;
    Vec centre, right, up;
    float halfWidth, halfHeight;
    int corners;
    float outline[8][2];
};

// Mounts are in the named frame's coordinates. The outline is normalised to
// the fitted plane, which gives each mirror independent UVs and aspect.
inline const Fit fits[] = {
#include "VehicleMirrorFits.inc"
};

inline const Fit *findFit(int variant, int model, int mirror)
{
    for (const auto &fit : fits)
        if (fit.variant == variant && fit.model == model && fit.mirror == mirror)
            return &fit;
    return nullptr;
}

inline Fit fallback(int mirror)
{
    const bool centre = mirror == Centre;
    const float sign = mirror == Left ? -1.0f : 1.0f;
    return {0, 0, mirror, centre ? Vec(0, .35f, .55f) : Vec(sign*.07f, -.30f, .34f),
            {1,0,0}, {0,0,1}, centre ? .12f : .11f, centre ? .04f : .07f,
            4, {{-1,-1}, {1,-1}, {1,1}, {-1,1}}};
}

inline std::string key(int mirror, int field)
{
    return std::string(prefixes[mirror]) + fields[field];
}

inline void addDefaults(Values &values, int variant, int model)
{
    for (int mirror = 0; mirror < Count; mirror++) {
        const Fit *fit = findFit(variant, model, mirror);
        const Fit guess = fallback(mirror);
        values[key(mirror, 0)] = fit ? 1.0f : 0.0f;
        for (int field = 1; field < 7; field++) values[key(mirror, field)] = 0.0f;
        values[key(mirror, 7)] = (fit ? fit->halfWidth : guess.halfWidth)*200.0f;
        values[key(mirror, 8)] = (fit ? fit->halfHeight : guess.halfHeight)*200.0f;
        for (int field = AimPitch; field <= AimRoll; field++) values[key(mirror, field)] = 0.0f;
        values[key(mirror, DrawDistance)] = 100.0f;
        values[key(mirror, Resolution)] = 1.0f;
        values[key(mirror, UpdateInterval)] = 1.0f;
    }
}

inline Basis mounted(const Fit &fit, const Basis &parent, const Values &values)
{
    const int mirror = fit.mirror;
    Basis result;
    result.position = parent.point(fit.centre + Vec(values.at(key(mirror, 1)),
        values.at(key(mirror, 2)), values.at(key(mirror, 3)))*.01f);
    result.right = VehiclePlacement::unit(parent.vector(fit.right));
    result.forward = VehiclePlacement::unit(VehiclePlacement::cross(parent.vector(fit.up), result.right));
    result.up = VehiclePlacement::cross(result.right, result.forward);
    result.turn(values.at(key(mirror, 4)), values.at(key(mirror, 5)), values.at(key(mirror, 6)));
    return result;
}

inline Basis aimed(Basis pose, int mirror, const Values &values)
{
    pose.turn(values.at(key(mirror, AimPitch)), values.at(key(mirror, AimYaw)), values.at(key(mirror, AimRoll)));
    return pose;
}
}
