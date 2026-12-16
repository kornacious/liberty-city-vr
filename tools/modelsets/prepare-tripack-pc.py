#!/usr/bin/env python3
"""Prepare the audited Tri-Pack III assets in a local PCVR data copy."""

import argparse
import hashlib
import math
import os
import re
import struct
import subprocess
import tempfile
from pathlib import Path


PREFIX = "GTA3HDVEHICLES Tri-Pack III\\"
ARCHIVE_HASH = "A1640CD9EAB70EB937A4BB1E00CD874375BD5064F0189B5C410BC5F4F2663BBF"
VEHICLES = (
    "kuruma", "infernus", "blista", "banshee",
    "taxi", "police", "sentinel", "patriot",
    "cheetah", "stinger", "manana", "cabbie",
    "bobcat", "fbicar", "landstal", "mafia", "moonbeam", "rumpo", "stretch", "yakuza",
    "idaho", "peren", "pony", "mrwhoop", "stallion", "diablos",
    "esperant", "yardie", "mule", "securica",
    "ambulan", "enforcer", "borgnine", "toyz", "bellyup", "mrwongs", "hoods", "columb",
    "linerun", "firetruk", "trash", "barracks", "flatbed", "yankee", "corpse", "panlant",
    "bfinject", "bus", "coach", "rhino", "dodo", "rcbandit",
    "hermes", "cuban", "sabretur", "ztype", "deluxo",
    "predator", "speeder", "reefer",
)
BONUS_HANDLING = {"hermes": "STALLION", "cuban": "DIABLOS", "sabretur": "STALLION",
                  "ztype": "ESPERANT", "deluxo": "CHEETAH"}
BOATS = {"predator", "speeder", "reefer"}
RADAR_TILES = {f"radar{i:02}.txd" for i in range(64)}
CLAUDE_ASSETS = tuple(name + ext for name in ("player", "playerh") for ext in (".dff", ".txd"))
LIVERIES = {
    "patriot": ("patriotskin", tuple(f"patriotpaint{i}" for i in range(1, 6))),
    "cuban": ("cubanpaintgta3", ("cubanpaintvcs",)),
}
# The tank, aircraft and RC car retain their source geometry and native controls.
NATIVE_CONTROL_VEHICLES = {"rhino", "dodo", "rcbandit"} | BOATS
SECTOR = 2048
DIR = struct.Struct("<II24s")
HEADER = struct.Struct("<III")


def require(condition, message):
    if not condition:
        raise ValueError(message)


def digest(path):
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest().upper()


def name(data):
    return bytes(data).split(b"\0", 1)[0].decode("ascii").lower()


def chunks(data):
    position = 0
    while position < len(data):
        kind, size, version = HEADER.unpack_from(data, position)
        start = position + HEADER.size
        position = start + size
        require(kind and position <= len(data), "Invalid RenderWare chunk")
        yield kind, version, data[start:position]


def chunk(kind, version, data):
    return HEADER.pack(kind, len(data), version) + data


def one(parts, kind):
    matching = [part for part in parts if part[0] == kind]
    require(len(matching) == 1, f"Expected one RenderWare chunk {kind:#x}")
    return matching[0]


def replace(parts, kind, data):
    one(parts, kind)
    return b"".join(chunk(k, v, data if k == kind else payload) for k, v, payload in parts)


def root(data, kind):
    actual, size, version = HEADER.unpack_from(data)
    require(actual == kind and size + HEADER.size <= len(data), "Unexpected RenderWare asset")
    return version, list(chunks(data[HEADER.size:HEADER.size + size]))


def archive_subset(index, stream, names):
    result = {}
    for sector, sectors, raw in DIR.iter_unpack(index):
        key = name(raw)
        if key in names:
            require(key not in result and 0 < sectors <= 16384, f"Invalid archive entry {key}")
            stream.seek(sector * SECTOR)
            payload = stream.read(sectors * SECTOR)
            require(len(payload) == sectors * SECTOR, f"Truncated entry {key}")
            result[key] = payload
    require(result.keys() == set(names), "Missing expected IMG entries")
    return result


def texture_parts(data):
    version, parts = root(data, 22)
    return version, parts, {
        name(one(list(chunks(payload)), 1)[2][8:40]): (kind, flags, payload)
        for kind, flags, payload in parts if kind == 21
    }


def make_txd(data, textures):
    version, parts, _ = texture_parts(data)
    kind, flags, header = one(parts, 1)
    extension = one(parts, 3)
    return chunk(22, version, chunk(kind, flags, struct.pack("<H", len(textures)) + header[2:]) +
                 b"".join(chunk(*part) for part in textures.values()) + chunk(*extension))


def font_assets(source):
    _, _, textures = texture_parts(source)
    require(textures.keys() == {"font1", "font2", "pager"}, "Unexpected Tri-Pack font dictionary")
    kind, version, payload = textures["font1"]
    parts = list(chunks(payload))
    raster = one(parts, 1)[2]
    require(name(raster[40:72]) == "font1a", "Unexpected Tri-Pack bank font mask")
    raster = raster[:40] + b"font1_mask".ljust(32, b"\0") + raster[72:]
    textures["font1"] = (kind, version, replace(parts, 1, raster))
    return make_txd(source, textures)


# Tri-Pack III's particle.txd replaces shad_exp with solid white at alpha 0
# (turning additive streetlight/explosion pools into solid rectangles),
# downsizes shad_car to 32x32, and re-compresses unchanged stock coronas,
# clouds and shadows with lossy DXT1/DXT3 blocks. Retain the smooth PC Classic
# originals for those entries.
STOCK_PARTICLES = (
    "shad_exp", "shad_car", "shad_ped", "shad_heli",
    "coronastar", "corona", "coronaringa", "coronacircle",
    "coronahex", "coronareflect", "streek",
    "cloud1", "cloud2", "cloud3",
)
# Drawn with rwBLENDONE/rwBLENDONE (ignoring texture alpha), but stored in
# Tri-Pack III as straight 32-bit BGRA with non-black RGB behind alpha=0.
PREMULTIPLY_OPAQUE_PARTICLES = ("headlight", "cloudhilit")
# Drawn with both additive ONE/ONE (PARTICLE_TREE_LEAVES) and alpha blend
# SRCALPHA/INVSRCALPHA (PARTICLE_DEBRIS); keep alpha intact while blacking RGB
# by alpha so additive passes never show the solid green background.
PREMULTIPLY_ALPHA_PARTICLES = ("gameleaf01_64",)
DEFAULT_FILTER_ADDRESSING = 0x00001102  # LINEAR, WRAP, WRAP


