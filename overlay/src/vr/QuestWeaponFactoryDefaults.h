#pragma once

// Headset-authored Save As Default checkpoints, updated for the PolyOne VR
// hand grip pocket (+2 half-cm X, -5 half-cm Y vs UltimateXR BigHands).
// Exact half-centimetres / half-degrees; each hand is independent.
// Classic, Xbox, and Tri-Pack III (via QuestTriPackWeaponFits deltas) share
// these base defaults. Modern stays separate.
namespace QuestWeaponFactoryDefaults {
struct Profile {
    int weaponType, hand;
    // Weapon XYZ, aim XYZ, aim rotation XYZ, weapon rotation XYZ.
    int main[12];
    // Support XYZ, support rotation XYZ, grip style.
    int support[7];
    int supportPoseVersion;
};
static const Profile profiles[] = {
    { WEAPONTYPE_BASEBALLBAT, 0, // LEFT
        { 2,-10,0,0,0,0,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_BASEBALLBAT, 1, // RIGHT
        { 2,-11,-6,2,0,0,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_COLT45, 0, // LEFT
        { 3,-12,-1,-2,10,-8,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_COLT45, 1, // RIGHT
        { 4,-13,-7,-2,10,-8,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_UZI, 0, // LEFT
        { 4,-13,3,11,8,0,-10,-2,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_UZI, 1, // RIGHT
        { 4,-13,-7,11,8,0,-10,-2,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_SHOTGUN, 0, // LEFT
        { 4,-13,6,-4,12,0,0,0,0,0,0,0 },
        { -3,91,5,354,358,208,1 }, 6 },
    { WEAPONTYPE_SHOTGUN, 1, // RIGHT
        { 4,-13,-4,-4,12,0,0,0,0,0,0,0 },
        { -15,91,5,-25,338,228,1 }, 6 },
    { WEAPONTYPE_AK47, 0, // LEFT
        { 5,-12,0,0,20,0,0,12,13,-1,0,0 },
        { 6,66,9,-14,15,-144,1 }, 6 },
    { WEAPONTYPE_AK47, 1, // RIGHT
        { 5,-12,-7,0,20,0,0,12,13,-1,0,0 },
        { -9,65,4,26,345,216,1 }, 6 },
    { WEAPONTYPE_M16, 0, // LEFT
        { 0,-13,2,-6,25,65,0,0,0,0,0,0 },
        { 2,79,13,-2,0,-132,1 }, 6 },
    { WEAPONTYPE_M16, 1, // RIGHT
        { 0,-13,-7,-6,25,65,0,0,0,0,0,0 },
        { -10,79,13,358,0,-132,1 }, 6 },
    { WEAPONTYPE_SNIPERRIFLE, 0, // LEFT
        { 1,-16,2,0,10,100,0,0,0,0,0,0 },
        { -1,82,7,14,0,-152,1 }, 6 },
    { WEAPONTYPE_SNIPERRIFLE, 1, // RIGHT
        { 1,-16,-3,0,10,100,0,0,0,0,0,0 },
        { -13,82,7,315,0,-152,1 }, 6 },
    { WEAPONTYPE_ROCKETLAUNCHER, 0, // LEFT
        { 6,-8,12,0,0,0,0,0,0,-360,0,60 },
        { 12,120,-23,-300,20,-132,1 }, 6 },
    { WEAPONTYPE_ROCKETLAUNCHER, 1, // RIGHT
        { 6,-11,3,0,0,0,0,0,0,-360,0,60 },
        { 29,120,-24,100,-60,-72,1 }, 6 },
    { WEAPONTYPE_FLAMETHROWER, 0, // LEFT
        { -1,-58,6,0,-7,100,0,0,0,0,0,0 },
        { 6,80,11,-14,33,-172,1 }, 6 },
    { WEAPONTYPE_FLAMETHROWER, 1, // RIGHT
        { -1,-52,-3,0,-7,100,0,0,0,0,0,0 },
        { -11,70,10,24,333,208,1 }, 6 },
    { WEAPONTYPE_MOLOTOV, 0, // LEFT
        { -33,-10,-1,0,0,0,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_MOLOTOV, 1, // RIGHT
        { -33,-7,-5,0,0,0,0,0,0,0,0,0 },
        { 0,60,0,0,360,0,0 }, 5 },
    { WEAPONTYPE_GRENADE, 0, // LEFT
        { 2,-11,2,0,0,0,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
    { WEAPONTYPE_DETONATOR, 0, // LEFT
        { 2,-7,2,0,1,0,0,0,0,0,0,0 },
        { 0,60,-10,0,360,0,0 }, 5 },
};

inline const Profile *Find(int weaponType, int hand)
{
    for(unsigned i = 0; i < sizeof(profiles)/sizeof(profiles[0]); ++i)
        if(profiles[i].weaponType == weaponType && profiles[i].hand == hand)
            return &profiles[i];
    return 0;
}
}
