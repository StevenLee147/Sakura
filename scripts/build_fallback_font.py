"""Deterministic TrueType fallback symbol & CJK supplement font builder for Sakura.

Inspects resources/fonts/NotoSansSC-Regular.ttf cmap coverage and builds
resources/fonts/SakuraFallback-Regular.ttf (unitsPerEm=1000, ascent=880,
descent=-120, Format 4 + Format 12 cmap) with clean vector outlines.
"""

from __future__ import annotations

import hashlib
import math
import sys
from pathlib import Path
from typing import Callable, Iterable

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from fontTools.ttLib.tables._c_m_a_p import CmapSubtable, table__c_m_a_p
from PIL import Image, ImageDraw, ImageFont

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")

ROOT = Path(__file__).resolve().parents[1]
FONTS_DIR = ROOT / "resources" / "fonts"
NOTO_REG_PATH = FONTS_DIR / "NotoSansSC-Regular.ttf"
OUTPUT_TTF_PATH = FONTS_DIR / "SakuraFallback-Regular.ttf"

UPM = 1000
ASCENT = 880
DESCENT = -120
LINE_GAP = 0
CX = 500.0
CY = 380.0
DEFAULT_ADVANCE = 1000

# Fixed Mac-epoch timestamp (2025-01-01T00:00:00Z) for byte-for-byte determinism.
DETERMINISTIC_MAC_EPOCH = 3818457600

Point = tuple[float, float]
ContourSpec = tuple[list[Point], bool]  # (points, is_hole)


# ============================================================================
# Geometry & Winding Utilities (TrueType Y-up: outer=CW/area<0, hole=CCW/area>0)
# ============================================================================

def clean_int_ring(pts: Iterable[Point]) -> list[tuple[int, int]]:
    raw = [(int(round(x)), int(round(y))) for x, y in pts]
    dedup: list[tuple[int, int]] = []
    for pt in raw:
        if not dedup or dedup[-1] != pt:
            dedup.append(pt)
    if len(dedup) > 1 and dedup[0] == dedup[-1]:
        dedup.pop()

    # Prune strictly collinear interior points to keep TrueType outlines crisp.
    changed = True
    while changed and len(dedup) >= 3:
        changed = False
        nxt: list[tuple[int, int]] = []
        n = len(dedup)
        for i in range(n):
            p0 = dedup[(i - 1) % n]
            p1 = dedup[i]
            p2 = dedup[(i + 1) % n]
            dx1, dy1 = p1[0] - p0[0], p1[1] - p0[1]
            dx2, dy2 = p2[0] - p1[0], p2[1] - p1[1]
            cross = dx1 * dy2 - dy1 * dx2
            dot = dx1 * dx2 + dy1 * dy2
            if cross == 0 and dot >= 0:
                changed = True
                continue
            nxt.append(p1)
        dedup = nxt
    return dedup


def signed_area_2x(pts: list[tuple[int, int]]) -> int:
    n = len(pts)
    if n < 3:
        return 0
    acc = 0
    for i in range(n):
        x1, y1 = pts[i]
        x2, y2 = pts[(i + 1) % n]
        acc += x1 * y2 - x2 * y1
    return acc


def orient_contour(pts: Iterable[Point], is_hole: bool = False) -> list[tuple[int, int]]:
    ring = clean_int_ring(pts)
    if len(ring) < 3:
        raise ValueError(f"Degenerate contour with {len(ring)} points")
    area2 = signed_area_2x(ring)
    if area2 == 0:
        raise ValueError("Zero-area degenerate contour")
    # In Y-up coordinates: CW has signed_area < 0; CCW has signed_area > 0.
    if not is_hole and area2 > 0:
        ring.reverse()
    elif is_hole and area2 < 0:
        ring.reverse()
    return ring


def contours_to_glyph(contours: list[ContourSpec]):
    pen = TTGlyphPen(None)
    for pts, is_hole in contours:
        ring = orient_contour(pts, is_hole=is_hole)
        pen.moveTo(ring[0])
        for pt in ring[1:]:
            pen.lineTo(pt)
        pen.closePath()
    return pen.glyph()


def rotate_pts(pts: Iterable[Point], deg: float, cx: float = CX, cy: float = CY) -> list[Point]:
    rad = math.radians(deg)
    c, s = math.cos(rad), math.sin(rad)
    out: list[Point] = []
    for x, y in pts:
        dx, dy = x - cx, y - cy
        out.append((cx + dx * c - dy * s, cy + dx * s + dy * c))
    return out


def mirror_x(pts: Iterable[Point], cx: float = CX) -> list[Point]:
    return [(2.0 * cx - x, y) for x, y in pts]


def translate_pts(pts: Iterable[Point], dx: float, dy: float) -> list[Point]:
    return [(x + dx, y + dy) for x, y in pts]


def scale_pts(pts: Iterable[Point], sx: float, sy: float | None = None, cx: float = CX, cy: float = CY) -> list[Point]:
    if sy is None:
        sy = sx
    return [(cx + (x - cx) * sx, cy + (y - cy) * sy) for x, y in pts]


def rect_pts(x0: float, y0: float, x1: float, y1: float) -> list[Point]:
    return [(x0, y0), (x0, y1), (x1, y1), (x1, y0)]


def rounded_rect_pts(x0: float, y0: float, x1: float, y1: float, r: float, segs: int = 8) -> list[Point]:
    r = min(r, 0.5 * (x1 - x0), 0.5 * (y1 - y0))
    pts: list[Point] = []
    # Clockwise in Y-up: top-left -> top-right -> bottom-right -> bottom-left
    corners = [
        (x0 + r, y1 - r, 180.0, 90.0),
        (x1 - r, y1 - r, 90.0, 0.0),
        (x1 - r, y0 + r, 0.0, -90.0),
        (x0 + r, y0 + r, -90.0, -180.0),
    ]
    for ccx, ccy, a0, a1 in corners:
        for i in range(segs + 1):
            ang = math.radians(a0 + (a1 - a0) * (i / segs))
            pts.append((ccx + r * math.cos(ang), ccy + r * math.sin(ang)))
    return pts


def circle_pts(cx: float, cy: float, r: float, n: int = 48) -> list[Point]:
    # Clockwise in Y-up
    return [
        (cx + r * math.cos(-2.0 * math.pi * i / n), cy + r * math.sin(-2.0 * math.pi * i / n))
        for i in range(n)
    ]


