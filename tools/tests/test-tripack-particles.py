#!/usr/bin/env python3
"""Verify Tri-Pack III particle.txd additive transparency and stock fallbacks."""

import importlib.util
import struct
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "prepare_tripack_pc", ROOT / "tools/modelsets/prepare-tripack-pc.py"
)
MOD = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MOD)


def make_native_texture(tex_name, mask_name, filter_addr, rformat, has_alpha,
                        width, height, depth, comp, raw_pixels):
    raster = (
        struct.pack("<II", 8, filter_addr)
        + tex_name.encode("ascii").ljust(32, b"\0")
        + mask_name.encode("ascii").ljust(32, b"\0")
        + struct.pack("<IIHHBBBBI", rformat, has_alpha, width, height, depth, 1, 4, comp, len(raw_pixels))
        + raw_pixels
    )
    payload = MOD.chunk(1, 0x0800FFFF, raster) + MOD.chunk(3, 0x0800FFFF, b"")
    return (21, 0x0800FFFF, payload)


def make_txd(entries):
    body = (
        MOD.chunk(1, 0x0800FFFF, struct.pack("<HH", len(entries), 1))
        + b"".join(MOD.chunk(*entry) for entry in entries)
        + MOD.chunk(3, 0x0800FFFF, b"")
    )
    return MOD.chunk(22, 0x0800FFFF, body)


def make_dxt3_block(color_565, alphas_16):
    alpha_bytes = bytearray(8)
    for i in range(8):
        lo = round(alphas_16[i * 2] / 17) & 0xF
        hi = round(alphas_16[i * 2 + 1] / 17) & 0xF
        alpha_bytes[i] = lo | (hi << 4)
    return bytes(alpha_bytes) + struct.pack("<HHI", color_565, color_565, 0)


def read_raster(part):
    raster = MOD.one(list(MOD.chunks(part[2])), 1)[2]
    platform, filter_addr = struct.unpack_from("<II", raster, 0)
    mask = MOD.name(raster[40:72])
    rformat, has_alpha, width, height, depth, mips, rtype, comp, size = struct.unpack_from(
        "<IIHHBBBBI", raster, 72
    )
    return platform, filter_addr, mask, rformat, has_alpha, width, height, depth, mips, rtype, comp, raster[92:92 + size]


