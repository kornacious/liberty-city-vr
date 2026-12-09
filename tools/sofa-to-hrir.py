#!/usr/bin/env python3
"""Convert an AES69 SimpleFreeFieldHRIR .sofa file into Liberty City VR's custom_hrtf.hrir.

Output format (LCVRHRIR v1, 212,000 bytes total):
  - 32-byte header: magic="LCVRHRIR" (8B), version=1, sampleRate=48000,
    responseCount=368, taps=144, reserved[2]={0, 0} (little-endian uint32).
  - Payload: 368 x 2 (left, right) x 144 little-endian int16 Q15 samples.

Usage:
  python tools/sofa-to-hrir.py input.sofa custom_hrtf.hrir [--normalize] [--knn 3]
  python tools/sofa-to-hrir.py --verify custom_hrtf.hrir
  python tools/sofa-to-hrir.py --export-kemar custom_hrtf.hrir
"""

from __future__ import annotations

import argparse
import math
import os
import re
import struct
import sys
from pathlib import Path
from typing import List, Tuple

MAGIC = b"LCVRHRIR"
HDF5_MAGIC = b"\x89HDF\r\n\x1a\n"
HEADER_FMT = "<8s6I"
HEADER_SIZE = 32
TARGET_SAMPLE_RATE = 48000
TARGET_RESPONSES = 368
TARGET_TAPS = 144
PAYLOAD_SAMPLES = TARGET_RESPONSES * 2 * TARGET_TAPS
EXPECTED_BYTES = HEADER_SIZE + PAYLOAD_SAMPLES * 2

# 14 elevation rings from -40 deg to +90 deg in 10-deg steps, matching QuestHrtfData.inc.
# Each entry is (elevation_deg, full_ring_count, stored_half_count).
KEMAR_RINGS: List[Tuple[float, int, int]] = [
    (-40.0, 56, 29),
    (-30.0, 60, 31),
    (-20.0, 72, 37),
    (-10.0, 72, 37),
    (  0.0, 72, 37),
    ( 10.0, 72, 37),
    ( 20.0, 72, 37),
    ( 30.0, 60, 31),
    ( 40.0, 56, 29),
    ( 50.0, 45, 23),
    ( 60.0, 36, 19),
    ( 70.0, 24, 13),
    ( 80.0, 12,  7),
    ( 90.0,  1,  1),
]
assert sum(r[2] for r in KEMAR_RINGS) == TARGET_RESPONSES


def target_directions_sofa() -> List[Tuple[float, float]]:
    """Return 368 (sofa_azimuth_deg, elevation_deg) pairs.

    Liberty City VR stores azimuths clockwise toward the RIGHT ear (0..180 deg).
    AES69 SOFA defines azimuth counter-clockwise toward the LEFT ear, so:
        sofa_az = (360.0 - lcvr_az_cw) % 360.0
    """
    dirs: List[Tuple[float, float]] = []
    for elev_deg, count, stored in KEMAR_RINGS:
        for idx in range(stored):
            lcvr_az_cw = (idx * 360.0) / float(count)
            sofa_az = (360.0 - lcvr_az_cw) % 360.0
            dirs.append((sofa_az, elev_deg))
    assert len(dirs) == TARGET_RESPONSES
    return dirs


def sofa_spherical_to_unit_vec(az_deg: float, el_deg: float) -> Tuple[float, float, float]:
    az = math.radians(az_deg)
    el = math.radians(el_deg)
    cos_el = math.cos(el)
    return (cos_el * math.cos(az), cos_el * math.sin(az), math.sin(el))


def write_hrir_file(output_path: Path, samples_q15: bytes) -> None:
    if len(samples_q15) != PAYLOAD_SAMPLES * 2:
        raise ValueError(f"Expected {PAYLOAD_SAMPLES * 2} payload bytes, got {len(samples_q15)}")
    header = struct.pack(
        HEADER_FMT,
        MAGIC,
        1,
        TARGET_SAMPLE_RATE,
        TARGET_RESPONSES,
        TARGET_TAPS,
        0,
        0,
    )
    output_path.parent.mkdir(parents=True, exist_ok=True)
    with open(output_path, "wb") as fp:
        fp.write(header)
        fp.write(samples_q15)


