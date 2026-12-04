"""Build Sakura-樱 high-DPI Luminous Glass & Moonlit Ink-Sakura visual assets.

Deterministic procedural visual material generator (numpy + Pillow).
Generates:
  - resources/images/particles/*.png   (radial glows, petals, bokeh, starbursts, ripples, silk core)
  - resources/images/ui/*.png          (sakura crest, gilded ornaments, rank emblems SS/S/A/B/C/D)
  - resources/images/backgrounds/*.png (moonlit ink-sakura sky, mountain layers, misty canopy)
  - resources/images/covers/default_cover.png
  - resources/charts/*/cover.png       (1200x1200 bespoke covers for existing built-in charts)

IMPORTANT: Does NOT touch chart *.json or music.* files so replay/chart hashes remain 100% intact.
"""

from __future__ import annotations

import io
import math
import struct
from pathlib import Path
import numpy as np
from PIL import Image, ImageChops, ImageDraw, ImageEnhance, ImageFilter, ImageFont

ROOT = Path(__file__).resolve().parents[1]
PARTICLES_DIR = ROOT / "resources" / "images" / "particles"
IMAGES_DIR = ROOT / "resources" / "images"
UI_DIR = IMAGES_DIR / "ui"
UI_ICONS_DIR = UI_DIR / "icons"
BG_DIR = ROOT / "resources" / "images" / "backgrounds"
COVERS_DIR = ROOT / "resources" / "images" / "covers"
CHARTS_DIR = ROOT / "resources" / "charts"
FONT_REG = ROOT / "resources" / "fonts" / "NotoSansSC-Regular.ttf"
FONT_BOLD = ROOT / "resources" / "fonts" / "NotoSansSC-Bold.ttf"


def ensure_dirs() -> None:
    for d in (IMAGES_DIR, PARTICLES_DIR, UI_DIR, UI_ICONS_DIR, BG_DIR, COVERS_DIR):
        d.mkdir(parents=True, exist_ok=True)


def load_font(bold: bool, size: int) -> ImageFont.FreeTypeFont:
    path = FONT_BOLD if (bold and FONT_BOLD.exists()) else FONT_REG
    return ImageFont.truetype(str(path), size)


def save_rgba(arr: np.ndarray, path: Path) -> None:
    arr_u8 = np.clip(np.rint(arr), 0, 255).astype(np.uint8)
    Image.fromarray(arr_u8, mode="RGBA").save(path, optimize=True)


# ============================================================================
# 1. Particle & Optical LUT Sprites
# ============================================================================

def build_radial_glow(size: int = 256) -> None:
    y, x = np.ogrid[:size, :size]
    c = (size - 1) * 0.5
    r = np.sqrt((x - c) ** 2 + (y - c) ** 2) / c
    mask = np.clip(1.0 - r, 0.0, 1.0)
    # Dual-Gaussian + smoothstep core for zero-banding additive/alpha glow
    core = np.exp(-5.2 * (r ** 2)) * (mask ** 1.35)
    halo = np.exp(-1.85 * (r ** 2)) * (mask ** 2.1)
    alpha = np.clip(0.68 * core + 0.42 * halo, 0.0, 1.0)
    arr = np.zeros((size, size, 4), dtype=np.float32)
    arr[..., :3] = 255.0
    arr[..., 3] = alpha * 255.0
    save_rgba(arr, PARTICLES_DIR / "glow_radial.png")


def build_anamorphic_streak(w: int = 768, h: int = 192) -> None:
    y, x = np.ogrid[:h, :w]
    nx = (x - (w - 1) * 0.5) / ((w - 1) * 0.5)
    ny = (y - (h - 1) * 0.5) / ((h - 1) * 0.5)
    horiz = np.exp(-3.6 * (np.abs(nx) ** 1.45)) * np.clip(1.0 - np.abs(nx), 0.0, 1.0) ** 1.2
    vert = np.exp(-14.0 * (ny ** 2)) * np.clip(1.0 - np.abs(ny), 0.0, 1.0) ** 1.5
    center = np.exp(-18.0 * (nx ** 2 + ny ** 2))
    alpha = np.clip(horiz * vert * 0.88 + center * 0.45, 0.0, 1.0)
    arr = np.zeros((h, w, 4), dtype=np.float32)
    arr[..., :3] = 255.0
    arr[..., 3] = alpha * 255.0
    save_rgba(arr, PARTICLES_DIR / "glow_streak.png")


def build_bokeh_disc(size: int = 256) -> None:
    y, x = np.ogrid[:size, :size]
    c = (size - 1) * 0.5
    dx = (x - c) / (c * 0.90)
    dy = (y - c) / (c * 0.90)
    r = np.sqrt(dx * dx + dy * dy)
    ang = np.arctan2(dy, dx)
    # Subtle 8-blade aperture polygon modulation
    poly = 0.965 + 0.035 * np.cos(8.0 * ang)
    rp = r / poly
    interior = np.clip((1.0 - rp) * 14.0, 0.0, 1.0)
    rim = np.exp(-42.0 * ((rp - 0.86) ** 2)) * (rp <= 1.03)
    fill = (0.28 + 0.24 * (rp ** 2)) * interior
    alpha = np.clip(fill + 0.62 * rim * interior, 0.0, 1.0)
    img = Image.fromarray(np.clip(alpha * 255.0, 0, 255).astype(np.uint8), mode="L")
    img = img.filter(ImageFilter.GaussianBlur(radius=2.2))
    a_np = np.asarray(img, dtype=np.float32)
    arr = np.zeros((size, size, 4), dtype=np.float32)
    arr[..., :3] = 255.0
    arr[..., 3] = a_np
    save_rgba(arr, PARTICLES_DIR / "bokeh_soft.png")


def build_starburst(size: int = 256) -> None:
    y, x = np.ogrid[:size, :size]
    c = (size - 1) * 0.5
    dx = (x - c) / c
    dy = (y - c) / c
    r = np.sqrt(dx * dx + dy * dy) + 1e-6
    falloff = np.clip(1.0 - r, 0.0, 1.0) ** 1.6
    # Primary 4-point cross + secondary 45-deg glint + bright core
    ray_hv = (np.exp(-95.0 * (dy ** 2)) * np.exp(-2.8 * np.abs(dx)) +
              np.exp(-95.0 * (dx ** 2)) * np.exp(-2.8 * np.abs(dy)))
    rx = (dx + dy) * 0.70710678
    ry = (dx - dy) * 0.70710678
    ray_diag = 0.52 * (np.exp(-140.0 * (ry ** 2)) * np.exp(-4.6 * np.abs(rx)) +
                       np.exp(-140.0 * (rx ** 2)) * np.exp(-4.6 * np.abs(ry)))
    core = np.exp(-28.0 * (r ** 2))
    alpha = np.clip((ray_hv + ray_diag + core * 1.15) * falloff, 0.0, 1.0)
    arr = np.zeros((size, size, 4), dtype=np.float32)
    arr[..., :3] = 255.0
    arr[..., 3] = alpha * 255.0
    save_rgba(arr, PARTICLES_DIR / "starburst.png")


def build_shockwave_ring(size: int = 256) -> None:
    y, x = np.ogrid[:size, :size]
    c = (size - 1) * 0.5
    r = np.sqrt((x - c) ** 2 + (y - c) ** 2) / (c * 0.92)
    outer_ring = np.exp(-115.0 * ((r - 0.84) ** 2))
    inner_wake = 0.34 * np.exp(-48.0 * ((r - 0.68) ** 2))
    shimmer = 0.12 * np.clip(1.0 - r / 0.86, 0.0, 1.0) * (r < 0.86)
    alpha = np.clip((outer_ring + inner_wake + shimmer) * (r <= 1.04), 0.0, 1.0)
    arr = np.zeros((size, size, 4), dtype=np.float32)
    arr[..., :3] = 255.0
    arr[..., 3] = alpha * 255.0
    save_rgba(arr, PARTICLES_DIR / "ring_ripple.png")


def build_sakura_petals() -> None:
    for variant, (wobble, notch_depth, width_scale, fname) in enumerate([
        (0.06, 0.24, 0.62, "petal_primary.png"),
        (-0.08, 0.18, 0.50, "petal_slender.png"),
    ]):
        ss = 1024
        y, x = np.mgrid[0:ss, 0:ss].astype(np.float32)
        nx = (x - ss * 0.5) / (ss * 0.42)
        ny = (y - ss * 0.52) / (ss * 0.42)
        # Bend petal curve gently
        nx_bent = nx + wobble * (ny ** 2)
        # Normalized纵向参数 v in [-1 (base), +1 (notched tip)]
        v = -ny
        # Teardrop envelope + apical sakura cleft notch
        t = np.clip((v + 1.0) * 0.5, 0.0, 1.0)
        half_w = width_scale * (np.sin(np.pi * (t ** 0.76)) + 0.14 * (1.0 - t) * t)
        notch = notch_depth * np.exp(-34.0 * ((nx_bent / max(width_scale, 0.2)) ** 2))
        top_limit = 0.96 - notch
        inside_y = (v >= -0.95) & (v <= top_limit)
        dist_edge = half_w - np.abs(nx_bent)
        dist_top = top_limit - v
        dist_bot = v + 0.95
        sdf = np.minimum(np.minimum(dist_edge, dist_top), dist_bot)
        alpha = np.clip(sdf * 76.0, 0.0, 1.0) * inside_y

        # Delicate vein & base-to-tip luminous gradient (near-white so vertex Color tints cleanly)
        vein = np.exp(-26.0 * (nx_bent ** 2)) * np.clip(1.0 - t * 0.85, 0.0, 1.0)
        lum_g = np.clip(236.0 + 19.0 * t - 12.0 * vein, 0.0, 255.0)
        lum_r = np.full_like(lum_g, 255.0)
        lum_b = np.clip(244.0 + 11.0 * t - 6.0 * vein, 0.0, 255.0)
        # Subtle translucent rim highlight
        rim = np.exp(-120.0 * (sdf ** 2)) * (alpha > 0.05)
        alpha_shaded = alpha * (0.84 + 0.16 * (1.0 - t * 0.35) + 0.14 * rim)

        arr = np.stack([
            lum_r,
            lum_g,
            lum_b,
            np.clip(alpha_shaded, 0.0, 1.0) * 255.0,
        ], axis=-1)
        img = Image.fromarray(np.clip(arr, 0, 255).astype(np.uint8), mode="RGBA")
        img = img.resize((256, 256), Image.Resampling.LANCZOS)
        img.save(PARTICLES_DIR / fname, optimize=True)


# ============================================================================
# 2. UI Emblems, Sakura Crest & Ornaments
# ============================================================================

def draw_sakura_blossom_mask(size: int, outer_r: float, inner_r: float, rotation: float = -math.pi / 2) -> np.ndarray:
    y, x = np.mgrid[0:size, 0:size].astype(np.float32)
    cx = cy = (size - 1) * 0.5
    dx = x - cx
    dy = y - cy
    r = np.sqrt(dx * dx + dy * dy)
    ang = np.arctan2(dy, dx) - rotation
    # 5-petal modular coordinate
    sector = (2.0 * math.pi) / 5.0
    local_a = ((ang + sector * 0.5) % sector) - sector * 0.5
    u = np.abs(local_a) / (sector * 0.5)  # 0 at petal centerline, 1 between petals
    # Cleft notch at u ~ 0
    cleft = 0.13 * np.exp(-26.0 * (u ** 2))
    lobe = np.cos(u * math.pi * 0.5) ** 0.72
    target_r = inner_r + (outer_r - inner_r) * lobe - outer_r * cleft
    mask = np.clip((target_r - r) * 0.85, 0.0, 1.0)
    return mask


