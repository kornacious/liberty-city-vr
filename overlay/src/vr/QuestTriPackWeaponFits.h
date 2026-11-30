#pragma once

// Model-space measurements from the stock and Tri-Pack weapon meshes.
namespace QuestTriPackWeaponFits {
struct Fit {
    int type;
    CVector primaryDelta;  // HD grip contact minus the stock contact
    int supportForward, supportUp; // Half-centimetre changes to the stock wrist socket
    CVector muzzle;
};

inline const Fit *Find(int type)
{
    static const Fit fits[] = {
        { WEAPONTYPE_COLT45,       CVector(-.012f, -.001f, .010f),   0,  0, CVector( .277f,  .001f, .093f) },
        { WEAPONTYPE_UZI,          CVector( .005f, -.001f, .005f),   0,  0, CVector( .240f, -.001f, .081f) },
        { WEAPONTYPE_SHOTGUN,      CVector( .000f,  .000f, .000f), -15, -2, CVector( .643f, -.065f, .100f) },
        { WEAPONTYPE_AK47,         CVector( .005f,  .001f, .005f),   4, -2, CVector( .662f, -.050f, .072f) },
        { WEAPONTYPE_M16,          CVector( .000f,  .000f, .000f),   0,  2, CVector( .741f, -.066f, .140f) },
        { WEAPONTYPE_SNIPERRIFLE,  CVector( .000f,  .000f, .000f),  -4,  0, CVector( .757f, -.086f, .088f) },
        { WEAPONTYPE_ROCKETLAUNCHER,CVector(.000f,  .000f, .000f),   0,  0, CVector(-.069f,  .111f, .787f) },
        { WEAPONTYPE_FLAMETHROWER,  CVector(-.010f, -.029f,-.020f),   6, -8, CVector( .884f, -.071f, .037f) },
    };
    for (const auto &fit : fits)
        if (fit.type == type) return &fit;
    return nullptr;
}
}
