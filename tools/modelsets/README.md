# Local Original Xbox asset conversion

Select Install Original Xbox variant under the manager's Build and install action
with your own supported GTA III US 1.0 ISO. This prepares a complete standalone
variant under `variants/xbox`, independently of PC data. `XboxIso.cs` reads XDVDFS directly; no extract-xiso, 7-Zip, Python or
external ISO extractor is invoked. `OriginalXboxModels.cs` validates the retail
manifest and builds the C++17 converter with CMake, librw and lzokay. CTest runs
the synthetic LZO validation test. Only source, hashes and sizes ship here.

See [TOOL_NOTICE.md](TOOL_NOTICE.md) for attribution and
[the asset guide](../../overlay/docs/QUEST_MODELSETS.md) for supported inputs.
IMG inspection/injection and TXD merge auxiliary modules remain available through
`--list-tools`; they need their configured Python/PowerShell runtime. The old
downloaded HD-pack builder and compressor are retired.

## Tri-Pack III for Windows PCVR

In **Manager → Mods**, select **Windows PCVR**, **Tri-Pack III**, then
**Install**. In Liberty City Setup, select **Install Tri-Pack III** for
Windows PCVR and supply the archive on the game files page. Both tools accept
the verified `GTA3HDVEHICLES-Tri-Pack-III.rar` (v1.0) or a direct HTTPS archive
URL. Leaving the source blank attempts a download from the host. If it asks
you to finish in a browser, use **Open download page**, download the RAR,
and select it in the tool. [LibertyCity download page](https://libertycity.net/files/gta-3/38239-gta3-hd-vehicles-tri-pack-iii.html)

Preparing the pack requires Python 3.11 or later and full 7-Zip with RAR
support. Both tools can discover these locally or use the executables you
select in Settings or Setup help. The tools prepare the pack inside the
isolated PCVR data directory. New managed installs enable the HD assets in
PC Classic by default. You can adjust them under **Appearance → Tri-Pack III**.
The pack requires PC Classic game data and works with both the base engine and
Upstate Liberty (where Upstate's `radar00`–`radar27` map tiles stay above
Tri-Pack's base-city radar archive so the expanded map remains visible).

### Command-line preparation

Use the same archive and tools to prepare a Windows PCVR data copy manually.

```powershell
python tools/modelsets/prepare-tripack-pc.py --archive <rar> --data <test-data> --seven-zip <7z.exe>
```

The preparer creates `mods/tri-pack-iii` with a filtered streaming archive and
dedicated road-wheel models shared by vehicles that use the same wheel.
The first batch includes Kuruma, Infernus, Blista and Banshee. The second adds
Taxi, Police, Sentinel and Patriot. The third adds Cheetah, Stinger, Manana and
Cabbie. The fourth adds Bobcat, FBI Car, Landstalker, Mafia Sentinel,
Moonbeam, Rumpo, Stretch and Yakuza Stinger. The fifth adds Idaho, Perennial,
Pony, Mr Whoopee, Stallion and Diablo Stallion. The sixth adds Esperanto,
Yardie Lobo, Mule and Securicar. The seventh adds Ambulance, Enforcer,
Borgnine, Toyz van, Belly-Up van, Mr. Wong's van, Hoods Rumpo XL and
Cartel Cruiser. The eighth adds Linerunner, Fire Truck, Trashmaster,
Barracks OL, Flatbed, Yankee, the mission Manana and the Panlantic van.
The ninth adds BF Injection, Bus, Coach, Rhino, Dodo and RC Bandit. The Rhino,
Dodo and RC Bandit retain their source geometry and native controls. The other
vehicles use their own textured steering geometry with VR steering input and
cockpit placements for the radio, speedometer and any modeled mirrors. Use a
fresh data copy to prepare the latest batch. The current build still supports
the earlier package versions.
Keep the source archive and prepared assets local.

The expanded package adds Hermes, Cuban Hermes, Sabre Turbo, Z-Type and
Deluxo with calibrated cockpits, plus Predator, Speeder and Reefer with the
game's boat controls. The bonus cars use stock road handling profiles and
the eight new vehicles use their Tri-Pack collision models.

In Windows PCVR with the PC Classic base, open **Settings → Appearance →
Tri-Pack III**, set **HD Vehicles & Wheels** to **On**, and fully restart.
The submenu displays the active state and any pending restart. To return to the
PC assets, set the option to **Off** and restart. Use an isolated user directory
for in-game calibration and traffic checks. These batches target the base game.
In **Assets → Tri-Pack III**, **Police Car** selects **Release** (black and
white) or **Beta** (blue and white) in the existing Police slot. Fully restart
to apply the selection. Release is the default in the expanded package.

**Assets → Tri-Pack III → HD HUD & Radar** selects the pack's HUD icons,
radar blips and 64 radar map tiles. Off uses the PC Classic textures. This
option is independent of **HD Vehicles & Wheels** and takes effect after a
full restart. Prepare a fresh package with the current script to enable it.

**Assets → Tri-Pack III → HD Weapons** selects the pack's weapon models and
their textures. This setting is independent of the vehicle and HUD options.
It defaults to Off and requires a full restart. Prepare the current package
to enable the option.
HD firearms use their own grip and muzzle defaults. Weapon calibration edits
and saved defaults are stored under the active weapon pack.

With **HD Vehicles & Wheels** enabled, **Patriot Livery** selects Default or
Paint 1–5, and **Cuban Hermes Livery** selects GTA III or Vice City. The
**Vehicle Data** setting selects Classic or the Tri-Pack handling, paint
palette and collision shapes together. The engine reads the first eight
paint combinations per model. These options apply after a full restart.

**Assets → Tri-Pack III → HD Fonts** switches the game's Western-language
font textures independently of **HD HUD & Radar**. A full restart applies
the change. Polish, Russian and Japanese use their separate font atlases.

**Assets → Tri-Pack III → HD Particles** switches the particle textures and
matching effect definitions together. Preparation retains PC Classic's smooth
coronas, clouds and ground shadow masks where the pack's copy is blank or
lossy, premultiplies straight-RGBA additive sprites (`headlight`, `cloudhilit`,
`gameleaf01_64`) so GTA III's additive blend modes respect their transparency,
and normalizes missing TXD sampler flags. It works independently of the other
Tri-Pack settings and applies after a full restart.

**Assets → Tri-Pack III → HD Claude** switches Claude's gameplay model and
his separate animated cutscene head. It works independently of the other
Tri-Pack settings and applies after a full restart. HD Claude uses its
bundled textures. Switching back restores the selected Classic skin.

### Runway driving test

`prepare-tripack-runway.py` writes a startup script for the PC Classic
package. Use `--data` to point to the prepared package and `--output`
to write `variants/pc/data/main.scm` in a separate data copy. Use a separate
`--user-data` directory and select **New Game**. Claude starts beside the
unlocked lineup on the airport runway. The first 26 vehicles park on the
original side. Vehicles added after those 26 park across the runway, facing
the first row. The sixth through ninth batches fill all 26 spots on that
side. The RC Bandit is parked as a display model and uses the game's native
remote-control system in standard gameplay.
The bonus cars extend the opposite row toward Claude's spawn. The three
boats spawn in the water south of the airport.
Pass `--weapons` to start with the regular weapons available for testing.