def ellipse_pts(cx: float, cy: float, rx: float, ry: float, tilt_deg: float = 0.0, n: int = 40) -> list[Point]:
    base = [
        (cx + rx * math.cos(-2.0 * math.pi * i / n), cy + ry * math.sin(-2.0 * math.pi * i / n))
        for i in range(n)
    ]
    return rotate_pts(base, tilt_deg, cx, cy) if tilt_deg != 0.0 else base


def inset_cw_polygon(pts: list[Point], inset: float) -> list[Point]:
    """Offsets a CW Y-up polygon inward by uniform perpendicular distance `inset`."""
    ring = [(float(x), float(y)) for x, y in orient_contour(pts, is_hole=False)]
    n = len(ring)
    normals: list[Point] = []
    for i in range(n):
        x1, y1 = ring[i]
        x2, y2 = ring[(i + 1) % n]
        dx, dy = x2 - x1, y2 - y1
        length = math.hypot(dx, dy)
        if length < 1e-6:
            normals.append((0.0, -1.0))
        else:
            # For CW in Y-up, inward normal to edge (dx, dy) is (dy, -dx) / len
            normals.append((dy / length, -dx / length))

    out: list[Point] = []
    for i in range(n):
        n_prev = normals[(i - 1) % n]
        n_curr = normals[i]
        bx = n_prev[0] + n_curr[0]
        by = n_prev[1] + n_curr[1]
        blen = math.hypot(bx, by)
        if blen < 1e-6:
            nx, ny = n_curr
            scale = inset
        else:
            nx, ny = bx / blen, by / blen
            denom = max(0.28, nx * n_curr[0] + ny * n_curr[1])
            scale = inset / denom
        out.append((ring[i][0] + nx * scale, ring[i][1] + ny * scale))
    return out


# ============================================================================
# Glyph Shape Builders
# ============================================================================

def right_arrow_base(scale: float = 1.0) -> list[Point]:
    # Crisp modern UI right-pointing arrow centered at (CX, CY)
    rel: list[Point] = [
        (-375, 48),
        (198, 48),
        (80, 166),
        (142, 228),
        (375, 0),
        (142, -228),
        (80, -166),
        (198, -48),
        (-375, -48),
    ]
    return [(CX + x * scale, CY + y * scale) for x, y in rel]


def double_arrow_horiz() -> list[Point]:
    rel: list[Point] = [
        (-176, 44),
        (176, 44),
        (78, 142),
        (134, 198),
        (392, 0),
        (134, -198),
        (78, -142),
        (176, -44),
        (-176, -44),
        (-78, -142),
        (-134, -198),
        (-392, 0),
        (-134, 198),
        (-78, 142),
    ]
    return [(CX + x, CY + y) for x, y in rel]


def hook_left_arrow() -> list[Point]:
    # U+21A9: Top arm going right -> right U-turn -> bottom shaft going left -> left chevron head
    ucx, ucy = 635.0, 445.0
    r_out, r_in = 225.0, 137.0  # stroke = 88, top bar [582, 670], bottom shaft [220, 308]
    pts: list[Point] = [(300.0, ucy + r_out)]
    # Outer U-turn from +90 deg clockwise to -90 deg
    for i in range(25):
        ang = math.radians(90.0 - 180.0 * (i / 24.0))
        pts.append((ucx + r_out * math.cos(ang), ucy + r_out * math.sin(ang)))
    # Bottom edge going left into lower arrowhead wing
    y_mid = ucy - 0.5 * (r_out + r_in)  # 264.0
    half_s = 0.5 * (r_out - r_in)       # 44.0
    pts.extend([
        (312.0, y_mid - half_s),
        (408.0, y_mid - half_s - 96.0),
        (350.0, y_mid - half_s - 154.0),
        (125.0, y_mid),
        (350.0, y_mid + half_s + 154.0),
        (408.0, y_mid + half_s + 96.0),
        (312.0, y_mid + half_s),
    ])
    # Inner U-turn from -90 deg counter-clockwise to +90 deg
    for i in range(25):
        ang = math.radians(-90.0 + 180.0 * (i / 24.0))
        pts.append((ucx + r_in * math.cos(ang), ucy + r_in * math.sin(ang)))
    pts.append((300.0, ucy + r_in))
    return pts


def open_circle_arrow_cw(rot_deg: float = 0.0) -> list[Point]:
    # Clockwise circular arc with integrated triangular arrowhead at the end.
    r_mid = 295.0
    half_t = 44.0
    r_out = r_mid + half_t
    r_in = r_mid - half_t
    start_deg = 38.0
    end_deg = -252.0  # 290-degree clockwise sweep ending at +108 deg
    tip_deg = -286.0
    steps = 44

    pts: list[Point] = []
    for i in range(steps + 1):
        a = math.radians(start_deg + (end_deg - start_deg) * (i / steps))
        pts.append((CX + r_out * math.cos(a), CY + r_out * math.sin(a)))

    a_end = math.radians(end_deg)
    a_tip = math.radians(tip_deg)
    pts.append((CX + (r_mid + 122.0) * math.cos(a_end), CY + (r_mid + 122.0) * math.sin(a_end)))
    pts.append((CX + r_mid * math.cos(a_tip), CY + r_mid * math.sin(a_tip)))
    pts.append((CX + (r_mid - 122.0) * math.cos(a_end), CY + (r_mid - 122.0) * math.sin(a_end)))

    for i in range(steps, -1, -1):
        a = math.radians(start_deg + (end_deg - start_deg) * (i / steps))
        pts.append((CX + r_in * math.cos(a), CY + r_in * math.sin(a)))

    return rotate_pts(pts, rot_deg) if rot_deg != 0.0 else pts


def arc_ring_pts(cx: float, cy: float, r_in: float, r_out: float, start_deg: float, end_deg: float, steps: int = 44) -> list[Point]:
    pts: list[Point] = []
    for i in range(steps + 1):
        a = math.radians(start_deg + (end_deg - start_deg) * (i / steps))
        pts.append((cx + r_out * math.cos(a), cy + r_out * math.sin(a)))
    for i in range(steps, -1, -1):
        a = math.radians(start_deg + (end_deg - start_deg) * (i / steps))
        pts.append((cx + r_in * math.cos(a), cy + r_in * math.sin(a)))
    return pts