def verify_hrir_file(path: Path) -> None:
    data = path.read_bytes()
    if len(data) >= 8 and data[:8] == HDF5_MAGIC:
        raise SystemExit(
            f"ERROR: '{path}' is a raw HDF5/SOFA container. "
            "Convert it first with: python tools/sofa-to-hrir.py input.sofa custom_hrtf.hrir"
        )
    if len(data) != EXPECTED_BYTES:
        raise SystemExit(f"ERROR: Expected {EXPECTED_BYTES} bytes, got {len(data)} bytes.")
    magic, ver, sr, resp, taps, r0, r1 = struct.unpack(HEADER_FMT, data[:HEADER_SIZE])
    if (magic, ver, sr, resp, taps) != (MAGIC, 1, TARGET_SAMPLE_RATE, TARGET_RESPONSES, TARGET_TAPS):
        raise SystemExit(
            f"ERROR: Invalid LCVRHRIR header: magic={magic!r}, version={ver}, "
            f"sampleRate={sr}, responses={resp}, taps={taps}"
        )
    samples = struct.unpack(f"<{PAYLOAD_SAMPLES}h", data[HEADER_SIZE:])
    peak = max(abs(s) for s in samples)
    rms = math.sqrt(sum(s * s for s in samples) / float(len(samples))) / 32768.0
    print(
        f"OK: {path} (LCVRHRIR v1, {sr} Hz, {resp}x2x{taps}, "
        f"peak={peak / 32768.0:.4f}, rms={rms:.5f}, {len(data)} bytes)"
    )


def export_builtin_kemar(output_path: Path) -> None:
    inc_path = Path(__file__).resolve().parent.parent / "overlay" / "src" / "audio" / "QuestHrtfData.inc"
    if not inc_path.is_file():
        raise SystemExit(f"ERROR: Could not find {inc_path}")
    text = inc_path.read_text(encoding="utf-8")
    marker = "static constexpr int16_t Responses[][2][Taps] ="
    pos = text.find(marker)
    if pos < 0:
        raise SystemExit("ERROR: Could not locate Responses array in QuestHrtfData.inc")
    nums = [int(m.group(0)) for m in re.finditer(r"-?\d+", text[pos + len(marker):])]
    if len(nums) != PAYLOAD_SAMPLES:
        raise SystemExit(f"ERROR: Parsed {len(nums)} samples from QuestHrtfData.inc, expected {PAYLOAD_SAMPLES}")
    payload = struct.pack(f"<{PAYLOAD_SAMPLES}h", *nums)
    write_hrir_file(output_path, payload)
    verify_hrir_file(output_path)


def resample_ir(ir, src_rate: float, dst_rate: float, np):
    if abs(src_rate - dst_rate) < 1.0:
        return ir.astype(np.float64, copy=False)
    try:
        from scipy.signal import resample_poly  # type: ignore
        g = math.gcd(int(round(src_rate)), int(round(dst_rate)))
        up = int(round(dst_rate)) // g
        down = int(round(src_rate)) // g
        return resample_poly(ir.astype(np.float64), up, down, axis=-1)
    except ImportError:
        sys.stderr.write(
            f"WARNING: scipy is not installed; falling back to linear interpolation for "
            f"{src_rate:.0f} Hz -> {dst_rate:.0f} Hz resampling (may introduce high-frequency aliasing). "
            f"Install scipy for polyphase anti-aliased resampling.\n"
        )
        n_in = ir.shape[-1]
        n_out = max(1, int(round(n_in * dst_rate / src_rate)))
        x_old = np.linspace(0.0, 1.0, n_in, endpoint=False)
        x_new = np.linspace(0.0, 1.0, n_out, endpoint=False)
        out = np.empty(ir.shape[:-1] + (n_out,), dtype=np.float64)
        for idx in np.ndindex(ir.shape[:-1]):
            out[idx] = np.interp(x_new, x_old, ir[idx])
        return out


