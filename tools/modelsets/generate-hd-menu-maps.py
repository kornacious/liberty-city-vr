#!/usr/bin/env python3
"""Generate AI-upscaled pause-menu map TXDs for Liberty City VR.

Produces:
  - menu_map_quest.txd            (Stock Liberty City, 1024x1024 per tile, 3x3 = 3072x3072, DXT3 + mipmaps)
  - menu_map_upstate_quest.txd    (Upstate Liberty,    1024x1024 per tile, 3x3 = 3072x3072, DXT3 + mipmaps)
  - menu_map_pcvr.txd             (Stock Liberty City, 2048x2048 per tile, 3x3 = 6144x6144, DXT3 + mipmaps)
  - menu_map_upstate_pcvr.txd     (Upstate Liberty,    2048x2048 per tile, 3x3 = 6144x6144, DXT3 + mipmaps)

Requires:
  - Python 3.10+ with pillow and numpy
  - realesrgan-ncnn-vulkan (with realesrgan-x4plus-anime model)
  - re3 gamefiles/models/menu.txd
  - Optional: local Upstate Liberty ul.dir / ul.img for the Upstate variants
"""

from __future__ import annotations

import argparse
from collections import deque
from pathlib import Path
import struct
import subprocess
import tempfile
import numpy as np
from PIL import Image, ImageFilter


MAP_GRID = [
    ("mapTop01", 0, 0),
    ("mapTop02", 1, 0),
    ("mapTop03", 2, 0),
    ("mapMid01", 0, 1),
    ("mapMid02", 1, 1),
    ("mapMid03", 2, 1),
    ("mapBot01", 0, 2),
    ("mapBot02", 1, 2),
    ("mapBot03", 2, 2),
]


def decode_rgb565(c: np.ndarray) -> tuple[np.ndarray, np.ndarray, np.ndarray]:
    r = ((c >> 11) & 0x1F) * 255 // 31
    g = ((c >> 5) & 0x3F) * 255 // 63
    b = (c & 0x1F) * 255 // 31
    return r.astype(np.uint8), g.astype(np.uint8), b.astype(np.uint8)


def encode_rgb565(r: np.ndarray, g: np.ndarray, b: np.ndarray) -> np.ndarray:
    return (
        ((r.astype(np.uint16) >> 3) << 11)
        | ((g.astype(np.uint16) >> 2) << 5)
        | (b.astype(np.uint16) >> 3)
    )