def main():
    # Minimal 2x2 RGBA32 pixel patterns (BGRA layout)
    stock_entries = []
    pack_entries = []
    for key in MOD.STOCK_PARTICLES:
        # Stock: distinct dark-gray 2x2 C888
        stock_px = bytes([10, 20, 30, 255] * 4)
        stock_entries.append(make_native_texture(key, "", 0x1102, 0x0600, 0, 2, 2, 32, 0, stock_px))
        # Broken pack: solid white with alpha=0 DXT3 (mirrors Tri-Pack shad_exp)
        bad_block = make_dxt3_block(0xF79E, [0] * 16)
        pack_entries.append(make_native_texture(key, key + "a", 0, 0x0300, 1, 4, 4, 16, 3, bad_block))

    # Straight RGBA32 headlight & cloudhilit with bright RGB behind alpha=0 and semi-transparent center
    straight_bgra = bytes([
        100, 150, 200, 0,    # transparent pixel with non-zero RGB
        200, 100, 50, 128,   # half-transparent pixel
        255, 255, 255, 255,  # fully opaque pixel
        80, 90, 100, 0,      # transparent pixel with non-zero RGB
    ])
    for key in MOD.PREMULTIPLY_OPAQUE_PARTICLES:
        stock_entries.append(make_native_texture(key, "", 0x1102, 0x0600, 0, 2, 2, 32, 0, bytes([0, 0, 0, 255] * 4)))
        pack_entries.append(make_native_texture(key, key + "a", 0, 0x0500, 1, 2, 2, 32, 0, straight_bgra))

    # DXT3 gameleaf01_64 with green RGB behind alpha=0 and opaque leaf center
    green_565 = (10 << 11) | (32 << 5) | 10  # approx R=82, G=129, B=82
    leaf_alphas = [0, 0, 0, 0, 0, 255, 255, 0, 0, 255, 136, 0, 0, 0, 0, 0]
    leaf_block = make_dxt3_block(green_565, leaf_alphas)
    stock_entries.append(make_native_texture("gameleaf01_64", "gameleaf01_64m", 0x1102, 0x0500, 1, 4, 4, 32, 0, bytes([0] * 64)))
    pack_entries.append(make_native_texture("gameleaf01_64", "gameleaf01_64a", 0, 0x0300, 1, 4, 4, 16, 3, leaf_block))

    # Unmodified HD texture with zero filter_addr
    pack_entries.append(make_native_texture("flame1", "", 0, 0x0200, 0, 4, 4, 16, 1, bytes(8)))

    cfg_row = "TEST " + " ".join(["0"] * 37) + "\n"
    with tempfile.TemporaryDirectory() as tmp:
        base = Path(tmp)
        (base / "models").mkdir()
        (base / "data").mkdir()
        (base / "models/particle.txd").write_bytes(make_txd(stock_entries))
        (base / "data/particle.cfg").write_text(cfg_row, encoding="latin1")
        out_txd, _ = MOD.particle_assets(base, make_txd(pack_entries), cfg_row.encode("latin1"))

    _, _, textures = MOD.texture_parts(out_txd)

    # 1. All STOCK_PARTICLES come from PC Classic, not broken Tri-Pack entries
    for key in MOD.STOCK_PARTICLES:
        _, filt, mask, rfmt, has_alpha, w, h, depth, _, _, comp, raw = read_raster(textures[key])
        assert (w, h, depth, comp, has_alpha, filt, mask) == (2, 2, 32, 0, 0, 0x1102, ""), f"{key} not restored from stock"
        assert raw[:4] == bytes([10, 20, 30, 255]), f"{key} pixel mismatch"

    # 2. PREMULTIPLY_OPAQUE_PARTICLES are premultiplied into C888 with A=255 and blank mask
    for key in MOD.PREMULTIPLY_OPAQUE_PARTICLES:
        _, filt, mask, rfmt, has_alpha, w, h, depth, _, _, comp, raw = read_raster(textures[key])
        assert (rfmt, has_alpha, depth, comp, filt, mask) == (0x0600, 0, 32, 0, 0x1102, ""), f"{key} header mismatch"
        assert list(raw[0:4]) == [0, 0, 0, 255], f"{key} transparent corner not zeroed: {list(raw[0:4])}"
        assert list(raw[4:8]) == [100, 50, 25, 255], f"{key} half-alpha premult mismatch: {list(raw[4:8])}"
        assert list(raw[8:12]) == [255, 255, 255, 255], f"{key} opaque pixel changed"
        assert list(raw[12:16]) == [0, 0, 0, 255], f"{key} transparent corner 2 not zeroed"

    # 3. gameleaf01_64 is decoded to C8888, RGB premultiplied by alpha, alpha preserved
    _, filt, mask, rfmt, has_alpha, w, h, depth, _, _, comp, raw = read_raster(textures["gameleaf01_64"])
    assert (rfmt, has_alpha, w, h, depth, comp, filt, mask) == (0x0500, 1, 4, 4, 32, 0, 0x1102, "gameleaf01_64a")
    assert list(raw[0:4]) == [0, 0, 0, 0], f"leaf corner not transparent black: {list(raw[0:4])}"
    center = list(raw[(1 * 4 + 1) * 4:(1 * 4 + 1) * 4 + 4])
    assert center[3] == 255 and center[1] > 120, f"leaf center lost color/alpha: {center}"
    half = list(raw[(2 * 4 + 2) * 4:(2 * 4 + 2) * 4 + 4])
    assert half[3] == 136 and 60 <= half[1] <= 75, f"leaf partial alpha not premultiplied: {half}"

    # 4. Zero filter_addr normalized to LINEAR/WRAP/WRAP
    _, filt, *_ = read_raster(textures["flame1"])
    assert filt == 0x1102, f"flame1 filter not normalized: {filt:#x}"

    print("Tri-Pack III particle.txd normalization checks passed")


if __name__ == "__main__":
    main()
