#pragma once

namespace androidgame {

extern bool gBodyIKSettingsLoaded;
extern bool gCutsceneModeSettingsLoaded;
extern int gCutsceneMode;
extern int gBodyIKEnabled;
extern int gVehicleBodyIKEnabled;

void LoadPersistentCutsceneModeSettings(void);
void SavePersistentCutsceneModeSettings(void);
void LoadPersistentBodyIKSettings(void);
void SavePersistentBodyIKSettings(void);

} // namespace androidgame