def triangle_up_pts(r: float = 385.0, cx: float = CX, cy: float = CY) -> list[Point]:
    # Balanced visual triangle centered in em box
    h = r * 1.68
    half_w = r * 0.98
    y_bot = cy - h * 0.44
    y_top = cy + h * 0.56
    return [(cx - half_w, y_bot), (cx, y_top), (cx + half_w, y_bot)]


def triangle_right_pts(r: float = 385.0, cx: float = CX, cy: float = CY) -> list[Point]:
    w = r * 1.64
    half_h = r * 0.96
    x_left = cx - w * 0.45
    x_right = cx + w * 0.55
    return [(x_left, cy - half_h), (x_left, cy + half_h), (x_right, cy)]


def star_5_pts(r_out: float = 405.0, r_in: float = 158.0, cx: float = CX, cy: float = CY) -> list[Point]:
    pts: list[Point] = []
    for i in range(10):
        r = r_out if i % 2 == 0 else r_in
        ang = math.radians(90.0 - 36.0 * i)  # CW starting at 12 o'clock
        pts.append((cx + r * math.cos(ang), cy + r * math.sin(ang)))
    return pts


def star_4_concave_pts(r_tip: float = 415.0, r_waist: float = 112.0, cx: float = CX, cy: float = CY, segs: int = 8) -> list[Point]:
    # Smooth 4-pointed concave sparkle star using quadratic Bezier sampling per quadrant
    tips = [
        (cx, cy + r_tip),
        (cx + r_tip, cy),
        (cx, cy - r_tip),
        (cx - r_tip, cy),
    ]
    waists = [
        (cx + r_waist, cy + r_waist),
        (cx + r_waist, cy - r_waist),
        (cx - r_waist, cy - r_waist),
        (cx - r_waist, cy + r_waist),
    ]
    pts: list[Point] = []
    for q in range(4):
        p0 = tips[q]
        ctrl = waists[q]
        p2 = tips[(q + 1) % 4]
        for s in range(segs):
            t = s / segs
            omt = 1.0 - t
            x = omt * omt * p0[0] + 2.0 * omt * t * ctrl[0] + t * t * p2[0]
            y = omt * omt * p0[1] + 2.0 * omt * t * ctrl[1] + t * t * p2[1]
            pts.append((x, y))
    return pts


def eighth_note_single() -> list[ContourSpec]:
    # Single-contour eighth note (oval head + vertical stem + sweeping curved flag)
    # Notehead center (385, 135), stem x in [456, 522] up to y=785
    pts: list[Point] = [
        (456.0, 212.0),
        (456.0, 785.0),
        (522.0, 785.0),
    ]
    # Outer flag Bezier from (522, 785) -> (770, 620) -> (700, 320)
    p0, p1, p2, p3 = (522.0, 785.0), (668.0, 715.0), (772.0, 560.0), (692.0, 325.0)
    for i in range(1, 17):
        t = i / 16.0
        u = 1.0 - t
        pts.append((
            u**3 * p0[0] + 3 * u**2 * t * p1[0] + 3 * u * t**2 * p2[0] + t**3 * p3[0],
            u**3 * p0[1] + 3 * u**2 * t * p1[1] + 3 * u * t**2 * p2[1] + t**3 * p3[1],
        ))
    pts.append((642.0, 348.0))
    # Inner flag Bezier back up to right stem edge (522, 625)
    q0, q1, q2 = (642.0, 348.0), (702.0, 515.0), (522.0, 628.0)
    for i in range(1, 13):
        t = i / 12.0
        u = 1.0 - t
        pts.append((
            u**2 * q0[0] + 2 * u * t * q1[0] + t**2 * q2[0],
            u**2 * q0[1] + 2 * u * t * q1[1] + t**2 * q2[1],
        ))
    # Down right stem edge into tilted oval notehead
    hcx, hcy, rx, ry, tilt = 384.0, 132.0, 148.0, 102.0, math.radians(22.0)
    ct, st = math.cos(tilt), math.sin(tilt)
    # Parameter angles on tilted ellipse from ~+10 deg CW around bottom/left/top to ~+66 deg
    for i in range(29):
        ang = math.radians(10.0 - 304.0 * (i / 28.0))
        ex, ey = rx * math.cos(ang), ry * math.sin(ang)
        pts.append((hcx + ex * ct - ey * st, hcy + ex * st + ey * ct))
    return [(pts, False)]


def beamed_notes(double_beam: bool = False) -> list[ContourSpec]:
    # Non-self-intersecting beamed eighth/sixteenth notes
    l_cx, l_cy = 248.0, 122.0
    r_cx, r_cy = 676.0, 182.0
    rx, ry = 128.0, 90.0
    tilt = math.radians(20.0)
    ct, st = math.cos(tilt), math.sin(tilt)

    l_stem_l, l_stem_r = 308.0, 368.0
    r_stem_l, r_stem_r = 736.0, 796.0
    top_l_y, top_r_y = (708.0, 796.0) if double_beam else (686.0, 776.0)
    bot_l_y, bot_r_y = (452.0, 540.0) if double_beam else (574.0, 664.0)

    pts: list[Point] = [
        (l_stem_l, 198.0),
        (l_stem_l, top_l_y),
        (r_stem_r, top_r_y),
        (r_stem_r, 206.0),
    ]
    # Right notehead CW sweep from right tangent around bottom/left/top to inner stem x=736
    for i in range(25):
        ang = math.radians(8.0 - 300.0 * (i / 24.0))
        ex, ey = rx * math.cos(ang), ry * math.sin(ang)
        pts.append((r_cx + ex * ct - ey * st, r_cy + ex * st + ey * ct))

    pts.extend([
        (r_stem_l, 256.0),
        (r_stem_l, bot_r_y),
        (l_stem_r, bot_l_y),
        (l_stem_r, 146.0),
    ])
    # Left notehead CW sweep from right tangent around bottom/left/top back to outer stem x=308
    for i in range(25):
        ang = math.radians(8.0 - 300.0 * (i / 24.0))
        ex, ey = rx * math.cos(ang), ry * math.sin(ang)
        pts.append((l_cx + ex * ct - ey * st, l_cy + ex * st + ey * ct))

    contours: list[ContourSpec] = [(pts, False)]
    if double_beam:
        # Inner CCW parallelogram hole between upper and lower sixteenth-note beams
        hole: list[Point] = [
            (l_stem_r, 538.0),
            (r_stem_l, 616.0),
            (r_stem_l, 694.0),
            (l_stem_r, 616.0),
        ]
        contours.append((hole, True))
    return contours


