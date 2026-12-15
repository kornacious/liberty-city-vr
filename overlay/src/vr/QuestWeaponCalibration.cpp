#include "common.h"

#if defined(GTA_VR_WEAPONS) && (defined(__ANDROID__) || (defined(LIBERTYVR_WINDOWS) || defined(LIBERTYVR_DESKTOP)))

#include "QuestWeaponCalibration.h"
#include "OculusVR.h"
#include "QuestWeaponGrip.h"
#include "QuestWeaponFactoryDefaults.h"
#include "QuestTriPackWeaponFits.h"
#include "VrWeaponCalibrationMenu.h"
#include "ModelSets.h"
#include "platform_android.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

extern const char *GetVrWeaponName(int weaponType);

template<typename T, typename U, typename V>
static inline T clamp(T val, U low, V high) {
	return val < (T)low ? (T)low : (val > (T)high ? (T)high : val);
}

namespace OculusVR {
namespace {

static const char *kSettingsPath = ".\\vr_settings.ini";

struct WeaponLaserOverride
{
	bool loaded;
	int value;
};
static WeaponLaserOverride gWeaponLaserOverrides[2][WEAPONTYPE_TOTALWEAPONS];
static WeaponCalibration gCalibration[VR_HAND_COUNT][WEAPONTYPE_TOTALWEAPONS];
struct BuiltInHandCalibration
{
	int main[12];
	int support[3];
};

struct BuiltInWeaponDefaults
{
	int weaponType;
	BuiltInHandCalibration hand[VR_HAND_COUNT];
};

struct BuiltInWeaponSetDefaults
{
	int weaponType;
	ModelSets::eModelSet modelSet;
	BuiltInHandCalibration hand[VR_HAND_COUNT];
};

struct BuiltInSupportGripDefaults
{
	int weaponType;
	ModelSets::eModelSet modelSet;
	int offset[3];
	int rotation[3];
	int gripType;
};

// Stable v0.3.1 release baselines captured from the desktop project's
// calibrated vr_settings.ini. Values are absolute half-centimetres /
// half-degrees; a configured user value replaces its matching default and is
// never added to it. Hand order is LEFT, RIGHT.
static const BuiltInWeaponDefaults gBuiltInWeaponDefaults[] = {
	{ WEAPONTYPE_UNARMED, {
		{ { -12,0,-8, 0,8,0, 0,0,0, 0,8,12 }, { 0,60,-10 } },
		{ { -12,0,-8, 0,8,0, 0,0,0, 0,8,12 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_BASEBALLBAT, {
		{ { -16,-5,-10, 0,0,0, 0,0,0, 0,0,0 }, { 7,-2,-11 } },
		{ { -16,-5,-11, 2,0,0, 0,0,0, 0,0,0 }, { 1,-2,-10 } } } },
	{ WEAPONTYPE_GRENADE, {
		{ { 0,0,-16, 0,0,0, 0,0,0, 0,0,0 }, { 0,60,-10 } },
		{ { 0,0,-16, 0,0,0, 0,0,0, 0,0,0 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_MOLOTOV, {
		{ { 24,0,-16, 0,0,0, 0,0,0, 0,0,0 }, { 0,60,-10 } },
		{ { 24,0,-16, 0,0,0, 0,0,0, 0,0,0 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_COLT45, {
		{ { 0,-2,-6, 1,9,-8, 0,0,0, -4,16,-8 }, { 0,60,-10 } },
		{ { 2,-3,-7, -2,10,-8, 0,0,0, -4,16,-8 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_SHOTGUN, {
		{ { -2,2,-10, 0,7,0, 0,0,0, 0,18,14 }, { 0,60,-10 } },
		{ { -2,2,-10, 0,7,0, 0,0,0, 0,18,14 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_UZI, {
		{ { 0,-3,-10, 2,8,0, -10,2,0, 0,18,14 }, { 0,60,-10 } },
		{ { 0,-3,-10, -2,8,0, -10,-2,0, 0,18,14 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_AK47, {
		{ { 1,0,-11, 0,20,0, 0,0,0, 0,8,11 }, { 0,51,-7 } },
		{ { -1,0,-11, 0,20,0, 0,0,0, 0,8,11 }, { 0,50,-6 } } } },
	{ WEAPONTYPE_M16, {
		{ { 5,0,-12, 6,25,65, 0,0,0, 0,0,11 }, { -1,41,-20 } },
		{ { 5,0,-12, -6,25,65, 0,0,0, 0,0,11 }, { -1,41,-20 } } } },
	{ WEAPONTYPE_SNIPERRIFLE, {
		{ { -3,0,-6, 0,10,100, 0,0,0, 0,10,11 }, { 0,60,-10 } },
		{ { -3,0,-6, 0,10,100, 0,0,0, 0,10,11 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_ROCKETLAUNCHER, {
		{ { 5,0,-16, -8,21,71, 0,0,0, 0,0,0 }, { 0,60,-10 } },
		{ { 5,30,-16, -8,21,71, 0,0,0, 0,0,0 }, { 0,45,-10 } } } },
	{ WEAPONTYPE_FLAMETHROWER, {
		{ { 21,1,-10, 0,-7,100, 0,0,0, -3,56,8 }, { 0,60,-10 } },
		{ { 21,1,-10, 0,-7,100, 0,0,0, -3,56,8 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_DETONATOR, {
		{ { 5,0,-16, 0,1,0, 0,0,0, 0,0,0 }, { 0,60,-10 } },
		{ { 5,0,-16, 0,1,0, 0,0,0, 0,0,0 }, { 0,60,-10 } } } },
};

// Desktop v0.5.0 calibration corrections which are independent of the
// graphics backend. Keeping them as an override table makes the Quest update
// explicit while preserving its original fallback rows for untouched weapons.
static const BuiltInWeaponDefaults gBuiltInWeaponV050Overrides[] = {
	{ WEAPONTYPE_COLT45, {
		{ { 0,-3,-7, 2,10,-8, 0,0,0, -4,16,-8 }, { 0,60,-10 } },
		{ { 0,-3,-7, -2,10,-8, 0,0,0, -4,16,-8 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_SHOTGUN, {
		{ { 3,1,-10, 4,12,0, 0,0,0, 2,19,11 }, { 0,60,-10 } },
		{ { 3,1,-10, -4,12,0, 0,0,0, 2,19,11 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_UZI, {
		{ { 0,-3,-10, 2,8,0, -10,2,0, 0,18,14 }, { 0,60,-10 } },
		{ { 0,-3,-10, -2,8,0, -10,-2,0, 0,18,14 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_AK47, {
		{ { -1,0,-11, 0,20,0, 0,0,0, 0,8,11 }, { 0,51,-7 } },
		{ { -1,0,-11, 0,20,0, 0,0,0, 0,8,11 }, { 0,50,-6 } } } },
	{ WEAPONTYPE_SNIPERRIFLE, {
		{ { -2,-5,-9, 0,10,100, 0,0,0, 0,10,0 }, { 0,60,-10 } },
		{ { -2,-5,-9, 0,10,100, 0,0,0, 0,10,0 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_ROCKETLAUNCHER, {
		{ { -2,26,-11, 8,21,71, 0,0,0, 0,0,0 }, { 0,60,-10 } },
		{ { -2,26,-11, -8,21,71, 0,0,0, 0,0,0 }, { 0,45,-10 } } } },
};

// Model-specific v0.5.0 baselines. Missing rows fall back to the corrected
// Classic table above; user INI data still has higher priority.
static const BuiltInWeaponSetDefaults gBuiltInWeaponSetDefaults[] = {
	{ WEAPONTYPE_COLT45, ModelSets::MODEL_SET_MODERN, {
		{ { 2,-8,-7, 2,10,-8, 0,0,0, -4,16,-8 }, { 0,60,-10 } },
		{ { 2,-8,-7, -2,10,-8, 0,0,0, -4,16,-8 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_SHOTGUN, ModelSets::MODEL_SET_MODERN, {
		{ { 5,-4,-10, 0,7,0, 0,0,0, 2,19,11 }, { 0,60,-10 } },
		{ { 5,-4,-10, 0,7,0, 0,0,0, 2,19,11 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_UZI, ModelSets::MODEL_SET_MODERN, {
		{ { 2,-8,-10, 2,9,0, -10,-1,0, 0,18,14 }, { 0,60,-10 } },
		{ { 2,-8,-10, -2,9,0, -10,1,0, 0,18,14 }, { 0,60,-10 } } } },
	{ WEAPONTYPE_M16, ModelSets::MODEL_SET_MODERN, {
		{ { 7,-5,-12, 2,16,48, 2,0,0, 0,0,11 }, { -1,41,-20 } },
		{ { 3,-10,-8, -2,16,48, 2,0,0, 0,0,11 }, { -1,41,-20 } } } },
	{ WEAPONTYPE_AK47, ModelSets::MODEL_SET_MODERN, {
		{ { 1,-5,-11, 2,8,87, 1,-3,0, 0,8,11 }, { 0,51,-7 } },
		{ { 3,-11,-12, -2,8,87, 1,3,0, 0,8,11 }, { 0,50,-6 } } } },
	{ WEAPONTYPE_ROCKETLAUNCHER, ModelSets::MODEL_SET_MODERN, {
		{ { 0,21,-11, 4,15,71, 0,0,0, 0,0,0 }, { 0,60,-10 } },
		{ { 0,21,-11, -4,15,71, 0,0,0, 0,0,0 }, { 0,45,-10 } } } },
};

// PC v0.5.0 support-hand profiles. The socket is RIGHT-canonical and bound to
// the visible weapon model: X=lateral, Y=barrel, Z=top. LEFT-primary gameplay
// derives the mirrored pose at runtime, so both hands and both model sets share
// one authoritative calibration.
static const BuiltInSupportGripDefaults gBuiltInSupportGripDefaults[] = {
	{ WEAPONTYPE_BASEBALLBAT, ModelSets::MODEL_SET_CLASSIC,
		{ 1,-2,-10 }, { 0,0,0 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_SHOTGUN, ModelSets::MODEL_SET_CLASSIC,
		{ -13,80,-6 }, { -32,320,-360 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_M16, ModelSets::MODEL_SET_CLASSIC,
		{ -15,75,-6 }, { -66,359,-292 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_AK47, ModelSets::MODEL_SET_CLASSIC,
		{ -14,92,-8 }, { -54,360,-295 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_SNIPERRIFLE, ModelSets::MODEL_SET_CLASSIC,
		{ -15,71,-4 }, { -47,300,-332 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_ROCKETLAUNCHER, ModelSets::MODEL_SET_CLASSIC,
		{ -7,12,-1 }, { -75,-360,0 }, SUPPORT_GRIP_MAGAZINE },
	{ WEAPONTYPE_FLAMETHROWER, ModelSets::MODEL_SET_CLASSIC,
		{ -30,48,0 }, { 0,234,0 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_AK47, ModelSets::MODEL_SET_MODERN,
		{ -11,98,-4 }, { -29,359,-360 }, SUPPORT_GRIP_FROM_BELOW },
	{ WEAPONTYPE_M16, ModelSets::MODEL_SET_MODERN,
		{ -12,70,-6 }, { -74,360,-332 }, SUPPORT_GRIP_FROM_BELOW },
};


} // namespace

static const char *
CalibrationKey(int hand, const char *name, char *storage)
{
	if(hand == 0){
		sprintf(storage, "Left%s", name);
		return storage;
	}
	return name;
}

static int
ReadCalibrationValue(const char *section, int hand, const char *name,
	int fallback)
{
	char key[64];
	return (int)(int32)GetPrivateProfileIntA(section,
		CalibrationKey(hand, name, key), fallback, kSettingsPath);
}

// The laser override lives beside the weapon's calibration, in the same
// section, so it travels with everything else authored for that weapon.
// -1 follows the global switch, 0 is off, 1 is on.
static void
WeaponLaserSection(int weaponType, bool modern, char *section, int size)
{
	snprintf(section, size, modern ? "VRWeaponModern_%02d_%s" :
		"VRWeapon_%02d_%s", weaponType, GetVrWeaponName(weaponType));
}

int
ReadWeaponLaserOverride(int weaponType)
{
	if(weaponType < 0 || weaponType >= WEAPONTYPE_TOTALWEAPONS)
		return -1;
	const bool modern = ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_WEAPONS) == ModelSets::MODEL_SET_MODERN;
	WeaponLaserOverride &cached = gWeaponLaserOverrides[modern ? 1 : 0][weaponType];
	if(cached.loaded)
		return cached.value;
	char section[96];
	WeaponLaserSection(weaponType, modern, section, sizeof(section));
	const int stored = (int)(int32)GetPrivateProfileIntA(section,
		"Laser", -1, kSettingsPath);
	cached.value = stored < 0 ? -1 : (stored != 0 ? 1 : 0);
	cached.loaded = true;
	return cached.value;
}

void
WriteWeaponLaserOverride(int weaponType, int value)
{
	if(weaponType < 0 || weaponType >= WEAPONTYPE_TOTALWEAPONS)
		return;
	const bool modern = ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_WEAPONS) == ModelSets::MODEL_SET_MODERN;
	WeaponLaserOverride &cached = gWeaponLaserOverrides[modern ? 1 : 0][weaponType];
	char section[96], text[16];
	WeaponLaserSection(weaponType, modern, section, sizeof(section));
	snprintf(text, sizeof(text), "%d", value);
	cached.loaded = WritePrivateProfileStringA(section, "Laser", text, kSettingsPath) != 0;
	if(cached.loaded)
		cached.value = value < 0 ? -1 : (value != 0 ? 1 : 0);
}

static bool
CalibrationConfigured(const char *section, int hand)
{
	return ReadCalibrationValue(section, hand, "Configured", 0) != 0;
}

static bool
SupportCalibrationConfigured(const char *section, int hand)
{
	return ReadCalibrationValue(section, hand,
		"SupportGripConfigured", 0) != 0;
}

static bool
SectionHasCalibration(const char *section)
{
	return CalibrationConfigured(section, 0) ||
		CalibrationConfigured(section, 1) ||
		SupportCalibrationConfigured(section, 0) ||
		SupportCalibrationConfigured(section, 1);
}

static void
ApplyBuiltInHandCalibration(const BuiltInHandCalibration &value,
	WeaponCalibration *calibration)
{
	calibration->offsetX = value.main[0];
	calibration->offsetY = value.main[1];
	calibration->offsetZ = value.main[2];
	calibration->aimOffsetX = value.main[3];
	calibration->aimOffsetY = value.main[4];
	calibration->aimOffsetZ = value.main[5];
	calibration->aimRotationX = value.main[6];
	calibration->aimRotationY = value.main[7];
	calibration->aimRotationZ = value.main[8];
	calibration->rotationX = value.main[9];
	calibration->rotationY = value.main[10];
	calibration->rotationZ = value.main[11];
	calibration->supportX = value.support[0];
	calibration->supportY = value.support[1];
	calibration->supportZ = value.support[2];
}

static const BuiltInSupportGripDefaults *
FindBuiltInSupportGripDefaults(int weaponType, ModelSets::eModelSet modelSet)
{
	for(int index = 0; index < (int)ARRAY_SIZE(gBuiltInSupportGripDefaults);
	    index++){
		const BuiltInSupportGripDefaults &value =
			gBuiltInSupportGripDefaults[index];
		if(value.weaponType == weaponType && value.modelSet == modelSet)
			return &value;
	}
	return nil;
}

static void
ApplyMirroredSupportGrip(const WeaponCalibration &source,
	WeaponCalibration *mirrored)
{
	if(!mirrored)
		return;
	// V5 socket reflection is lateral only. Wrist Euler values are axial and
	// use the proven PC v0.5.0 local-basis conjugation (-X,+Y,-Z).
	mirrored->supportX = -source.supportX;
	mirrored->supportY = source.supportY;
	mirrored->supportZ = source.supportZ;
	mirrored->supportRotationX = -source.supportRotationX;
	mirrored->supportRotationY = source.supportRotationY;
	mirrored->supportRotationZ = -source.supportRotationZ;
	mirrored->supportGripType = source.supportGripType;
	mirrored->supportPoseVersion = source.supportPoseVersion;
}

static void
ApplyDefaultSupportGrip(int weaponType, int hand,
	ModelSets::eModelSet modelSet, WeaponCalibration *calibration)
{
	if(!calibration)
		return;
	const BuiltInSupportGripDefaults *value =
		FindBuiltInSupportGripDefaults(weaponType, modelSet);
	if(!value && modelSet == ModelSets::MODEL_SET_MODERN)
		value = FindBuiltInSupportGripDefaults(weaponType,
			ModelSets::MODEL_SET_CLASSIC);
	WeaponCalibration canonical = *calibration;
	if(value){
		canonical.supportX = value->offset[0];
		canonical.supportY = value->offset[1];
		canonical.supportZ = value->offset[2];
		canonical.supportRotationX = value->rotation[0];
		canonical.supportRotationY = value->rotation[1];
		canonical.supportRotationZ = value->rotation[2];
		canonical.supportGripType = value->gripType;
	}else{
		// Untuned weapons keep their established RIGHT support coordinates, but
		// enter the deterministic model-bound v5 contract.
		canonical.supportRotationX = 0;
		canonical.supportRotationY = 360;
		canonical.supportRotationZ = 0;
		canonical.supportGripType = SUPPORT_GRIP_MAGAZINE;
	}
	canonical.supportPoseVersion = SUPPORT_GRIP_MODEL_BOUND_V5;
	if(hand == 0)
		ApplyMirroredSupportGrip(canonical, calibration);
	else{
		calibration->supportX = canonical.supportX;
		calibration->supportY = canonical.supportY;
		calibration->supportZ = canonical.supportZ;
		calibration->supportRotationX = canonical.supportRotationX;
		calibration->supportRotationY = canonical.supportRotationY;
		calibration->supportRotationZ = canonical.supportRotationZ;
		calibration->supportGripType = canonical.supportGripType;
		calibration->supportPoseVersion = canonical.supportPoseVersion;
	}
}

static void
GetFallbackCalibrationForSet(int weaponType, int hand,
	ModelSets::eModelSet modelSet,
	WeaponCalibration *calibration)
{
	if(!calibration)
		return;
	*calibration = WeaponCalibration();
	if(hand < 0 || hand >= VR_HAND_COUNT){
		calibration->valid = true;
		return;
	}
	for(int index = 0;
	    index < (int)ARRAY_SIZE(gBuiltInWeaponDefaults); index++){
		const BuiltInWeaponDefaults &defaults =
			gBuiltInWeaponDefaults[index];
		if(defaults.weaponType != weaponType)
			continue;
		ApplyBuiltInHandCalibration(defaults.hand[hand], calibration);
		break;
	}
	for(int index = 0;
	    index < (int)ARRAY_SIZE(gBuiltInWeaponV050Overrides); index++){
		const BuiltInWeaponDefaults &defaults =
			gBuiltInWeaponV050Overrides[index];
		if(defaults.weaponType == weaponType){
			ApplyBuiltInHandCalibration(defaults.hand[hand], calibration);
			break;
		}
	}
	if(modelSet == ModelSets::MODEL_SET_MODERN){
		for(int index = 0;
		    index < (int)ARRAY_SIZE(gBuiltInWeaponSetDefaults); index++){
			const BuiltInWeaponSetDefaults &defaults =
				gBuiltInWeaponSetDefaults[index];
			if(defaults.weaponType == weaponType &&
			   defaults.modelSet == modelSet){
				ApplyBuiltInHandCalibration(defaults.hand[hand], calibration);
				break;
			}
		}
	}
	ApplyDefaultSupportGrip(weaponType, hand, modelSet, calibration);
	if(modelSet != ModelSets::MODEL_SET_MODERN){
		const QuestWeaponGrip::Profile *profile = QuestWeaponGrip::Find(weaponType);
		if(profile){
			// Keep the established controller-to-hand roll. Mesh Z-up does not
			// mean that the calibrated hand basis itself is world Z-up.
			calibration->rotationX = 0;
			calibration->rotationY = (int)roundf(profile->pitch*WEAPON_VALUE_SCALE);
			calibration->rotationZ = 0;
			const float a = DEGTORAD(profile->pitch);
			const float x = cosf(a)*profile->x+sinf(a)*profile->z;
			const float z = -sinf(a)*profile->x+cosf(a)*profile->z;
			// Put the physical grip in the closed palm, 5.5 cm ahead of the
			// controller origin and 4.5 cm below it (the baked wrist offset).
			calibration->offsetX = (int)roundf(-z*200.0f);
			calibration->offsetY = (int)roundf((0.055f-x)*200.0f);
			calibration->offsetZ = (int)roundf((-0.045f-profile->y)*200.0f);
		}
		// Wrist sockets beside/below III's actual foregrips, in lateral,
		// barrel, top coordinates. Mirror once for left-primary gameplay.
		static const BuiltInSupportGripDefaults grips[] = {
			{ WEAPONTYPE_BASEBALLBAT, ModelSets::MODEL_SET_CLASSIC, { 1,-2,-10 }, { 0,0,0 }, SUPPORT_GRIP_FROM_BELOW },
			{ WEAPONTYPE_SHOTGUN, ModelSets::MODEL_SET_CLASSIC, { -10,90,8 }, { 0,360,-292 }, SUPPORT_GRIP_FROM_BELOW },
			{ WEAPONTYPE_AK47, ModelSets::MODEL_SET_CLASSIC, { -10,68,6 }, { 0,360,-292 }, SUPPORT_GRIP_FROM_BELOW },
			{ WEAPONTYPE_M16, ModelSets::MODEL_SET_CLASSIC, { -10,76,12 }, { 0,360,-292 }, SUPPORT_GRIP_FROM_BELOW },
			{ WEAPONTYPE_SNIPERRIFLE, ModelSets::MODEL_SET_CLASSIC, { -10,60,4 }, { 0,360,-292 }, SUPPORT_GRIP_FROM_BELOW },
			{ WEAPONTYPE_ROCKETLAUNCHER, ModelSets::MODEL_SET_CLASSIC, { -10,34,-28 }, { 0,360,-292 }, SUPPORT_GRIP_FROM_BELOW },
			{ WEAPONTYPE_FLAMETHROWER, ModelSets::MODEL_SET_CLASSIC, { -14,36,10 }, { 0,360,-292 }, SUPPORT_GRIP_FROM_BELOW },
		};
		for(unsigned i = 0; i < ARRAY_SIZE(grips); ++i){
			if(grips[i].weaponType != weaponType) continue;
			WeaponCalibration canonical = *calibration;
			canonical.supportX = grips[i].offset[0];
			canonical.supportY = grips[i].offset[1];
			canonical.supportZ = grips[i].offset[2];
			canonical.supportRotationX = grips[i].rotation[0];
			canonical.supportRotationY = grips[i].rotation[1];
			canonical.supportRotationZ = grips[i].rotation[2];
			canonical.supportGripType = grips[i].gripType;
			canonical.supportPoseVersion = SUPPORT_GRIP_POSE_VERSION;
			if(hand == 0) ApplyMirroredSupportGrip(canonical, &canonical);
			calibration->supportX = canonical.supportX;
			calibration->supportY = canonical.supportY;
			calibration->supportZ = canonical.supportZ;
			calibration->supportRotationX = canonical.supportRotationX;
			calibration->supportRotationY = canonical.supportRotationY;
			calibration->supportRotationZ = canonical.supportRotationZ;
			calibration->supportGripType = canonical.supportGripType;
			calibration->supportPoseVersion = canonical.supportPoseVersion;
		}
	}
	calibration->valid = true;
}

void
GetWeaponModelRotation(const WeaponCalibration &calibration, CMatrix *rotation)
{
	CMatrix base, rotationX, rotationY, rotationZ;
	base.SetRotate(DEGTORAD(90.0f), 0.0f, DEGTORAD(-90.0f));
	rotationX.SetRotateX(DEGTORAD((float)calibration.rotationX/WEAPON_VALUE_SCALE));
	rotationY.SetRotateY(DEGTORAD((float)calibration.rotationY/WEAPON_VALUE_SCALE));
	rotationZ.SetRotateZ(DEGTORAD((float)calibration.rotationZ/WEAPON_VALUE_SCALE));
	*rotation = base*rotationX*rotationY*rotationZ;
}

static void
GetDefaultCalibrationForSet(int weaponType, int hand,
	ModelSets::eModelSet modelSet, WeaponCalibration *calibration)
{
	GetFallbackCalibrationForSet(weaponType, hand, modelSet, calibration);
	if(!calibration || modelSet == ModelSets::MODEL_SET_MODERN)
		return;
	const QuestWeaponFactoryDefaults::Profile *profile =
		QuestWeaponFactoryDefaults::Find(weaponType, hand);
	if(!profile)
		return;
	// Apply authored values last, without mirroring or coordinate conversion.
	BuiltInHandCalibration primary;
	memcpy(primary.main, profile->main, sizeof(primary.main));
	memcpy(primary.support, profile->support, sizeof(primary.support));
	ApplyBuiltInHandCalibration(primary, calibration);
	calibration->supportRotationX = profile->support[3];
	calibration->supportRotationY = profile->support[4];
	calibration->supportRotationZ = profile->support[5];
	calibration->supportGripType = profile->support[6];
	calibration->supportPoseVersion = profile->supportPoseVersion;
	if (ModelSets::IsTriPackWeaponsActive()) {
		const auto *fit = QuestTriPackWeaponFits::Find(weaponType);
		if (!fit) return;
		CMatrix rotation;
		GetWeaponModelRotation(*calibration, &rotation);
		const CVector contact = Multiply3x3(rotation, fit->primaryDelta);
		// The tracked model basis negates the first two hand axes.
		calibration->offsetX += (int)roundf(contact.x * 200.0f);
		calibration->offsetY += (int)roundf(contact.y * 200.0f);
		calibration->offsetZ -= (int)roundf(contact.z * 200.0f);
		calibration->supportY += fit->supportForward;
		calibration->supportZ += fit->supportUp;
	}
}

static void
QuestCalibrationSection(int weaponType, bool defaults, char *section)
{
	sprintf(section, ModelSets::IsTriPackWeaponsActive() ? "VRWeaponTriPack%s_%02d_%s" :
		ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_WEAPONS) == ModelSets::MODEL_SET_MODERN ?
		"VRWeaponModern%s_%02d_%s" : "VRWeapon%s_%02d_%s",
		defaults ? "Default" : "", weaponType, GetVrWeaponName(weaponType));
}

void
GetDefaultCalibration(int weaponType, int hand,
	WeaponCalibration *calibration)
{
	GetDefaultCalibrationForSet(weaponType, hand,
		ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_WEAPONS),
		calibration);
}

WeaponCalibration *
GetCalibration(int hand, int weaponType)
{
	if(hand < 0 || hand >= VR_HAND_COUNT || weaponType < 0 ||
	   weaponType >= WEAPONTYPE_TOTALWEAPONS)
		return nil;
	WeaponCalibration &calibration = gCalibration[hand][weaponType];
	if(calibration.valid)
		return &calibration;
	char section[96];
	const bool modern = ModelSets::GetCalibrationSetForCategory(
		ModelSets::MODEL_CATEGORY_WEAPONS) == ModelSets::MODEL_SET_MODERN;
	ModelSets::eModelSet calibrationSet = modern ?
		ModelSets::MODEL_SET_MODERN : ModelSets::MODEL_SET_CLASSIC;
	QuestCalibrationSection(weaponType, false, section);
	if(modern && !SectionHasCalibration(section)){
		char classicSection[96];
		sprintf(classicSection, "VRWeapon_%02d_%s", weaponType,
			GetVrWeaponName(weaponType));
		if(SectionHasCalibration(classicSection)){
			strcpy(section, classicSection);
			calibrationSet = ModelSets::MODEL_SET_CLASSIC;
		}
	}
	GetDefaultCalibrationForSet(weaponType, hand, calibrationSet,
		&calibration);

	int readHand = hand;
	bool configured = CalibrationConfigured(section, hand);
	if(!configured && hand == 0 && CalibrationConfigured(section, 1)){
		readHand = 1;
		configured = true;
	}
	if(configured){
		WeaponCalibration defaults;
		GetDefaultCalibrationForSet(weaponType, readHand, calibrationSet,
			&defaults);
		const int storedScale =
			ReadCalibrationValue(section, readHand, "ValueScale", 1);
		const int conversion =
			storedScale == WEAPON_VALUE_SCALE ? 1 : WEAPON_VALUE_SCALE;
		const int fallbackDivisor = conversion;
		calibration.offsetX = clamp(ReadCalibrationValue(section, readHand,
			"OffsetX", defaults.offsetX/fallbackDivisor)*conversion,
			-100, 100);
		calibration.offsetY = clamp(ReadCalibrationValue(section, readHand,
			"OffsetY", defaults.offsetY/fallbackDivisor)*conversion,
			-100, 100);
		calibration.offsetZ = clamp(ReadCalibrationValue(section, readHand,
			"OffsetZ", defaults.offsetZ/fallbackDivisor)*conversion,
			-100, 100);
		calibration.aimOffsetX = clamp(ReadCalibrationValue(section, readHand,
			"AimOffsetX", defaults.aimOffsetX/fallbackDivisor)*conversion,
			-100, 100);
		calibration.aimOffsetY = clamp(ReadCalibrationValue(section, readHand,
			"AimOffsetY", defaults.aimOffsetY/fallbackDivisor)*conversion,
			-100, 100);
		calibration.aimOffsetZ = clamp(ReadCalibrationValue(section, readHand,
			"AimOffsetZ", defaults.aimOffsetZ/fallbackDivisor)*conversion,
			-100, 100);
		calibration.aimRotationX = clamp(ReadCalibrationValue(section,
			readHand, "AimRotationX",
			defaults.aimRotationX/fallbackDivisor)*conversion, -360, 360);
		calibration.aimRotationY = clamp(ReadCalibrationValue(section,
			readHand, "AimRotationY",
			defaults.aimRotationY/fallbackDivisor)*conversion, -360, 360);
		calibration.aimRotationZ = clamp(ReadCalibrationValue(section,
			readHand, "AimRotationZ",
			defaults.aimRotationZ/fallbackDivisor)*conversion, -360, 360);
		calibration.rotationX = clamp(ReadCalibrationValue(section, readHand,
			"RotationX", defaults.rotationX/fallbackDivisor)*conversion,
			-360, 360);
		calibration.rotationY = clamp(ReadCalibrationValue(section, readHand,
			"RotationY", defaults.rotationY/fallbackDivisor)*conversion,
			-360, 360);
		calibration.rotationZ = clamp(ReadCalibrationValue(section, readHand,
			"RotationZ", defaults.rotationZ/fallbackDivisor)*conversion,
			-360, 360);
	}

	int supportHand = hand;
	bool mirrorSupportFromRight = false;
	bool supportConfigured = SupportCalibrationConfigured(section, hand);
	if(!supportConfigured && hand == 0 &&
	   SupportCalibrationConfigured(section, 1)){
		supportHand = 1;
		supportConfigured = true;
		mirrorSupportFromRight = true;
	}
	if(supportConfigured){
		WeaponCalibration defaults;
		GetDefaultCalibrationForSet(weaponType, supportHand, calibrationSet,
			&defaults);
		const int storedScale = ReadCalibrationValue(section, supportHand,
			"SupportGripValueScale", 1);
		const int conversion =
			storedScale == WEAPON_VALUE_SCALE ? 1 : WEAPON_VALUE_SCALE;
		const int fallbackDivisor = conversion;
		calibration.supportX = clamp(ReadCalibrationValue(section, supportHand,
			"SupportGripOffsetX",
			defaults.supportX/fallbackDivisor)*conversion, -200, 200);
		calibration.supportY = clamp(ReadCalibrationValue(section, supportHand,
			"SupportGripOffsetY",
			defaults.supportY/fallbackDivisor)*conversion, -200, 200);
		calibration.supportZ = clamp(ReadCalibrationValue(section, supportHand,
			"SupportGripOffsetZ",
			defaults.supportZ/fallbackDivisor)*conversion, -200, 200);
		calibration.supportRotationX = clamp(ReadCalibrationValue(section,
			supportHand, "SupportGripRotationX",
			defaults.supportRotationX/fallbackDivisor)*conversion, -360, 360);
		calibration.supportRotationY = clamp(ReadCalibrationValue(section,
			supportHand, "SupportGripRotationY",
			defaults.supportRotationY/fallbackDivisor)*conversion, -360, 360);
		calibration.supportRotationZ = clamp(ReadCalibrationValue(section,
			supportHand, "SupportGripRotationZ",
			defaults.supportRotationZ/fallbackDivisor)*conversion, -360, 360);
		calibration.supportPoseVersion = clamp(ReadCalibrationValue(section,
			supportHand, "SupportGripPoseVersion",
			SUPPORT_GRIP_LEGACY_VERSION), 1, SUPPORT_GRIP_POSE_VERSION);
		calibration.supportGripType = clamp(ReadCalibrationValue(section, supportHand,
			"SupportGripStyle", (int)(int32)GetPrivateProfileIntA(section,
				"SupportGripStyle", defaults.supportGripType, kSettingsPath)),
			0, SUPPORT_GRIP_TYPE_COUNT-1);
		if(calibration.supportPoseVersion == SUPPORT_GRIP_MODEL_BOUND_V4){
			const int oldX = calibration.supportX;
			const int oldY = calibration.supportY;
			const int oldZ = calibration.supportZ;
			calibration.supportX = -oldZ;
			calibration.supportY = oldX;
			calibration.supportZ = -oldY;
			calibration.supportPoseVersion = SUPPORT_GRIP_MODEL_BOUND_V5;
		}
		if(mirrorSupportFromRight){
			WeaponCalibration canonical = calibration;
			ApplyMirroredSupportGrip(canonical, &calibration);
		}
	}
	calibration.valid = true;
	return &calibration;
}



void
InvalidateQuestWeaponLaserOverrides()
{
	memset(gWeaponLaserOverrides, 0, sizeof(gWeaponLaserOverrides));
}

// The Weapons page is the master switch. Per-weapon choices can suppress a
// laser while it is on, but cannot leave a laser visible after it is disabled.
bool
IsTrackedWeaponLaserEnabledForType(int weaponType)
{
	const bool master = IsTrackedWeaponLaserEnabled();
	const int stored = ReadWeaponLaserOverride(weaponType);
	return master && stored != 0;
}

int
GetQuestWeaponLaserOverride(int weaponType)
{
	(void)IsTrackedWeaponLaserEnabled();
	return ReadWeaponLaserOverride(weaponType);
}

void
CycleQuestWeaponLaserOverride(int weaponType, int direction)
{
	(void)IsTrackedWeaponLaserEnabled();
	// Three states in a ring: follow the master switch, off, on when enabled.
	int stored = ReadWeaponLaserOverride(weaponType)+1;
	stored = (stored+3+(direction < 0 ? -1 : 1)) % 3;
	WriteWeaponLaserOverride(weaponType, stored-1);
}

static int *
QuestCalibrationValue(WeaponCalibration *calibration, int item,
	int *minimum, int *maximum)
{
	if(!calibration || !minimum || !maximum)
		return nil;
	*minimum = -100;
	*maximum = 100;
	switch(item){
	case 0: return &calibration->aimOffsetX;
	case 1: return &calibration->aimOffsetY;
	case 2: return &calibration->aimOffsetZ;
	case 3:
		*minimum = -360; *maximum = 360;
		return &calibration->aimRotationX;
	case 4:
		*minimum = -360; *maximum = 360;
		return &calibration->aimRotationY;
	case 5:
		*minimum = -360; *maximum = 360;
		return &calibration->aimRotationZ;
	case 6: return &calibration->offsetX;
	case 7: return &calibration->offsetY;
	case 8: return &calibration->offsetZ;
	case 9:
		*minimum = -360; *maximum = 360;
		return &calibration->rotationX;
	case 10:
		*minimum = -360; *maximum = 360;
		return &calibration->rotationY;
	case 11:
		*minimum = -360; *maximum = 360;
		return &calibration->rotationZ;
	case 12:
		*minimum = -200; *maximum = 200;
		return &calibration->supportX;
	case 13:
		*minimum = -200; *maximum = 200;
		return &calibration->supportY;
	case 14:
		*minimum = -200; *maximum = 200;
		return &calibration->supportZ;
	case 15:
		*minimum = -360; *maximum = 360;
		return &calibration->supportRotationX;
	case 16:
		*minimum = -360; *maximum = 360;
		return &calibration->supportRotationY;
	case 17:
		*minimum = -360; *maximum = 360;
		return &calibration->supportRotationZ;
	case 18:
		*minimum = 0; *maximum = SUPPORT_GRIP_TYPE_COUNT-1;
		return &calibration->supportGripType;
	default: return nil;
	}
}

static void
WriteCalibrationInt(const char *section, int hand, const char *name,
	int value)
{
	char key[64], text[24];
	sprintf(text, "%d", value);
	WritePrivateProfileStringA(section,
		CalibrationKey(hand, name, key), text, kSettingsPath);
}

static void
SaveQuestCalibrationToSection(const char *section, int hand,
	const WeaponCalibration &calibration)
{
	WriteCalibrationInt(section, hand, "Configured", 1);
	WriteCalibrationInt(section, hand, "ValueScale", WEAPON_VALUE_SCALE);
	WriteCalibrationInt(section, hand, "OffsetX", calibration.offsetX);
	WriteCalibrationInt(section, hand, "OffsetY", calibration.offsetY);
	WriteCalibrationInt(section, hand, "OffsetZ", calibration.offsetZ);
	WriteCalibrationInt(section, hand, "AimOffsetX",
		calibration.aimOffsetX);
	WriteCalibrationInt(section, hand, "AimOffsetY",
		calibration.aimOffsetY);
	WriteCalibrationInt(section, hand, "AimOffsetZ",
		calibration.aimOffsetZ);
	WriteCalibrationInt(section, hand, "AimRotationX",
		calibration.aimRotationX);
	WriteCalibrationInt(section, hand, "AimRotationY",
		calibration.aimRotationY);
	WriteCalibrationInt(section, hand, "AimRotationZ",
		calibration.aimRotationZ);
	WriteCalibrationInt(section, hand, "RotationX",
		calibration.rotationX);
	WriteCalibrationInt(section, hand, "RotationY",
		calibration.rotationY);
	WriteCalibrationInt(section, hand, "RotationZ",
		calibration.rotationZ);
	WriteCalibrationInt(section, hand, "SupportGripConfigured", 1);
	WriteCalibrationInt(section, hand, "SupportGripValueScale",
		WEAPON_VALUE_SCALE);
	WriteCalibrationInt(section, hand, "SupportGripOffsetX",
		calibration.supportX);
	WriteCalibrationInt(section, hand, "SupportGripOffsetY",
		calibration.supportY);
	WriteCalibrationInt(section, hand, "SupportGripOffsetZ",
		calibration.supportZ);
	WriteCalibrationInt(section, hand, "SupportGripRotationX",
		calibration.supportRotationX);
	WriteCalibrationInt(section, hand, "SupportGripRotationY",
		calibration.supportRotationY);
	WriteCalibrationInt(section, hand, "SupportGripRotationZ",
		calibration.supportRotationZ);
	WriteCalibrationInt(section, hand, "SupportGripPoseVersion",
		calibration.supportPoseVersion);
	WriteCalibrationInt(section, hand, "SupportGripStyle", calibration.supportGripType);
}

static void
SaveQuestCalibration(int hand, int weaponType, const WeaponCalibration &calibration)
{
	char section[96];
	QuestCalibrationSection(weaponType, false, section);
	SaveQuestCalibrationToSection(section, hand, calibration);
}

void
SaveQuestCalibrationDefault(int hand, int weaponType)
{
	WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	if(!calibration) return;
	char section[96];
	QuestCalibrationSection(weaponType, true, section);
	SaveQuestCalibrationToSection(section, hand, *calibration);
}

void
RestoreQuestCalibrationDefault(int hand, int weaponType, bool factory)
{
	WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	if(!calibration) return;
	GetDefaultCalibrationForSet(weaponType, hand,
		ModelSets::GetCalibrationSetForCategory(ModelSets::MODEL_CATEGORY_WEAPONS), calibration);
	char section[96];
	QuestCalibrationSection(weaponType, true, section);
	if(!factory && ReadCalibrationValue(section, hand, "Configured", 0)){
		static const char *keys[] = {
			"AimOffsetX", "AimOffsetY", "AimOffsetZ",
			"AimRotationX", "AimRotationY", "AimRotationZ",
			"OffsetX", "OffsetY", "OffsetZ", "RotationX", "RotationY", "RotationZ",
			"SupportGripOffsetX", "SupportGripOffsetY", "SupportGripOffsetZ",
			"SupportGripRotationX", "SupportGripRotationY", "SupportGripRotationZ",
			"SupportGripStyle"
		};
		for(int item = 0; item < (int)ARRAY_SIZE(keys); ++item){
			int minimum, maximum;
			int *value = QuestCalibrationValue(calibration, item, &minimum, &maximum);
			*value = clamp(ReadCalibrationValue(section, hand, keys[item], *value), minimum, maximum);
		}
		calibration->supportPoseVersion = clamp(ReadCalibrationValue(section, hand,
			"SupportGripPoseVersion", calibration->supportPoseVersion), 1, SUPPORT_GRIP_POSE_VERSION);
	}
	SaveQuestCalibration(hand, weaponType, *calibration);
}

void
CopyQuestCalibrationToOtherHand(int hand, int weaponType)
{
	WeaponCalibration *source = GetCalibration(hand, weaponType);
	WeaponCalibration *destination = GetCalibration(1-hand, weaponType);
	if(!source || !destination) return;
	*destination = *source;
	SaveQuestCalibration(1-hand, weaponType, *destination);
}

int
GetQuestCalibrationValue(int hand, int weaponType, int item)
{
	int minimum, maximum;
	int *value = QuestCalibrationValue(
		GetCalibration(hand, weaponType), item, &minimum, &maximum);
	return value ? *value : 0;
}

void
AdjustQuestCalibrationValue(int hand, int weaponType, int item,
	int direction)
{
	if(direction == 0)
		return;
	WeaponCalibration *calibration = GetCalibration(hand, weaponType);
	int minimum, maximum;
	int *value = QuestCalibrationValue(calibration, item,
		&minimum, &maximum);
	if(!value)
		return;
	*value = VrWeaponCalibrationMenu::Adjusted(*value, item,
		direction, minimum, maximum);
	// The underhand grip starts palm down, which points the fingers at the
	// floor instead of around the grip. Seed the roll the first time the
	// style is picked; a wrist that has already been rolled keeps its own.
	if(item == 18 && *value == SUPPORT_GRIP_FROM_BELOW &&
	   calibration->supportRotationZ == 0)
		calibration->supportRotationZ =
			SUPPORT_GRIP_FROM_BELOW_ROLL_HALF_DEG;
	if(item >= 12 && calibration->supportPoseVersion < SUPPORT_GRIP_MODEL_BOUND_V5)
		calibration->supportPoseVersion = SUPPORT_GRIP_MODEL_BOUND_V5;
	SaveQuestCalibration(hand, weaponType, *calibration);
}

} // namespace OculusVR

#endif
