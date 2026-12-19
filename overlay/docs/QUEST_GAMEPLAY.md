# VR gameplay on Quest and PCVR

## 0.9.17 Release Candidate

Quest 3 and Windows PCVR are release candidates. Standalone Pico 4 is
experimental with initial hardware validation (PICO OS 5.13.8: clean boot, first
mission completion, and save reloading across restarts); Linux PCVR
includes the shared gameplay changes and remains experimental; Quest 2 and
Pico 4 Pro installations are experimental pending hardware validation. See
[platform validation](../../docs/PLATFORMS.md).
Report mission progression, comfort and compatibility issues with the target, mission name,
PC or Original Xbox asset source and steps to reproduce. Keep saves and game data
local and omit personal device identifiers from reports.

Garages retain the player camera and require both the player body and
tracked eyes to clear the delivery doorway. Ammu-Nation shops preserve normal
VR turning and seamless entry/exit while their purchase logic keeps running.
Ambient bathroom and stair cameras no longer take over the player view. Train
passenger views retain the body, tracked hands and immersive HUD, with adjusted
eye/neck clearance. R3 switches cinematic views.

Show Car Windows is available in first-person car view with Default, Motion and
Immersive driving. Live first-person mirrors default to Off on standalone Android
headsets (Quest 2, Quest 3, Pico 4 / 4 Pro). You can turn them on and adjust each mirror in the Vehicles settings.
Vehicles settings include digital/analog speedometers with
shared placement, steering caster, detailed 3D motion-synced physical cabin
interactions (center-console handbrake lever, emergency-only overhead siren
switch, interior/exterior car door handles, and live hand-grab mirror aiming),
and VR turret aiming. The Dodo uses full fixed-wing flight physics with yoke
controls and a 3D cockpit flight cluster.
Pistol/SMG dual wielding is enabled by default and uses separate magazines; full-arsenal
manual VR reload supports Colt .45, Uzi, Shotgun, AK-47, M16, Sniper Rifle, and
Rocket Launcher with Stage-2 physical action cycling (pump, charging handle,
bolt), and the rocket launcher requires both hands. Two-handed weapons unify
Virtual Stock and aim smoothing across mesh, laser, and projectiles, and the 3D
physical sniper scope renders in stereo with one-handed activation. Holster grab
distance is adjustable independently of front holster placement. Multi-controller
input profiles support Quest Touch, Valve Index, PlayStation VR2 Sense, Pico 4 /
4 Pro, HTC Vive, Windows Mixed Reality (WMR), and HP Reverb G2 controllers with
semantic action / split vehicle remapping, radial stick curves, southpaw layout,
toggle grips, capacitive hand posing, procedural PCM and Touch Pro thumb haptics,
VR comfort presets and vignette, optional arc Teleport locomotion, interactive
4-step VR Onboarding, continuous physical IRL crouching (Classic and Xbox
skeletons), and live Left + Right controller preview diagrams
(`CTRL -> VIEW`), alongside 2000s vehicle radio dashboards (**LoveSonic
CDX-2001 VFD** and **Maibatsu OEM double-DIN**) with 2-speaker KEMAR HRTF
dashboard & exterior 3D car radio, continuous cabin audio occlusion, lock-free
head-tracked minimum-phase HRTF head-size profiles (with custom `.hrir` loading),
FDN room reverb, stereo sub-bass haptics, and unified direct touch / Hold-X
laser input. **Quick-Save Anywhere** saves on foot or in vehicles with
pose/vehicle restoration from the LovePad 2001 PDA **SAVE** tab (holstered on
the Center Chest by default, with Map autorotate, GTA III **Pager Inbox**, and
optional crisp OpenXR quad compositor layer), and **VR Damaged Hood** offers
**Cracked Latch**, **Breakaway**, and **Vanilla** modes while driving. See the
[weapon guide](QUEST_WEAPON_CALIBRATION.md) for calibration.

Flight/Noclip, weather/time, mission countdown, paginated vehicle spawn,
**INFINITE AMMO**, **REPAIR CAR**, and **ENEMIES IGNORE PLAYER** controls are in
the cheat menus. See the
[changelog](../../CHANGELOG.md#0916--release-candidate) for the release changes.

## Controls and behavior

The in-headset menus group cheats by purpose. Back returns to the parent
category. Never Wanted is under WANTED / POLICE; it clears current pursuit and
blocks new wanted levels while enabled. The override is separate from native
mission/garage flags and is not saved: it defaults to OFF after app restart.
Scripted enemies are not removed.

Tracked weapon aim uses the held barrel pose, a limited range and view cone,
and an obstruction check before dispatching the original pedestrian or police
reaction. Holstered guns, invalid tracking and restricted game states do not
produce that reaction. Police checks are staggered over frames.

The tracked instant-hit path also invokes the original special police
helicopter damage test. World geometry and intervening vehicles still block
the shot; weapon damage rules remain native. Rockets use their own path.

Physical melee follows the full calibrated blade, including the first deliberate
swing after drawing. Contact latching, player-motion compensation and tracking
gap rejection prevent a continuous contact or a tracking jump from repeatedly
counting as a new swing. Fists, the bat and held guns scale blunt damage and
knockback with speed at contact and distance travelled during the stroke. Slow
brushes do negligible damage; moderate strokes deal reduced damage. Full native
damage requires roughly 3 m/s over 30 cm for a fist, or 4 m/s over 55 cm for a
bat or gun. Damage never exceeds native strength. A slowed follow-through loses
strength rather than retaining the swing's peak. Guns use their calibrated
grip-to-muzzle reach and bat-like blunt damage without spending ammunition.
Native pedestrian and car melee targets and obstruction checks still apply.
Run Without Limits bypasses the usual weapon-specific
sprint restrictions while enabled.

Vehicle entry distinguishes movement held during the approach from a new cancel
input after the control returns to neutral. Door locks, speed and vehicle state
checks still apply. Seat centering waits for the actual seat and valid current
head tracking, then centers once. Leaning later does not retrigger it.

The main VR menu has a direct Vehicle shortcut. Ragdoll and vehicle deformation
settings have their own pages, with per-setting explanations and saved tuning.
The culling inspector is available only when building with developer tools;
ordinary graphics culling choices remain available in player builds.

See [QUEST_RAGDOLL.md](QUEST_RAGDOLL.md) and
[QUEST_VEHICLE_DEFORMATION.md](QUEST_VEHICLE_DEFORMATION.md) for contact physics
and optional visual vehicle damage.