def warning_sign_glyph() -> list[ContourSpec]:
    # Rounded warning triangle with exclamation stem + dot cut-out holes
    tri_verts = [(100.0, 35.0), (500.0, 760.0), (900.0, 35.0)]
    # Smooth rounded corners around each vertex
    outer: list[Point] = []
    rc = 42.0
    # Bottom-left corner
    for i in range(9):
        a = math.radians(-90.0 - 120.0 * (i / 8.0))
        outer.append((136.0 + rc * math.cos(a), 77.0 + rc * math.sin(a)))
    # Top apex
    for i in range(9):
        a = math.radians(150.0 - 120.0 * (i / 8.0))
        outer.append((500.0 + rc * math.cos(a), 712.0 + rc * math.sin(a)))
    # Bottom-right corner
    for i in range(9):
        a = math.radians(30.0 - 120.0 * (i / 8.0))
        outer.append((864.0 + rc * math.cos(a), 77.0 + rc * math.sin(a)))

    stem_hole: list[Point] = [
        (456.0, 530.0),
        (544.0, 530.0),
        (528.0, 265.0),
        (472.0, 265.0),
    ]
    dot_hole = circle_pts(500.0, 162.0, 44.0, n=24)
    return [(outer, False), (stem_hole, True), (dot_hole, True)]


def gear_glyph() -> list[ContourSpec]:
    teeth = 8
    r_root = 272.0
    r_tip = 378.0
    r_hole = 136.0
    pts: list[Point] = []
    for k in range(teeth):
        base = -360.0 * k / teeth
        # CW sweep across one tooth sector
        sector = [
            (r_root, base + 18.0),
            (r_root, base + 11.5),
            (r_tip, base + 7.2),
            (r_tip, base - 7.2),
            (r_root, base - 11.5),
            (r_root, base - 18.0),
        ]
        for rad_len, deg in sector:
            a = math.radians(deg)
            pts.append((CX + rad_len * math.cos(a), CY + rad_len * math.sin(a)))
    return [(pts, False), (circle_pts(CX, CY, r_hole, n=36), True)]


def crossed_swords_glyph() -> list[ContourSpec]:
    # Foreground continuous sword (-45 deg -> +45 deg, bottom-left to top-right)
    # built upright along +Y centered at (CX, CY), then rotated -45 deg.
    def upright_sword() -> list[Point]:
        rel = [
            (0, 445),
            (46, 355),
            (46, -155),
            (145, -155),
            (145, -215),
            (34, -215),
            (34, -365),
            (62, -395),
            (0, -445),
            (-62, -395),
            (-34, -365),
            (-34, -215),
            (-145, -215),
            (-145, -155),
            (-46, -155),
            (-46, 355),
        ]
        return [(CX + x, CY + y) for x, y in rel]

    fg = rotate_pts(upright_sword(), -45.0)  # Bottom-left hilt to top-right tip

    # Background sword split cleanly around center crossing (|y_local| >= 72) so 0 overlap
    upper_blade = [(CX + x, CY + y) for x, y in [
        (0, 445), (46, 355), (46, 74), (-46, 74), (-46, 355)
    ]]
    lower_hilt = [(CX + x, CY + y) for x, y in [
        (46, -74), (46, -155), (145, -155), (145, -215), (34, -215),
        (34, -365), (62, -395), (0, -445), (-62, -395), (-34, -365),
        (-34, -215), (-145, -215), (-145, -155), (-46, -155), (-46, -74),
    ]]
    return [
        (fg, False),
        (rotate_pts(upper_blade, 45.0), False),
        (rotate_pts(lower_hilt, 45.0), False),
    ]


def cross_x_pts(half_arm: float = 340.0, half_thick: float = 40.0) -> list[Point]:
    # 12-vertex Swiss cross along axes, rotated 45 deg -> zero self-intersection
    t, a = half_thick, half_arm
    plus = [
        (-t, a), (t, a), (t, t), (a, t), (a, -t), (t, -t),
        (t, -a), (-t, -a), (-t, -t), (-a, -t), (-a, t), (-t, t),
    ]
    return rotate_pts([(CX + x, CY + y) for x, y in plus], 45.0)


def ballot_x_pts(heavy: bool = False) -> list[Point]:
    # Calligraphic asymmetric ballot X
    t1 = 62.0 if heavy else 38.0
    t2 = 52.0 if heavy else 32.0
    a1, a2 = 355.0, 325.0
    plus = [
        (-t1, a1), (t1 * 0.85, a1 + 18.0), (t1, t2),
        (a2 + 20.0, t2 * 0.9), (a2, -t2), (t1, -t2),
        (t1 * 0.9, -a1), (-t1, -a1 - 14.0), (-t1, -t2),
        (-a2, -t2 * 0.85), (-a2 - 16.0, t2), (-t1, t2),
    ]
    return rotate_pts([(CX + x, CY + y) for x, y in plus], 42.0)


def checkmark_pts(heavy: bool = False) -> list[Point]:
    if not heavy:
        return [
            (155.0, 372.0),
            (218.0, 435.0),
            (402.0, 251.0),
            (790.0, 640.0),
            (854.0, 576.0),
            (402.0, 122.0),
        ]
    return [
        (135.0, 378.0),
        (232.0, 475.0),
        (405.0, 302.0),
        (772.0, 670.0),
        (870.0, 572.0),
        (405.0, 106.0),
    ]


def crown_queen_glyph() -> list[ContourSpec]:
    # U+265B Black Chess Queen (used in scene_arena & scene_game #1 badge)
    body: list[Point] = [
        (170.0, 145.0),
        (115.0, 545.0),
        (295.0, 365.0),
        (365.0, 615.0),
        (455.0, 390.0),
        (500.0, 645.0),
        (545.0, 390.0),
        (635.0, 615.0),
        (705.0, 365.0),
        (885.0, 545.0),
        (830.0, 145.0),
    ]
    band = rounded_rect_pts(165.0, 48.0, 835.0, 122.0, 24.0, segs=5)
    pearls = [
        circle_pts(112.0, 595.0, 36.0, n=18),
        circle_pts(362.0, 665.0, 36.0, n=18),
        circle_pts(500.0, 698.0, 40.0, n=18),
        circle_pts(638.0, 665.0, 36.0, n=18),
        circle_pts(888.0, 595.0, 36.0, n=18),
    ]
    jewel_hole = inset_cw_polygon(
        [(460.0, 245.0), (500.0, 305.0), (540.0, 245.0), (500.0, 185.0)],
        0.0,
    )
    contours: list[ContourSpec] = [(body, False), (band, False), (jewel_hole, True)]
    for p in pearls:
        contours.append((p, False))
    return contours