def build_sakura_crest() -> None:
    ss = 1024
    mask_outer = draw_sakura_blossom_mask(ss, ss * 0.42, ss * 0.13)
    mask_inner = draw_sakura_blossom_mask(ss, ss * 0.25, ss * 0.08, rotation=-math.pi / 2 + math.pi / 5)

    y, x = np.mgrid[0:ss, 0:ss].astype(np.float32)
    c = (ss - 1) * 0.5
    r = np.sqrt((x - c) ** 2 + (y - c) ** 2) / (ss * 0.5)

    # Iridescent sakura-pearl to warm-gold gradient
    grad = np.clip(r / 0.85, 0.0, 1.0)
    cr = 255.0 * (1.0 - grad * 0.04)
    cg = 232.0 * (1.0 - grad) + 188.0 * grad
    cb = 242.0 * (1.0 - grad) + 216.0 * grad

    # Gilded outline & stamen ring
    edge = np.clip(mask_outer * (1.0 - mask_outer) * 4.0, 0.0, 1.0)
    ring = np.exp(-260.0 * ((r - 0.16) ** 2)) + 0.7 * np.exp(-220.0 * ((r - 0.74) ** 2))

    alpha = np.clip(mask_outer * 0.88 + mask_inner * 0.35 + ring * 0.55, 0.0, 1.0)
    cr = np.clip(cr + (250.0 - cr) * np.clip(edge + ring, 0.0, 1.0), 0.0, 255.0)
    cg = np.clip(cg + (216.0 - cg) * np.clip(edge + ring, 0.0, 1.0), 0.0, 255.0)
    cb = np.clip(cb + (157.0 - cb) * np.clip(edge + ring, 0.0, 1.0), 0.0, 255.0)

    img = Image.fromarray(np.clip(np.stack([cr, cg, cb, alpha * 255.0], axis=-1), 0, 255).astype(np.uint8), "RGBA")
    draw = ImageDraw.Draw(img)
    for i in range(10):
        a = i * math.tau / 10.0 - math.pi / 2
        x1 = c + math.cos(a) * (ss * 0.05)
        y1 = c + math.sin(a) * (ss * 0.05)
        x2 = c + math.cos(a) * (ss * 0.145)
        y2 = c + math.sin(a) * (ss * 0.145)
        draw.line([(x1, y1), (x2, y2)], fill=(252, 224, 170, 235), width=6)
        draw.ellipse([x2 - 10, y2 - 10, x2 + 10, y2 + 10], fill=(255, 242, 206, 250))
    draw.ellipse([c - 22, c - 22, c + 22, c + 22], fill=(255, 245, 222, 255))

    img.resize((512, 512), Image.Resampling.LANCZOS).save(UI_DIR / "sakura_crest.png", optimize=True)


def build_rank_emblems() -> None:
    ranks = [
        ("SS", (255, 232, 168), (255, 166, 212), (255, 248, 225)),
        ("S",  (252, 214, 138), (242, 148, 188), (255, 244, 214)),
        ("A",  (244, 162, 198), (168, 132, 236), (255, 236, 246)),
        ("B",  (132, 208, 236), (98, 142, 228),  (232, 248, 255)),
        ("C",  (156, 214, 186), (96, 166, 152),  (234, 250, 242)),
        ("D",  (178, 168, 192), (112, 104, 132), (232, 228, 238)),
    ]
    ss = 1024
    c = ss * 0.5
    for label, col_top, col_bot, col_spec in ranks:
        img = Image.new("RGBA", (ss, ss), (0, 0, 0, 0))
        draw = ImageDraw.Draw(img)

        # Outer radial halo
        y, x = np.mgrid[0:ss, 0:ss].astype(np.float32)
        r = np.sqrt((x - c) ** 2 + (y - c) ** 2) / (ss * 0.5)
        halo = np.exp(-4.2 * (r ** 2)) * np.clip(1.0 - r, 0.0, 1.0)
        halo_arr = np.zeros((ss, ss, 4), dtype=np.uint8)
        halo_arr[..., 0] = col_top[0]
        halo_arr[..., 1] = col_top[1]
        halo_arr[..., 2] = col_top[2]
        halo_arr[..., 3] = np.clip(halo * 135.0, 0, 255).astype(np.uint8)
        img = Image.alpha_composite(img, Image.fromarray(halo_arr, "RGBA"))
        draw = ImageDraw.Draw(img)

        # Octagram / Diamond-blossom frame
        for k, rot in enumerate((0.0, math.pi / 4.0)):
            pts = []
            rad = ss * (0.37 if k == 0 else 0.34)
            for i in range(4):
                a = rot + i * math.pi / 2.0
                pts.append((c + math.cos(a) * rad, c + math.sin(a) * rad))
            fill_col = (24, 22, 42, 205) if k == 0 else (34, 28, 56, 155)
            draw.polygon(pts, fill=fill_col, outline=(*col_top, 230), width=10 if k == 0 else 6)

        # Concentric gilded ring
        ring_r = ss * 0.31
        draw.ellipse([c - ring_r, c - ring_r, c + ring_r, c + ring_r],
                     fill=(18, 20, 38, 220), outline=(*col_spec, 240), width=10)
        inner_r = ss * 0.275
        draw.ellipse([c - inner_r, c - inner_r, c + inner_r, c + inner_r],
                     outline=(*col_bot, 185), width=4)

        # Rank typography with gradient fill
        font_sz = 380 if len(label) == 1 else 304
        font = load_font(bold=True, size=font_sz)
        txt_mask = Image.new("L", (ss, ss), 0)
        td = ImageDraw.Draw(txt_mask)
        bbox = td.textbbox((0, 0), label, font=font)
        tw, th = bbox[2] - bbox[0], bbox[3] - bbox[1]
        tx = c - tw * 0.5 - bbox[0]
        ty = c - th * 0.5 - bbox[1] - 8
        td.text((tx, ty), label, font=font, fill=255)

        # Soft glow behind glyph
        glow_mask = txt_mask.filter(ImageFilter.GaussianBlur(radius=28))
        glow_layer = Image.new("RGBA", (ss, ss), (*col_bot, 0))
        glow_layer.putalpha(ImageEnhance.Brightness(glow_mask).enhance(0.9))
        img = Image.alpha_composite(img, glow_layer)

        # Metallic vertical gradient inside glyph
        gy = np.linspace(0.0, 1.0, ss, dtype=np.float32)[:, None]
        grad_rgb = np.zeros((ss, ss, 4), dtype=np.uint8)
        for ch in range(3):
            v = (col_spec[ch] * np.clip(1.0 - gy * 1.9, 0.0, 1.0)
                 + col_top[ch] * (1.0 - np.abs(gy - 0.48) * 1.6).clip(0.0, 1.0) * 0.65
                 + col_bot[ch] * np.clip((gy - 0.35) * 1.5, 0.0, 1.0))
            grad_rgb[..., ch] = np.clip(v, 0, 255).astype(np.uint8)
        grad_rgb[..., 3] = np.asarray(txt_mask, dtype=np.uint8)
        img = Image.alpha_composite(img, Image.fromarray(grad_rgb, "RGBA"))

        img.resize((512, 512), Image.Resampling.LANCZOS).save(
            UI_DIR / f"rank_{label.lower()}.png", optimize=True
        )


# ============================================================================
# 3. Moonlit Ink-Sakura Backdrop & Cover Artwork Engine
# ============================================================================

def fbm_1d(x: np.ndarray, seed: int, octaves: int = 5) -> np.ndarray:
    rng = np.random.default_rng(seed)
    val = np.zeros_like(x, dtype=np.float32)
    amp = 0.5
    freq = 1.0
    for _ in range(octaves):
        phase = float(rng.uniform(0.0, math.tau))
        val += amp * np.sin(x * freq + phase)
        freq *= 2.07
        amp *= 0.5
    return val