def convert_sofa_to_hrir(sofa_path: Path, output_path: Path, knn: int, normalize: bool) -> None:
    try:
        import numpy as np  # type: ignore
    except ImportError:
        raise SystemExit("ERROR: numpy is required for .sofa conversion (pip install numpy h5py).")

    h5_file = None
    try:
        import h5py  # type: ignore
        h5_file = h5py.File(sofa_path, "r")
        src_pos = np.array(h5_file["SourcePosition"], dtype=np.float64)
        data_ir = np.array(h5_file["Data.IR"], dtype=np.float64)
        sample_rate_arr = np.array(h5_file["Data.SamplingRate"], dtype=np.float64).reshape(-1)
        pos_type = h5_file["SourcePosition"].attrs.get("Type", b"spherical")
        if isinstance(pos_type, bytes):
            pos_type = pos_type.decode("utf-8", errors="ignore")
    except ImportError:
        try:
            from netCDF4 import Dataset  # type: ignore
            ds = Dataset(str(sofa_path), "r")
            src_pos = np.array(ds.variables["SourcePosition"][:], dtype=np.float64)
            data_ir = np.array(ds.variables["Data.IR"][:], dtype=np.float64)
            sample_rate_arr = np.array(ds.variables["Data.SamplingRate"][:], dtype=np.float64).reshape(-1)
            pos_type = getattr(ds.variables["SourcePosition"], "Type", "spherical")
            ds.close()
        except ImportError:
            raise SystemExit(
                "ERROR: Neither 'h5py' nor 'netCDF4' is installed. "
                "Install with: pip install h5py numpy"
            )
    finally:
        if h5_file is not None:
            h5_file.close()

    if data_ir.ndim != 3 or data_ir.shape[1] < 2:
        raise SystemExit(f"ERROR: Expected Data.IR shape (M, 2, N), got {data_ir.shape}")
    if src_pos.ndim != 2 or src_pos.shape[0] != data_ir.shape[0] or src_pos.shape[1] < 2:
        raise SystemExit(f"ERROR: Unexpected SourcePosition shape {src_pos.shape}")

    src_rate = float(sample_rate_arr[0])
    if str(pos_type).lower().startswith("cartesian"):
        norms = np.linalg.norm(src_pos[:, :3], axis=1, keepdims=True)
        norms = np.where(norms > 1e-9, norms, 1.0)
        src_vecs = src_pos[:, :3] / norms
    else:
        src_vecs = np.array(
            [sofa_spherical_to_unit_vec(float(row[0]), float(row[1])) for row in src_pos],
            dtype=np.float64,
        )

    # Resample IRs to 48 kHz if needed
    ir_48k = resample_ir(data_ir[:, :2, :], src_rate, float(TARGET_SAMPLE_RATE), np)

    # Truncate or zero-pad to 144 taps with a short 8-tap cosine fade-out when truncating
    n_taps = ir_48k.shape[2]
    if n_taps >= TARGET_TAPS:
        ir_fixed = ir_48k[:, :, :TARGET_TAPS].copy()
        if n_taps > TARGET_TAPS:
            fade = 0.5 * (1.0 + np.cos(np.linspace(0.0, math.pi, 8, endpoint=True)))
            ir_fixed[:, :, -8:] *= fade
    else:
        ir_fixed = np.zeros((ir_48k.shape[0], 2, TARGET_TAPS), dtype=np.float64)
        ir_fixed[:, :, :n_taps] = ir_48k

    # Interpolate onto the 368 KEMAR half-sphere grid
    targets = target_directions_sofa()
    out_table = np.zeros((TARGET_RESPONSES, 2, TARGET_TAPS), dtype=np.float64)
    k = max(1, min(knn, src_vecs.shape[0]))
    exact_cos = math.cos(math.radians(0.25))

    for t_idx, (az_deg, el_deg) in enumerate(targets):
        t_vec = np.array(sofa_spherical_to_unit_vec(az_deg, el_deg), dtype=np.float64)
        dots = np.clip(src_vecs @ t_vec, -1.0, 1.0)
        best = int(np.argmax(dots))
        if k == 1 or dots[best] >= exact_cos:
            out_table[t_idx] = ir_fixed[best]
        else:
            top_idx = np.argpartition(dots, -k)[-k:]
            angles = np.arccos(dots[top_idx])
            weights = 1.0 / np.maximum(angles, 1e-4)
            weights /= np.sum(weights)
            out_table[t_idx] = np.tensordot(weights, ir_fixed[top_idx], axes=(0, 0))

    peak = float(np.max(np.abs(out_table)))
    if normalize and peak > 1e-9:
        out_table *= 0.95 / peak
    elif peak > 0.999:
        out_table *= 0.999 / peak

    q15 = np.clip(np.rint(out_table * 32768.0), -32768, 32767).astype("<i2")
    write_hrir_file(output_path, q15.tobytes())
    print(
        f"Converted '{sofa_path}' ({src_pos.shape[0]} measurements @ {src_rate:.0f} Hz) "
        f"-> '{output_path}' ({TARGET_RESPONSES}x2x{TARGET_TAPS} @ {TARGET_SAMPLE_RATE} Hz)"
    )
    verify_hrir_file(output_path)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Convert AES69 .sofa HRIR files to Liberty City VR's custom_hrtf.hrir format."
    )
    parser.add_argument("input", nargs="?", help="Input .sofa file (or .hrir when using --verify)")
    parser.add_argument("output", nargs="?", help="Output custom_hrtf.hrir path")
    parser.add_argument("--verify", metavar="HRIR", help="Validate an existing .hrir file")
    parser.add_argument("--export-kemar", metavar="OUT", help="Export built-in KEMAR table as a reference .hrir file")
    parser.add_argument("--knn", type=int, default=3, help="Spherical IDW neighbors for interpolation (default: 3)")
    parser.add_argument("--normalize", action="store_true", help="Peak-normalize output table to -0.45 dBFS")
    args = parser.parse_args()

    if args.verify:
        verify_hrir_file(Path(args.verify))
        return 0
    if args.export_kemar:
        export_builtin_kemar(Path(args.export_kemar))
        return 0
    if not args.input or not args.output:
        parser.print_help()
        return 2

    convert_sofa_to_hrir(Path(args.input), Path(args.output), knn=args.knn, normalize=args.normalize)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