def sakura_blossom_glyph() -> list[ContourSpec]:
    # U+1F338 Cherry Blossom (5 notched sakura petals + center ring)
    contours: list[ContourSpec] = []
    for k in range(5):
        petal_local: list[Point] = [
            (CX, CY + 108.0),
            (CX - 98.0, CY + 215.0),
            (CX - 112.0, CY + 338.0),
            (CX - 48.0, CY + 418.0),
            (CX, CY + 368.0),  # signature sakura petal cleft notch
            (CX + 48.0, CY + 418.0),
            (CX + 112.0, CY + 338.0),
            (CX + 98.0, CY + 215.0),
        ]
        contours.append((rotate_pts(petal_local, -72.0 * k), False))
    contours.append((circle_pts(CX, CY, 68.0, n=24), False))
    return contours


# ============================================================================
# Complete Symbol Registry
# ============================================================================

def build_symbol_specs() -> dict[int, Callable[[], list[ContourSpec]]]:
    specs: dict[int, Callable[[], list[ContourSpec]]] = {}

    # 1. Arrows
    specs[0x2192] = lambda: [(right_arrow_base(1.0), False)]                        # ->
    specs[0x2191] = lambda: [(rotate_pts(right_arrow_base(1.0), 90.0), False)]      # ^
    specs[0x2190] = lambda: [(rotate_pts(right_arrow_base(1.0), 180.0), False)]     # <-
    specs[0x2193] = lambda: [(rotate_pts(right_arrow_base(1.0), -90.0), False)]     # v
    specs[0x2194] = lambda: [(double_arrow_horiz(), False)]                         # <->
    specs[0x2195] = lambda: [(rotate_pts(double_arrow_horiz(), 90.0), False)]       # up-down
    specs[0x2197] = lambda: [(rotate_pts(right_arrow_base(0.94), 45.0), False)]     # NE
    specs[0x2196] = lambda: [(rotate_pts(right_arrow_base(0.94), 135.0), False)]    # NW
    specs[0x2199] = lambda: [(rotate_pts(right_arrow_base(0.94), 225.0), False)]    # SW
    specs[0x2198] = lambda: [(rotate_pts(right_arrow_base(0.94), -45.0), False)]    # SE
    specs[0x21A9] = lambda: [(hook_left_arrow(), False)]                            # hook left
    specs[0x21AA] = lambda: [(mirror_x(hook_left_arrow()), False)]                  # hook right
    specs[0x21BB] = lambda: [(open_circle_arrow_cw(0.0), False)]                    # CW open circle arrow
    specs[0x21BA] = lambda: [(mirror_x(open_circle_arrow_cw(0.0)), False)]          # CCW open circle arrow
    specs[0x27F3] = lambda: [(open_circle_arrow_cw(-42.0), False)]                  # CW gapped circle arrow
    specs[0x27F2] = lambda: [(mirror_x(open_circle_arrow_cw(-42.0)), False)]        # CCW gapped circle arrow

    # 2. Media / Tech
    def prev_track() -> list[ContourSpec]:
        bar = rect_pts(135.0, 120.0, 225.0, 640.0)
        t1 = [(548.0, 120.0), (248.0, 380.0), (548.0, 640.0)]
        t2 = [(862.0, 120.0), (562.0, 380.0), (862.0, 640.0)]
        return [(bar, False), (t1, False), (t2, False)]

    specs[0x23EE] = prev_track
    specs[0x23ED] = lambda: [(mirror_x(pts), hole) for pts, hole in prev_track()]
    specs[0x23EF] = lambda: [
        ([(145.0, 120.0), (145.0, 640.0), (545.0, 380.0)], False),
        (rect_pts(615.0, 120.0, 715.0, 640.0), False),
        (rect_pts(775.0, 120.0, 875.0, 640.0), False),
    ]
    specs[0x23F8] = lambda: [
        (rounded_rect_pts(255.0, 95.0, 420.0, 665.0, 24.0), False),
        (rounded_rect_pts(580.0, 95.0, 745.0, 665.0, 24.0), False),
    ]
    specs[0x23F9] = lambda: [(rounded_rect_pts(215.0, 95.0, 785.0, 665.0, 28.0), False)]
    specs[0x23FA] = lambda: [(circle_pts(CX, CY, 295.0, n=48), False)]
    specs[0x23F5] = lambda: [(triangle_right_pts(280.0), False)]
    specs[0x23F4] = lambda: [(mirror_x(triangle_right_pts(280.0)), False)]
    specs[0x23F6] = lambda: [(triangle_up_pts(280.0), False)]
    specs[0x23F7] = lambda: [(rotate_pts(triangle_up_pts(280.0), 180.0), False)]
    specs[0x23FB] = lambda: [
        (arc_ring_pts(CX, 336.0, 234.0, 322.0, 50.0, -230.0, steps=44), False),
        (rounded_rect_pts(454.0, 355.0, 546.0, 756.0, 24.0), False),
    ]

    # 3. Geometric
    specs[0x25A0] = lambda: [(rect_pts(160.0, 40.0, 840.0, 720.0), False)]
    specs[0x25A1] = lambda: [
        (rect_pts(155.0, 35.0, 845.0, 725.0), False),
        (rect_pts(233.0, 113.0, 767.0, 647.0), True),
    ]
    specs[0x25AA] = lambda: [(rect_pts(300.0, 180.0, 700.0, 580.0), False)]
    specs[0x25AB] = lambda: [
        (rect_pts(285.0, 165.0, 715.0, 595.0), False),
        (rect_pts(353.0, 233.0, 647.0, 527.0), True),
    ]

    def hollow_poly(pts: list[Point], wall: float = 68.0) -> list[ContourSpec]:
        return [(pts, False), (inset_cw_polygon(pts, wall), True)]

    specs[0x25B2] = lambda: [(triangle_up_pts(385.0), False)]
    specs[0x25B3] = lambda: hollow_poly(triangle_up_pts(395.0), 68.0)
    specs[0x25B6] = lambda: [(triangle_right_pts(385.0), False)]
    specs[0x25B7] = lambda: hollow_poly(triangle_right_pts(395.0), 68.0)
    specs[0x25BC] = lambda: [(rotate_pts(triangle_up_pts(385.0), 180.0), False)]
    specs[0x25BD] = lambda: hollow_poly(rotate_pts(triangle_up_pts(395.0), 180.0), 68.0)
    specs[0x25C0] = lambda: [(mirror_x(triangle_right_pts(385.0)), False)]
    specs[0x25C1] = lambda: hollow_poly(mirror_x(triangle_right_pts(395.0)), 68.0)

    # Small triangles used in Sakura UI (e.g. U+25B8 in scene_select / scene_result)
    specs[0x25B4] = lambda: [(triangle_up_pts(235.0), False)]
    specs[0x25B5] = lambda: hollow_poly(triangle_up_pts(250.0), 50.0)
    specs[0x25B8] = lambda: [(triangle_right_pts(235.0), False)]
    specs[0x25B9] = lambda: hollow_poly(triangle_right_pts(250.0), 50.0)
    specs[0x25BE] = lambda: [(rotate_pts(triangle_up_pts(235.0), 180.0), False)]
    specs[0x25BF] = lambda: hollow_poly(rotate_pts(triangle_up_pts(250.0), 180.0), 50.0)
    specs[0x25C2] = lambda: [(mirror_x(triangle_right_pts(235.0)), False)]
    specs[0x25C3] = lambda: hollow_poly(mirror_x(triangle_right_pts(250.0)), 50.0)

    def diamond(r: float) -> list[Point]:
        return [(CX, CY + r), (CX + r, CY), (CX, CY - r), (CX - r, CY)]

    specs[0x25C6] = lambda: [(diamond(385.0), False)]
    specs[0x25C7] = lambda: hollow_poly(diamond(395.0), 70.0)
    specs[0x25C8] = lambda: [
        (diamond(405.0), False),
        (diamond(302.0), True),
        (diamond(172.0), False),
    ]
    specs[0x25CB] = lambda: [
        (circle_pts(CX, CY, 355.0, n=48), False),
        (circle_pts(CX, CY, 281.0, n=48), True),
    ]
    # U+25CC: 12 small filled dots arranged evenly in a ring
    specs[0x25CC] = lambda: [
        (
            circle_pts(
                CX + 332.0 * math.cos(math.radians(90.0 - 30.0 * k)),
                CY + 332.0 * math.sin(math.radians(90.0 - 30.0 * k)),
                42.0,
                n=16,
            ),
            False,
        )
        for k in range(12)
    ]
    # U+25CE: Outer ring + inner filled circle
    specs[0x25CE] = lambda: [
        (circle_pts(CX, CY, 375.0, n=48), False),
        (circle_pts(CX, CY, 299.0, n=48), True),
        (circle_pts(CX, CY, 168.0, n=36), False),
    ]
    specs[0x25CF] = lambda: [(circle_pts(CX, CY, 355.0, n=48), False)]
    specs[0x25EF] = lambda: [
        (circle_pts(CX, CY, 420.0, n=56), False),
        (circle_pts(CX, CY, 348.0, n=56), True),
    ]
    specs[0x2B1B] = lambda: [(rounded_rect_pts(115.0, -5.0, 885.0, 765.0, 42.0), False)]
    specs[0x2B1C] = lambda: [
        (rounded_rect_pts(115.0, -5.0, 885.0, 765.0, 42.0), False),
        (rounded_rect_pts(193.0, 73.0, 807.0, 687.0, 18.0), True),
    ]

    # 4. Stars / Music / Status
    specs[0x2605] = lambda: [(star_5_pts(408.0, 158.0), False)]
    specs[0x2606] = lambda: [
        (star_5_pts(415.0, 164.0), False),
        (star_5_pts(255.0, 100.0), True),
    ]
    specs[0x266A] = eighth_note_single
    specs[0x266B] = lambda: beamed_notes(double_beam=False)
    specs[0x266C] = lambda: beamed_notes(double_beam=True)
    specs[0x26A0] = warning_sign_glyph
    specs[0x26A1] = lambda: [([
        (575.0, 805.0),
        (225.0, 365.0),
        (465.0, 365.0),
        (410.0, -35.0),
        (775.0, 415.0),
        (530.0, 415.0),
    ], False)]
    specs[0x2699] = gear_glyph
    specs[0x2694] = crossed_swords_glyph
    specs[0x265B] = crown_queen_glyph

    # 5. Check / Cross / Sparkles
    specs[0x2705] = lambda: [
        (rounded_rect_pts(115.0, 0.0, 885.0, 760.0, 96.0), False),
        (scale_pts(checkmark_pts(heavy=True), 0.72, 0.72), True),
    ]
    specs[0x2713] = lambda: [(checkmark_pts(heavy=False), False)]
    specs[0x2714] = lambda: [(checkmark_pts(heavy=True), False)]
    specs[0x2715] = lambda: [(cross_x_pts(340.0, 38.0), False)]
    specs[0x2716] = lambda: [(cross_x_pts(345.0, 66.0), False)]
    specs[0x2717] = lambda: [(ballot_x_pts(heavy=False), False)]
    specs[0x2718] = lambda: [(ballot_x_pts(heavy=True), False)]
    specs[0x2726] = lambda: [(star_4_concave_pts(415.0, 110.0), False)]
    specs[0x2727] = lambda: [
        (star_4_concave_pts(422.0, 122.0), False),
        (star_4_concave_pts(258.0, 62.0), True),
    ]
    specs[0x2728] = lambda: [
        (star_4_concave_pts(292.0, 78.0, cx=605.0, cy=405.0), False),
        (star_4_concave_pts(145.0, 40.0, cx=245.0, cy=635.0), False),
        (star_4_concave_pts(108.0, 30.0, cx=260.0, cy=155.0), False),
    ]
    specs[0x2B50] = lambda: [(star_5_pts(396.0, 182.0), False)]

    # 6. SMP Rhythm / Sakura Supplement Icons (also populates real Format 12 cmap)
    specs[0x1F338] = sakura_blossom_glyph
    specs[0x1F3B5] = eighth_note_single
    specs[0x1F3B6] = lambda: beamed_notes(double_beam=False)
    specs[0x1F3AF] = specs[0x25CE]
    specs[0x1F532] = lambda: [
        (rounded_rect_pts(130.0, 10.0, 870.0, 750.0, 48.0), False),
        (rect_pts(255.0, 135.0, 745.0, 625.0), True),
        (rect_pts(335.0, 215.0, 665.0, 545.0), False),
    ]
    specs[0x1F534] = lambda: [(circle_pts(CX, CY, 380.0, n=48), False)]
    specs[0x1F7E0] = lambda: [(circle_pts(CX, CY, 380.0, n=48), False)]
    specs[0x1F7E1] = lambda: [(circle_pts(CX, CY, 380.0, n=48), False)]
    specs[0x1F7E2] = lambda: [(circle_pts(CX, CY, 380.0, n=48), False)]

    return specs


