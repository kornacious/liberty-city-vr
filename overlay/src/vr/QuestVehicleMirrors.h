#pragma once

#include <cstring>
#include <utility>
#include "VehicleMirrors.h"
#include "VrHapticProfiles.h"
#include "android.h"
#include "platform_android.h"
#ifdef RW_VULKAN
#include <vulkan/rwvk.h>
#endif
#include "OculusVR.h"
#include "ModelSets.h"
#include "NodeName.h"
#include "GameRenderCommand.h"
#include "Vehicle.h"
#include "VisibilityPlugins.h"
#include "PlayerInfo.h"

namespace QuestVehicleMirrors {
using namespace VehicleMirrors;

inline constexpr int CategoryRow = 2;
inline constexpr int FirstField = 3;
inline constexpr int ResetRow = FirstField + AimPitch;
inline constexpr int BackRow = ResetRow + 1;
inline constexpr int MenuRows = BackRow + 1;
#ifdef __ANDROID__
inline constexpr bool defaultVisible = false;
#else
inline constexpr bool defaultVisible = true;
#endif
inline int selectedMirror = Centre;
inline bool aimAndQuality = false;
inline bool visible = defaultVisible;
inline bool loaded = false;
inline char status[96] = "";
inline constexpr const char *settings = ".\\vr_settings.ini";

inline void Load()
{
    if (loaded) return;
    visible = GetPrivateProfileIntA("VR", "VehicleMirrors", defaultVisible, settings) != 0;
    loaded = true;
}

inline CVehicle *Vehicle()
{
    CVehicle *car = FindPlayerVehicle();
    if (!car || !car->IsCar() || car->IsRealHeli() || car->IsRealPlane() ||
        !OculusVR::IsVehicleMirrorDrivingActive(car)) return nil;
    return car;
}

inline Values GetValues(CVehicle *car)
{
    Values values;
    const int model = car->GetModelIndex();
    const int set = ModelSets::GetVehiclePlacementSet(model);
    addDefaults(values, set, model);
    return VehiclePlacement::resolve(VehiclePlacement::runtime(), set, model, values);
}

inline int MenuField(int row)
{
    return row-FirstField+(aimAndQuality ? AimPitch : Enabled);
}

inline bool MenuRowVisible(int row)
{
    return row < FirstField || row >= ResetRow || MenuField(row) < FieldCount;
}

inline const char *Status()
{
    if (status[0]) return status;
    return aimAndQuality ? "AIM CHANGES THE REFLECTION INSIDE THE GLASS" : "POSITION OFFSETS / WIDTH AND HEIGHT IN CM";
}

inline void MenuRow(int row, char *text, int length)
{
    Load();
    CVehicle *car = Vehicle();
    if (row == 0) std::snprintf(text, length, "LIVE MIRRORS  < %s >", visible ? "ON" : "OFF");
    else if (row == 1) std::snprintf(text, length, "MIRROR  < %s >", names[selectedMirror]);
    else if (row == CategoryRow) std::snprintf(text, length, "ADJUST  < %s >", aimAndQuality ? "AIM AND QUALITY" : "PLACEMENT");
    else if (row == ResetRow) std::snprintf(text, length, "RESET THIS MIRROR");
    else if (row == BackRow) std::snprintf(text, length, "BACK");
    else if (!car) std::snprintf(text, length, "%s  < ENTER A CAR >", labels[MenuField(row)]);
    else {
        const int field = MenuField(row);
        const float value = GetValues(car).at(key(selectedMirror, field));
        if (field == Enabled) std::snprintf(text, length, "ENABLED  < %s >", value ? "YES" : "NO");
        else if (field == Resolution) {
            int32 width, height;
            rw::vulkan::getVehicleMirrorResolution(selectedMirror, int(std::lround(value)), width, height);
            std::snprintf(text, length, "RESOLUTION  < %d x %d >", width, height);
        } else if (field == UpdateInterval) {
            if (value < 1.5f) std::snprintf(text, length, "UPDATE RATE  < EVERY FRAME >");
            else std::snprintf(text, length, "UPDATE RATE  < EVERY %d FRAMES >", int(std::lround(value)));
        } else {
            const bool angle = (field >= Pitch && field <= Roll) || (field >= AimPitch && field <= AimRoll);
            std::snprintf(text, length, "%s  < %.1f %s >", labels[field], value,
                          angle ? "DEG" : field == DrawDistance ? "M" : "CM");
        }
    }
}

inline void MenuAction(int row, int direction)
{
    Load();
    if (row == 0) {
        if (WritePrivateProfileStringA("VR", "VehicleMirrors", visible ? "0" : "1", settings))
            visible = !visible;
        else std::snprintf(status, sizeof(status), "SETTING SAVE FAILED");
        return;
    }
    if (row == 1) {
        selectedMirror = (selectedMirror + (direction < 0 ? Count-1 : 1)) % Count;
        return;
    }
    if (row == CategoryRow) {
        aimAndQuality = !aimAndQuality;
        status[0] = 0;
        return;
    }
    CVehicle *car = Vehicle();
    if (!car || !MenuRowVisible(row)) return;
    auto &store = VehiclePlacement::runtime();
    auto next = store.personal;
    const int model = car->GetModelIndex();
    auto &entry = next.entries[VehiclePlacement::section(ModelSets::GetVehiclePlacementSet(model), model)];
    if (row == ResetRow) {
        for (int field = 0; field < FieldCount; field++) entry.erase(key(selectedMirror, field));
    } else {
        const int field = MenuField(row);
        const auto name = key(selectedMirror, field);
        const float value = GetValues(car).at(name);
        float lo, hi;
        VehiclePlacement::limits(name, lo, hi);
        const bool discrete = field == Resolution || field == UpdateInterval;
        const float step = field == DrawDistance ? 10.0f : (field >= AimPitch || (field >= Pitch && field <= Roll)) ? 1.0f : .5f;
        const float adjusted = discrete ? std::round(value)+(direction < 0 ? -1 : 1) : value+direction*step;
        entry[name] = field == Enabled ? (value ? 0.0f : 1.0f) : std::max(lo, std::min(hi, adjusted));
    }
    std::string error;
    if (next.save(VehiclePlacement::personalPath(), error)) {
        store.personal = std::move(next);
        std::snprintf(status, sizeof(status), "%s", row == ResetRow ? "MIRROR RESET" : "MIRROR PLACEMENT SAVED");
    } else std::snprintf(status, sizeof(status), "PLACEMENT SAVE FAILED");
}

#ifdef RW_VULKAN
static_assert(int(Count) == int(rw::vulkan::VEHICLE_MIRROR_COUNT));
struct Surface {
    Fit fit;
    Basis pose;
    float halfWidth, halfHeight;
    bool active;
};

inline Surface surfaces[Count];
inline CVehicle *lastCar;
inline int lastModel = -1;
inline bool reuseImage;

inline RpAtomic *FindMount(RpAtomic *atomic, void *data)
{
    if (!(RpAtomicGetFlags(atomic) & rpATOMICRENDER) ||
        (CVisibilityPlugins::GetAtomicId(atomic) & ATOMIC_FLAG_DAM)) return atomic;
    auto mounts = static_cast<RwFrame **>(data);
    RwFrame *frame = RpAtomicGetFrame(atomic);
    const char *name = frame ? GetFrameNodeName(frame) : nil;
    if (!name) return atomic;
    // VehicleModelInfo collapses the high-detail door children onto these
    // dummies. The editor opens the raw DFF, where the children still exist.
    if (std::strcmp(name, "door_lf_dummy") == 0) mounts[Left] = frame;
    if (std::strcmp(name, "door_rf_dummy") == 0) mounts[Right] = frame;
    for (int i = 0; i < Count; i++)
        if (std::strcmp(name, frames[i]) == 0) mounts[i] = frame;
    return atomic;
}

inline Vec Vector(const RwV3d &v) { return {v.x, v.y, v.z}; }

inline void Begin()
{
    for (auto &surface : surfaces) surface.active = false;
    Load();
    CVehicle *car = visible ? Vehicle() : nil;
    reuseImage = car && car == lastCar && lastModel == car->GetModelIndex();
    lastCar = car;
    lastModel = car ? car->GetModelIndex() : -1;
    rw::vulkan::beginVehicleMirrors(!reuseImage);
    if (!car || !car->m_rwObject || androidgame::VrShouldUseTheaterMode()) return;
    float r[3], u[3], f[3], eyes[2][3];
    if (!rw::vulkan::getFirstPersonEyeViewFrame(0, r, u, f, eyes[0]) ||
        !rw::vulkan::getFirstPersonEyeViewFrame(1, r, u, f, eyes[1])) return;
    const float head[3] = {(eyes[0][0]+eyes[1][0])*.5f, (eyes[0][1]+eyes[1][1])*.5f,
                           (eyes[0][2]+eyes[1][2])*.5f};
    const auto values = GetValues(car);
    const int model = car->GetModelIndex();
    const int set = ModelSets::GetVehiclePlacementSet(model);
    RwFrame *mounts[Count] = {};
    RpClumpForAllAtomics(car->GetClump(), FindMount, mounts);
    for (int i = 0; i < Count; i++) {
        const int mount = mountIndex(car->GetModelIndex(), i, set);
        if (!mounts[mount] || values.at(key(i, 0)) == 0.0f) continue;
        const auto *fit = findFit(set, model, i);
        Surface &surface = surfaces[i];
        surface.fit = fit ? *fit : fallback(i);
        const auto *matrix = RwFrameGetLTM(mounts[mount]);
        Basis parent;
        parent.position = Vector(matrix->pos);
        parent.right = Vector(matrix->right);
        parent.forward = Vector(matrix->up);
        parent.up = Vector(matrix->at);
        surface.pose = mounted(surface.fit, parent, values);
        surface.halfWidth = values.at(key(i, 7))*.005f;
        surface.halfHeight = values.at(key(i, 8))*.005f;
        const auto &pose = surface.pose;
        if (!rw::vulkan::isFirstPersonWorldSphereVisibleInStereo(&pose.position.x,
                std::hypot(surface.halfWidth, surface.halfHeight), .12f)) continue;
        const Basis aim = aimed(pose, i, values);
        const Vec normal = aim.forward * -1.0f;
        surface.active = rw::vulkan::setVehicleMirrorFrame(i, &pose.position.x,
            &aim.right.x, &aim.up.x, &normal.x, surface.halfWidth, surface.halfHeight, head,
            values.at(key(i, DrawDistance)), int(std::lround(values.at(key(i, Resolution)))),
            uint32(std::lround(values.at(key(i, UpdateInterval)))));
    }
}

inline void Render()
{
    rw::vulkan::endVehicleMirrorCapture();
    if (!reuseImage || std::none_of(std::begin(surfaces), std::end(surfaces),
            [](const Surface &surface) { return surface.active; })) return;
    const RwRenderState states[] = {rwRENDERSTATETEXTURERASTER, rwRENDERSTATEZTESTENABLE,
        rwRENDERSTATEZWRITEENABLE, rwRENDERSTATEVERTEXALPHAENABLE, rwRENDERSTATEFOGENABLE,
        rwRENDERSTATECULLMODE, rwRENDERSTATETEXTUREFILTER, rwRENDERSTATETEXTUREADDRESSU,
        rwRENDERSTATETEXTUREADDRESSV};
    void *saved[sizeof(states)/sizeof(states[0])];
    for (unsigned i = 0; i < sizeof(states)/sizeof(states[0]); i++)
        RwRenderStateGet(states[i], &saved[i]);
    RwRenderStateSet(rwRENDERSTATEZTESTENABLE, (void *)TRUE);
    RwRenderStateSet(rwRENDERSTATEZWRITEENABLE, (void *)FALSE);
    RwRenderStateSet(rwRENDERSTATEVERTEXALPHAENABLE, (void *)FALSE);
    RwRenderStateSet(rwRENDERSTATEFOGENABLE, (void *)FALSE);
    RwRenderStateSet(rwRENDERSTATECULLMODE, (void *)rwCULLMODECULLNONE);
    RwRenderStateSet(rwRENDERSTATETEXTUREFILTER, (void *)rwFILTERLINEAR);
    RwRenderStateSet(rwRENDERSTATETEXTUREADDRESS, (void *)rwTEXTUREADDRESSCLAMP);
    const auto oldRole = rw::vulkan::setPhysicalScopeDrawRole(1);
    for (int mirror = 0; mirror < Count; mirror++) {
        const Surface &surface = surfaces[mirror];
        RwRaster *raster = surface.active ? rw::vulkan::getVehicleMirrorRaster(mirror) : nil;
        if (!raster) continue;
        RwIm3DVertex vertices[8] = {};
        RwImVertexIndex indices[18] = {};
        const Basis &pose = surface.pose;
        const Vec centre = pose.position - pose.forward*.0015f;
        for (int i = 0; i < surface.fit.corners; i++) {
            const float x = surface.fit.outline[i][0], y = surface.fit.outline[i][1];
            const Vec p = centre + pose.right*(x*surface.halfWidth) + pose.up*(y*surface.halfHeight);
            RwIm3DVertexSetPos(&vertices[i], p.x, p.y, p.z);
            RwIm3DVertexSetU(&vertices[i], .5f-.5f*x);
            RwIm3DVertexSetV(&vertices[i], .5f-.5f*y);
            RwIm3DVertexSetRGBA(&vertices[i], 255, 255, 255, 255);
        }
        for (int i = 0; i < surface.fit.corners-2; i++) {
            indices[3*i+1] = i+1;
            indices[3*i+2] = i+2;
        }
        RwRenderStateSet(rwRENDERSTATETEXTURERASTER, raster);
        if (GameRender::BeginImmediate3D(vertices, surface.fit.corners, nil,
                rwIM3D_VERTEXXYZ | rwIM3D_VERTEXRGBA | rwIM3D_VERTEXUV, GameRender::IMMEDIATE3D_DRAW_VR_HAND)) {
            GameRender::SubmitImmediate3DIndexed(rwPRIMTYPETRILIST, indices, (surface.fit.corners-2)*3);
            GameRender::EndImmediate3D();
        }
    }
    rw::vulkan::setPhysicalScopeDrawRole(oldRole);
    for (unsigned i = 0; i < sizeof(states)/sizeof(states[0]); i++) RwRenderStateSet(states[i], saved[i]);
}

// Direct in-cabin hand-grab tilting for live vehicle mirrors:
// gripping near an active mirror adjusts AimYaw/AimPitch smoothly in-memory
// and saves once to personal vehicle placements on release.
inline int grabbedMirror = -1;
inline int grabbedHand = -1;
inline bool grabGripDown[2] = {};
inline Vec grabStartPos{};
inline float grabStartAimYaw = 0.0f;
inline float grabStartAimPitch = 0.0f;
inline bool grabDirty = false;

inline void ResetHandGrab()
{
    grabbedMirror = -1;
    grabbedHand = -1;
    grabDirty = false;
}

inline uint32 UpdateHandGrab(const float grips[2], const CVector handPos[2],
                             const bool handValid[2], uint32 blockedHands)
{
    CVehicle *car = visible ? Vehicle() : nil;
    if (!car || !reuseImage) {
        ResetHandGrab();
        for (int h = 0; h < 2; ++h) grabGripDown[h] = grips && grips[h] >= 0.45f;
        return 0;
    }
    const int model = car->GetModelIndex();
    const int set = ModelSets::GetVehiclePlacementSet(model);
    const std::string sec = VehiclePlacement::section(set, model);

    // Maintain or release an active mirror grab.
    if (grabbedMirror >= 0 && grabbedHand >= 0) {
        const int h = grabbedHand;
        const int m = grabbedMirror;
        const bool lost = !handValid[h] || (blockedHands & (1u << h)) != 0 ||
            !surfaces[m].active || grips[h] <= 0.30f;
        if (lost) {
            if (grabDirty) {
                std::string error;
                auto &store = VehiclePlacement::runtime();
                store.personal.save(VehiclePlacement::personalPath(), error);
                std::snprintf(status, sizeof(status), "MIRROR AIM SAVED");
            }
            androidgame::TriggerHapticEvent(h, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.7f);
            ResetHandGrab();
        } else {
            const Surface &surf = surfaces[m];
            const Vec cur{ handPos[h].x, handPos[h].y, handPos[h].z };
            const Vec delta{ cur.x - grabStartPos.x, cur.y - grabStartPos.y, cur.z - grabStartPos.z };
            const float dRight = delta.x * surf.pose.right.x + delta.y * surf.pose.right.y + delta.z * surf.pose.right.z;
            const float dUp = delta.x * surf.pose.up.x + delta.y * surf.pose.up.y + delta.z * surf.pose.up.z;
            float loYaw = -45.f, hiYaw = 45.f, loPitch = -45.f, hiPitch = 45.f;
            const std::string yawKey = key(m, AimYaw);
            const std::string pitchKey = key(m, AimPitch);
            VehiclePlacement::limits(yawKey, loYaw, hiYaw);
            VehiclePlacement::limits(pitchKey, loPitch, hiPitch);
            const float nextYaw = std::max(loYaw, std::min(hiYaw, grabStartAimYaw + dRight * 180.0f));
            const float nextPitch = std::max(loPitch, std::min(hiPitch, grabStartAimPitch + dUp * 180.0f));
            auto &entry = VehiclePlacement::runtime().personal.entries[sec];
            entry[yawKey] = nextYaw;
            entry[pitchKey] = nextPitch;
            grabDirty = true;
        }
    }

    // Attempt new grab on a free hand near any active mirror surface.
    if (grabbedMirror < 0) {
        for (int h = 0; h < 2; ++h) {
            if (!handValid[h] || (blockedHands & (1u << h)) != 0 ||
                grips[h] < 0.65f || grabGripDown[h])
                continue;
            int bestM = -1;
            float bestDist = 1e9f;
            for (int m = 0; m < Count; ++m) {
                if (!surfaces[m].active) continue;
                const float dx = handPos[h].x - surfaces[m].pose.position.x;
                const float dy = handPos[h].y - surfaces[m].pose.position.y;
                const float dz = handPos[h].z - surfaces[m].pose.position.z;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                const float radius = std::max(surfaces[m].halfWidth, surfaces[m].halfHeight) + 0.095f;
                if (dist <= radius && dist < bestDist) {
                    bestDist = dist;
                    bestM = m;
                }
            }
            if (bestM >= 0) {
                const auto values = GetValues(car);
                grabbedMirror = bestM;
                grabbedHand = h;
                grabStartPos = { handPos[h].x, handPos[h].y, handPos[h].z };
                grabStartAimYaw = values.at(key(bestM, AimYaw));
                grabStartAimPitch = values.at(key(bestM, AimPitch));
                grabDirty = false;
                androidgame::TriggerHapticEvent(h, VrHapticProfiles::HAPTIC_VEHICLE_GRAB, 0.9f);
                break;
            }
        }
    }

    for (int h = 0; h < 2; ++h) {
        if (grips[h] <= 0.30f) grabGripDown[h] = false;
        else if (grips[h] >= 0.65f) grabGripDown[h] = true;
    }
    return grabbedHand >= 0 ? (1u << grabbedHand) : 0u;
}
#endif
}
