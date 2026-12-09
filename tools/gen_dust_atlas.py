"""Generates custom_assets/wind_hl_atlas.iwi: soft, billowing dust-puff frames in place of the
game's thin vertical streak sprites for the wind-blown dust effect (seen in Dome).

The original is a 512x512 DXT5 sheet of 4x4 frames, white RGB with the shape in alpha. This writes
the same layout at 1024x1024 (frames of 256x256) with the same convention, so the effect elements
that use it need no change. Alpha is drawn from 3D fractal value noise masked by a radial falloff, so
each frame is a puff, consecutive frames evolve, and every frame fades to zero before its cell edge.

Usage: python tools/gen_dust_atlas.py [out.iwi]   (needs numpy and Pillow; Pillow only for --preview)
"""
import struct
import sys
import numpy as np

SIZE = 1024
GRID = 4
CELL = SIZE // GRID
PEAK = 150.0  # maximum alpha 0-255; the original streaks peak near 210 but cover far less area


def value_noise3(x, y, z, seed):
    """Smooth 3D value noise in [0, 1] sampled at float coordinate arrays."""
    xi, yi, zi = np.floor(x).astype(np.int64), np.floor(y).astype(np.int64), np.floor(z).astype(np.int64)
    xf, yf, zf = x - xi, y - yi, z - zi
    def fade(t):
        return t * t * t * (t * (t * 6 - 15) + 10)
    u, v, w = fade(xf), fade(yf), fade(zf)
    def h(ix, iy, iz):
        n = (ix * 374761393 + iy * 668265263 + iz * 2147483647 + seed * 1274126177) & 0xFFFFFFFF
        n = ((n ^ (n >> 13)) * 1274126177) & 0xFFFFFFFF
        n = n ^ (n >> 16)
        return (n & 0xFFFF) / 65535.0
    c = {}
    for dx in (0, 1):
        for dy in (0, 1):
            for dz in (0, 1):
                c[(dx, dy, dz)] = h(xi + dx, yi + dy, zi + dz)
    def lerp(a, b, t):
        return a + (b - a) * t
    x00 = lerp(c[(0, 0, 0)], c[(1, 0, 0)], u); x10 = lerp(c[(0, 1, 0)], c[(1, 1, 0)], u)
    x01 = lerp(c[(0, 0, 1)], c[(1, 0, 1)], u); x11 = lerp(c[(0, 1, 1)], c[(1, 1, 1)], u)
    return lerp(lerp(x00, x10, v), lerp(x01, x11, v), w)


def frame_alpha(index):
    ys, xs = np.mgrid[0:CELL, 0:CELL].astype(np.float64)
    nx, ny = (xs + 0.5) / CELL, (ys + 0.5) / CELL
    r = np.sqrt((nx - 0.5) ** 2 + (ny - 0.5) ** 2) * 2.0  # 0 centre, 1 at the cell edge
    z = index * 0.22  # frames drift through the noise so the animation reads as billowing
    n = np.zeros_like(nx)
    amp, freq, norm = 1.0, 3.0, 0.0
    for octave in range(5):
        n += amp * value_noise3(nx * freq + 17.3 * octave, ny * freq + 5.1 * octave, z * (1 + octave * 0.35), 11 + octave)
        norm += amp
        amp *= 0.5
        freq *= 2.0
    n /= norm
    density = np.clip((n - 0.30) / 0.45, 0.0, 1.0)         # billow contrast: voids and dense lumps
    fall = np.clip(1.0 - r / 0.92, 0.0, 1.0) ** 1.6          # soft round falloff, exactly 0 near the edge
    a = density * fall * (0.55 + 0.45 * np.clip(1.0 - r, 0, 1))
    return np.clip(a, 0.0, 1.0) * PEAK


def encode_bc3(alpha):
    """White RGB, given alpha plane (H, W) uint8 -> BC3/DXT5 bytes."""
    h, w = alpha.shape
    blocks = alpha.reshape(h // 4, 4, w // 4, 4).transpose(0, 2, 1, 3).reshape(-1, 16).astype(np.int32)
    a0 = blocks.max(axis=1)
    a1 = blocks.min(axis=1)
    pal = np.stack([a0, a1] + [((7 - k) * a0 + k * a1) // 7 for k in range(1, 7)], axis=1)  # a0 > a1 mode
    flat = a0 == a1
    idx = np.abs(blocks[:, :, None] - pal[:, None, :]).argmin(axis=2).astype(np.uint64)
    idx[flat] = 0
    packed = np.zeros(len(blocks), dtype=np.uint64)
    for i in range(16):
        packed |= idx[:, i] << np.uint64(3 * i)
    out = np.zeros((len(blocks), 16), dtype=np.uint8)
    out[:, 0] = a0
    out[:, 1] = a1
    for b in range(6):
        out[:, 2 + b] = ((packed >> np.uint64(8 * b)) & np.uint64(0xFF)).astype(np.uint8)
    out[:, 8] = out[:, 10] = 0xFF  # colour endpoints 0xFFFF (white), indices all 0
    out[:, 9] = out[:, 11] = 0xFF
    return out.tobytes()


def build():
    atlas = np.zeros((SIZE, SIZE), dtype=np.float64)
    for f in range(GRID * GRID):
        gy, gx = divmod(f, GRID)
        atlas[gy * CELL:(gy + 1) * CELL, gx * CELL:(gx + 1) * CELL] = frame_alpha(f)
    return np.round(atlas).astype(np.uint8)


def write_iwi(path, alpha):
    data = encode_bc3(alpha)
    total = 32 + len(data)
    header = b'IWi' + bytes([8]) + struct.pack('<I', 0x143) + bytes([0x0D, 0]) + struct.pack('<HHH', SIZE, SIZE, 1) + struct.pack('<4I', *([total] * 4))
    with open(path, 'wb') as fh:
        fh.write(header + data)
    return total


if __name__ == '__main__':
    out = sys.argv[1] if len(sys.argv) > 1 and not sys.argv[1].startswith('--') else 'proxy_d3d9/custom_assets/wind_hl_atlas.iwi'
    alpha = build()
    print('wrote', out, write_iwi(out, alpha), 'bytes; alpha mean', round(float(alpha.mean()), 1), 'max', int(alpha.max()))