def glyph_name_for_cp(cp: int) -> str:
    return f"uni{cp:04X}" if cp <= 0xFFFF else f"u{cp:05X}"


def inspect_noto_coverage() -> tuple[TTFont, set[int], list[int]]:
    if not NOTO_REG_PATH.exists():
        raise FileNotFoundError(f"Primary font not found: {NOTO_REG_PATH}")
    noto = TTFont(str(NOTO_REG_PATH))
    cmap = set((noto.getBestCmap() or {}).keys())

    hiragana = list(range(0x3041, 0x3097))
    katakana = list(range(0x30A1, 0x30FB))
    hw_katakana = list(range(0xFF65, 0xFFA0))
    common_kanji = [ord(c) for c in "桜儚凛遥響恋"]

    missing_jp = [
        cp for cp in (hiragana + katakana + hw_katakana + common_kanji)
        if cp not in cmap
    ]
    print(
        f"[NotoSansSC-Regular] cmap={len(cmap)} codepoints | "
        f"missing Hiragana/Katakana/HWKata/Kanji={len(missing_jp)}"
    )
    return noto, cmap, missing_jp


def adapt_missing_cjk_from_noto(noto: TTFont, noto_cmap: set[int], cp: int):
    """Copies/adapts an outline from NotoSansSC variant or builds clean vector fallback."""
    variant_map = {
        ord("桜"): [0x6AFB, 0x6A31],
        ord("儚"): [0x511A, 0x4EBC],
        ord("凛"): [0x51DC],
        ord("遥"): [0x9059],
        ord("響"): [0x54CD],
        ord("恋"): [0x6200],
    }
    glyf_table = noto["glyf"]
    for cand in variant_map.get(cp, []):
        if cand in noto_cmap:
            gname = noto.getBestCmap()[cand]
            pen = TTGlyphPen(noto.getGlyphSet())
            noto.getGlyphSet()[gname].draw(pen)
            return pen.glyph()
    # Fallback crisp boxed ideograph frame if no variant exists
    return contours_to_glyph([
        (rect_pts(120.0, 20.0, 880.0, 780.0), False),
        (rect_pts(190.0, 90.0, 810.0, 710.0), True),
        (rect_pts(465.0, 150.0, 535.0, 650.0), False),
    ])