def render_ink_sakura_artwork(
    width: int,
    height: int,
    palette: dict,
    seed: int,
    with_typography: dict | None = None,
    geometric_motif: str = "moon",
) -> Image.Image:
    rng = np.random.default_rng(seed)
    scale = width / 1200.0
    y, x = np.mgrid[0:height, 0:width].astype(np.float32)
    nx = x / max(width - 1, 1)
    ny = y / max(height - 1, 1)

    top = np.array(palette["sky_top"], dtype=np.float32)
    mid = np.array(palette["sky_mid"], dtype=np.float32)
    horizon = np.array(palette["horizon"], dtype=np.float32)
    accent = np.array(palette["accent"], dtype=np.float32)
    gold = np.array(palette.get("gold", (250, 216, 157)), dtype=np.float32)

    # Multi-stop atmospheric night-ink sky
    t1 = np.clip(ny / 0.56, 0.0, 1.0)[..., None]
    t2 = np.clip((ny - 0.45) / 0.55, 0.0, 1.0)[..., None]
    canvas = top * (1.0 - t1) + mid * t1
    canvas = canvas * (1.0 - t2 * 0.85) + horizon * (t2 * 0.85)

    # Diagonal aurora / silk mist ribbon across sky
    wave_coord = nx * 3.4 + math.sin(seed) * 0.7
    silk_center = 0.36 + 0.11 * np.sin(wave_coord) + 0.05 * np.cos(nx * 6.2 + 1.1)
    silk_band = np.exp(-26.0 * ((ny - silk_center) ** 2)) * (0.45 + 0.55 * np.sin(nx * math.pi))
    canvas += accent[None, None, :] * silk_band[..., None] * 0.28

    # Luminous Moon + halo
    mcx = width * palette.get("moon_x", 0.62)
    mcy = height * palette.get("moon_y", 0.36)
    mr = min(width, height) * palette.get("moon_r", 0.21)
    md = np.sqrt((x - mcx) ** 2 + (y - mcy) ** 2) / mr
    moon_glow = np.exp(-1.55 * (md ** 2)) * 0.52 + np.exp(-0.45 * (md ** 2)) * 0.22
    canvas += (accent * 0.55 + gold * 0.45)[None, None, :] * moon_glow[..., None]

    img = Image.fromarray(np.clip(canvas, 0, 255).astype(np.uint8), mode="RGB").convert("RGBA")
    draw = ImageDraw.Draw(img)

    # Starfield pinpoints
    for _ in range(int(95 * scale)):
        sx = float(rng.uniform(0.02, 0.98)) * width
        sy = float(rng.uniform(0.02, 0.62)) * height
        sr = float(rng.uniform(0.7, 2.1)) * scale
        sa = int(rng.uniform(70, 210))
        draw.ellipse([sx - sr, sy - sr, sx + sr, sy + sr], fill=(255, 246, 232, sa))

    # Crisp moon disc + gilded astrolabe rings
    moon_disc = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    mdraw = ImageDraw.Draw(moon_disc)
    moon_fill = (
        min(255, int(gold[0] * 0.52 + 122)),
        min(255, int(gold[1] * 0.48 + 126)),
        min(255, int(accent[2] * 0.42 + 142)),
        238,
    )
    mdraw.ellipse([mcx - mr, mcy - mr, mcx + mr, mcy + mr], fill=moon_fill)
    for ring_scale, alpha_ring, w_ring in [(1.14, 120, 2), (1.30, 75, 2), (1.52, 40, 1)]:
        rr = mr * ring_scale
        mdraw.ellipse(
            [mcx - rr, mcy - rr, mcx + rr, mcy + rr],
            outline=(int(gold[0]), int(gold[1]), int(gold[2]), alpha_ring),
            width=max(1, int(round(w_ring * scale))),
        )

    if geometric_motif == "prism":
        # Arcaea-style crystalline diamond prism lines
        for k, rad_mul in enumerate((0.88, 1.24, 1.56)):
            rr = mr * rad_mul
            pts = [
                (mcx, mcy - rr * 1.12),
                (mcx + rr * 0.92, mcy),
                (mcx, mcy + rr * 1.12),
                (mcx - rr * 0.92, mcy),
            ]
            mdraw.polygon(
                pts,
                outline=(int(accent[0]), int(accent[1]), 255, 130 - k * 32),
                width=max(2, int(round(3 * scale))),
            )
    elif geometric_motif == "vortex":
        for i in range(18):
            a0 = i * 20.0 + seed * 7.0
            rr = mr * (0.72 + (i % 5) * 0.19)
            mdraw.arc(
                [mcx - rr, mcy - rr, mcx + rr, mcy + rr],
                start=a0,
                end=a0 + 68.0,
                fill=(255, 195, 222, 135),
                width=max(2, int(round(3 * scale))),
            )
    elif geometric_motif == "clockwork":
        for i in range(24):
            ang = i * math.tau / 24.0
            r_in = mr * (1.05 if i % 2 == 0 else 1.10)
            r_out = mr * (1.26 if i % 6 == 0 else 1.18)
            mdraw.line(
                [(mcx + math.cos(ang) * r_in, mcy + math.sin(ang) * r_in),
                 (mcx + math.cos(ang) * r_out, mcy + math.sin(ang) * r_out)],
                fill=(int(gold[0]), int(gold[1]), int(gold[2]), 165),
                width=max(2, int(round(2 * scale))),
            )

    img = Image.alpha_composite(img, moon_disc)

    # Layered sumi-ink mountain ridges with atmospheric mist separation
    xs = np.linspace(0.0, 1.0, width // 2 + 1, dtype=np.float32)
    ridge_cols = palette["ridges"]
    for idx, rcol in enumerate(ridge_cols):
        base_y = height * (0.60 + idx * 0.085)
        amp_y = height * (0.075 - idx * 0.012)
        curve = base_y - amp_y * fbm_1d(xs * (3.8 + idx * 1.3), seed + 31 * (idx + 1))
        poly = [(float(i * 2), float(curve[i])) for i in range(len(xs))]
        poly.extend([(float(width), float(height)), (0.0, float(height))])

        layer = Image.new("RGBA", (width, height), (0, 0, 0, 0))
        ld = ImageDraw.Draw(layer)
        ld.polygon(poly, fill=(*rcol, 242))
        img = Image.alpha_composite(img, layer)

        # Soft valley mist strip between mountain layers
        if idx < len(ridge_cols) - 1:
            mist_y = base_y + height * 0.03
            mist = np.exp(-((y - mist_y) ** 2) / ((height * 0.055) ** 2)) * 0.24
            mist_arr = np.zeros((height, width, 4), dtype=np.uint8)
            mist_arr[..., 0] = min(255, int(accent[0] * 0.55 + 95))
            mist_arr[..., 1] = min(255, int(accent[1] * 0.55 + 95))
            mist_arr[..., 2] = min(255, int(accent[2] * 0.65 + 110))
            mist_arr[..., 3] = np.clip(mist * 255.0, 0, 255).astype(np.uint8)
            img = Image.alpha_composite(img, Image.fromarray(mist_arr, "RGBA"))

    # Foreground ink-wash sakura boughs & luminous blossom clusters
    bough_layer = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    bd = ImageDraw.Draw(bough_layer)

    def draw_bough(bx: float, by: float, angle: float, length: float, depth: int) -> None:
        ex = bx + math.cos(angle) * length
        ey = by + math.sin(angle) * length
        mx = (bx + ex) * 0.5 + math.sin(angle * 2.3 + depth) * length * 0.08
        my = (by + ey) * 0.5 - math.cos(angle * 1.9 + depth) * length * 0.08
        w_line = max(1, int((1.5 + depth * 2.6) * scale))
        bark = (32, 22, 38, 245)
        bd.line([(bx, by), (mx, my), (ex, ey)], fill=bark, width=w_line, joint="curve")
        if depth > 0:
            draw_bough(ex, ey, angle - 0.34 + float(rng.uniform(-0.08, 0.08)), length * 0.74, depth - 1)
            draw_bough(ex, ey, angle + 0.48 + float(rng.uniform(-0.08, 0.08)), length * 0.63, depth - 1)
        if depth <= 2:
            cluster_n = 4 if depth < 2 else 2
            for c_i in range(cluster_n):
                fx = ex + float(rng.normal(0.0, min(width, height) * 0.018))
                fy = ey + float(rng.normal(0.0, min(width, height) * 0.015))
                fsize = min(width, height) * float(rng.uniform(0.008, 0.017))
                # Soft blossom glow
                bd.ellipse(
                    [fx - fsize * 2.1, fy - fsize * 2.1, fx + fsize * 2.1, fy + fsize * 2.1],
                    fill=(int(accent[0]), int(accent[1]), int(accent[2]), 44),
                )
                for p_i in range(5):
                    pa = p_i * math.tau / 5.0 + c_i * 0.5
                    px = fx + math.cos(pa) * fsize * 0.72
                    py = fy + math.sin(pa) * fsize * 0.72
                    pcol = (
                        min(255, int(accent[0] * 0.45 + 145)),
                        min(255, int(accent[1] * 0.42 + 132)),
                        min(255, int(accent[2] * 0.45 + 145)),
                        228,
                    )
                    bd.ellipse([px - fsize * 0.58, py - fsize * 0.58, px + fsize * 0.58, py + fsize * 0.58], fill=pcol)
                bd.ellipse([fx - fsize * 0.22, fy - fsize * 0.22, fx + fsize * 0.22, fy + fsize * 0.22],
                           fill=(255, 236, 192, 245))

    draw_bough(width * 1.04, height * 0.06, 2.72, min(width, height) * 0.30, 4)
    draw_bough(-width * 0.03, height * 0.20, 0.28, min(width, height) * 0.23, 3)
    img = Image.alpha_composite(img, bough_layer)

    # Floating wind-swept petals & golden bokeh
    fx_layer = Image.new("RGBA", (width, height), (0, 0, 0, 0))
    fxd = ImageDraw.Draw(fx_layer)
    for _ in range(38):
        bx = float(rng.uniform(0.05, 0.95)) * width
        by = float(rng.uniform(0.08, 0.92)) * height
        br = min(width, height) * float(rng.uniform(0.006, 0.032))
        is_gold = rng.random() < 0.38
        col = (*[int(c) for c in (gold if is_gold else accent)], int(rng.uniform(22, 72)))
        fxd.ellipse([bx - br, by - br, bx + br, by + br], fill=col)
    bokeh_blur = max(2, int(round(4 * scale)))
    fx_layer = fx_layer.filter(ImageFilter.GaussianBlur(radius=bokeh_blur))
    img = Image.alpha_composite(img, fx_layer)

    if with_typography is not None:
        typo_layer = Image.new("RGBA", (width, height), (0, 0, 0, 0))
        td = ImageDraw.Draw(typo_layer)

        # Lower frosted gradient scrim for crisp cover legibility
        scrim = np.zeros((height, width, 4), dtype=np.uint8)
        sy = np.clip((ny - 0.56) / 0.44, 0.0, 1.0)
        scrim[..., 0] = 10
        scrim[..., 1] = 12
        scrim[..., 2] = 24
        scrim[..., 3] = np.clip((sy ** 1.35) * 198.0, 0, 255).astype(np.uint8)
        typo_layer = Image.alpha_composite(typo_layer, Image.fromarray(scrim, "RGBA"))
        td = ImageDraw.Draw(typo_layer)

        # Fine gilded framing border
        pad = int(width * 0.042)
        td.rectangle([pad, pad, width - pad, height - pad],
                     outline=(int(gold[0]), int(gold[1]), int(gold[2]), 118), width=2)
        inner_pad = pad + 10
        td.rectangle([inner_pad, inner_pad, width - inner_pad, height - inner_pad],
                     outline=(255, 255, 255, 38), width=1)

        f_tag = load_font(bold=False, size=int(width * 0.022))
        f_idx = load_font(bold=True, size=int(width * 0.082))
        f_title = load_font(bold=True, size=int(width * 0.048))
        f_sub = load_font(bold=False, size=int(width * 0.023))

        left = int(width * 0.078)
        td.text((left, int(height * 0.072)), with_typography["series"],
                font=f_tag, fill=(int(gold[0]), int(gold[1]), int(gold[2]), 225))
        td.text((left, int(height * 0.725)), with_typography["index"],
                font=f_idx, fill=(int(accent[0]), int(accent[1]), int(accent[2]), 210))
        td.line([(left, int(height * 0.838)), (int(width * 0.46), int(height * 0.838))],
                fill=(int(gold[0]), int(gold[1]), int(gold[2]), 175), width=2)
        td.text((left, int(height * 0.852)), with_typography["title"],
                font=f_title, fill=(248, 243, 248, 252))
        td.text((left, int(height * 0.916)), with_typography["subtitle"],
                font=f_sub, fill=(196, 190, 214, 215))

        img = Image.alpha_composite(img, typo_layer)

    return img


def build_backgrounds_and_covers() -> None:
    # 3840x2160 (4K UHD) master moonlit ink-sakura menu/gameplay backdrop
    base_palette = {
        "sky_top": (9, 12, 26),
        "sky_mid": (22, 25, 50),
        "horizon": (58, 36, 68),
        "accent": (242, 158, 192),
        "gold": (250, 216, 157),
        "moon_x": 0.68,
        "moon_y": 0.33,
        "moon_r": 0.20,
        "ridges": [(28, 26, 48), (20, 19, 37), (13, 13, 26)],
    }
    bg_img = render_ink_sakura_artwork(
        3840, 2160, base_palette, seed=202601, with_typography=None, geometric_motif="moon"
    )
    bg_img.convert("RGB").save(BG_DIR / "moonlit_sakura_bg.png", optimize=True, compress_level=9)

    # Default fallback cover (1200x1200)
    default_cover = render_ink_sakura_artwork(
        1200, 1200, base_palette, seed=202699,
        with_typography={
            "series": "SAKURA-樱  ·  LUMINOUS ANTHOLOGY",
            "index": "🌸",
            "title": "Moonlit Reverie",
            "subtitle": "Sakura Soundworks",
        },
        geometric_motif="moon",
    )
    default_cover.convert("RGB").save(COVERS_DIR / "default_cover.png", optimize=True)

    # Bespoke high-DPI song covers (only written for existing built-in chart directories;
    # deleted procedural WAV placeholder folders are intentionally excluded and never recreated)
    song_specs = [
        (
            "sakura_breath", 1007, "prism",
            {
                "sky_top": (12, 14, 32), "sky_mid": (32, 26, 62), "horizon": (92, 54, 96),
                "accent": (252, 168, 210), "gold": (252, 224, 174),
                "moon_x": 0.59, "moon_y": 0.35, "moon_r": 0.225,
                "ridges": [(34, 26, 52), (24, 18, 39), (15, 12, 27)],
            },
            {"series": "SAKURA ORIGINALS  ·  VOL. 02", "index": "01", "title": "樱落呼吸", "subtitle": "178 BPM  ·  Sakura Soundworks"},
        ),
    ]

    for folder_name, seed, motif, pal, typo in song_specs:
        chart_folder = CHARTS_DIR / folder_name
        if not chart_folder.is_dir():
            continue
        art = render_ink_sakura_artwork(1200, 1200, pal, seed=seed, with_typography=typo, geometric_motif=motif)
        art.convert("RGB").save(chart_folder / "cover.png", optimize=True)


# ============================================================================
# 4. Luminous Glass Desktop / Chart Icons & Multi-Frame ICO Pipeline (v4.2.0)
# ============================================================================

ICO_FRAME_SIZES: list[int] = [16, 20, 24, 32, 40, 48, 64, 128, 256]

UI_ICON_SLUGS: list[str] = [
    # Media & Transport
    "play",
    "pause",
    "stop",
    "replay",
    "volume",
    "music_note",
    # Direction & Navigation
    "back",
    "forward",
    "chevron_left",
    "chevron_right",
    "chevron_up",
    "chevron_down",
    "home",
    "external",
    # Status & Feedback
    "check",
    "close",
    "warning",
    "info",
    "online_dot",
    "offline_ring",
    "sync_spin",
    "doctor",
    # Collection & Competitive
    "star_filled",
    "star_outline",
    "sparkle",
    "trophy",
    "crown",
    "rival_swords",
    "dan_crest",
    # Tools & System
    "search",
    "filter",
    "sort",
    "folder",
    "download",
    "upload",
    "settings",
    "display",
    "controls",
    "palette",
    "data",
    "eye",
    "eye_off",
    "lock",
    "edit_pen",
]


def _alpha_over(dst: np.ndarray, src_rgb: np.ndarray, src_a: np.ndarray) -> np.ndarray:
    """Straight-alpha Porter-Duff source-over composite in float32 [0..255] RGB & [0..1] A."""
    sa = np.clip(src_a, 0.0, 1.0)[..., None]
    da = dst[..., 3:4]
    out_a = sa + da * (1.0 - sa)
    safe_a = np.maximum(out_a, 1e-6)
    out_rgb = (src_rgb * sa + dst[..., :3] * da * (1.0 - sa)) / safe_a
    out_rgb = np.where(out_a > 1e-5, out_rgb, 0.0)
    return np.concatenate([np.clip(out_rgb, 0.0, 255.0), out_a], axis=-1)


def _encode_ico_dib_bgra(img: Image.Image) -> bytes:
    """Encode < 256x256 RGBA frame as 32-bit BGRA BITMAPINFOHEADER + XOR + 1-bpp AND mask."""
    rgba = np.asarray(img.convert("RGBA"), dtype=np.uint8)
    h, w, _ = rgba.shape
    if w != h or w >= 256:
        raise ValueError(f"DIB ICO frame requires square size < 256, got {w}x{h}")

    rgb_clean = np.where(rgba[..., 3:4] == 0, 0, rgba[..., :3])
    bgra_bu = np.empty((h, w, 4), dtype=np.uint8)
    bgra_bu[..., 0] = rgb_clean[::-1, :, 2]
    bgra_bu[..., 1] = rgb_clean[::-1, :, 1]
    bgra_bu[..., 2] = rgb_clean[::-1, :, 0]
    bgra_bu[..., 3] = rgba[::-1, :, 3]
    xor_bytes = bgra_bu.tobytes()

    and_stride = ((w + 31) // 32) * 4
    and_buf = np.zeros((h, and_stride), dtype=np.uint8)
    trans_bu = rgba[::-1, :, 3] == 0
    for x_idx in range(w):
        byte_col = x_idx >> 3
        bit_mask = 1 << (7 - (x_idx & 7))
        and_buf[:, byte_col] |= np.where(trans_bu[:, x_idx], bit_mask, 0).astype(np.uint8)
    and_bytes = and_buf.tobytes()

    bmi_header = struct.pack(
        "<IiiHHIIiiII",
        40,
        w,
        h * 2,
        1,
        32,
        0,
        len(xor_bytes) + len(and_bytes),
        0,
        0,
        0,
        0,
    )
    return bmi_header + xor_bytes + and_bytes


def _pack_multi_frame_ico(frames: list[tuple[int, Image.Image]], out_path: Path) -> None:
    """Deterministically pack ICONDIR (0, 1, N) + ICONDIRENTRY + DIB (<256) / PNG (256) payloads."""
    payloads: list[tuple[int, bytes]] = []
    for sz, frame_img in frames:
        if sz == 256:
            buf = io.BytesIO()
            frame_img.convert("RGBA").save(buf, format="PNG", optimize=True)
            payloads.append((sz, buf.getvalue()))
        else:
            payloads.append((sz, _encode_ico_dib_bgra(frame_img)))

    header = struct.pack("<HHH", 0, 1, len(payloads))
    offset = 6 + 16 * len(payloads)
    entries: list[bytes] = []
    blobs: list[bytes] = []
    for sz, data in payloads:
        w_byte = 0 if sz >= 256 else sz
        h_byte = 0 if sz >= 256 else sz
        entries.append(
            struct.pack(
                "<BBBBHHII",
                w_byte,
                h_byte,
                0,
                0,
                1,
                32,
                len(data),
                offset,
            )
        )
        blobs.append(data)
        offset += len(data)

    out_path.write_bytes(header + b"".join(entries) + b"".join(blobs))


def _downsample_rgba_premul(
    master_large: Image.Image,
    master_small: Image.Image,
    sz: int,
    sharpen_small: bool = True,
) -> Image.Image:
    src = master_small if sz <= 32 else master_large
    arr = np.asarray(src.convert("RGBA"), dtype=np.float32)
    alpha = arr[..., 3:4] / 255.0
    premul = np.concatenate([arr[..., :3] * alpha, arr[..., 3:4]], axis=-1)
    premul_img = Image.fromarray(np.clip(np.rint(premul), 0, 255).astype(np.uint8), mode="RGBA")
    resized_pre = np.asarray(premul_img.resize((sz, sz), Image.Resampling.LANCZOS), dtype=np.float32)
    a_out = resized_pre[..., 3:4] / 255.0
    rgb_out = np.where(a_out > 1e-3, resized_pre[..., :3] / np.maximum(a_out, 1e-3), 0.0)
    rgba_out = np.concatenate([np.clip(rgb_out, 0.0, 255.0), resized_pre[..., 3:4]], axis=-1)
    out_img = Image.fromarray(np.clip(np.rint(rgba_out), 0, 255).astype(np.uint8), mode="RGBA")
    if sharpen_small and sz <= 32:
        r_ch, g_ch, b_ch, a_ch = out_img.split()
        rgb_sharp = Image.merge("RGB", (r_ch, g_ch, b_ch)).filter(
            ImageFilter.UnsharpMask(radius=0.85, percent=118, threshold=2)
        )
        s_np = np.asarray(rgb_sharp, dtype=np.uint8)
        a_np = np.asarray(a_ch, dtype=np.uint8)
        s_np = np.where(a_np[..., None] == 0, 0, s_np)
        out_img = Image.fromarray(np.dstack([s_np, a_np]), mode="RGBA")
    return out_img


def _render_app_icon_master(ss: int = 1024, small_optical: bool = False) -> Image.Image:
    """Render 'Moonlit Ink-Sakura · Luminous Glass Crest' master application icon."""
    y, x = np.mgrid[0:ss, 0:ss].astype(np.float32)
    c = (ss - 1) * 0.5
    half = ss * 0.5
    nx = (x - c) / half
    ny = (y - c) / half

    canvas = np.zeros((ss, ss, 4), dtype=np.float32)

    # 1. Squircle Gem Base (#0E1328 -> #2A1C48) with gradient-normalized superellipse SDF
    sq_r = 0.935 if small_optical else 0.902
    p_exp = 4.35
    qx = np.abs(nx) / sq_r
    qy = np.abs(ny) / sq_r
    qp = np.maximum(qx ** p_exp + qy ** p_exp, 1e-12)
    f_sq = qp ** (1.0 / p_exp)
    grad_sq = np.hypot(qx ** (p_exp - 1.0), qy ** (p_exp - 1.0)) / np.maximum(
        sq_r * (qp ** (1.0 - 1.0 / p_exp)), 1e-5
    )
    sd_sq_px = np.where(f_sq > 1e-3, (f_sq - 1.0) / np.maximum(grad_sq, 1e-4), -sq_r) * half
    sq_cov = np.clip(0.5 - sd_sq_px, 0.0, 1.0)

    # Soft ambient outer halo on high-res frames
    if not small_optical:
        halo_a = np.exp(-((np.maximum(sd_sq_px, 0.0) / (ss * 0.032)) ** 2)) * 0.28 * (sd_sq_px > -1.0)
        halo_rgb = np.broadcast_to(np.array([250.0, 186.0, 214.0], dtype=np.float32), (ss, ss, 3))
        canvas = _alpha_over(canvas, halo_rgb, halo_a)

    # Deep indigo (#0E1328 = 14,19,40) -> twilight violet (#2A1C48 = 42,28,72)
    t_diag = np.clip((nx * 0.34 + ny * 0.78 + 0.92) / 1.84, 0.0, 1.0)[..., None]
    col_indigo = np.array([14.0, 19.0, 40.0], dtype=np.float32)
    col_violet = np.array([42.0, 28.0, 72.0], dtype=np.float32)
    base_rgb = col_indigo * (1.0 - t_diag) + col_violet * t_diag

    # Center jewel depth bloom
    r_center = np.hypot(nx, ny)
    core_bloom = np.exp(-2.8 * (r_center ** 2))[..., None]
    base_rgb += np.array([34.0, 18.0, 52.0], dtype=np.float32) * core_bloom * (0.55 if small_optical else 0.75)

    # Subtle inner aurora silk ribbon
    aurora_curve = -0.10 + 0.20 * np.sin(nx * 2.7 + 0.45) - 0.16 * nx
    aurora_band = np.exp(-13.5 * ((ny - aurora_curve) ** 2)) * np.clip(1.0 - 0.55 * (r_center ** 2), 0.0, 1.0)
    aurora_col = (
        np.array([236.0, 122.0, 188.0], dtype=np.float32) * np.clip(0.5 + 0.5 * nx[..., None], 0.0, 1.0)
        + np.array([116.0, 152.0, 246.0], dtype=np.float32) * np.clip(0.5 - 0.5 * nx[..., None], 0.0, 1.0)
    )
    base_rgb += aurora_col * aurora_band[..., None] * (0.18 if small_optical else 0.32)

    # Top glass specular refraction arc
    dome_d = np.hypot(nx * 0.86, ny + 0.62)
    spec_arc = (
        np.clip(1.0 - (dome_d - 0.78) * 5.5, 0.0, 1.0)
        * np.clip((-ny + 0.12) * 1.45, 0.0, 1.0)
        * np.clip((sd_sq_px + ss * 0.032) * -0.25, 0.0, 1.0)
    )
    spec_rim = np.exp(-((dome_d - 0.80) ** 2) * 260.0) * (ny < 0.02) * (sd_sq_px < -ss * 0.03)
    base_rgb += np.array([235.0, 232.0, 255.0], dtype=np.float32) * (spec_arc[..., None] * 0.18 + spec_rim[..., None] * 0.24)
    canvas = _alpha_over(canvas, base_rgb, sq_cov)

    # Inner dark bevel & crisp gilded outer rim (#FAD89D = 250, 216, 157)
    rim_w = ss * (0.056 if small_optical else 0.024)
    bevel_a = np.exp(-(((sd_sq_px + rim_w * 1.35) / (ss * 0.010)) ** 2)) * sq_cov * 0.55
    canvas = _alpha_over(canvas, np.zeros((ss, ss, 3), dtype=np.float32), bevel_a)

    rim_cov = sq_cov * np.clip((sd_sq_px + rim_w) + 0.5, 0.0, 1.0)
    sheen = np.clip(0.5 - 0.42 * nx - 0.48 * ny, 0.0, 1.0)[..., None]
    gold_hi = np.array([255.0, 242.0, 206.0], dtype=np.float32)
    gold_mid = np.array([250.0, 216.0, 157.0], dtype=np.float32)
    gold_lo = np.array([204.0, 150.0, 82.0], dtype=np.float32)
    rim_rgb = np.where(
        sheen >= 0.5,
        gold_mid + (gold_hi - gold_mid) * ((sheen - 0.5) * 2.0),
        gold_lo + (gold_mid - gold_lo) * (sheen * 2.0),
    )
    canvas = _alpha_over(canvas, rim_rgb, rim_cov)

    # 2. Dual-layer gilded astrolabe ring & four subtle corner star glints (omitted on <=32 optical branch)
    if not small_optical:
        r_px = r_center * half
        ring1 = np.clip(0.5 - (np.abs(r_px - ss * 0.356) - ss * 0.0032), 0.0, 1.0) * 0.76
        ring2 = np.clip(0.5 - (np.abs(r_px - ss * 0.320) - ss * 0.0022), 0.0, 1.0) * 0.52
        ast_a = np.maximum(ring1, ring2) * sq_cov
        ast_rgb = np.broadcast_to(gold_mid, (ss, ss, 3))
        canvas = _alpha_over(canvas, ast_rgb, ast_a)

        tick_layer = Image.new("RGBA", (ss, ss), (0, 0, 0, 0))
        td = ImageDraw.Draw(tick_layer)
        for i in range(36):
            ang = i * (math.tau / 36.0)
            major = (i % 9) == 0
            med = (i % 3) == 0
            r_in = ss * (0.312 if major else (0.324 if med else 0.330))
            r_out = ss * (0.366 if major else (0.354 if med else 0.348))
            w_t = max(2, int(ss * (0.0036 if major else 0.0022)))
            alpha_t = 215 if major else (155 if med else 105)
            td.line(
                [(c + math.cos(ang) * r_in, c + math.sin(ang) * r_in),
                 (c + math.cos(ang) * r_out, c + math.sin(ang) * r_out)],
                fill=(250, 216, 157, alpha_t),
                width=w_t,
            )
        t_np = np.asarray(tick_layer, dtype=np.float32)
        canvas = _alpha_over(canvas, t_np[..., :3], (t_np[..., 3] / 255.0) * sq_cov)

        # Four corner 4-point star glints
        glint_a = np.zeros((ss, ss), dtype=np.float32)
        for gx_n, gy_n in ((-0.60, -0.60), (0.60, -0.60), (-0.60, 0.60), (0.60, 0.60)):
            gdx = (nx - gx_n) / 0.085
            gdy = (ny - gy_n) / 0.085
            gr = np.hypot(gdx, gdy)
            fall = np.clip(1.0 - gr, 0.0, 1.0) ** 1.5
            star_g = (
                np.exp(-58.0 * (gdy ** 2)) * np.exp(-2.6 * np.abs(gdx))
                + np.exp(-58.0 * (gdx ** 2)) * np.exp(-2.6 * np.abs(gdy))
                + 0.9 * np.exp(-18.0 * (gr ** 2))
            ) * fall
            glint_a = np.maximum(glint_a, np.clip(star_g, 0.0, 1.0))
        canvas = _alpha_over(canvas, np.broadcast_to(gold_hi, (ss, ss, 3)), glint_a * 0.88 * sq_cov)

    # 3. 3D-shaded Iridescent 5-Petal Sakura Blossom with Apical Cleft Notches
    blossom_r = ss * (0.378 if small_optical else 0.332)
    valley_r = blossom_r * (0.30 if small_optical else 0.285)
    sector = math.tau / 5.0

    def _blossom_sd(ox: float, oy: float) -> tuple[np.ndarray, np.ndarray, np.ndarray, np.ndarray]:
        dx = x - (c + ox)
        dy = y - (c + oy)
        rp = np.hypot(dx, dy)
        ang = np.arctan2(dy, dx) + math.pi * 0.5
        local_a = ((ang + sector * 0.5) % sector) - sector * 0.5
        signed_u = local_a / (sector * 0.5)
        u = np.abs(signed_u)
        lobe = (np.cos(u * math.pi * 0.5) ** 0.66) * (1.0 + 0.09 * np.sin(u * math.pi))
        cleft_depth = 0.168 if small_optical else 0.148
        cleft = cleft_depth * np.exp(-32.0 * (u ** 2))
        target_r = valley_r + (blossom_r - valley_r) * lobe - blossom_r * cleft
        return (rp - target_r) * 0.85, rp, signed_u, u

    # Blossom ambient occlusion shadow for high silhouette contrast
    sd_sh, _, _, _ = _blossom_sd(0.0, ss * 0.018)
    sh_sigma = ss * (0.022 if small_optical else 0.028)
    sh_a = np.exp(-((np.maximum(sd_sh, 0.0) / sh_sigma) ** 2)) * (0.72 if small_optical else 0.52) * sq_cov
    canvas = _alpha_over(canvas, np.array([6.0, 7.0, 18.0], dtype=np.float32)[None, None, :], sh_a)

    # Soft sakura rose outer glow behind petals
    sd_bl, rp_bl, signed_u, u_bl = _blossom_sd(0.0, 0.0)
    petal_glow = np.exp(-((np.maximum(sd_bl, 0.0) / (ss * 0.045)) ** 2)) * (0.34 if small_optical else 0.42) * sq_cov
    canvas = _alpha_over(canvas, np.array([255.0, 142.0, 184.0], dtype=np.float32)[None, None, :], petal_glow)

    petal_cov = np.clip(0.5 - sd_bl, 0.0, 1.0) * sq_cov
    rad_t = np.clip(rp_bl / blossom_r, 0.0, 1.0)

    # Pearl-white center (#FFF9FC) -> blush (#FFD0E3) -> luminous sakura-rose (#FF8EB8 = 255,142,184) tips
    c_pearl = np.array([255.0, 249.0, 252.0], dtype=np.float32)
    c_blush = np.array([255.0, 206.0, 228.0], dtype=np.float32)
    c_rose = np.array([255.0, 142.0, 184.0], dtype=np.float32)
    t_mid = np.clip(rad_t / 0.52, 0.0, 1.0)[..., None]
    t_tip = np.clip((rad_t - 0.45) / 0.55, 0.0, 1.0)[..., None]
    petal_rgb = c_pearl * (1.0 - t_mid) + c_blush * t_mid
    petal_rgb = petal_rgb * (1.0 - t_tip) + c_rose * t_tip

    # 3D sculpted petal facet lighting, midrib crease, and iridescent rim
    light_top = np.clip((-0.65 * (x - c) - 0.76 * (y - c)) / (blossom_r + 1.0), -1.0, 1.0)
    facet = 0.075 * signed_u * np.clip(rad_t * 1.4, 0.0, 1.0)
    crease = np.exp(-48.0 * (u_bl ** 2)) * np.clip(1.0 - rad_t * 0.2, 0.0, 1.0) * (1.0 - np.exp(-18.0 * (rad_t ** 2)))
    petal_rgb += np.array([26.0, 28.0, 32.0], dtype=np.float32) * (light_top + facet)[..., None]
    petal_rgb -= np.array([12.0, 34.0, 22.0], dtype=np.float32) * crease[..., None]

    petal_rim_w = ss * (0.016 if small_optical else 0.009)
    petal_rim = np.exp(-(((sd_bl + petal_rim_w * 0.65) / petal_rim_w) ** 2)) * (petal_cov > 0.05)
    rim_tint = np.array([255.0, 244.0, 232.0], dtype=np.float32) if small_optical else np.array([255.0, 236.0, 222.0], dtype=np.float32)
    petal_rgb = petal_rgb * (1.0 - petal_rim[..., None] * 0.55) + rim_tint * (petal_rim[..., None] * 0.55)
    canvas = _alpha_over(canvas, petal_rgb, petal_cov)

    # Golden stamen rays & glowing crystal core
    stamen_layer = Image.new("RGBA", (ss, ss), (0, 0, 0, 0))
    sd_draw = ImageDraw.Draw(stamen_layer)
    num_stamens = 5 if small_optical else 10
    ray_len = blossom_r * (0.34 if small_optical else 0.38)
    ray_w = max(2, int(ss * (0.014 if small_optical else 0.0055)))
    tip_r = ss * (0.016 if small_optical else 0.0095)
    for i in range(num_stamens):
        ang = i * (math.tau / num_stamens) - math.pi * 0.5
        r0 = blossom_r * 0.09
        r1 = ray_len * (0.88 if (not small_optical and i % 2 == 1) else 1.0)
        x0_s, y0_s = c + math.cos(ang) * r0, c + math.sin(ang) * r0
        x1_s, y1_s = c + math.cos(ang) * r1, c + math.sin(ang) * r1
        sd_draw.line([(x0_s, y0_s), (x1_s, y1_s)], fill=(250, 216, 157, 242), width=ray_w)
        sd_draw.ellipse([x1_s - tip_r, y1_s - tip_r, x1_s + tip_r, y1_s + tip_r], fill=(255, 244, 212, 255))
    st_np = np.asarray(stamen_layer, dtype=np.float32)
    canvas = _alpha_over(canvas, st_np[..., :3], (st_np[..., 3] / 255.0) * sq_cov)

    core_r = blossom_r * (0.145 if small_optical else 0.115)
    core_glow = np.exp(-((rp_bl / (core_r * 2.1)) ** 2)) * 0.72 * sq_cov
    canvas = _alpha_over(canvas, np.array([255.0, 224.0, 176.0], dtype=np.float32)[None, None, :], core_glow)
    core_cov = np.clip(0.5 - (rp_bl - core_r), 0.0, 1.0) * sq_cov
    core_t = np.clip(rp_bl / max(core_r, 1.0), 0.0, 1.0)[..., None]
    core_rgb = np.array([255.0, 253.0, 246.0], dtype=np.float32) * (1.0 - core_t) + gold_mid * core_t
    canvas = _alpha_over(canvas, core_rgb, core_cov)

    out_u8 = np.dstack([
        np.clip(np.rint(canvas[..., :3]), 0, 255).astype(np.uint8),
        np.clip(np.rint(canvas[..., 3] * 255.0), 0, 255).astype(np.uint8),
    ])
    out_u8[out_u8[..., 3] == 0, :3] = 0
    return Image.fromarray(out_u8, mode="RGBA")


def _render_chart_icon_master(ss: int = 1024, small_optical: bool = False) -> Image.Image:
    """Render '.sakura' chart icon: folded luminous glass music-scroll sheet + gold eighth-note + crimson sakura wax seal."""
    y, x = np.mgrid[0:ss, 0:ss].astype(np.float32)
    c = (ss - 1) * 0.5
    half = ss * 0.5
    nx = (x - c) / half
    ny = (y - c) / half

    canvas = np.zeros((ss, ss, 4), dtype=np.float32)

    # 1. Portrait Folded Luminous Glass Music-Scroll Sheet
    x0, x1 = (-0.73, 0.65) if small_optical else (-0.66, 0.58)
    y0, y1 = (-0.89, 0.87) if small_optical else (-0.85, 0.84)
    fold_n = 0.40 if small_optical else 0.38
    cx_s = 0.5 * (x0 + x1)
    cy_s = 0.5 * (y0 + y1)
    hw_s = 0.5 * (x1 - x0)
    hh_s = 0.5 * (y1 - y0)
    cr_s = 0.125

    qx_b = np.abs(nx - cx_s) - (hw_s - cr_s)
    qy_b = np.abs(ny - cy_s) - (hh_s - cr_s)
    sd_box_n = np.hypot(np.maximum(qx_b, 0.0), np.maximum(qy_b, 0.0)) + np.minimum(np.maximum(qx_b, qy_b), 0.0) - cr_s

    fx = x1 - fold_n
    fy = y0 + fold_n
    sd_cut_n = ((nx - fx) - (ny - y0)) * 0.70710678
    sd_sheet_px = np.maximum(sd_box_n, sd_cut_n) * half
    sheet_cov = np.clip(0.5 - sd_sheet_px, 0.0, 1.0)

    # Soft outer shadow/glow behind sheet
    if not small_optical:
        sh_doc = np.exp(-((np.maximum(sd_sheet_px, 0.0) / (ss * 0.030)) ** 2)) * 0.30
        canvas = _alpha_over(canvas, np.array([26.0, 20.0, 52.0], dtype=np.float32)[None, None, :], sh_doc)

    # Luminous twilight-indigo glass fill + aurora ribbon + specular sheen
    t_doc = np.clip((ny - y0) / (y1 - y0), 0.0, 1.0)[..., None]
    doc_top = np.array([18.0, 26.0, 56.0], dtype=np.float32)
    doc_bot = np.array([48.0, 30.0, 78.0], dtype=np.float32)
    doc_rgb = doc_top * (1.0 - t_doc) + doc_bot * t_doc
    ribbon = np.exp(-15.0 * ((ny + 0.14 - 0.16 * np.sin(nx * 3.1)) ** 2))
    doc_rgb += np.array([150.0, 128.0, 232.0], dtype=np.float32) * ribbon[..., None] * 0.24
    top_gleam = np.clip(1.0 - (ny - y0) * 1.6, 0.0, 1.0)[..., None]
    doc_rgb += np.array([220.0, 228.0, 255.0], dtype=np.float32) * (top_gleam ** 2.2) * 0.18
    canvas = _alpha_over(canvas, doc_rgb, sheet_cov)

    # Subtle golden musical staff lines on full-detail frames
    if not small_optical:
        staff_a = np.zeros((ss, ss), dtype=np.float32)
        in_staff_x = np.clip((nx - (x0 + 0.12)) * 28.0, 0.0, 1.0) * np.clip(((x1 - 0.12) - nx) * 28.0, 0.0, 1.0)
        for s_idx in range(5):
            sy_n = -0.44 + s_idx * 0.115
            wave_y = sy_n + 0.022 * np.sin(nx * 2.8 + 0.3)
            line_cov = np.clip(0.5 - (np.abs(ny - wave_y) * half - ss * 0.0022), 0.0, 1.0)
            staff_a = np.maximum(staff_a, line_cov * in_staff_x)
        canvas = _alpha_over(
            canvas,
            np.array([250.0, 216.0, 157.0], dtype=np.float32)[None, None, :],
            staff_a * sheet_cov * 0.28,
        )

    # Crisp gilded border on document sheet
    doc_rim_w = ss * (0.052 if small_optical else 0.022)
    doc_rim_cov = sheet_cov * np.clip((sd_sheet_px + doc_rim_w) + 0.5, 0.0, 1.0)
    gold_hi = np.array([255.0, 243.0, 210.0], dtype=np.float32)
    gold_mid = np.array([250.0, 216.0, 157.0], dtype=np.float32)
    gold_lo = np.array([202.0, 146.0, 74.0], dtype=np.float32)
    sheen_doc = np.clip(0.5 - 0.38 * nx - 0.44 * ny, 0.0, 1.0)[..., None]
    doc_rim_rgb = gold_lo * (1.0 - sheen_doc) + gold_hi * sheen_doc
    canvas = _alpha_over(canvas, doc_rim_rgb, doc_rim_cov)

    # Folded dog-ear flap shadow & frosted gold-glass triangle
    flap_pts = [
        (c + fx * half, c + y0 * half),
        (c + fx * half, c + fy * half),
        (c + x1 * half, c + fy * half),
    ]
    flap_c = Canvas512(ss)
    sd_flap = flap_c.sd_poly(flap_pts, round_r=ss * 0.010)
    sh_flap = np.exp(-((np.maximum(sd_flap - ss * 0.012, 0.0) / (ss * 0.026)) ** 2)) * sheet_cov * 0.55
    canvas = _alpha_over(canvas, np.array([6.0, 8.0, 22.0], dtype=np.float32)[None, None, :], sh_flap)

    flap_cov = np.clip(0.5 - sd_flap, 0.0, 1.0) * sheet_cov
    flap_grad = np.clip(((nx - fx) + (fy - ny)) / max(fold_n * 1.5, 1e-3), 0.0, 1.0)[..., None]
    flap_rgb = gold_mid * (1.0 - flap_grad * 0.5) + gold_hi * (flap_grad * 0.5)
    canvas = _alpha_over(canvas, flap_rgb, flap_cov)

    # 2. Gleaming Golden Eighth-Note (upper-left / center of document)
    note_c = Canvas512(ss)
    head_cx = c + (-0.23 if small_optical else -0.20) * half
    head_cy = c + (0.14 if small_optical else 0.13) * half
    head_rx = ss * (0.105 if small_optical else 0.090)
    head_ry = ss * (0.078 if small_optical else 0.066)
    sd_head = note_c.sd_ellipse(head_cx, head_cy, head_rx, head_ry, angle_deg=-24.0)

    stem_x = head_cx + head_rx * 0.78
    stem_top_y = c + (-0.49 if small_optical else -0.46) * half
    stem_w = ss * (0.056 if small_optical else 0.042)
    sd_stem = note_c.sd_segment(stem_x, head_cy - head_ry * 0.1, stem_x, stem_top_y, stem_w * 0.5)

    flag_pts = [
        (stem_x, stem_top_y),
        (stem_x + ss * 0.105, stem_top_y + ss * 0.065),
        (stem_x + ss * 0.155, stem_top_y + ss * 0.165),
        (stem_x + ss * 0.115, stem_top_y + ss * 0.255),
    ]
    sd_flag = note_c.sd_polyline(flag_pts, thickness=stem_w * 0.95)
    sd_note = np.minimum(sd_head, np.minimum(sd_stem, sd_flag))

    note_sh = np.exp(-((np.maximum(sd_note, 0.0) / (ss * 0.022)) ** 2)) * sheet_cov * 0.68
    canvas = _alpha_over(canvas, np.array([8.0, 9.0, 22.0], dtype=np.float32)[None, None, :], note_sh)

    note_cov = np.clip(0.5 - sd_note, 0.0, 1.0)
    note_t = np.clip((y - stem_top_y) / max(head_cy + head_ry - stem_top_y, 1.0), 0.0, 1.0)[..., None]
    note_rgb = gold_hi * (1.0 - note_t * 0.65) + np.array([232.0, 170.0, 84.0], dtype=np.float32) * (note_t * 0.65)
    canvas = _alpha_over(canvas, note_rgb, note_cov)

    # 3. Crimson-Pink Sakura Wax Seal Emblem (lower-right corner)
    seal_cx = c + (0.32 if small_optical else 0.31) * half
    seal_cy = c + (0.44 if small_optical else 0.43) * half
    seal_r = ss * (0.245 if small_optical else 0.225)
    dx_s = x - seal_cx
    dy_s = y - seal_cy
    rp_s = np.hypot(dx_s, dy_s)
    ang_s = np.arctan2(dy_s, dx_s)
    wax_wobble = 1.0 + (0.025 if small_optical else 0.036) * np.cos(10.0 * ang_s + 0.4)
    sd_seal = rp_s - seal_r * wax_wobble

    seal_sh = np.exp(-((np.maximum(sd_seal, 0.0) / (ss * 0.026)) ** 2)) * 0.65
    canvas = _alpha_over(canvas, np.array([8.0, 6.0, 18.0], dtype=np.float32)[None, None, :], seal_sh)

    seal_cov = np.clip(0.5 - sd_seal, 0.0, 1.0)
    seal_light = np.clip(0.5 - (0.55 * dx_s + 0.65 * dy_s) / max(seal_r * 1.4, 1.0), 0.0, 1.0)[..., None]
    crimson_lo = np.array([138.0, 24.0, 66.0], dtype=np.float32)
    crimson_hi = np.array([238.0, 74.0, 128.0], dtype=np.float32)
    seal_rgb = crimson_lo * (1.0 - seal_light) + crimson_hi * seal_light

    # Raised wax ridge ring & gilded accent
    ridge = np.exp(-(((rp_s - seal_r * 0.78) / (ss * 0.014)) ** 2)) * seal_cov
    seal_rgb = seal_rgb * (1.0 - ridge[..., None] * 0.42) + np.array([255.0, 162.0, 198.0], dtype=np.float32) * (ridge[..., None] * 0.42)
    seal_gold_rim = np.clip(0.5 - (np.abs(rp_s - seal_r * 0.84) - ss * (0.009 if small_optical else 0.005)), 0.0, 1.0) * seal_cov
    canvas = _alpha_over(canvas, seal_rgb, seal_cov)
    canvas = _alpha_over(canvas, np.broadcast_to(gold_mid, (ss, ss, 3)), seal_gold_rim * 0.78)

    # Stamped 5-petal sakura crest inside the wax seal
    sector = math.tau / 5.0
    loc_a = ((ang_s + math.pi * 0.5 + sector * 0.5) % sector) - sector * 0.5
    u_s = np.abs(loc_a) / (sector * 0.5)
    s_outer = seal_r * (0.62 if small_optical else 0.58)
    s_inner = s_outer * 0.30
    s_lobe = np.cos(u_s * math.pi * 0.5) ** 0.68
    s_cleft = 0.15 * np.exp(-30.0 * (u_s ** 2))
    sd_stamp = (rp_s - (s_inner + (s_outer - s_inner) * s_lobe - s_outer * s_cleft)) * 0.85
    stamp_cov = np.clip(0.5 - sd_stamp, 0.0, 1.0) * seal_cov
    stamp_t = np.clip(rp_s / max(s_outer, 1.0), 0.0, 1.0)[..., None]
    stamp_rgb = np.array([255.0, 248.0, 242.0], dtype=np.float32) * (1.0 - stamp_t * 0.45) + gold_hi * (stamp_t * 0.45)
    canvas = _alpha_over(canvas, stamp_rgb, stamp_cov)

    out_u8 = np.dstack([
        np.clip(np.rint(canvas[..., :3]), 0, 255).astype(np.uint8),
        np.clip(np.rint(canvas[..., 3] * 255.0), 0, 255).astype(np.uint8),
    ])
    out_u8[out_u8[..., 3] == 0, :3] = 0
    return Image.fromarray(out_u8, mode="RGBA")


def build_app_and_chart_icons() -> None:
    """Generate app_icon.png (512x512) and deterministic 9-frame sakura.ico & sakura_chart.ico."""
    app_master_1024 = _render_app_icon_master(ss=1024, small_optical=False)
    app_master_small = _render_app_icon_master(ss=512, small_optical=True)

    app_icon_512 = _downsample_rgba_premul(app_master_1024, app_master_small, 512, sharpen_small=False)
    app_icon_512.save(IMAGES_DIR / "app_icon.png", optimize=True)

    app_frames = [
        (sz, _downsample_rgba_premul(app_master_1024, app_master_small, sz, sharpen_small=True))
        for sz in ICO_FRAME_SIZES
    ]
    _pack_multi_frame_ico(app_frames, IMAGES_DIR / "sakura.ico")

    chart_master_1024 = _render_chart_icon_master(ss=1024, small_optical=False)
    chart_master_small = _render_chart_icon_master(ss=512, small_optical=True)
    chart_frames = [
        (sz, _downsample_rgba_premul(chart_master_1024, chart_master_small, sz, sharpen_small=True))
        for sz in ICO_FRAME_SIZES
    ]
    _pack_multi_frame_ico(chart_frames, IMAGES_DIR / "sakura_chart.ico")


# ============================================================================
# 5. Pure-White SDF Vector UI Icon Atlas (44 Icons, 512->128 Lanczos RGBA)
# ============================================================================

class Canvas512:
    """512x512 float32 signed-distance vector canvas within [64..448] safe inner box."""

    def __init__(self, ss: int = 512) -> None:
        self.ss = ss
        self.y, self.x = np.mgrid[0:ss, 0:ss].astype(np.float32)
        self.alpha = np.zeros((ss, ss), dtype=np.float32)

    @staticmethod
    def _cov(sd: np.ndarray) -> np.ndarray:
        return np.clip(0.5 - sd, 0.0, 1.0)

    def add(self, sd: np.ndarray) -> None:
        self.alpha = np.maximum(self.alpha, self._cov(sd))

    def sub(self, sd: np.ndarray) -> None:
        self.alpha = self.alpha * (1.0 - self._cov(sd))

    def sd_circle(self, cx: float, cy: float, r: float) -> np.ndarray:
        return np.hypot(self.x - cx, self.y - cy) - r

    def sd_ring(self, cx: float, cy: float, r: float, thickness: float) -> np.ndarray:
        return np.abs(np.hypot(self.x - cx, self.y - cy) - r) - thickness * 0.5

    def sd_ellipse(self, cx: float, cy: float, rx: float, ry: float, angle_deg: float = 0.0) -> np.ndarray:
        rad = math.radians(angle_deg)
        ca, sa = math.cos(rad), math.sin(rad)
        dx = self.x - cx
        dy = self.y - cy
        px = ca * dx + sa * dy
        py = -sa * dx + ca * dy
        qx = px / rx
        qy = py / ry
        f = np.hypot(qx, qy)
        grad = np.hypot(qx / rx, qy / ry)
        return np.where(f > 1e-5, (f - 1.0) * f / np.maximum(grad, 1e-5), -min(rx, ry))

    def sd_ellipse_ring(
        self, cx: float, cy: float, rx: float, ry: float, thickness: float, angle_deg: float = 0.0
    ) -> np.ndarray:
        return np.abs(self.sd_ellipse(cx, cy, rx, ry, angle_deg)) - thickness * 0.5

    def sd_segment(self, x1: float, y1: float, x2: float, y2: float, r: float) -> np.ndarray:
        vx, vy = x2 - x1, y2 - y1
        wx, wy = self.x - x1, self.y - y1
        denom = vx * vx + vy * vy
        if denom < 1e-6:
            return np.hypot(wx, wy) - r
        t = np.clip((wx * vx + wy * vy) / denom, 0.0, 1.0)
        return np.hypot(wx - t * vx, wy - t * vy) - r

    def sd_polyline(self, pts: list[tuple[float, float]], thickness: float, closed: bool = False) -> np.ndarray:
        r = thickness * 0.5
        sd = np.full((self.ss, self.ss), 1e6, dtype=np.float32)
        n = len(pts)
        limit = n if closed else n - 1
        for i in range(limit):
            x1, y1 = pts[i]
            x2, y2 = pts[(i + 1) % n]
            sd = np.minimum(sd, self.sd_segment(x1, y1, x2, y2, r))
        return sd

    def sd_rrect(self, cx: float, cy: float, hw: float, hh: float, cr: float | np.ndarray) -> np.ndarray:
        cr_clamped = np.minimum(cr, min(hw, hh))
        qx = np.abs(self.x - cx) - (hw - cr_clamped)
        qy = np.abs(self.y - cy) - (hh - cr_clamped)
        return np.hypot(np.maximum(qx, 0.0), np.maximum(qy, 0.0)) + np.minimum(np.maximum(qx, qy), 0.0) - cr_clamped

    def sd_arc_deg(self, cx: float, cy: float, r: float, deg0: float, deg1: float, thickness: float) -> np.ndarray:
        mid = math.radians(0.5 * (deg0 + deg1))
        half_ang = math.radians(0.5 * (deg1 - deg0))
        cm, sm = math.cos(mid), math.sin(mid)
        ch, sh = math.cos(half_ang), math.sin(half_ang)
        dx = self.x - cx
        dy = self.y - cy
        rx = cm * dx + sm * dy
        ry = np.abs(-sm * dx + cm * dy)
        in_sector = (sh * rx - ch * ry) >= 0.0
        d_ring = np.abs(np.hypot(rx, ry) - r)
        d_cap = np.hypot(rx - r * ch, ry - r * sh)
        return np.where(in_sector, d_ring, d_cap) - thickness * 0.5

    def sd_poly(self, pts: list[tuple[float, float]], round_r: float = 0.0) -> np.ndarray:
        n = len(pts)
        min_d2 = np.full((self.ss, self.ss), 1e12, dtype=np.float32)
        inside = np.zeros((self.ss, self.ss), dtype=bool)
        for i in range(n):
            x1, y1 = pts[i]
            x2, y2 = pts[(i + 1) % n]
            ex, ey = x2 - x1, y2 - y1
            wx, wy = self.x - x1, self.y - y1
            denom = max(ex * ex + ey * ey, 1e-6)
            t = np.clip((wx * ex + wy * ey) / denom, 0.0, 1.0)
            bx, by = wx - ex * t, wy - ey * t
            min_d2 = np.minimum(min_d2, bx * bx + by * by)
            safe_ey = ey if abs(ey) > 1e-6 else 1e-6
            cond = ((y1 > self.y) != (y2 > self.y)) & (self.x < ex * (self.y - y1) / safe_ey + x1)
            inside ^= cond
        return np.sqrt(min_d2) * np.where(inside, -1.0, 1.0) - round_r

    def add_arrowhead_at_angle(
        self, cx: float, cy: float, r: float, deg: float, clockwise: bool, wing_len: float, thickness: float
    ) -> None:
        rad = math.radians(deg)
        px = cx + r * math.cos(rad)
        py = cy + r * math.sin(rad)
        tx = -math.sin(rad) if clockwise else math.sin(rad)
        ty = math.cos(rad) if clockwise else -math.cos(rad)
        tip_x = px + tx * (wing_len * 0.18)
        tip_y = py + ty * (wing_len * 0.18)
        bx, by = -tx, -ty
        ang_w = math.radians(38.0)
        ca, sa = math.cos(ang_w), math.sin(ang_w)
        w1 = (tip_x + (ca * bx - sa * by) * wing_len, tip_y + (sa * bx + ca * by) * wing_len)
        w2 = (tip_x + (ca * bx + sa * by) * wing_len, tip_y + (-sa * bx + ca * by) * wing_len)
        self.add(self.sd_polyline([w1, (tip_x, tip_y), w2], thickness))

    def to_rgba_128(self) -> Image.Image:
        # Clamp outside safe pad [40..472] to keep clean transparent borders
        mask_u8 = np.clip(np.rint(self.alpha * 255.0), 0, 255).astype(np.uint8)
        mask_128 = Image.fromarray(mask_u8, mode="L").resize((128, 128), Image.Resampling.LANCZOS)
        a_128 = np.asarray(mask_128, dtype=np.uint8)
        rgba = np.empty((128, 128, 4), dtype=np.uint8)
        rgba[..., :3] = 255
        rgba[..., 3] = a_128
        return Image.fromarray(rgba, mode="RGBA")


def _star_vertices(cx: float, cy: float, outer_r: float, inner_r: float, points: int = 5) -> list[tuple[float, float]]:
    pts: list[tuple[float, float]] = []
    for i in range(points * 2):
        ang = i * (math.pi / points) - math.pi * 0.5
        rad = outer_r if (i % 2 == 0) else inner_r
        pts.append((cx + math.cos(ang) * rad, cy + math.sin(ang) * rad))
    return pts


def _draw_ui_icon(slug: str) -> Image.Image:
    c = Canvas512(512)
    sw = 36.0

    if slug == "play":
        c.add(c.sd_poly([(176.0, 126.0), (392.0, 256.0), (176.0, 386.0)], round_r=22.0))

    elif slug == "pause":
        c.add(c.sd_rrect(188.0, 256.0, 32.0, 140.0, 22.0))
        c.add(c.sd_rrect(324.0, 256.0, 32.0, 140.0, 22.0))

    elif slug == "stop":
        c.add(c.sd_rrect(256.0, 256.0, 132.0, 132.0, 32.0))

    elif slug == "replay":
        c.add(c.sd_arc_deg(256.0, 264.0, 122.0, -45.0, 248.0, sw))
        c.add_arrowhead_at_angle(256.0, 264.0, 122.0, 248.0, clockwise=True, wing_len=72.0, thickness=34.0)

    elif slug == "volume":
        c.add(c.sd_rrect(134.0, 256.0, 34.0, 54.0, 14.0))
        c.add(c.sd_poly([(148.0, 208.0), (244.0, 132.0), (244.0, 380.0), (148.0, 304.0)], round_r=14.0))
        c.add(c.sd_arc_deg(256.0, 256.0, 74.0, -42.0, 42.0, 32.0))
        c.add(c.sd_arc_deg(256.0, 256.0, 136.0, -48.0, 48.0, 32.0))

    elif slug == "music_note":
        c.add(c.sd_ellipse(158.0, 366.0, 48.0, 35.0, angle_deg=-20.0))
        c.add(c.sd_ellipse(330.0, 338.0, 48.0, 35.0, angle_deg=-20.0))
        c.add(c.sd_segment(194.0, 358.0, 194.0, 142.0, 16.0))
        c.add(c.sd_segment(366.0, 330.0, 366.0, 114.0, 16.0))
        c.add(c.sd_poly([(180.0, 132.0), (380.0, 104.0), (380.0, 166.0), (180.0, 194.0)], round_r=8.0))

    elif slug == "back":
        c.add(c.sd_segment(124.0, 256.0, 392.0, 256.0, 20.0))
        c.add(c.sd_polyline([(240.0, 136.0), (120.0, 256.0), (240.0, 376.0)], 40.0))

    elif slug == "forward":
        c.add(c.sd_segment(120.0, 256.0, 388.0, 256.0, 20.0))
        c.add(c.sd_polyline([(272.0, 136.0), (392.0, 256.0), (272.0, 376.0)], 40.0))

    elif slug == "chevron_left":
        c.add(c.sd_polyline([(316.0, 120.0), (180.0, 256.0), (316.0, 392.0)], 42.0))

    elif slug == "chevron_right":
        c.add(c.sd_polyline([(196.0, 120.0), (332.0, 256.0), (196.0, 392.0)], 42.0))

    elif slug == "chevron_up":
        c.add(c.sd_polyline([(120.0, 316.0), (256.0, 180.0), (392.0, 316.0)], 42.0))

    elif slug == "chevron_down":
        c.add(c.sd_polyline([(120.0, 196.0), (256.0, 332.0), (392.0, 196.0)], 42.0))

    elif slug == "home":
        c.add(c.sd_polyline([(96.0, 248.0), (256.0, 108.0), (416.0, 248.0)], 38.0))
        c.add(c.sd_polyline([(144.0, 216.0), (144.0, 398.0), (368.0, 398.0), (368.0, 216.0)], 34.0))
        c.add(c.sd_polyline([(220.0, 398.0), (220.0, 290.0), (292.0, 290.0), (292.0, 398.0)], 30.0))

    elif slug == "external":
        box_ring = np.abs(c.sd_rrect(228.0, 284.0, 120.0, 120.0, 32.0)) - 17.0
        c.add(box_ring)
        c.sub(c.sd_rrect(344.0, 168.0, 92.0, 92.0, 12.0))
        c.add(c.sd_segment(236.0, 276.0, 396.0, 116.0, 18.0))
        c.add(c.sd_polyline([(284.0, 116.0), (396.0, 116.0), (396.0, 228.0)], 36.0))

    elif slug == "check":
        c.add(c.sd_polyline([(112.0, 268.0), (212.0, 368.0), (400.0, 156.0)], 44.0))

    elif slug == "close":
        c.add(c.sd_segment(136.0, 136.0, 376.0, 376.0, 22.0))
        c.add(c.sd_segment(376.0, 136.0, 136.0, 376.0, 22.0))

    elif slug == "warning":
        c.add(c.sd_polyline([(256.0, 108.0), (412.0, 392.0), (100.0, 392.0)], 34.0, closed=True))
        c.add(c.sd_segment(256.0, 204.0, 256.0, 294.0, 18.0))
        c.add(c.sd_circle(256.0, 344.0, 20.0))

    elif slug == "info":
        c.add(c.sd_ring(256.0, 256.0, 162.0, 34.0))
        c.add(c.sd_circle(256.0, 172.0, 21.0))
        c.add(c.sd_segment(256.0, 234.0, 256.0, 344.0, 19.0))

    elif slug == "online_dot":
        c.add(c.sd_circle(256.0, 256.0, 98.0))
        c.add(c.sd_ring(256.0, 256.0, 158.0, 26.0))

    elif slug == "offline_ring":
        c.add(c.sd_ring(256.0, 256.0, 146.0, 38.0))
        c.add(c.sd_segment(204.0, 256.0, 308.0, 256.0, 18.0))

    elif slug == "sync_spin":
        c.add(c.sd_arc_deg(256.0, 256.0, 120.0, 202.0, 336.0, 34.0))
        c.add_arrowhead_at_angle(256.0, 256.0, 120.0, 336.0, clockwise=True, wing_len=66.0, thickness=32.0)
        c.add(c.sd_arc_deg(256.0, 256.0, 120.0, 22.0, 156.0, 34.0))
        c.add_arrowhead_at_angle(256.0, 256.0, 120.0, 156.0, clockwise=True, wing_len=66.0, thickness=32.0)

    elif slug == "doctor":
        shield_pts = [
            (256.0, 96.0),
            (392.0, 144.0),
            (384.0, 276.0),
            (256.0, 412.0),
            (128.0, 276.0),
            (120.0, 144.0),
        ]
        c.add(c.sd_polyline(shield_pts, 32.0, closed=True))
        c.add(c.sd_rrect(256.0, 248.0, 26.0, 84.0, 13.0))
        c.add(c.sd_rrect(256.0, 248.0, 84.0, 26.0, 13.0))

    elif slug == "star_filled":
        c.add(c.sd_poly(_star_vertices(256.0, 264.0, 174.0, 74.0, 5), round_r=10.0))

    elif slug == "star_outline":
        c.add(c.sd_polyline(_star_vertices(256.0, 264.0, 168.0, 74.0, 5), 32.0, closed=True))

    elif slug == "sparkle":
        c.add(c.sd_poly(_star_vertices(238.0, 274.0, 158.0, 44.0, 4), round_r=8.0))
        c.add(c.sd_poly(_star_vertices(368.0, 144.0, 62.0, 18.0, 4), round_r=5.0))

    elif slug == "trophy":
        cr_cup = np.where(c.y > 196.0, 90.0, 18.0)
        cup_outer = c.sd_rrect(256.0, 196.0, 96.0, 88.0, cr_cup)
        cr_in = np.where(c.y > 192.0, 58.0, 8.0)
        cup_inner = c.sd_rrect(256.0, 192.0, 62.0, 56.0, cr_in)
        c.add(np.maximum(cup_outer, -cup_inner))
        c.add(c.sd_arc_deg(158.0, 188.0, 44.0, 95.0, 265.0, 28.0))
        c.add(c.sd_arc_deg(354.0, 188.0, 44.0, -85.0, 85.0, 28.0))
        c.add(c.sd_circle(256.0, 190.0, 20.0))
        c.add(c.sd_segment(256.0, 284.0, 256.0, 386.0, 18.0))
        c.add(c.sd_segment(168.0, 394.0, 344.0, 394.0, 19.0))

    elif slug == "crown":
        crown_pts = [
            (116.0, 336.0),
            (98.0, 184.0),
            (192.0, 258.0),
            (256.0, 136.0),
            (320.0, 258.0),
            (414.0, 184.0),
            (396.0, 336.0),
        ]
        c.add(c.sd_poly(crown_pts, round_r=10.0))
        c.add(c.sd_circle(98.0, 160.0, 20.0))
        c.add(c.sd_circle(256.0, 114.0, 22.0))
        c.add(c.sd_circle(414.0, 160.0, 20.0))
        c.add(c.sd_rrect(256.0, 384.0, 142.0, 18.0, 14.0))

    elif slug == "rival_swords":
        # Sword 2 (bottom-right hilt to top-left tip)
        c.add(c.sd_segment(340.0, 340.0, 124.0, 124.0, 16.0))
        c.add(c.sd_segment(304.0, 376.0, 376.0, 304.0, 14.0))
        c.add(c.sd_segment(340.0, 340.0, 396.0, 396.0, 13.0))
        # Clean crossing gap around Sword 1 blade
        c.sub(c.sd_segment(172.0, 340.0, 388.0, 124.0, 30.0))
        # Sword 1 (bottom-left hilt to top-right tip)
        c.add(c.sd_segment(172.0, 340.0, 388.0, 124.0, 16.0))
        c.add(c.sd_segment(136.0, 304.0, 208.0, 376.0, 14.0))
        c.add(c.sd_segment(172.0, 340.0, 116.0, 396.0, 13.0))

    elif slug == "dan_crest":
        hex_pts = [
            (256.0 + 168.0 * math.cos(i * math.pi / 3.0 - math.pi / 2.0),
             256.0 + 168.0 * math.sin(i * math.pi / 3.0 - math.pi / 2.0))
            for i in range(6)
        ]
        c.add(c.sd_polyline(hex_pts, 30.0, closed=True))
        blossom_m = draw_sakura_blossom_mask(512, 108.0, 36.0)
        c.alpha = np.maximum(c.alpha, np.clip((blossom_m - 0.35) * 3.0, 0.0, 1.0))
        c.sub(c.sd_circle(256.0, 256.0, 22.0))

    elif slug == "search":
        c.add(c.sd_ring(228.0, 228.0, 114.0, 36.0))
        c.add(c.sd_segment(310.0, 310.0, 398.0, 398.0, 21.0))

    elif slug == "filter":
        funnel_pts = [
            (104.0, 128.0),
            (408.0, 128.0),
            (292.0, 266.0),
            (292.0, 392.0),
            (220.0, 360.0),
            (220.0, 266.0),
        ]
        c.add(c.sd_polyline(funnel_pts, 32.0, closed=True))

    elif slug == "sort":
        c.add(c.sd_segment(176.0, 384.0, 176.0, 128.0, 18.0))
        c.add(c.sd_polyline([(116.0, 190.0), (176.0, 126.0), (236.0, 190.0)], 34.0))
        c.add(c.sd_segment(336.0, 128.0, 336.0, 384.0, 18.0))
        c.add(c.sd_polyline([(276.0, 322.0), (336.0, 386.0), (396.0, 322.0)], 34.0))

    elif slug == "folder":
        folder_pts = [
            (98.0, 142.0),
            (214.0, 142.0),
            (250.0, 184.0),
            (414.0, 184.0),
            (414.0, 382.0),
            (98.0, 382.0),
        ]
        c.add(c.sd_polyline(folder_pts, 32.0, closed=True))
        c.add(c.sd_segment(98.0, 232.0, 414.0, 232.0, 14.0))

    elif slug == "download":
        c.add(c.sd_segment(256.0, 108.0, 256.0, 314.0, 19.0))
        c.add(c.sd_polyline([(168.0, 228.0), (256.0, 318.0), (344.0, 228.0)], 36.0))
        c.add(c.sd_polyline([(112.0, 316.0), (112.0, 394.0), (400.0, 394.0), (400.0, 316.0)], 34.0))

    elif slug == "upload":
        c.add(c.sd_segment(256.0, 318.0, 256.0, 112.0, 19.0))
        c.add(c.sd_polyline([(168.0, 198.0), (256.0, 108.0), (344.0, 198.0)], 36.0))
        c.add(c.sd_polyline([(112.0, 316.0), (112.0, 394.0), (400.0, 394.0), (400.0, 316.0)], 34.0))

    elif slug == "settings":
        c.add(c.sd_circle(256.0, 256.0, 132.0))
        for i in range(8):
            ang = i * (math.pi / 4.0)
            ca, sa = math.cos(ang), math.sin(ang)
            tx, ty = 256.0 + ca * 144.0, 256.0 + sa * 144.0
            dx_g, dy_g = c.x - tx, c.y - ty
            px_g = ca * dx_g + sa * dy_g
            py_g = -sa * dx_g + ca * dy_g
            qx_g = np.abs(px_g) - 18.0
            qy_g = np.abs(py_g) - 14.0
            sd_tooth = np.hypot(np.maximum(qx_g, 0.0), np.maximum(qy_g, 0.0)) + np.minimum(np.maximum(qx_g, qy_g), 0.0) - 12.0
            c.add(sd_tooth)
        c.sub(c.sd_circle(256.0, 256.0, 54.0))

    elif slug == "display":
        c.add(np.abs(c.sd_rrect(256.0, 222.0, 158.0, 106.0, 28.0)) - 17.0)
        c.add(c.sd_segment(228.0, 250.0, 284.0, 194.0, 13.0))
        c.add(c.sd_segment(256.0, 328.0, 256.0, 392.0, 18.0))
        c.add(c.sd_segment(174.0, 392.0, 338.0, 392.0, 18.0))

    elif slug == "controls":
        for y_tr, knob_x in ((152.0, 204.0), (256.0, 316.0), (360.0, 192.0)):
            c.add(c.sd_segment(108.0, y_tr, 404.0, y_tr, 14.0))
            c.sub(c.sd_circle(knob_x, y_tr, 44.0))
            c.add(c.sd_ring(knob_x, y_tr, 32.0, 24.0))

    elif slug == "palette":
        c.add(c.sd_circle(256.0, 256.0, 166.0))
        c.sub(c.sd_circle(394.0, 290.0, 54.0))
        for wx, wy in ((176.0, 206.0), (232.0, 150.0), (312.0, 174.0), (168.0, 294.0)):
            c.sub(c.sd_circle(wx, wy, 24.0))
        c.sub(c.sd_circle(306.0, 328.0, 30.0))

    elif slug == "data":
        c.add(c.sd_ellipse_ring(256.0, 146.0, 136.0, 46.0, 32.0))
        c.add(c.sd_segment(120.0, 146.0, 120.0, 366.0, 16.0))
        c.add(c.sd_segment(392.0, 146.0, 392.0, 366.0, 16.0))
        mid_ell = c.sd_ellipse_ring(256.0, 256.0, 136.0, 46.0, 30.0)
        c.add(np.where(c.y >= 256.0, mid_ell, 1e6))
        bot_ell = c.sd_ellipse_ring(256.0, 366.0, 136.0, 46.0, 32.0)
        c.add(np.where(c.y >= 366.0, bot_ell, 1e6))

    elif slug in ("eye", "eye_off"):
        c.add(c.sd_arc_deg(256.0, 340.48, 184.48, 207.25, 332.75, 34.0))
        c.add(c.sd_arc_deg(256.0, 171.52, 184.48, 27.25, 152.75, 34.0))
        c.add(c.sd_circle(256.0, 256.0, 54.0))
        c.sub(c.sd_circle(274.0, 238.0, 16.0))
        if slug == "eye_off":
            c.sub(c.sd_segment(112.0, 112.0, 400.0, 400.0, 34.0))
            c.add(c.sd_segment(112.0, 112.0, 400.0, 400.0, 18.0))

    elif slug == "lock":
        c.add(c.sd_arc_deg(256.0, 172.0, 74.0, 180.0, 360.0, 34.0))
        c.add(c.sd_segment(182.0, 172.0, 182.0, 236.0, 17.0))
        c.add(c.sd_segment(330.0, 172.0, 330.0, 236.0, 17.0))
        c.add(np.abs(c.sd_rrect(256.0, 320.0, 124.0, 88.0, 26.0)) - 17.0)
        c.add(c.sd_circle(256.0, 308.0, 20.0))
        c.add(c.sd_segment(256.0, 308.0, 256.0, 348.0, 12.0))

    elif slug == "edit_pen":
        barrel_pts = [
            (344.0, 112.0),
            (400.0, 168.0),
            (212.0, 356.0),
            (120.0, 392.0),
            (156.0, 300.0),
        ]
        c.add(c.sd_polyline(barrel_pts, 30.0, closed=True))
        c.add(c.sd_segment(302.0, 154.0, 358.0, 210.0, 14.0))
        c.add(c.sd_segment(248.0, 396.0, 400.0, 396.0, 16.0))

    else:
        raise ValueError(f"Unhandled UI icon slug: {slug}")

    return c.to_rgba_128()


def build_ui_icon_atlas() -> None:
    """Generate all 44 pure-white (255,255,255) 128x128 RGBA UI icons in resources/images/ui/icons/."""
    for slug in UI_ICON_SLUGS:
        icon_img = _draw_ui_icon(slug)
        icon_img.save(UI_ICONS_DIR / f"{slug}.png", optimize=True)


def main() -> None:
    ensure_dirs()
    build_radial_glow()
    build_anamorphic_streak()
    build_bokeh_disc()
    build_starburst()
    build_shockwave_ring()
    build_sakura_petals()
    build_sakura_crest()
    build_rank_emblems()
    build_backgrounds_and_covers()
    build_app_and_chart_icons()
    build_ui_icon_atlas()
    print("Generated Sakura Luminous Glass & Moonlit Ink-Sakura assets successfully.")


if __name__ == "__main__":
    main()
