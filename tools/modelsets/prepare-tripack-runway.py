#!/usr/bin/env python3
"""Write a mission-free GTA III PC startup script for a local Tri-Pack test copy."""

import argparse
import struct
from pathlib import Path


RUNWAY_ROW_CAPACITY = 26
# Keep both rows inside the runway edge lights.
RUNWAY_ROW_Y = (-984, -961)
BONUS_CAR_CAPACITY = 5
BOAT_POSITIONS = {120: (-1000, -1376, 0), 142: (-984, -1376, 0), 143: (-968, -1376, 0)}
OPCODES = {
    "goto": 0x0002,
    "end": 0x004E,
    "create_player": 0x0053,
    "create_car": 0x00A5,
    "set_time": 0x00C0,
    "fade": 0x016A,
    "hospital_restart": 0x016C,
    "police_restart": 0x016D,
    "player_heading": 0x0171,
    "car_heading": 0x0175,
    "give_player_weapon": 0x01B1,
    "player_control": 0x01B4,
    "force_weather": 0x01B6,
    "select_player_weapon": 0x01B8,
    "traffic_density": 0x01EB,
    "wanted_cap": 0x01F0,
    "door_lock": 0x020A,
    "request_model": 0x0247,
    "restore_camera": 0x02EB,
    "camera_behind_player": 0x0373,
    "load_requested_models": 0x038B,
    "load_scene": 0x03CB,
    "ped_density": 0x03DE,
    "load_collision": 0x03F7,
    "set_intro_playing": 0x043D,
}


def command(name, *parameters):
    return struct.pack("<H", OPCODES[name]) + b"".join(parameters)


def integer(value):
    return struct.pack("<Bi", 1, value)


def real(value):
    # GTA III SCM stores real literals as signed fixed-point values.
    return struct.pack("<Bh", 6, round(value * 16))


def local(index):
    return struct.pack("<BH", 3, index)


def build_script(models, weapons=False):
    player = local(0)
    car = local(1)
    start = tuple(map(real, (-1016, -1000, -100)))
    code = [
        command("load_collision", integer(3)),  # Shoreside Vale
        command("load_scene", *map(real, (-1124, -972.5, 11))),
        command("create_player", integer(0), *start, player),
        command("player_heading", player, real(90)),
        command("set_time", integer(12), integer(0)),
        command("force_weather", integer(0)),  # Clear weather
        command("traffic_density", real(0)),
        command("ped_density", real(0)),
        command("wanted_cap", integer(0)),
        command("hospital_restart", *start, real(90)),
        command("police_restart", *start, real(90)),
    ]
    code.extend(command("request_model", integer(model)) for model in models)
    code.append(command("load_requested_models"))
    road_vehicles = [model for model in models if model not in BOAT_POSITIONS]
    placements = []
    for index, model in enumerate(road_vehicles):
        side, slot = divmod(index, RUNWAY_ROW_CAPACITY)
        if side == 2:
            x, y, heading = -1016 + 8 * slot, RUNWAY_ROW_Y[1], 180
        else:
            x, y, heading = -1024 - 8 * slot, RUNWAY_ROW_Y[side], 180 * side
        placements.append((model, (x, y, -100), heading))
    placements.extend((model, BOAT_POSITIONS[model], 180) for model in models if model in BOAT_POSITIONS)
    for model, coords, heading in placements:
        code.extend((
            command("create_car", integer(model), *map(real, coords), car),
            command("car_heading", car, real(heading)),
            command("door_lock", car, integer(1)),  # Unlocked
        ))
    if weapons:
        # Inventory weapon IDs run from the bat through the grenade. The detonator is mission-only.
        code.extend(command("give_player_weapon", player, integer(weapon), integer(60))
                    for weapon in range(1, 13))
        code.append(command("select_player_weapon", player, integer(2)))  # Pistol
    code.extend((
        command("player_control", player, integer(1)),
        command("set_intro_playing", integer(0)),
        command("restore_camera"),
        command("camera_behind_player"),
        command("fade", integer(0), integer(1)),
        command("end"),
    ))
    main = b"".join(code)
    # The first three jumps skip the global variables, object table, and
    # mission header respectively. The runway script has no objects or missions.
    globals_end = 256
    objects_end = globals_end + 12
    main_start = objects_end + 20
    return (
        command("goto", integer(globals_end)).ljust(globals_end, b"\0")
        + command("goto", integer(objects_end)).ljust(12, b"\0")
        + command("goto", integer(main_start)) + b"\0"
        + struct.pack("<III", main_start + len(main), 0, 0)
        + main
    )


def pack_models(data):
    package = data / "mods/tri-pack-iii"
    index = (package / "models/tripack.dir").read_bytes()
    entries = [raw.split(b"\0", 1)[0].decode("ascii").lower()
               for _, _, raw in struct.iter_unpack("<II24s", index)]
    names = [entry.removesuffix(".dff") for entry in entries if entry.endswith(".dff")]
    rows = {}
    for line in (package / "data/default.ide").read_text(encoding="latin1").splitlines():
        fields = [value.strip() for value in line.split(",")]
        if len(fields) >= 10 and fields[0].isdigit() and fields[2] == fields[1] and fields[3] in ("car", "boat"):
            rows[fields[1].lower()] = int(fields[0])
    if not 20 <= len(names) <= 2 * RUNWAY_ROW_CAPACITY + BONUS_CAR_CAPACITY + len(BOAT_POSITIONS) or len(set(names)) != len(names) or any(
        name not in rows for name in names
    ):
        raise ValueError("Use a prepared PC Classic pack with the original runway lineup")
    # Preserve the original alphabetical lineup. Append later models in archive order.
    roster = [rows[name] for name in sorted(names[:20]) + names[20:]]
    if sum(model not in BOAT_POSITIONS for model in roster) > 2 * RUNWAY_ROW_CAPACITY + BONUS_CAR_CAPACITY:
        raise ValueError("Runway vehicle lineup exceeds the available parking spots")
    return roster


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data", required=True, type=Path, help="Source PC Classic test data")
    parser.add_argument("--output", required=True, type=Path, help="New script path in an isolated copy")
    parser.add_argument("--weapons", action="store_true", help="Start with the regular weapons available for testing")
    args = parser.parse_args()
    template = args.data / "variants/pc/data/main.scm"
    model_ids = pack_models(args.data)
    payload = build_script(model_ids, args.weapons)
    size = template.stat().st_size
    if len(payload) > size:
        raise ValueError("Runway script exceeds the existing PC file size")
    # Preserve the length recorded in the test copy's variant inventory.
    with args.output.open("xb") as output:
        output.write(payload.ljust(size, b"\0"))
    print(f"Prepared runway startup script for {len(model_ids)} vehicles")


if __name__ == "__main__":
    main()