def build_cmap_table(cmap_dict: dict[int, str]) -> table__c_m_a_p:
    bmp_map = {cp: name for cp, name in cmap_dict.items() if cp <= 0xFFFF}
    full_map = dict(cmap_dict)

    cmap_table = table__c_m_a_p()
    cmap_table.tableVersion = 0
    subtables = []

    # Clean Format 4 subtables (Unicode BMP + Windows Unicode BMP)
    for platform_id, plat_enc_id in ((0, 3), (3, 1)):
        st4 = CmapSubtable.newSubtable(4)
        st4.platformID = platform_id
        st4.platEncID = plat_enc_id
        st4.language = 0
        st4.cmap = dict(bmp_map)
        subtables.append(st4)

    # Clean Format 12 subtables (Unicode Full + Windows UCS-4)
    for platform_id, plat_enc_id in ((0, 4), (3, 10)):
        st12 = CmapSubtable.newSubtable(12)
        st12.platformID = platform_id
        st12.platEncID = plat_enc_id
        st12.language = 0
        st12.cmap = dict(full_map)
        subtables.append(st12)

    cmap_table.tables = subtables
    return cmap_table


def build_fallback_font() -> Path:
    noto, noto_cmap, missing_jp = inspect_noto_coverage()
    specs = build_symbol_specs()

    missing_in_noto = [cp for cp in sorted(specs) if cp not in noto_cmap]
    print(f"[SakuraFallback] Building {len(specs)} symbol glyphs ({len(missing_in_noto)} missing in NotoSansSC)")

    glyph_order: list[str] = [".notdef", "space"]
    glyphs: dict[str, object] = {}
    metrics: dict[str, tuple[int, int]] = {}
    cmap_dict: dict[int, str] = {0x0020: "space"}

    # .notdef glyph
    notdef_glyph = contours_to_glyph([
        (rect_pts(100.0, 0.0, 500.0, 760.0), False),
        (rect_pts(164.0, 64.0, 436.0, 696.0), True),
    ])
    glyphs[".notdef"] = notdef_glyph
    metrics[".notdef"] = (600, 100)

    # space glyph
    space_pen = TTGlyphPen(None)
    glyphs["space"] = space_pen.glyph()
    metrics["space"] = (500, 0)

    all_codepoints = sorted(set(specs.keys()) | set(missing_jp))
    for cp in all_codepoints:
        gname = glyph_name_for_cp(cp)
        glyph_order.append(gname)
        cmap_dict[cp] = gname
        if cp in specs:
            g = contours_to_glyph(specs[cp]())
        else:
            g = adapt_missing_cjk_from_noto(noto, noto_cmap, cp)
        glyphs[gname] = g

    # Compute accurate LSB from outline xMin
    fb = FontBuilder(UPM, isTTF=True)
    fb.setupGlyphOrder(glyph_order)
    fb.setupGlyf(glyphs)
    glyf_table = fb.font["glyf"]
    for gname in glyph_order:
        if gname in (".notdef", "space"):
            continue
        g = glyf_table[gname]
        g.recalcBounds(glyf_table)
        lsb = int(getattr(g, "xMin", 0))
        metrics[gname] = (DEFAULT_ADVANCE, lsb)

    fb.font["cmap"] = build_cmap_table(cmap_dict)
    fb.setupHorizontalMetrics(metrics)
    fb.setupHorizontalHeader(ascent=ASCENT, descent=DESCENT, lineGap=LINE_GAP)
    fb.setupNameTable({
        "copyright": "Copyright (c) 2026 Sakura Rhythm Project Contributors",
        "familyName": "Sakura Fallback",
        "styleName": "Regular",
        "uniqueFontIdentifier": "SakuraFallback-Regular;v4.1.0",
        "fullName": "Sakura Fallback Regular",
        "psName": "SakuraFallback-Regular",
        "version": "Version 4.100",
        "licenseDescription": "Licensed under the SIL Open Font License, Version 1.1.",
        "licenseInfoURL": "https://scripts.sil.org/OFL",
    })
    fb.setupOS2(
        sTypoAscender=ASCENT,
        sTypoDescender=DESCENT,
        sTypoLineGap=LINE_GAP,
        usWinAscent=ASCENT,
        usWinDescent=abs(DESCENT),
        sxHeight=520,
        sCapHeight=730,
        fsType=0,
    )
    fb.setupPost()

    fb.font["head"].created = DETERMINISTIC_MAC_EPOCH
    fb.font["head"].modified = DETERMINISTIC_MAC_EPOCH

    FONTS_DIR.mkdir(parents=True, exist_ok=True)
    fb.save(str(OUTPUT_TTF_PATH))
    noto.close()
    return OUTPUT_TTF_PATH