def decode_dxt(data: bytes, w: int, h: int, dxt_type: int) -> Image.Image:
    bx, by = (w + 3) // 4, (h + 3) // 4
    block_size = 8 if dxt_type == 1 else 16
    raw = np.frombuffer(data[: bx * by * block_size], dtype=np.uint8).reshape(by, bx, block_size)

    color_off = 0 if dxt_type == 1 else 8
    c0 = raw[:, :, color_off].astype(np.uint16) | (raw[:, :, color_off + 1].astype(np.uint16) << 8)
    c1 = raw[:, :, color_off + 2].astype(np.uint16) | (raw[:, :, color_off + 3].astype(np.uint16) << 8)
    bits = (
        raw[:, :, color_off + 4].astype(np.uint32)
        | (raw[:, :, color_off + 5].astype(np.uint32) << 8)
        | (raw[:, :, color_off + 6].astype(np.uint32) << 16)
        | (raw[:, :, color_off + 7].astype(np.uint32) << 24)
    )

    r0, g0, b0 = decode_rgb565(c0)
    r1, g1, b1 = decode_rgb565(c1)

    pal = np.zeros((by, bx, 4, 4), dtype=np.uint8)
    pal[:, :, 0, 0], pal[:, :, 0, 1], pal[:, :, 0, 2], pal[:, :, 0, 3] = r0, g0, b0, 255
    pal[:, :, 1, 0], pal[:, :, 1, 1], pal[:, :, 1, 2], pal[:, :, 1, 3] = r1, g1, b1, 255
    gt = (c0 > c1) if dxt_type == 1 else np.ones_like(c0, dtype=bool)

    for ch, (v0, v1) in enumerate([(r0, r1), (g0, g1), (b0, b1)]):
        v0i, v1i = v0.astype(np.int32), v1.astype(np.int32)
        pal[:, :, 2, ch] = np.where(gt, (2 * v0i + v1i) // 3, (v0i + v1i) // 2).astype(np.uint8)
        pal[:, :, 3, ch] = np.where(gt, (v0i + 2 * v1i) // 3, 0).astype(np.uint8)
    pal[:, :, 2, 3] = 255
    pal[:, :, 3, 3] = np.where(gt, 255, 0).astype(np.uint8)

    out = np.zeros((by, bx, 4, 4, 4), dtype=np.uint8)
    for py in range(4):
        for px in range(4):
            shift = 2 * (py * 4 + px)
            idx = (bits >> shift) & 0x3
            out[:, :, py, px, :] = np.take_along_axis(pal, idx[:, :, None, None], axis=2)[:, :, 0, :]

    if dxt_type == 3:
        abits = raw[:, :, 0:8]
        for py in range(4):
            for px in range(4):
                pidx = py * 4 + px
                bval = abits[:, :, pidx // 2]
                nib = (bval >> (4 * (pidx % 2))) & 0xF
                out[:, :, py, px, 3] = (nib * 17).astype(np.uint8)
    elif dxt_type == 5:
        a0 = raw[:, :, 0].astype(np.int32)
        a1 = raw[:, :, 1].astype(np.int32)
        ap = np.zeros((by, bx, 8), dtype=np.uint8)
        ap[:, :, 0], ap[:, :, 1] = a0, a1
        agt = a0 > a1
        for k in range(2, 8):
            if k <= 5:
                ap[:, :, k] = np.where(
                    agt,
                    ((7 - k) * a0 + (k - 1) * a1) // 7,
                    ((5 - k) * a0 + (k - 1) * a1) // 5,
                ).astype(np.uint8)
            elif k == 6:
                ap[:, :, k] = np.where(agt, (a0 + 6 * a1) // 7, 0).astype(np.uint8)
            else:
                ap[:, :, k] = np.where(agt, (6 * a0 + a1) // 7, 255).astype(np.uint8)
        ab = np.zeros((by, bx), dtype=np.uint64)
        for i in range(6):
            ab |= raw[:, :, 2 + i].astype(np.uint64) << (8 * i)
        for py in range(4):
            for px in range(4):
                shift = 3 * (py * 4 + px)
                aidx = ((ab >> shift) & 0x7).astype(np.int64)
                out[:, :, py, px, 3] = np.take_along_axis(ap, aidx[:, :, None], axis=2)[:, :, 0]

    img = out.transpose(0, 2, 1, 3, 4).reshape(by * 4, bx * 4, 4)[:h, :w, :]
    return Image.fromarray(img, "RGBA")


def parse_txd(data: bytes) -> dict[str, Image.Image]:
    results: dict[str, Image.Image] = {}
    pos = 12
    _, sz, _ = struct.unpack_from("<III", data, pos)
    pos += 12 + sz
    while pos + 12 <= len(data):
        t, sz, _ = struct.unpack_from("<III", data, pos)
        if t == 0x15:
            spos = pos + 24
            name = data[spos + 8 : spos + 40].split(b"\0")[0].decode("ascii", "replace")
            rfmt, _, w, h, depth, _, _, comp = struct.unpack_from("<IIHHBBBB", data, spos + 72)
            fourcc = data[spos + 76 : spos + 80]
            dpos = spos + 88
            if fourcc in (b"DXT1", b"DXT3", b"DXT5"):
                comp = int(fourcc[3:4])
            if (rfmt & 0x2000) and depth == 8:
                pal = np.frombuffer(data[dpos : dpos + 1024], dtype=np.uint8).reshape(256, 4)
                dpos += 1024 + 4
                idx = np.frombuffer(data[dpos : dpos + w * h], dtype=np.uint8).reshape(h, w)
                results[name.lower()] = Image.fromarray(pal[idx], "RGBA")
            elif comp in (1, 3, 5):
                mip_sz = struct.unpack_from("<I", data, dpos)[0]
                dpos += 4
                results[name.lower()] = decode_dxt(data[dpos : dpos + mip_sz], w, h, comp)
            elif depth == 32:
                dpos += 4
                arr = np.frombuffer(data[dpos : dpos + w * h * 4], dtype=np.uint8).reshape(h, w, 4).copy()
                arr[:, :, [0, 2]] = arr[:, :, [2, 0]]
                if (rfmt & 0x0F00) == 0x0600:
                    arr[:, :, 3] = 255
                results[name.lower()] = Image.fromarray(arr, "RGBA")
        pos += 12 + sz
    return results


def sample_stock_road_rgb(stock_rgba: np.ndarray) -> np.ndarray:
    sub = stock_rgba[750:1350, 600:1350, :3]
    sub_a = stock_rgba[750:1350, 600:1350, 3]
    opaque = sub[sub_a > 240]
    lum = opaque.mean(axis=1)
    return np.median(opaque[(lum > 55) & (lum < 95)], axis=0).astype(np.uint8)


def style_upstate_radar(ul_rgba: np.ndarray, stock_rgba_1024: np.ndarray, road_rgb: np.ndarray) -> Image.Image:
    h, w, _ = ul_rgba.shape
    a = ul_rgba[:, :, 3]
    rgb = ul_rgba[:, :, :3].copy()

    ul_cov = np.zeros((h, w), dtype=bool)
    ul_cov[0:384, 0:1024] = True
    ul_cov[384:512, 0:512] = True
    ul_cov[430:512, 440:512] = False  # Keep stock northern tip of Staunton Island

    is_trans = (a < 128) & ul_cov
    stock_water = stock_rgba_1024[:, :, 3] < 128
    eroded = np.asarray(
        Image.fromarray((is_trans.astype(np.uint8) * 255), "L").filter(ImageFilter.MinFilter(5))
    ) > 128

    open_water = np.zeros((h, w), dtype=bool)
    q: deque[tuple[int, int]] = deque()

    def seed(y: int, x: int) -> None:
        if 0 <= y < h and 0 <= x < w and eroded[y, x] and not open_water[y, x]:
            open_water[y, x] = True
            q.append((y, x))

    for x in range(512, w):
        seed(381, x)
    for y in range(200, 512):
        seed(y, 2)
    for y in range(0, 384):
        seed(y, w - 3)
    for x in range(0, 512):
        if stock_water[512, x]:
            seed(509, x)
    for sy, sx in [(310, 220), (330, 215), (365, 225), (415, 235), (465, 295)]:
        seed(sy, sx)

    while q:
        cy, cx = q.popleft()
        for ny, nx in ((cy - 1, cx), (cy + 1, cx), (cy, cx - 1), (cy, cx + 1)):
            if 0 <= ny < h and 0 <= nx < w and eroded[ny, nx] and not open_water[ny, nx]:
                open_water[ny, nx] = True
                q.append((ny, nx))

    water = (
        np.asarray(
            Image.fromarray((open_water.astype(np.uint8) * 255), "L").filter(ImageFilter.MaxFilter(5))
        )
        > 128
    ) & is_trans
    water[200:512, :3] |= is_trans[200:512, :3]
    water[:384, -3:] |= is_trans[:384, -3:]
    water[381:384, 512:] |= is_trans[381:384, 512:]
    roads = is_trans & (~water)

    out = stock_rgba_1024.copy()
    out[ul_cov] = 0
    land_mask = (~is_trans) & ul_cov
    out[land_mask, :3] = rgb[land_mask]
    out[land_mask, 3] = 255
    out[roads, :3] = road_rgb
    out[roads, 3] = 255

    partial = (a >= 128) & (a < 250) & ul_cov
    if np.any(partial):
        t = (a[partial].astype(np.float32) / 255.0)[:, None]
        out[partial, :3] = (rgb[partial] * t + road_rgb * (1.0 - t)).astype(np.uint8)
        out[partial, 3] = 255

    full_water = out[:, :, 3] < 128
    water_dilated = (
        np.asarray(
            Image.fromarray((full_water.astype(np.uint8) * 255), "L").filter(ImageFilter.MaxFilter(3))
        )
        > 128
    )
    coast = water_dilated & (~full_water) & ul_cov
    out[coast, :3] = 18
    out[coast, 3] = 255
    return Image.fromarray(out, "RGBA")


def upscale_rgba_with_esrgan(exe: Path, model: str, img_rgba: Image.Image, work_dir: Path, tag: str) -> Image.Image:
    arr = np.asarray(img_rgba)
    rgb_clean = np.where(arr[:, :, 3:4] > 10, arr[:, :, :3], 0).astype(np.uint8)
    rgb_in, rgb_out = work_dir / f"{tag}_rgb_in.png", work_dir / f"{tag}_rgb_out.png"
    a_in, a_out = work_dir / f"{tag}_a_in.png", work_dir / f"{tag}_a_out.png"

    Image.fromarray(rgb_clean, "RGB").save(rgb_in)
    Image.fromarray(np.repeat(arr[:, :, 3:4], 3, axis=2), "RGB").save(a_in)

    for inp, outp in ((rgb_in, rgb_out), (a_in, a_out)):
        subprocess.run([str(exe), "-i", str(inp), "-o", str(outp), "-n", model, "-s", "4", "-f", "png"], check=True)

    up_rgb = np.asarray(Image.open(rgb_out).convert("RGB"))
    up_a = np.asarray(Image.open(a_out).convert("L"))
    up_a = np.where(up_a < 16, 0, np.where(up_a > 240, 255, up_a)).astype(np.uint8)
    return Image.fromarray(np.dstack([up_rgb, up_a]), "RGBA")


def encode_dxt3_level(img_rgba: Image.Image) -> bytes:
    w, h = img_rgba.size
    arr = np.asarray(img_rgba.convert("RGBA"), dtype=np.uint8)
    pw, ph = ((w + 3) // 4) * 4, ((h + 3) // 4) * 4
    if pw != w or ph != h:
        padded = np.zeros((ph, pw, 4), dtype=np.uint8)
        padded[:h, :w] = arr
        if w < pw:
            padded[:h, w:] = padded[:h, w - 1 : w]
        if h < ph:
            padded[h:, :] = padded[h - 1 : h, :]
        arr = padded

    bx, by = pw // 4, ph // 4
    blocks = arr.reshape(by, 4, bx, 4, 4).transpose(0, 2, 1, 3, 4).reshape(by * bx, 16, 4)

    a4 = ((blocks[:, :, 3].astype(np.uint16) * 15 + 127) // 255).astype(np.uint8)
    alpha_bytes = (a4[:, 0::2] | (a4[:, 1::2] << 4)).astype(np.uint8)

    rgb = blocks[:, :, :3].astype(np.int32)
    cmin, cmax = rgb.min(axis=1), rgb.max(axis=1)
    inset = (cmax - cmin) >> 4
    cmin = np.clip(cmin + inset, 0, 255)
    cmax = np.clip(cmax - inset, 0, 255)

    c0_565 = encode_rgb565(cmax[:, 0], cmax[:, 1], cmax[:, 2])
    c1_565 = encode_rgb565(cmin[:, 0], cmin[:, 1], cmin[:, 2])

    def dec565(c: np.ndarray) -> np.ndarray:
        r = ((c >> 11) & 0x1F) * 255 // 31
        g = ((c >> 5) & 0x3F) * 255 // 63
        b = (c & 0x1F) * 255 // 31
        return np.stack([r, g, b], axis=-1).astype(np.int32)

    p0, p1 = dec565(c0_565), dec565(c1_565)
    pal = np.stack([p0, p1, (2 * p0 + p1) // 3, (p0 + 2 * p1) // 3], axis=1)
    diff = rgb[:, :, None, :] - pal[:, None, :, :]
    idx = (diff * diff).sum(axis=-1).argmin(axis=-1).astype(np.uint32)
    bits = (idx << (np.arange(16, dtype=np.uint32) * 2)[None, :]).sum(axis=1, dtype=np.uint32)

    out = np.empty((by * bx, 16), dtype=np.uint8)
    out[:, 0:8] = alpha_bytes
    out[:, 8], out[:, 9] = c0_565 & 0xFF, (c0_565 >> 8) & 0xFF
    out[:, 10], out[:, 11] = c1_565 & 0xFF, (c1_565 >> 8) & 0xFF
    out[:, 12], out[:, 13], out[:, 14], out[:, 15] = (
        bits & 0xFF,
        (bits >> 8) & 0xFF,
        (bits >> 16) & 0xFF,
        (bits >> 24) & 0xFF,
    )
    return out.tobytes()


def rw_chunk(chunk_type: int, payload: bytes, version: int = 0x0C02FFFF) -> bytes:
    return struct.pack("<III", chunk_type, len(payload), version) + payload


def pack_map_txd(stitched: Image.Image, out_txd: Path, tile_size: int) -> None:
    expected = tile_size * 3
    img = stitched if stitched.size == (expected, expected) else stitched.resize((expected, expected), Image.Resampling.LANCZOS)
    num_mips = 1
    s = tile_size
    while s > 4:
        s //= 2
        num_mips += 1

    chunks = [rw_chunk(0x01, struct.pack("<HH", len(MAP_GRID), 0))]
    for name, col, row in MAP_GRID:
        tile = img.crop((col * tile_size, row * tile_size, (col + 1) * tile_size, (row + 1) * tile_size))
        mip_blobs = []
        cw, ch = tile_size, tile_size
        cur = tile
        for level in range(num_mips):
            dxt = encode_dxt3_level(cur)
            mip_blobs.append(struct.pack("<I", len(dxt)) + dxt)
            if level + 1 < num_mips:
                cw, ch = max(1, cw // 2), max(1, ch // 2)
                cur = tile.resize((cw, ch), Image.Resampling.LANCZOS)
        header = struct.pack(
            "<II32s32sIIHHBBBB",
            8,
            0x00001106 if num_mips > 1 else 0x00001102,
            name.encode("ascii").ljust(32, b"\0")[:32],
            b"\0" * 32,
            0x0300 | (0x8000 if num_mips > 1 else 0),
            1,
            tile_size,
            tile_size,
            16,
            num_mips,
            4,
            3,
        )
        chunks.append(rw_chunk(0x15, rw_chunk(0x01, header + b"".join(mip_blobs)) + rw_chunk(0x03, b"")))
    chunks.append(rw_chunk(0x03, b""))
    out_txd.parent.mkdir(parents=True, exist_ok=True)
    out_txd.write_bytes(rw_chunk(0x16, b"".join(chunks)))
    print(f"Wrote {out_txd} ({out_txd.stat().st_size / (1024 * 1024):.2f} MB)")


def main() -> None:
    parser = argparse.ArgumentParser(description="Generate AI-upscaled Quest (1K/tile) and PCVR (2K/tile) pause-menu map TXDs.")
    parser.add_argument("--menu-txd", required=True, type=Path, help="Path to re3 gamefiles/models/menu.txd")
    parser.add_argument("--realesrgan", required=True, type=Path, help="Path to realesrgan-ncnn-vulkan executable")
    parser.add_argument("--model", default="realesrgan-x4plus-anime", help="Real-ESRGAN model name")
    parser.add_argument("--ul-dir", type=Path, help="Optional path to local Upstate Liberty ul.dir")
    parser.add_argument("--ul-img", type=Path, help="Optional path to local Upstate Liberty ul.img")
    parser.add_argument("--output-dir", required=True, type=Path, help="Directory to write generated TXDs")
    parser.add_argument(
        "--target",
        choices=("all", "pcvr", "quest"),
        default="all",
        help="Which resolution target(s) to pack: pcvr (2048/tile), quest (1024/tile), or all",
    )
    args = parser.parse_args()

    want_quest = args.target in ("all", "quest")
    want_pcvr = args.target in ("all", "pcvr")

    menu_textures = parse_txd(args.menu_txd.read_bytes())
    tw, th = menu_textures["maptop01"].size
    stock = Image.new("RGBA", (tw * 3, th * 3), (0, 0, 0, 0))
    for name, col, row in MAP_GRID:
        stock.paste(menu_textures[name.lower()], (col * tw, row * th))

    with tempfile.TemporaryDirectory(prefix="lcvr-hd-map-") as tmp:
        work = Path(tmp)
        stock_6144 = upscale_rgba_with_esrgan(args.realesrgan, args.model, stock, work, "stock")
        if want_quest:
            pack_map_txd(stock_6144, args.output_dir / "menu_map_quest.txd", 1024)
        if want_pcvr:
            pack_map_txd(stock_6144, args.output_dir / "menu_map_pcvr.txd", 2048)

        if args.ul_dir and args.ul_img:
            dir_b = args.ul_dir.read_bytes()
            tiles: dict[int, Image.Image] = {}
            with args.ul_img.open("rb") as f:
                for off in range(0, len(dir_b), 32):
                    so, ss = struct.unpack_from("<II", dir_b, off)
                    nm = dir_b[off + 8 : off + 32].split(b"\0")[0].decode("ascii", "replace").lower()
                    if nm.startswith("radar") and nm.endswith(".txd") and nm[5:-4].isdigit():
                        f.seek(so * 2048)
                        texs = parse_txd(f.read(ss * 2048))
                        if texs:
                            tiles[int(nm[5:-4])] = next(iter(texs.values()))
            rcanvas = Image.new("RGBA", (1024, 1024), (0, 0, 0, 0))
            for idx, im in tiles.items():
                r, c = divmod(idx, 8)
                rcanvas.paste(im, (c * 128, r * 128))
            road_rgb = sample_stock_road_rgb(np.asarray(stock))
            stock_1024 = np.asarray(stock.resize((1024, 1024), Image.Resampling.LANCZOS))
            ul_padded = style_upstate_radar(np.asarray(rcanvas), stock_1024, road_rgb)
            ul_4096 = upscale_rgba_with_esrgan(args.realesrgan, args.model, ul_padded, work, "upstate")
            ul_6144 = ul_4096.resize((6144, 6144), Image.Resampling.LANCZOS)

            mask = np.zeros((6144, 6144), dtype=np.float32)
            mask[0:2304, 0:6144] = 1.0
            mask[2304:3072, 0:3072] = 1.0
            mask[2580:3072, 2640:3072] = 0.0
            blend = (
                np.asarray(Image.fromarray((mask * 255).astype(np.uint8), "L").filter(ImageFilter.GaussianBlur(radius=4)), dtype=np.float32)
                / 255.0
            )[:, :, None]
            comp = np.clip(np.asarray(ul_6144, dtype=np.float32) * blend + np.asarray(stock_6144, dtype=np.float32) * (1.0 - blend), 0, 255).astype(np.uint8)
            comp[:, :, 3] = np.where(comp[:, :, 3] < 16, 0, np.where(comp[:, :, 3] > 240, 255, comp[:, :, 3]))
            upstate_6144 = Image.fromarray(comp, "RGBA")
            if want_quest:
                pack_map_txd(upstate_6144, args.output_dir / "menu_map_upstate_quest.txd", 1024)
            if want_pcvr:
                pack_map_txd(upstate_6144, args.output_dir / "menu_map_upstate_pcvr.txd", 2048)


if __name__ == "__main__":
    main()