def decode_dxt3_bgra(data, width, height):
    out = bytearray(width * height * 4)
    blocks_x = max(1, (width + 3) // 4)
    blocks_y = max(1, (height + 3) // 4)
    require(len(data) >= blocks_x * blocks_y * 16, "Truncated DXT3 particle texture")
    for by in range(blocks_y):
        for bx in range(blocks_x):
            offset = (by * blocks_x + bx) * 16
            c0, c1, indices = struct.unpack_from("<HHI", data, offset + 8)
            r0, g0, b0 = ((c0 >> 11) & 31) * 255 // 31, ((c0 >> 5) & 63) * 255 // 63, (c0 & 31) * 255 // 31
            r1, g1, b1 = ((c1 >> 11) & 31) * 255 // 31, ((c1 >> 5) & 63) * 255 // 63, (c1 & 31) * 255 // 31
            lut = (
                (b0, g0, r0),
                (b1, g1, r1),
                ((2 * b0 + b1) // 3, (2 * g0 + g1) // 3, (2 * r0 + r1) // 3),
                ((b0 + 2 * b1) // 3, (g0 + 2 * g1) // 3, (r0 + 2 * r1) // 3),
            )
            for py in range(4):
                y = by * 4 + py
                if y >= height:
                    continue
                for px in range(4):
                    x = bx * 4 + px
                    if x >= width:
                        continue
                    slot = py * 4 + px
                    alpha_byte = data[offset + (slot >> 1)]
                    alpha = ((alpha_byte >> 4) if (slot & 1) else (alpha_byte & 0xF)) * 17
                    b, g, r = lut[(indices >> (slot * 2)) & 3]
                    dst = (y * width + x) * 4
                    out[dst:dst + 4] = bytes((b, g, r, alpha))
    return out


def premultiply_particle_texture(part, keep_alpha):
    kind, version, payload = part
    parts = list(chunks(payload))
    raster = one(parts, 1)[2]
    platform, filter_addr = struct.unpack_from("<II", raster, 0)
    require(platform == 8, "Unexpected Tri-Pack particle raster platform")
    rformat, _, width, height, depth, mips, rtype, comp = struct.unpack_from("<IIHHBBBB", raster, 72)
    require(mips == 1 and rtype == 4, "Unexpected Tri-Pack particle raster layout")
    pixel_size = struct.unpack_from("<I", raster, 88)[0]
    raw = raster[92:92 + pixel_size]
    if comp == 0 and depth == 32:
        require(len(raw) == width * height * 4, "Truncated 32-bit Tri-Pack particle texture")
        pixels = bytearray(raw)
    elif comp == 3:
        pixels = decode_dxt3_bgra(raw, width, height)
    else:
        raise ValueError(f"Unsupported Tri-Pack particle raster format {rformat:#x}/{comp}")
    for i in range(0, len(pixels), 4):
        alpha = pixels[i + 3]
        pixels[i] = (pixels[i] * alpha + 127) // 255
        pixels[i + 1] = (pixels[i + 1] * alpha + 127) // 255
        pixels[i + 2] = (pixels[i + 2] * alpha + 127) // 255
        if not keep_alpha:
            pixels[i + 3] = 255
    new_filter = filter_addr or DEFAULT_FILTER_ADDRESSING
    mask = raster[40:72] if keep_alpha else b"\0" * 32
    new_format = 0x0500 if keep_alpha else 0x0600
    header = (struct.pack("<II", platform, new_filter) + raster[8:40] + mask +
              struct.pack("<IIHHBBBBI", new_format, 1 if keep_alpha else 0,
                          width, height, 32, 1, 4, 0, len(pixels)))
    return kind, version, replace(parts, 1, header + bytes(pixels))


def normalize_particle_filter(part):
    kind, version, payload = part
    parts = list(chunks(payload))
    raster = one(parts, 1)[2]
    platform, filter_addr = struct.unpack_from("<II", raster, 0)
    if platform != 8 or filter_addr != 0:
        return part
    raster = struct.pack("<II", platform, DEFAULT_FILTER_ADDRESSING) + raster[8:]
    return kind, version, replace(parts, 1, raster)


def particle_assets(base, texture_pack, config_pack):
    stock_txd = (base / "models/particle.txd").read_bytes()
    _, _, textures = texture_parts(texture_pack)
    _, _, stock_textures = texture_parts(stock_txd)
    for key in STOCK_PARTICLES:
        require(key in stock_textures, f"Missing PC Classic particle texture {key}")
        textures[key] = stock_textures[key]
    for key in PREMULTIPLY_OPAQUE_PARTICLES:
        require(key in textures, f"Missing Tri-Pack particle texture {key}")
        textures[key] = premultiply_particle_texture(textures[key], keep_alpha=False)
    for key in PREMULTIPLY_ALPHA_PARTICLES:
        require(key in textures, f"Missing Tri-Pack particle texture {key}")
        textures[key] = premultiply_particle_texture(textures[key], keep_alpha=True)
    for key in list(textures):
        if key not in STOCK_PARTICLES:
            textures[key] = normalize_particle_filter(textures[key])
    for key, texture in stock_textures.items():
        textures.setdefault(key, texture)

    def rows(text):
        return [row.split() for line in text.splitlines()
                if (row := line.partition(";")[0].strip())]

    stock = rows((base / "data/particle.cfg").read_text(encoding="latin1"))
    pack = rows(config_pack.decode("latin1"))
    # The game indexes particle records by row order.
    require([row[0] for row in stock] == [row[0] for row in pack] and
            all(len(row) == 38 and len(" ".join(row)) < 500 for row in pack),
            "Tri-Pack particle definitions do not match PC Classic")
    cfg = "\n".join(" ".join(row) for row in pack) + "\n;the end\n"
    return make_txd(texture_pack, textures), cfg.encode("latin1")


def merged_vehicle_txd(vehicle, original, mod):
    source = mod[vehicle + ".txd"]
    _, _, textures = texture_parts(source)
    _, _, stock = texture_parts(original.get(vehicle + ".txd", source))
    for key, part in stock.items():
        textures.setdefault(key, part)
    if vehicle == "banshee":
        textures["yakuzahd"] = texture_parts(mod["yakuza.txd"])[2]["yakuzahd"]
    return make_txd(source, textures)


def edit_ide(base, pack, slots):
    pack_rows = {fields[1].lower(): fields for line in pack.splitlines()
                 if len(fields := [field.strip() for field in line.split(",")]) >= 12
                 and fields[0].isdigit()}
    pack_names = {fields[0]: fields[1].lower() for line in pack.splitlines()
                  if len(fields := [field.strip() for field in line.split(",")]) >= 3
                  and fields[0].isdigit() and fields[1].lower().startswith("wheel_")}
    wheel_atoms, replacements = {}, {}
    free_slots = iter(slots)
    for vehicle in VEHICLES:
        if vehicle in BOATS:
            continue
        wheel_id, scale = pack_rows[vehicle][10:12]
        source = pack_names[wheel_id]
        if source not in wheel_atoms:
            slot = next(free_slots, None)
            require(slot is not None, "The PC base has insufficient unused wheel IDs")
            wheel_atoms[source] = slot
        slot = wheel_atoms[source]
        replacements[vehicle] = (str(slot), scale)

    lines = []
    section = ""
    seen = set()
    for line in base.splitlines(keepends=True):
        label = line.strip().lower()
        fields = [field.strip() for field in line.split(",")]
        if label in ("objs", "cars"):
            section = label
        elif label == "end":
            if section == "objs":
                for slot in wheel_atoms.values():
                    lines.append(f"{slot}, triwheel{slot}, generic, 2, 20, 70, 0\n")
            if section == "cars":
                for model, handling in BONUS_HANDLING.items():
                    bonus = pack_rows[model].copy()
                    bonus[4] = handling
                    bonus[10:12] = replacements[model]
                    lines.append(", ".join(bonus) + "\n")
                    seen.add(model)
            section = ""
        elif section == "cars" and len(fields) >= 12 and fields[1].lower() in replacements:
            vehicle = fields[1].lower()
            fields[10:12] = replacements[vehicle]
            line = ", ".join(fields) + "\n"
            seen.add(vehicle)
        lines.append(line)
    require(seen == set(replacements), "Incomplete PC vehicle definitions")
    return "".join(lines), {source: f"triwheel{slot}" for source, slot in wheel_atoms.items()}


def rename_material_textures(geometry, texture_names, prefix):
    parts = list(chunks(geometry))
    materials = []
    for kind, version, material in chunks(one(parts, 8)[2]):
        if kind == 7:
            material_parts = list(chunks(material))
            if any(k == 6 for k, _, _ in material_parts):
                texture = list(chunks(one(material_parts, 6)[2]))
                string_kind, string_version, original = next(p for p in texture if p[0] == 2)
                key = name(original)
                renamed = texture_names.setdefault(key, prefix + key)
                value = (renamed.encode("ascii") + b"\0")
                value += bytes(-len(value) % 4)
                first = texture.index((string_kind, string_version, original))
                texture[first] = (string_kind, string_version, value)
                material = replace(material_parts, 6, b"".join(chunk(*part) for part in texture))
        materials.append(chunk(kind, version, material))
    return replace(parts, 8, b"".join(materials))


def renamed_texture_dictionary(misc, texture_names):
    _, _, available = texture_parts(misc)
    textures = {}
    for key, renamed in texture_names.items():
        require(key in available, f"Missing Tri-Pack texture {key}")
        kind, flags, payload = available[key]
        parts = list(chunks(payload))
        raster = one(parts, 1)[2]
        encoded = renamed.encode("ascii")
        require(len(encoded) < 32, "Texture name exceeds RenderWare limit")
        raster = raster[:8] + encoded.ljust(32, b"\0") + raster[40:]
        textures[renamed] = (kind, flags, replace(parts, 1, raster))
    return make_txd(misc, textures)


def weapon_assets(dff, misc):
    version, parts = root(dff, 16)
    geometry_kind, _, geometries = one(parts, 26)
    texture_names = {}
    geometry_list = b"".join(
        chunk(kind, flags, rename_material_textures(payload, texture_names, "tripweap_") if kind == 15 else payload)
        for kind, flags, payload in chunks(geometries)
    )
    return (chunk(16, version, replace(parts, geometry_kind, geometry_list)),
            renamed_texture_dictionary(misc, texture_names))


def wheel_assets(dff, misc, wheel_names):
    version, parts = root(dff, 16)
    frame_parts = list(chunks(one(parts, 14)[2]))
    geometry_parts = list(chunks(one(parts, 26)[2]))
    geometries = [part for part in geometry_parts if part[0] == 15]
    frame_names = []
    for index, (kind, flags, data) in enumerate(frame_parts[1:], 1):
        require(kind == 3, "Unexpected wheel frame extension")
        plugins = list(chunks(data))
        node_names = [payload for k, _, payload in plugins if k == 0x253F2FE]
        frame_name = name(node_names[0]) if node_names else ""
        # `wheel_lightvan_l0` contains `_l` twice. The final occurrence is the LOD.
        if re.search(r"_l[01]$", frame_name):
            base, lod = frame_name[:-3], frame_name[-1]
        else:
            base, lod = frame_name, ""
        frame_names.append((base, lod))
        if base in wheel_names:
            new = wheel_names[base] + ("_l" + lod if lod else "")
            frame_parts[index] = (kind, flags, replace(plugins, 0x253F2FE, new.encode("ascii") + b"\0"))

    atomics, selected, index_map, texture_names = [], {}, {}, {}
    for kind, flags, data in parts:
        if kind != 20:
            continue
        atomic = list(chunks(data))
        fields = one(atomic, 1)[2]
        frame_id, geometry_id = struct.unpack_from("<II", fields)
        base, lod = frame_names[frame_id]
        if base not in wheel_names:
            continue
        require(lod in ("0", "1") and lod not in selected.setdefault(base, set()), "Invalid wheel LOD")
        selected[base].add(lod)
        if geometry_id not in index_map:
            k, v, geometry = geometries[geometry_id]
            index_map[geometry_id] = (len(index_map), chunk(k, v, rename_material_textures(geometry, texture_names, "tripw_")))
        fields = fields[:4] + struct.pack("<I", index_map[geometry_id][0]) + fields[8:]
        atomics.append(chunk(kind, flags, replace(atomic, 1, fields)))
    require(selected == {key: {"0", "1"} for key in wheel_names}, "Missing requested wheel LODs")

    count, header_version, header = one(parts, 1)
    output = chunk(count, header_version, struct.pack("<I", len(atomics)) + header[4:])
    output += chunk(14, one(parts, 14)[1], b"".join(chunk(*p) for p in frame_parts))
    geometry_header = chunk(1, one(geometry_parts, 1)[1], struct.pack("<I", len(index_map)))
    output += chunk(26, one(parts, 26)[1], geometry_header + b"".join(part for _, part in index_map.values()))
    output += b"".join(atomics) + chunk(*one(parts, 3))

    return chunk(16, version, output), renamed_texture_dictionary(misc, texture_names)


# Only the indexed rim and hub components rotate. The steering column and
# stalks occupy nearby, separate components in the same source atomic.
STEERING_WHEELS = {
    "kuruma": ("onepiece", (-.426, .384, .021), .23, (146, 146, 200)),
    "blista": ("onepiece", (-.460, .803, .121), .25, (146, 146, 200)),
    "infernus": ("onepiece", (-.453, .433, .147), .18, (582,)),
    "banshee": ("chassis_hi", (-.359, -.142, .235), .18, (600,)),
    "taxi": ("onepiece", (-.428, .285, .151), .23, (146, 146, 200)),
    "police": ("onepiece", (-.428, .285, .151), .23, (146, 146, 200)),
    "sentinel": ("onepiece", (-.426, .320, .104), .23, (146, 146, 200)),
    # The Patriot also has a 16-face cabin component inside the rim's bounds.
    "patriot": ("onepiece", (-.682, .399, .081), .23, (16, 16, 16, 200), {16: .14}),
    "cheetah": ("onepiece", (-.513, .392, .169), .17, (582,)),
    "stinger": ("onepiece", (-.427, .034, .182), .18, (600,)),
    "manana": ("onepiece", (-.432, .264, .251), .23, (146, 146, 200)),
    # The tilted Cabbie wheel has two rim sections and four spoke sections.
    "cabbie": ("onepiece", (-.486, .648, .074), .25, (16, 16, 16, 16, 216, 216), {16: .14}, .135),
    "bobcat": ("onepiece", (-.428, .329, .106), .23, (146, 146, 200)),
    "fbicar": ("onepiece", (-.426, .384, .021), .23, (146, 146, 200)),
    "landstal": ("onepiece", (-.473, .446, .023), .25, (146, 146, 200)),
    "mafia": ("onepiece", (-.426, .320, .104), .23, (146, 146, 200)),
    # Moonbeam's small spoke trim panels and column cap have matching face counts.
    # The spoke components all reach in front of the column cap's tilted plane.
    "moonbeam": ("onepiece", (-.462, .933, .209), .22,
                 (2,) * 24 + (4,) * 8 + (10, 10, 10, 10, 44, 44, 44, 44, 60, 64, 76, 76, 76, 76),
                 None, .075, (-.1763, .039)),
    "rumpo": ("onepiece", (-.483, 1.202, .143), .23, (146, 146, 200)),
    "stretch": ("onepiece", (-.427, 1.400, .075), .22, (146, 146, 200)),
    "yakuza": ("onepiece", (-.427, .034, .182), .18, (600,)),
    "idaho": ("onepiece", (-.423, .374, -.031), .24, (2, 2, 2, 2, 2, 6, 6, 6, 6, 236)),
    "peren": ("onepiece", (-.387, .389, .242), .24,
              (2,) * 15 + (14, 14, 14, 16, 16, 16, 19, 43, 348), None, .13),
    "pony": ("onepiece", (-.483, 1.275, .190), .23, (146, 146, 200)),
    "mrwhoop": ("onepiece", (-.468, 1.592, .273), .22, (146, 146, 200), None, .095),
    "stallion": ("onepiece", (-.443, .053, .027), .24, (2, 2, 2, 2, 2, 6, 6, 6, 6, 236)),
    "diablos": ("onepiece", (-.443, .053, .027), .24, (2, 2, 2, 2, 2, 6, 6, 6, 6, 236)),
    "esperant": ("onepiece", (-.450, .158, .021), .24, (2, 2, 2, 2, 2, 6, 6, 6, 6, 236)),
    "yardie": ("onepiece", (-.468, .218, .006), .245, (2, 2, 2, 2, 2, 6, 6, 6, 6, 236)),
    "mule": ("onepiece", (-.496, 1.379, .462), .23, (146, 146, 200), None, .082),
    "securica": ("onepiece", (-.536, 1.107, .405), .265, (146, 146, 200)),
    "ambulan": ("onepiece", (-.4474, 1.3616, .3595), .22, (146, 146, 200), None, .082),
    "enforcer": ("onepiece", (-.4312, 1.2587, .7134), .25, (146, 146, 200), None, .11),
    "borgnine": ("onepiece", (-.486, .648, .074), .25, (16, 16, 16, 16, 216, 216), {16: .14}, .135),
    "toyz": ("onepiece", (-.483, 1.275, .190), .23, (146, 146, 200)),
    "bellyup": ("onepiece", (-.496, 1.379, .462), .23, (146, 146, 200), None, .082),
    "mrwongs": ("onepiece", (-.496, 1.379, .462), .23, (146, 146, 200), None, .082),
    "hoods": ("onepiece", (-.5363, 1.3366, .1582), .245, (146, 146, 200), None, .082),
    "columb": ("onepiece", (-.5058, .8178, .2216), .265,
               (1, 1, 1, 1, 2, 2, 10, 28, 44, 56) + (100,) * 8 + (168, 230, 239, 239, 606, 637, 637), None, .060),
    "linerun": ("onepiece", (-.4933, 1.7873, .7101), .26, (16, 16, 216), {16: .14}, .102),
    "firetruk": ("onepiece", (-.5948, 3.3728, .4068), .27, (146, 146, 200), None, .116),
    "trash": ("onepiece", (-.5278, 3.0704, .3535), .25, (146, 146, 200), None, .11),
    "barracks": ("onepeice", (-.544, 1.5157, .8382), .30, (16, 16, 216), {16: .14}, .162),
    "flatbed": ("onepeice", (-.544, 1.5157, .8382), .30, (16, 16, 216), {16: .14}, .162),
    "yankee": ("onepiece", (-.4447, 1.5666, .523), .245, (146, 146, 200), None, .087),
    "corpse": ("onepiece", (-.432, .264, .251), .23, (146, 146, 200)),
    "panlant": ("onepiece", (-.483, 1.275, .190), .23, (146, 146, 200)),
    "bfinject": ("onepiece", (-.4419, .1305, .3521), .245, (16, 16, 216), {16: .14}, .098),
    "bus": ("leftside", (-.5317, 2.958, .3087), .25, (16, 16, 216), {16: .14}, .137),
    "coach": ("rhanddrive", (-.7208, 5.1433, .5794), .185,
              (2,) * 24 + (4,) * 8 + (10,) * 4 + (44,) * 4 + (60, 64) + (76,) * 4,
              None, .120, (-.8, .043)),
    "hermes": ("onepiece", (-.5419, .0433, .2624), .25, (6, 6, 16, 16, 16, 16, 216, 216), {16: .14}, .130),
    "cuban": ("onepiece", (-.5419, .0433, .2624), .25, (6, 6, 16, 16, 16, 16, 216, 216), {16: .14}, .130),
    "ztype": ("onepiece", (-.2992, -.0872, .0968), .212, (2, 2, 2, 2, 2, 6, 6, 6, 6, 236)),
    "sabretur": ("onepiece", (-.5316, .0098, .1246), .205, (8,) * 18 + (24, 64), None, .093, None, True),
    "deluxo": ("onepiece", (-.437, .116, .111), .245, (64, 122, 198, 278), None, .132, None, True),
}


def steering_component(triangles, points, radius, expected, height_limits, depth, front_plane, uv=None):
    parent = list(range(len(points)))

    def find(vertex):
        while parent[vertex] != vertex:
            parent[vertex] = parent[parent[vertex]]
            vertex = parent[vertex]
        return vertex

    for b, a, _, c in triangles:
        parent[find(b)] = find(a)
        parent[find(c)] = find(a)
    if uv is not None:
        # These wheels split their indexed rims and spokes along UV seams.
        shared = {}
        for i, (point, texcoord) in enumerate(zip(points, uv)):
            key = tuple(round(v, 4) for v in (*point, *texcoord))
            parent[find(i)] = find(shared.setdefault(key, i))
    components = {}
    for b, a, _, c in triangles:
        component = find(a)
        vertices, count = components.setdefault(component, (set(), 0))
        vertices.update((a, b, c))
        components[component] = (vertices, count + 1)

    chosen = set()
    counts = []
    for vertices, count in components.values():
        if count not in expected:
            continue
        height = height_limits.get(count, radius)
        if not all(abs(points[i][0]) <= radius and abs(points[i][1]) <= depth and
                   abs(points[i][2]) <= height for i in vertices):
            continue
        if front_plane is not None:
            slope, limit = front_plane
            if not any(points[i][1] + slope * points[i][2] <= limit for i in vertices):
                continue
        chosen.update(vertices)
        counts.append(count)
    require(tuple(sorted(counts)) == expected, "Steering rim and hub components did not match the audited mesh")
    return chosen


def split_steering_geometry(geometry, pivot, radius, expected, height_limits=None, depth=.075,
                            front_plane=None, weld_uv=False, *, scale=1):
    parts = list(chunks(geometry))
    _, version, raw = one(parts, 1)
    flags, face_count, vertex_count, morph_count = struct.unpack_from("<4I", raw)
    require(version == 0x0800FFFF and flags in (0x10034, 0x10074) and morph_count == 1,
            "Unexpected steering geometry format")
    # RW 3.2 geometry uses a 12-byte surface record, one UV set and a single
    # vertex/normal morph target. The four 16-bit face fields store b,a,slot,c.
    uv_start = 28
    faces_start = uv_start + vertex_count * 8
    morph_start = faces_start + face_count * 8
    vertices_start = morph_start + 24
    normals_start = vertices_start + vertex_count * 12
    require(len(raw) == normals_start + vertex_count * 12 and
            struct.unpack_from("<II", raw, morph_start + 16) == (1, 1), "Invalid steering morph target")
    points = [tuple((coord - origin) * scale for coord, origin in zip(vertex, pivot))
              for vertex in struct.iter_unpack("<3f", raw[vertices_start:normals_start])]
    triangles = list(struct.iter_unpack("<4H", raw[faces_start:morph_start]))
    uv = struct.iter_unpack("<2f", raw[uv_start:faces_start]) if weld_uv else None
    moving = steering_component(triangles, points, radius, expected, height_limits or {}, depth, front_plane, uv)
    indices = sorted(moving)
    remap = {vertex: i for i, vertex in enumerate(indices)}

    def is_moving(a, b, c):
        selected = (a in moving, b in moving, c in moving)
        require(all(selected) or not any(selected), "A bin-mesh face joins the steering wheel to the cabin")
        return selected[0]

    body_faces = bytearray()
    wheel_faces = bytearray()
    for b, a, slot, c in triangles:
        if is_moving(a, b, c):
            wheel_faces += struct.pack("<4H", remap[b], remap[a], slot, remap[c])
        else:
            body_faces += struct.pack("<4H", b, a, slot, c)

    extensions = list(chunks(one(parts, 3)[2]))
    require(len(extensions) == 1, "Unexpected steering geometry extension")
    _, bin_version, batches = one(extensions, 0x50E)
    primitive, batch_count, index_count = HEADER.unpack_from(batches)
    require(primitive == 0 and index_count == face_count * 3, "Expected indexed triangle lists")
    body_batches, wheel_batches = [], []
    position = 12
    for _ in range(batch_count):
        count, slot = struct.unpack_from("<II", batches, position)
        start = position + 8
        position = start + count * 4
        stationary, rotating = bytearray(), bytearray()
        for a, b, c in struct.iter_unpack("<3I", batches[start:position]):
            if is_moving(a, b, c):
                rotating += struct.pack("<3I", remap[a], remap[b], remap[c])
            else:
                stationary += struct.pack("<3I", a, b, c)
        if stationary:
            body_batches.append((slot, stationary))
        if rotating:
            wheel_batches.append((slot, rotating))
    require(position == len(batches) and sum(len(batch) for _, batch in wheel_batches) == sum(expected) * 12,
            "Steering faces did not match the rendered triangle batches")

    def make_geometry(payload, batches):
        bin_mesh = HEADER.pack(0, len(batches), sum(len(batch) // 4 for _, batch in batches))
        bin_mesh += b"".join(struct.pack("<II", len(batch) // 4, slot) + batch for slot, batch in batches)
        return replace(list(chunks(replace(parts, 1, payload))), 3, chunk(0x50E, bin_version, bin_mesh))

    body = struct.pack("<4I", flags, len(body_faces) // 8, vertex_count, 1)
    body += raw[16:faces_start] + body_faces + raw[morph_start:]
    local = [points[i] for i in indices]
    sphere = max(math.hypot(*vertex) for vertex in local)
    wheel = struct.pack("<4I", flags, len(wheel_faces) // 8, len(indices), 1) + raw[16:uv_start]
    wheel += b"".join(raw[uv_start + 8*i:uv_start + 8*(i+1)] for i in indices) + wheel_faces
    wheel += struct.pack("<4f2I", 0, 0, 0, sphere, 1, 1)
    wheel += b"".join(struct.pack("<3f", *vertex) for vertex in local)
    wheel += b"".join(raw[normals_start + 12*i:normals_start + 12*(i+1)] for i in indices)
    return make_geometry(body, body_batches), make_geometry(wheel, wheel_batches)


def animated_steering_wheel(dff, vehicle):
    owner, centre, radius, count, *limits = STEERING_WHEELS[vehicle]
    version, clump = root(dff, 16)
    _, frame_version, frame_data = one(clump, 14)
    frames = list(chunks(frame_data))
    _, frame_header_version, frame_header = frames[0]
    frame_count, = struct.unpack_from("<I", frame_header)
    names = [name(one(list(chunks(extension)), 0x253F2FE)[2]) for _, _, extension in frames[1:]]
    require(len(names) == frame_count and "swheel_hi" not in names, "Unexpected source vehicle hierarchy")
    owner_frame = names.index(owner)
    matrix = struct.unpack_from("<12fiI", frame_header, 4 + owner_frame * 56)
    parent_frame = matrix[12]
    identity = (1, 0, 0, 0, 1, 0, 0, 0, 1)
    chassis = struct.unpack_from("<12fiI", frame_header, 4 + parent_frame * 56)
    scale = matrix[0]
    require(scale > 0 and matrix[:9] == (scale, 0, 0, 0, scale, 0, 0, 0, scale) and
            chassis[:12] == identity + (0, 0, 0) and chassis[12] == 0,
            "Unexpected steering owner transform")
    pivot = tuple((centre[i] - matrix[9+i]) / scale for i in range(3))
    wheel_frame = struct.pack("<12fiI", *identity, *centre, 0, 3)
    node_version = one(list(chunks(frames[owner_frame + 1][2])), 0x253F2FE)[1]
    frames[0] = (1, frame_header_version, struct.pack("<I", frame_count + 1) + frame_header[4:] + wheel_frame)
    frames.append((3, frames[-1][1], chunk(0x253F2FE, node_version, b"swheel_hi\0")))

    _, geometry_version, geometry_data = one(clump, 26)
    geometries = list(chunks(geometry_data))
    geometry_count, = struct.unpack("<I", geometries[0][2])
    atomics = [part for part in clump if part[0] == 20]
    source = [part for part in atomics if struct.unpack_from("<I", one(list(chunks(part[2])), 1)[2])[0] == owner_frame]
    require(len(source) == 1, "Missing unique steering owner atomic")
    _, atomic_version, atomic_data = source[0]
    atomic_parts = list(chunks(atomic_data))
    fields = one(atomic_parts, 1)[2]
    _, geometry_id = struct.unpack_from("<II", fields)
    kind, geo_version, geo = geometries[geometry_id + 1]
    body, wheel = split_steering_geometry(geo, pivot, radius, count, *limits, scale=scale)
    geometries[geometry_id + 1] = (kind, geo_version, body)
    geometries.append((kind, geo_version, wheel))
    geometries[0] = (1, geometries[0][1], struct.pack("<I", geometry_count + 1))

    _, header_version, header = one(clump, 1)
    require(struct.unpack_from("<I", header)[0] == len(atomics), "Invalid vehicle atomic count")
    output = chunk(1, header_version, struct.pack("<I", len(atomics) + 1) + header[4:])
    output += chunk(14, frame_version, b"".join(chunk(*part) for part in frames))
    output += chunk(26, geometry_version, b"".join(chunk(*part) for part in geometries))
    output += b"".join(chunk(*part) for part in atomics)
    output += chunk(20, atomic_version, replace(atomic_parts, 1, struct.pack("<II", frame_count, geometry_count) + fields[8:]))
    return chunk(16, version, output + chunk(*one(clump, 3)))


def write_archive(package, stem, assets, beta_police=None):
    directory = bytearray()
    with (package / f"models/{stem}.img").open("wb") as stream:
        for key, data in assets.items():
            sectors = (len(data) + SECTOR - 1) // SECTOR
            directory += DIR.pack(stream.tell() // SECTOR, sectors, key.encode("ascii"))
            stream.write(data)
            stream.write(bytes(sectors * SECTOR - len(data)))
        (package / f"models/{stem}.dir").write_bytes(directory)
        if beta_police is None:
            return
        offset = stream.tell() // SECTOR
        sectors = (len(beta_police) + SECTOR - 1) // SECTOR
        stream.write(beta_police)
        stream.write(bytes(sectors * SECTOR - len(beta_police)))
    beta = bytearray(directory)
    police = list(assets).index("police.dff") * DIR.size
    DIR.pack_into(beta, police, offset, sectors, b"police.dff")
    (package / "models/tripack-beta.dir").write_bytes(beta)


def collision_models(data, wanted=None, allow_replacements=False):
    position = 0
    output = {}
    while position < len(data):
        magic, size = struct.unpack_from("<4sI", data, position)
        end = position + 8 + size
        require(magic == b"COLL" and size >= 24 and end <= len(data), "Invalid vehicle collision record")
        model = name(data[position + 8:position + 32]).strip()
        if wanted is None or model in wanted:
            require(allow_replacements or model not in output, "Duplicate vehicle collision record")
            output[model] = data[position:end]
        position = end
    return output


def merge_collisions(stock, mod, full=False):
    models = collision_models(stock)
    wanted = BOATS | BONUS_HANDLING.keys()
    # The original file loads the second Enforcer record last.
    added = collision_models(mod, models.keys() | wanted if full else wanted, allow_replacements=full)
    require(wanted <= added.keys(), "Missing Tri-Pack vehicle collision record")
    models.update(added)
    return b"".join(models.values())


def merge_colors(stock, mod):
    def clean(line):
        return line.partition("#")[0].strip()

    palette = []
    in_palette = False
    for line in stock.splitlines():
        row = clean(line)
        if row == "col":
            in_palette = True
        elif row == "end" and in_palette:
            break
        elif row and in_palette:
            palette.append(row)
    require(palette, "Missing PC vehicle color palette")
    colors = {}
    for line in mod.splitlines():
        model, _, tail = clean(line).partition(",")
        if model not in BONUS_HANDLING:
            continue
        values = [int(value.strip()) for value in tail.split(",")]
        pairs = [(a, b) for a, b in zip(values[::2], values[1::2]) if max(a, b) < len(palette)]
        require(pairs, f"Missing compatible colors for {model}")
        colors[model] = model + ", " + ", ".join(f"{a},{b}" for a, b in pairs)
    require(colors.keys() == BONUS_HANDLING.keys(), "Missing bonus vehicle colors")
    head, match, rest = stock.partition("\ncar\n")
    require(match, "Missing PC car color list")
    return head + match + "\n".join(colors.values()) + "\n" + rest


def pack_handling(stock, mod):
    def rows(text):
        return [line.split(";", 1)[0].split() for line in text.splitlines()
                if line.split(";", 1)[0].strip()]

    original = rows(stock)
    tuned = rows(mod)
    require([row[0] for row in tuned] == [row[0] for row in original] and
            all(len(row) == 32 and len(" ".join(row)) < 201 for row in tuned),
            "Tri-Pack handling rows do not match PC Classic")
    return "\n".join(" ".join(row) for row in tuned) + "\n;the end\n"


def pack_colors(mod, police_blue):
    lines = []
    section = ""
    count = 0
    for line in mod.splitlines():
        row = line.partition("#")[0].strip().rstrip(",")
        if not row:
            continue
        if row in ("col", "car", "end"):
            section = row
        elif section == "col":
            values = [int(value) for value in row.split(",")]
            require(len(values) == 3 and all(0 <= v <= 255 for v in values), "Invalid Tri-Pack paint")
            count += 1
        elif section == "car":
            model, *fields = (field.strip() for field in row.split(","))
            colors = [int(field) for field in fields]
            require(colors and len(colors) % 2 == 0 and all(0 <= v < count <= 256 for v in colors),
                    f"Invalid Tri-Pack paint combinations for {model}")
            if model == "police":
                colors = [2 if police_blue else 0, 1]
            # GTA III's vehicle info stores eight pairs.
            row = model + ", " + ",".join(map(str, colors[:16]))
        lines.append(row)
    return "\n".join(lines) + "\n"


def write_liveries(stage, assets):
    files = []
    for model, (target, choices) in LIVERIES.items():
        key = model + ".txd"
        source = assets[key]
        textures = texture_parts(source)[2]
        base = {name: texture for name, texture in textures.items() if name not in choices}
        require(target in base, "Missing base livery texture")
        for index, choice in enumerate(choices, 1):
            alt = renamed_texture_dictionary(source, {choice: target})
            base[target] = texture_parts(alt)[2][target]
            stem = f"tripack-{model}-{index}"
            write_archive(stage, stem, {key: make_txd(source, base)})
            files.extend((f"models/{stem}.img", f"models/{stem}.dir"))
    return files


def prepare(archive, data, seven_zip, output=None):
    require((data / ".libertyvr-pcvr-data").is_file(), "Use a prepared local Windows PCVR data root")
    base = data / "variants/pc"
    require((base / "VARIANT_INFO.txt").read_text().splitlines()[0] == "LCVR_VARIANT_PC_1", "PC Classic is required")
    require(digest(archive) == ARCHIVE_HASH, "Archive is not the audited Tri-Pack III v1.0 release")
    keys = {vehicle + ext for vehicle in VEHICLES for ext in (".dff", ".txd")}
    base_index = (base / "models/gta3.dir").read_bytes()
    with (base / "models/gta3.img").open("rb") as stream:
        original = archive_subset(base_index, stream, {vehicle + ".txd" for vehicle in VEHICLES
                                                       if vehicle not in BONUS_HANDLING})
    used_ids = set()
    for ide in (base / "data").rglob("*.ide"):
        used_ids.update(map(int, re.findall(r"(?m)^[ \t]*(\d+)\s*,", ide.read_text(encoding="latin1"))))
    require(not used_ids.intersection({151, 152, 153, 156, 157}), "Bonus vehicle IDs already in use")
    # IDs 185–199 include cutscene objects and hardcoded debris/body parts, and
    # 5480–5499 overlap Upstate Liberty's Ghost Town LOD models. IDs 3440–3459
    # are unused in both PC Classic and Upstate Liberty.
    slots = [slot for slot in (*range(167, 185), *range(3440, 3460)) if slot not in used_ids]

    def extract(member, output=subprocess.PIPE):
        archive_member = (PREFIX + member).replace("\\", os.sep)
        return subprocess.run([seven_zip, "x", "-so", str(archive), archive_member],
                              stdout=output, stderr=subprocess.PIPE, check=True).stdout

    with tempfile.TemporaryFile() as stream:
        extract("models\\gta3.img", stream)
        mod = archive_subset(extract("models\\gta3.dir"), stream,
                             keys | RADAR_TILES | set(CLAUDE_ASSETS) | {"policeoriginal.dff"})
    radar = {key: mod.pop(key) for key in sorted(RADAR_TILES)}
    claude = {key: mod.pop(key) for key in CLAUDE_ASSETS}
    for key, tile in radar.items():
        require(key[:-4] in texture_parts(tile)[2], f"Missing map texture in {key}")
    hud = extract("models\\hud.txd")
    fonts = font_assets(extract("models\\fonts.txd"))
    particles, particle_config = particle_assets(base, extract("models\\particle.txd"),
                                                  extract("data\\particle.cfg"))
    _, _, hud_textures = texture_parts(hud)
    _, _, stock_hud_textures = texture_parts((base / "models/hud.txd").read_bytes())
    for key, texture in stock_hud_textures.items():
        hud_textures.setdefault(key, texture)
    ide, wheel_names = edit_ide((base / "data/default.ide").read_text(encoding="latin1"),
                                extract("data\\default.ide").decode("latin1"), slots)
    misc = extract("models\\MISC.TXD")
    wheels, textures = wheel_assets(extract("models\\Generic\\wheels.dff"), misc, wheel_names)
    weapons, weapon_textures = weapon_assets(extract("models\\Generic\\weapons.dff"), misc)
    dat = (base / "data/default.dat").read_text(encoding="latin1")
    marker = re.compile(r"(?im)^MODELFILE\s+MODELS[\\/]GENERIC[\\/]WHEELS\.DFF[ \t]*$")
    dat, count = marker.subn(lambda match: match[0] + "\nMODELFILE MODELS\\GENERIC\\TRIWHEELS.DFF", dat)
    require(count == 1, "Could not locate the PC shared wheel loader")
    assets = {}
    for vehicle in VEHICLES:
        model = mod[vehicle + ".dff"]
        assets[vehicle + ".dff"] = (model if vehicle in NATIVE_CONTROL_VEHICLES
                                    else animated_steering_wheel(model, vehicle))
        assets[vehicle + ".txd"] = merged_vehicle_txd(vehicle, original, mod)
    beta_police = assets["police.dff"]
    assets["police.dff"] = animated_steering_wheel(mod["policeoriginal.dff"], "police")
    stock_collisions = (base / "models/coll/vehicles.col").read_bytes()
    mod_collisions = extract("models\\Coll\\vehicles.col")
    collisions = merge_collisions(stock_collisions, mod_collisions)
    mod_colors = extract("data\\carcols.dat").decode("latin1")
    colors = merge_colors((base / "data/carcols.dat").read_text(encoding="latin1"), mod_colors)
    handling = pack_handling((base / "data/handling.cfg").read_text(encoding="latin1"),
                             extract("data\\handling.cfg").decode("latin1"))
    beta_colors, police_rows = re.subn(r"(?m)^police,.*$", "police, 2,1", colors)
    require(police_rows == 1, "Missing PC Classic Police color row")

    target = output or data / "mods/tri-pack-iii"
    parent = target.parent
    parent.mkdir(exist_ok=True)
    require(not target.exists(), "A Tri-Pack package already exists in that data root")
    with tempfile.TemporaryDirectory(prefix=".tri-pack-", dir=parent) as temp:
        stage = Path(temp) / "payload"
        (stage / "data").mkdir(parents=True)
        (stage / "models/generic").mkdir(parents=True)
        (stage / "models/coll").mkdir()
        (stage / "data/default.dat").write_bytes(dat.encode("latin1"))
        (stage / "data/default.ide").write_bytes(ide.encode("latin1"))
        (stage / "models/generic/triwheels.dff").write_bytes(wheels)
        (stage / "models/generic/triwheels.txd").write_bytes(textures)
        (stage / "models/coll/vehicles.col").write_bytes(collisions)
        (stage / "data/carcols.dat").write_bytes(colors.encode("latin1"))
        (stage / "data/carcols-beta.dat").write_bytes(beta_colors.encode("latin1"))
        write_archive(stage, "tripack", assets, beta_police)
        write_archive(stage, "tripack-radar", radar)
        write_archive(stage, "tripack-claude", claude)
        (stage / "models/hud.txd").write_bytes(make_txd(hud, hud_textures))
        (stage / "models/generic/weapons.dff").write_bytes(weapons)
        (stage / "models/generic/weapons.txd").write_bytes(weapon_textures)
        tuned_files = {
            "data/handling-tripack.cfg": handling.encode("latin1"),
            "data/carcols-tripack.dat": pack_colors(mod_colors, False).encode("latin1"),
            "data/carcols-tripack-beta.dat": pack_colors(mod_colors, True).encode("latin1"),
            "models/coll/vehicles-tripack.col": merge_collisions(stock_collisions, mod_collisions, full=True),
        }
        for relative, payload in tuned_files.items():
            (stage / relative).write_bytes(payload)
        liveries = write_liveries(stage, assets)
        (stage / "models/fonts.txd").write_bytes(fonts)
        (stage / "models/particle.txd").write_bytes(particles)
        (stage / "data/particle.cfg").write_bytes(particle_config)
        files = [base / p for p in ("data/default.dat", "data/default.ide", "models/gta3.dir")]
        files += [stage / p for p in ("models/tripack.img", "models/tripack.dir", "data/default.dat",
                                      "data/default.ide", "models/generic/triwheels.dff", "models/generic/triwheels.txd")]
        files += [stage / p for p in ("models/tripack-beta.dir", "data/carcols-beta.dat",
                                      "models/coll/vehicles.col", "data/carcols.dat")]
        files += [stage / p for p in ("models/hud.txd", "models/tripack-radar.img", "models/tripack-radar.dir")]
        files += [stage / p for p in ("models/generic/weapons.dff", "models/generic/weapons.txd")]
        files += [stage / p for p in (*tuned_files, *liveries)]
        files += [stage / p for p in ("models/fonts.txd", "models/particle.txd", "data/particle.cfg")]
        files += [stage / p for p in ("models/tripack-claude.img", "models/tripack-claude.dir")]
        (stage / "inventory.txt").write_text("\n".join(["LCVR_TRI_PACK_PC_16", *map(digest, files)]) + "\n", encoding="ascii")
        stage.rename(target)
    print("Prepared PC Classic Tri-Pack III: " + ", ".join(VEHICLES))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--archive", required=True, type=Path)
    parser.add_argument("--data", required=True, type=Path)
    parser.add_argument("--seven-zip", default="7z")
    parser.add_argument("--output", type=Path, help="Write a new package at this path")
    args = parser.parse_args()
    prepare(args.archive, args.data, args.seven_zip, args.output)