def verify_generated_font(ttf_path: Path) -> None:
    tt = TTFont(str(ttf_path))
    assert tt["head"].unitsPerEm == UPM, f"Expected UPM={UPM}"
    assert tt["hhea"].ascent == ASCENT, f"Expected ascent={ASCENT}"
    assert tt["hhea"].descent == DESCENT, f"Expected descent={DESCENT}"

    formats = {st.format for st in tt["cmap"].tables}
    assert 4 in formats and 12 in formats, f"Expected Format 4 + 12 cmap, got {formats}"

    cmap = tt.getBestCmap() or {}
    glyf = tt["glyf"]
    pil_font = ImageFont.truetype(str(ttf_path), 120)

    for cp, gname in sorted(cmap.items()):
        if cp == 0x0020:
            continue
        g = glyf[gname]
        g.recalcBounds(glyf)
        w = getattr(g, "xMax", 0) - getattr(g, "xMin", 0)
        h = getattr(g, "yMax", 0) - getattr(g, "yMin", 0)
        assert w > 0 and h > 0, f"Empty glyf bounds for U+{cp:04X} ({gname})"

        img = Image.new("L", (200, 200), 0)
        draw = ImageDraw.Draw(img)
        draw.text((20, 20), chr(cp), fill=255, font=pil_font)
        bbox = img.getbbox()
        assert bbox is not None, f"PIL rendered blank bitmap for U+{cp:04X}"

    # Verify hollow glyphs preserve true interior cut-out holes under FreeType rasterization
    for hollow_cp in (0x25A1, 0x25B3, 0x25C7, 0x25CB, 0x25CC, 0x2606, 0x2727):
        img = Image.new("L", (240, 240), 0)
        draw = ImageDraw.Draw(img)
        # Origin (60, 60) with size=120: em center (0.5, (880-380)/1000=0.5) lands near (120, 120)
        draw.text((60, 60), chr(hollow_cp), fill=255, font=pil_font)
        center_val = img.getpixel((120, 120))
        assert center_val == 0, f"Hollow glyph U+{hollow_cp:04X} center filled ({center_val}) — check winding!"

    # Verify nested bullseye/diamond glyphs have filled center + empty moat
    for nested_cp in (0x25CE, 0x25C8):
        img = Image.new("L", (240, 240), 0)
        draw = ImageDraw.Draw(img)
        draw.text((60, 60), chr(nested_cp), fill=255, font=pil_font)
        assert img.getpixel((120, 120)) > 200, f"Nested glyph U+{nested_cp:04X} center should be filled"
        assert img.getpixel((120, 92)) == 0, f"Nested glyph U+{nested_cp:04X} moat should be hollow"

    # Verify NotoSansSC + SakuraFallback union covers 100% of required ranges
    noto = TTFont(str(NOTO_REG_PATH))
    union_cmap = set((noto.getBestCmap() or {}).keys()) | set(cmap.keys())
    noto.close()
    tt.close()

    required_checks = (
        [
            0x2190, 0x2191, 0x2192, 0x2193, 0x2194, 0x2195, 0x2196, 0x2197, 0x2198, 0x2199,
            0x21A9, 0x21AA, 0x21BA, 0x21BB,
            0x23EE, 0x23ED, 0x23EF, 0x23F8, 0x23F9, 0x23FA, 0x23F5, 0x23F4, 0x23F6, 0x23F7, 0x23FB,
            0x25A0, 0x25A1, 0x25AA, 0x25AB, 0x25B2, 0x25B3, 0x25B6, 0x25B7, 0x25BC, 0x25BD,
            0x25C0, 0x25C1, 0x25C6, 0x25C7, 0x25C8, 0x25CB, 0x25CC, 0x25CE, 0x25CF, 0x25EF,
            0x2605, 0x2606, 0x266A, 0x266B, 0x266C, 0x26A0, 0x26A1, 0x2699, 0x2694,
            0x2713, 0x2714, 0x2715, 0x2716, 0x2717, 0x2718, 0x2726, 0x2727, 0x2728, 0x2B50,
        ]
        + list(range(0x3041, 0x3097))
        + list(range(0x30A1, 0x30FB))
        + list(range(0xFF65, 0xFFA0))
        + [ord(c) for c in "桜儚凛遥響恋"]
    )
    missing = [cp for cp in required_checks if cp not in union_cmap]
    assert not missing, f"Missing codepoints in fallback chain: {[hex(c) for c in missing]}"

    digest = hashlib.sha256(ttf_path.read_bytes()).hexdigest()
    print(
        f"[Verified] {ttf_path.name} ({ttf_path.stat().st_size} bytes, "
        f"{len(cmap)} mapped glyphs, sha256={digest[:16]}...)"
    )


def main() -> None:
    out_path = build_fallback_font()
    verify_generated_font(out_path)


if __name__ == "__main__":
    main()
