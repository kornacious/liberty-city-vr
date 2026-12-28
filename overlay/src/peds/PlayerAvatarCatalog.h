#pragma once

#include <cctype>
#include <cstdint>
#include <cstring>

namespace PlayerAvatar {

enum class VrHandStyle : uint8_t {
	AutoMatchedVr = 0,  // Articulated 9-pose UXRH hands matched to current ped's skin/gloves/cuff/scale
	PedOutfitHands = 1, // Ped's own native PED_HANDL/PED_HANDR meshes
};

enum class HandMeshClass : uint8_t {
	Male = 0,
	Female = 1,
};

struct VrHandAppearance {
	HandMeshClass meshClass = HandMeshClass::Male;
	// Multiplicative tint over neutral desaturated BigHandsAlbedo.png (or 1,1,1 when useClaudeAlbedo).
	float tintR = 1.0f;
	float tintG = 1.0f;
	float tintB = 1.0f;
	bool useClaudeAlbedo = false;
	bool gloved = false;
	// Minimum cuff shadow multiplier at the wrist seam (0.22 = dark jacket, 0.65 = light/bare sleeve).
	float cuffShadeMin = 0.22f;
	// Anatomical proportions applied in both VRHandModel::Render and VRHandModel::IndexTip
	// when a dedicated SlimHand*.uxrh mesh is not present on disk.
	float scaleX = 1.0f; // finger length axis
	float scaleY = 1.0f; // palm thickness axis
	float scaleZ = 1.0f; // palm width axis
};

struct AvatarEntry {
	uint16_t avatarId;
	const char *displayName;
	const char *category;
	int16_t modelIndex;        // GTA III MI_* index, or -1 for special character from extraObjectsDir
	const char *specialName;   // Primary special-char model name (e.g. "frankie"), or nullptr
	const char *specialAlt1;   // Optional alternate name in extraObjectsDir
	const char *specialAlt2;   // Optional alternate name in extraObjectsDir
	VrHandAppearance hand;
};

namespace detail {

inline constexpr VrHandAppearance MakeClaudeHand()
{
	return { HandMeshClass::Male, 1.0f, 1.0f, 1.0f, true, false, 0.22f, 1.00f, 1.00f, 1.00f };
}

inline constexpr VrHandAppearance MakeMaleSkin(float r, float g, float b, float cuffMin = 0.34f,
                                               bool bulky = false)
{
	return {
		HandMeshClass::Male, r, g, b, false, false, cuffMin,
		bulky ? 1.05f : 1.00f,
		bulky ? 1.06f : 1.00f,
		bulky ? 1.06f : 1.00f
	};
}

inline constexpr VrHandAppearance MakeFemaleSkin(float r, float g, float b, float cuffMin = 0.50f,
                                                 bool fuller = false)
{
	return {
		HandMeshClass::Female, r, g, b, false, false, cuffMin,
		fuller ? 0.94f : 0.91f,
		fuller ? 0.90f : 0.85f,
		fuller ? 0.90f : 0.84f
	};
}

inline constexpr VrHandAppearance MakeGlovedHand(float r, float g, float b, float cuffMin = 0.24f,
                                                 bool bulky = false, bool female = false)
{
	return {
		female ? HandMeshClass::Female : HandMeshClass::Male,
		r, g, b, false, true, cuffMin,
		female ? 0.91f : (bulky ? 1.06f : 1.01f),
		female ? 0.86f : (bulky ? 1.07f : 1.02f),
		female ? 0.85f : (bulky ? 1.07f : 1.02f)
	};
}

inline bool EqualsIgnoreCase(const char *a, const char *b)
{
	if(!a || !b) return false;
	while(*a && *b){
		if(std::tolower(static_cast<unsigned char>(*a)) != std::tolower(static_cast<unsigned char>(*b)))
			return false;
		++a;
		++b;
	}
	return *a == '\0' && *b == '\0';
}

// Calibrated skin & glove palettes over neutral luminance-normalized BigHandsAlbedo.
inline constexpr VrHandAppearance kClaude       = MakeClaudeHand();
inline constexpr VrHandAppearance kFairMale     = MakeMaleSkin(0.90f, 0.72f, 0.61f, 0.36f);
inline constexpr VrHandAppearance kFairMaleSuit = MakeMaleSkin(0.89f, 0.71f, 0.60f, 0.24f);
inline constexpr VrHandAppearance kFairMaleLt   = MakeMaleSkin(0.90f, 0.72f, 0.61f, 0.62f);
inline constexpr VrHandAppearance kFairBulky    = MakeMaleSkin(0.88f, 0.70f, 0.59f, 0.36f, true);
inline constexpr VrHandAppearance kWarmMale     = MakeMaleSkin(0.84f, 0.63f, 0.48f, 0.26f);
inline constexpr VrHandAppearance kAsianMale    = MakeMaleSkin(0.88f, 0.72f, 0.54f, 0.28f);
inline constexpr VrHandAppearance kOliveMale    = MakeMaleSkin(0.77f, 0.56f, 0.41f, 0.30f);
inline constexpr VrHandAppearance kBrownMale    = MakeMaleSkin(0.49f, 0.32f, 0.22f, 0.32f);
inline constexpr VrHandAppearance kDeepMale     = MakeMaleSkin(0.35f, 0.22f, 0.15f, 0.30f);
inline constexpr VrHandAppearance kFairFemale   = MakeFemaleSkin(0.92f, 0.74f, 0.64f, 0.52f);
inline constexpr VrHandAppearance kWarmFemale   = MakeFemaleSkin(0.85f, 0.65f, 0.50f, 0.48f);
inline constexpr VrHandAppearance kAsianFemale  = MakeFemaleSkin(0.90f, 0.74f, 0.56f, 0.44f);
inline constexpr VrHandAppearance kOliveFemale  = MakeFemaleSkin(0.79f, 0.58f, 0.43f, 0.42f);
inline constexpr VrHandAppearance kBrownFemale  = MakeFemaleSkin(0.50f, 0.33f, 0.23f, 0.48f);
inline constexpr VrHandAppearance kSwatGloves   = MakeGlovedHand(0.18f, 0.19f, 0.21f, 0.20f, true);
inline constexpr VrHandAppearance kArmyGloves   = MakeGlovedHand(0.28f, 0.31f, 0.22f, 0.24f, true);
inline constexpr VrHandAppearance kFireGloves   = MakeGlovedHand(0.24f, 0.22f, 0.20f, 0.22f, true);
inline constexpr VrHandAppearance kWorkGloves   = MakeGlovedHand(0.48f, 0.42f, 0.34f, 0.34f, false);

} // namespace detail

// GTA III MI_* numeric constants (matching src/modelinfo/ModelIndices.h) so this header stays
// self-contained for standalone host unit tests as well as engine translation units.
inline constexpr int16_t kMiPlayer      = 0;
inline constexpr int16_t kMiCop         = 1;
inline constexpr int16_t kMiSwat        = 2;
inline constexpr int16_t kMiFbi         = 3;
inline constexpr int16_t kMiArmy        = 4;
inline constexpr int16_t kMiMedic       = 5;
inline constexpr int16_t kMiFireman     = 6;
inline constexpr int16_t kMiMale01      = 7;
inline constexpr int16_t kMiPimp        = 9;
inline constexpr int16_t kMiGang01      = 10; // Mafia 1
inline constexpr int16_t kMiGang02      = 11; // Mafia 2
inline constexpr int16_t kMiGang03      = 12; // Triad 1
inline constexpr int16_t kMiGang04      = 13; // Triad 2
inline constexpr int16_t kMiGang05      = 14; // Diablo 1
inline constexpr int16_t kMiGang06      = 15; // Diablo 2
inline constexpr int16_t kMiGang07      = 16; // Yakuza 1
inline constexpr int16_t kMiGang08      = 17; // Yakuza 2
inline constexpr int16_t kMiGang09      = 18; // Yardie 1
inline constexpr int16_t kMiGang10      = 19; // Yardie 2
inline constexpr int16_t kMiGang11      = 20; // Cartel 1
inline constexpr int16_t kMiGang12      = 21; // Cartel 2
inline constexpr int16_t kMiGang13      = 22; // Hoods 1
inline constexpr int16_t kMiGang14      = 23; // Hoods 2
inline constexpr int16_t kMiCriminal01  = 24;
inline constexpr int16_t kMiCriminal02  = 25;
inline constexpr int16_t kMiSpecial01   = 26;
inline constexpr int16_t kMiSpecial04   = 29;
inline constexpr int16_t kMiMale02      = 30;
inline constexpr int16_t kMiMale03      = 31;
inline constexpr int16_t kMiFatMale01   = 32;
inline constexpr int16_t kMiFatMale02   = 33;
inline constexpr int16_t kMiFemale01    = 34;
inline constexpr int16_t kMiFemale02    = 35;
inline constexpr int16_t kMiFemale03    = 36;
inline constexpr int16_t kMiFatFemale01 = 37;
inline constexpr int16_t kMiFatFemale02 = 38;
inline constexpr int16_t kMiProstitute  = 39;
inline constexpr int16_t kMiProstitute2 = 40;
inline constexpr int16_t kMiBMan1       = 59;
inline constexpr int16_t kMiBWom1       = 62;
inline constexpr int16_t kMiConst1      = 74;
inline constexpr int16_t kMiStudMan     = 79;
inline constexpr int16_t kMiStudWom     = 80;
inline constexpr int16_t kMiCasMan      = 81;
inline constexpr int16_t kMiCasWom      = 82;

inline constexpr AvatarEntry kAvatarRoster[] = {
	// Default
	{  0, "CLAUDE (DEFAULT)",    "DEFAULT", kMiPlayer,     nullptr,   nullptr, nullptr, detail::kClaude },
	// Law & Emergency
	{  1, "LCPD OFFICER",        "LAW",     kMiCop,        nullptr,   nullptr, nullptr, detail::kFairMaleSuit },
	{  2, "SWAT OFFICER",        "LAW",     kMiSwat,       nullptr,   nullptr, nullptr, detail::kSwatGloves },
	{  3, "FBI AGENT",           "LAW",     kMiFbi,        nullptr,   nullptr, nullptr, detail::kFairMaleSuit },
	{  4, "ARMY SOLDIER",        "LAW",     kMiArmy,       nullptr,   nullptr, nullptr, detail::kArmyGloves },
	{  5, "PARAMEDIC",           "LAW",     kMiMedic,      nullptr,   nullptr, nullptr, detail::kFairMaleLt },
	{  6, "FIREFIGHTER",         "LAW",     kMiFireman,    nullptr,   nullptr, nullptr, detail::kFireGloves },
	// Gangs
	{  7, "MAFIA 1",             "GANG",    kMiGang01,     nullptr,   nullptr, nullptr, detail::kWarmMale },
	{  8, "MAFIA 2",             "GANG",    kMiGang02,     nullptr,   nullptr, nullptr, detail::kWarmMale },
	{  9, "TRIAD 1",             "GANG",    kMiGang03,     nullptr,   nullptr, nullptr, detail::kAsianMale },
	{ 10, "TRIAD 2",             "GANG",    kMiGang04,     nullptr,   nullptr, nullptr, detail::kAsianMale },
	{ 11, "DIABLO 1",            "GANG",    kMiGang05,     nullptr,   nullptr, nullptr, detail::kOliveMale },
	{ 12, "DIABLO 2",            "GANG",    kMiGang06,     nullptr,   nullptr, nullptr, detail::kOliveMale },
	{ 13, "YAKUZA 1",            "GANG",    kMiGang07,     nullptr,   nullptr, nullptr, detail::kAsianMale },
	{ 14, "YAKUZA 2",            "GANG",    kMiGang08,     nullptr,   nullptr, nullptr, detail::kAsianMale },
	{ 15, "YARDIE 1",            "GANG",    kMiGang09,     nullptr,   nullptr, nullptr, detail::kBrownMale },
	{ 16, "YARDIE 2",            "GANG",    kMiGang10,     nullptr,   nullptr, nullptr, detail::kDeepMale },
	{ 17, "CARTEL 1",            "GANG",    kMiGang11,     nullptr,   nullptr, nullptr, detail::kOliveMale },
	{ 18, "CARTEL 2",            "GANG",    kMiGang12,     nullptr,   nullptr, nullptr, detail::kOliveMale },
	{ 19, "SOUTHSIDE HOOD 1",    "GANG",    kMiGang13,     nullptr,   nullptr, nullptr, detail::kBrownMale },
	{ 20, "SOUTHSIDE HOOD 2",    "GANG",    kMiGang14,     nullptr,   nullptr, nullptr, detail::kDeepMale },
	// Story Characters (resolved dynamically via extraObjectsDir when available)
	{ 21, "SALVATORE LEONE",     "STORY",   -1,            "frankie", "frank", "salv",  detail::kFairMaleSuit },
	{ 22, "8-BALL",              "STORY",   -1,            "eight",   "eight2",nullptr, detail::kBrownMale },
	{ 23, "MISTY",               "STORY",   -1,            "misty",   nullptr, nullptr, detail::kFairFemale },
	{ 24, "MARIA",               "STORY",   -1,            "maria",   nullptr, nullptr, detail::kFairFemale },
	{ 25, "TONI CIPRIANI",       "STORY",   -1,            "tony",    nullptr, nullptr, detail::kFairBulky },
	{ 26, "JOEY LEONE",          "STORY",   -1,            "joey",    nullptr, nullptr, detail::kWarmMale },
	{ 27, "LUIGI GOTERELLI",     "STORY",   -1,            "luigi",   nullptr, nullptr, detail::kWarmMale },
	{ 28, "ASUKA KASEN",         "STORY",   -1,            "asuka",   nullptr, nullptr, detail::kAsianFemale },
	{ 29, "DONALD LOVE",         "STORY",   -1,            "love",    "love2", nullptr, detail::kFairMaleSuit },
	{ 30, "CATALINA",            "STORY",   -1,            "cat",     nullptr, nullptr, detail::kOliveFemale },
	{ 31, "RAY MACHOWSKI",       "STORY",   -1,            "ray",     nullptr, nullptr, detail::kFairMaleSuit },
	{ 32, "KENJI KASEN",         "STORY",   -1,            "kenji",   nullptr, nullptr, detail::kAsianMale },
	// Civilians & Street (diverse genders, outfits & skin tones)
	{ 33, "CIVILIAN MALE 1",     "CIV",     kMiMale01,     nullptr,   nullptr, nullptr, detail::kFairMale },
	{ 34, "CIVILIAN MALE 2",     "CIV",     kMiMale02,     nullptr,   nullptr, nullptr, detail::kBrownMale },
	{ 35, "CIVILIAN MALE 3",     "CIV",     kMiMale03,     nullptr,   nullptr, nullptr, detail::kWarmMale },
	{ 36, "HEAVY MALE",          "CIV",     kMiFatMale01,  nullptr,   nullptr, nullptr, detail::kFairBulky },
	{ 37, "CIVILIAN FEMALE 1",   "CIV",     kMiFemale01,   nullptr,   nullptr, nullptr, detail::kFairFemale },
	{ 38, "CIVILIAN FEMALE 2",   "CIV",     kMiFemale02,   nullptr,   nullptr, nullptr, detail::kBrownFemale },
	{ 39, "CIVILIAN FEMALE 3",   "CIV",     kMiFemale03,   nullptr,   nullptr, nullptr, detail::kWarmFemale },
	{ 40, "PROSTITUTE 1",        "CIV",     kMiProstitute, nullptr,   nullptr, nullptr, detail::kFairFemale },
	{ 41, "PROSTITUTE 2",        "CIV",     kMiProstitute2,nullptr,   nullptr, nullptr, detail::kBrownFemale },
	{ 42, "BUSINESSMAN",         "CIV",     kMiBMan1,      nullptr,   nullptr, nullptr, detail::kFairMaleSuit },
	{ 43, "BUSINESSWOMAN",       "CIV",     kMiBWom1,      nullptr,   nullptr, nullptr, detail::kFairFemale },
	{ 44, "CONSTRUCTION WORKER", "CIV",     kMiConst1,     nullptr,   nullptr, nullptr, detail::kWorkGloves },
	{ 45, "PIMP",                "CIV",     kMiPimp,       nullptr,   nullptr, nullptr, detail::kBrownMale },
	{ 46, "CRIMINAL 1",          "CIV",     kMiCriminal01, nullptr,   nullptr, nullptr, detail::kFairMale },
	{ 47, "CRIMINAL 2",          "CIV",     kMiCriminal02, nullptr,   nullptr, nullptr, detail::kBrownMale },
	{ 48, "STUDENT FEMALE",      "CIV",     kMiStudWom,    nullptr,   nullptr, nullptr, detail::kFairFemale },
	{ 49, "CASUAL FEMALE",       "CIV",     kMiCasWom,     nullptr,   nullptr, nullptr, detail::kWarmFemale },
};

inline constexpr int kAvatarRosterCount = static_cast<int>(sizeof(kAvatarRoster) / sizeof(kAvatarRoster[0]));

inline const AvatarEntry &GetAvatarEntry(int index)
{
	if(index < 0 || index >= kAvatarRosterCount)
		return kAvatarRoster[0];
	return kAvatarRoster[index];
}

inline const AvatarEntry *FindAvatarById(uint16_t avatarId)
{
	for(int i = 0; i < kAvatarRosterCount; ++i){
		if(kAvatarRoster[i].avatarId == avatarId)
			return &kAvatarRoster[i];
	}
	return &kAvatarRoster[0];
}

inline int FindAvatarRosterIndexById(uint16_t avatarId)
{
	for(int i = 0; i < kAvatarRosterCount; ++i){
		if(kAvatarRoster[i].avatarId == avatarId)
			return i;
	}
	return 0;
}

// Resolves a VR hand appearance for ANY GTA III ped model index / streamed model name,
// including default Claude, curated roster entries, story special characters, and arbitrary peds.
inline VrHandAppearance ResolveHandAppearance(int32_t modelIndex, const char *modelName)
{
	if(modelIndex == kMiPlayer){
		// Preserve exact legacy Claude albedo for default "player" (and warm fallback for "playerp").
		if(modelName && detail::EqualsIgnoreCase(modelName, "playerp"))
			return detail::MakeMaleSkin(0.84f, 0.63f, 0.48f, 0.52f);
		return detail::kClaude;
	}

	if(modelName && modelName[0] != '\0'){
		for(int i = 0; i < kAvatarRosterCount; ++i){
			const AvatarEntry &e = kAvatarRoster[i];
			if((e.specialName && detail::EqualsIgnoreCase(modelName, e.specialName)) ||
			   (e.specialAlt1 && detail::EqualsIgnoreCase(modelName, e.specialAlt1)) ||
			   (e.specialAlt2 && detail::EqualsIgnoreCase(modelName, e.specialAlt2))){
				return e.hand;
			}
		}
		if(detail::EqualsIgnoreCase(modelName, "miguel"))
			return detail::kOliveMale;
	}

	for(int i = 0; i < kAvatarRosterCount; ++i){
		if(kAvatarRoster[i].modelIndex >= 0 && kAvatarRoster[i].modelIndex == modelIndex)
			return kAvatarRoster[i].hand;
	}

	// Sensible fallback for any uncurated civilian ped ID (e.g. Chinatown, Staunton, Shoreside peds).
	switch(modelIndex){
	case 37: case 38: // FATFEMALE01/02
		return detail::MakeFemaleSkin(0.86f, 0.67f, 0.56f, 0.48f, true);
	case 43: case 44: // P_WOM1/2
	case 51: case 52: // LI_WOM1/2
	case 56:          // SCUM_WOM
	case 63: case 64: // B_WOM2/3
	case 66: case 68: case 71: case 73: // MOD_WOM, ST_WOM, FAN_WOM, HOS_WOM
	case 76: case 77: case 78: // SHOPPER1..3
		return detail::kFairFemale;
	case 47: case 48: // CT_WOM1/2 (Chinatown)
		return detail::kAsianFemale;
	case 45: case 46: // CT_MAN1/2 (Chinatown)
		return detail::kAsianMale;
	case 33: // FATMALE02
		return detail::MakeMaleSkin(0.50f, 0.33f, 0.23f, 0.36f, true);
	case 53: case 54: case 75: // DOCKER1/2, CONST2
		return detail::kWorkGloves;
	default:
		return detail::kFairMale;
	}
}

} // namespace PlayerAvatar
