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

## Tri-Pack III PC Classic test batches

Use Python 3.11 or later and 7-Zip to prepare the audited Tri-Pack III v1.0
RAR against a local, prepared Windows PCVR data copy.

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
