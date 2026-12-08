#!/usr/bin/env python3
"""Generate the Hypersonic cyber atlas (TGA + preview PNG + frame map).

This is an authoring tool, not part of the app: the game loads the generated
assets/art/hypersonic-atlas.tga and hypersonic-atlas.txt at runtime. Edit the art here,
run the script, rebuild the app package, and the new art is bundled.

Requires Pillow:  py -m pip install pillow
"""

from pathlib import Path
import random

from PIL import Image, ImageDraw

OUT_DIR = Path(__file__).resolve().parent.parent / "assets" / "art"

# Cyber palette
TRANSPARENT = (0, 0, 0, 0)
OUTLINE = (6, 8, 16, 255)
HULL_DARK = (24, 28, 44, 255)
HULL = (48, 56, 78, 255)
HULL_LIGHT = (86, 98, 126, 255)
STEEL = (116, 128, 152, 255)
WHITE = (255, 255, 255, 255)
CYAN = (0, 255, 236, 255)
CYAN_DARK = (0, 112, 132, 255)
MAGENTA = (255, 24, 170, 255)
MAGENTA_DARK = (128, 0, 96, 255)
VIOLET = (152, 72, 255, 255)
VIOLET_DARK = (76, 28, 140, 255)
AMBER = (255, 184, 0, 255)
AMBER_DARK = (150, 88, 0, 255)
GREEN = (0, 255, 136, 255)
GREEN_DARK = (0, 112, 58, 255)
RED = (255, 36, 64, 255)
RED_DARK = (130, 0, 28, 255)
ROCK = (66, 60, 78, 255)
ROCK_DARK = (30, 28, 40, 255)
ROCK_LIGHT = (104, 98, 120, 255)


def new(w, h):
    return Image.new("RGBA", (w, h), TRANSPARENT)


def shape(draw, points, fill, outline=OUTLINE):
    draw.polygon(points, fill=fill)
    draw.line(points + [points[0]], fill=outline, width=1)


def box(draw, x0, y0, x1, y1, fill, outline=OUTLINE):
    draw.rectangle([x0, y0, x1, y1], fill=fill, outline=outline)


def line(draw, points, color, width=1):
    draw.line(points, fill=color, width=width)


def player():
    im = new(32, 20)
    d = ImageDraw.Draw(im)
    # Engine pods
    box(d, 0, 5, 6, 9, HULL_DARK)
    box(d, 0, 11, 6, 15, HULL_DARK)
    line(d, [(2, 7), (6, 7)], CYAN_DARK)
    line(d, [(2, 13), (6, 13)], CYAN_DARK)
    # Wings and hull
    shape(d, [(6, 9), (9, 3), (21, 5), (31, 10), (21, 15), (9, 17)], HULL_DARK)
    shape(d, [(9, 9), (11, 6), (22, 7), (27, 10), (22, 13), (11, 14)], HULL)
    shape(d, [(19, 7), (31, 10), (19, 13)], HULL_LIGHT)
    # Canopy
    shape(d, [(14, 8), (22, 8), (25, 10), (22, 12), (14, 12)], CYAN_DARK)
    shape(d, [(16, 9), (21, 9), (23, 10), (21, 11), (16, 11)], CYAN)
    # Neon wing edges and hull detail
    line(d, [(8, 4), (19, 6)], MAGENTA)
    line(d, [(8, 16), (19, 14)], MAGENTA)
    line(d, [(15, 10), (28, 10)], WHITE)
    line(d, [(10, 7), (12, 7)], WHITE)
    line(d, [(10, 13), (12, 13)], WHITE)
    return im


def player_kite():
    im = new(24, 16)
    d = ImageDraw.Draw(im)
    box(d, 0, 6, 4, 9, HULL_DARK)
    line(d, [(1, 7), (4, 7)], AMBER_DARK)
    line(d, [(1, 9), (4, 9)], CYAN_DARK)
    shape(d, [(4, 8), (9, 2), (19, 4), (23, 8), (19, 12), (9, 14)], HULL_DARK)
    shape(d, [(7, 8), (10, 4), (18, 5), (21, 8), (18, 11), (10, 12)], HULL)
    shape(d, [(12, 7), (20, 8), (12, 9)], CYAN_DARK)
    line(d, [(6, 3), (17, 5)], AMBER)
    line(d, [(6, 13), (17, 11)], AMBER)
    line(d, [(10, 8), (22, 8)], WHITE)
    d.point((15, 8), fill=CYAN)
    return im


def player_bulwark():
    im = new(36, 22)
    d = ImageDraw.Draw(im)
    box(d, 0, 5, 7, 9, HULL_DARK)
    box(d, 0, 13, 7, 17, HULL_DARK)
    line(d, [(1, 7), (6, 7)], GREEN_DARK)
    line(d, [(1, 15), (6, 15)], GREEN_DARK)
    shape(d, [(6, 11), (10, 3), (25, 2), (34, 8), (35, 11), (34, 14), (25, 20), (10, 19)], HULL_DARK)
    shape(d, [(9, 11), (12, 5), (25, 4), (31, 8), (32, 11), (31, 14), (25, 18), (12, 17)], HULL)
    shape(d, [(12, 6), (20, 4), (20, 9), (12, 9)], HULL_LIGHT)
    shape(d, [(12, 13), (20, 13), (20, 18), (12, 16)], HULL_LIGHT)
    shape(d, [(20, 10), (27, 9), (30, 11), (27, 13), (20, 12)], CYAN_DARK)
    shape(d, [(21, 10), (26, 10), (28, 11), (26, 12), (21, 12)], CYAN)
    line(d, [(10, 4), (29, 5)], GREEN)
    line(d, [(10, 18), (29, 17)], GREEN)
    line(d, [(20, 11), (33, 11)], WHITE)
    d.point((24, 11), fill=WHITE)
    return im


def flame(variant):
    im = new(12, 8)
    d = ImageDraw.Draw(im)
    if variant == 1:
        d.polygon([(0, 4), (4, 1), (11, 1), (8, 4), (11, 7), (4, 7)], fill=MAGENTA_DARK)
        d.polygon([(1, 4), (5, 2), (10, 2), (7, 4), (10, 6), (5, 6)], fill=CYAN_DARK)
        d.polygon([(3, 4), (6, 3), (9, 3), (7, 4), (9, 5), (6, 5)], fill=CYAN)
        d.point((5, 4), fill=WHITE)
    else:
        d.polygon([(1, 4), (5, 2), (9, 3), (7, 4), (10, 5), (5, 6)], fill=MAGENTA_DARK)
        d.polygon([(2, 4), (6, 3), (9, 3), (7, 4), (9, 5), (6, 5)], fill=CYAN)
        d.point((4, 4), fill=WHITE)
    return im


def drone():
    im = new(20, 16)
    d = ImageDraw.Draw(im)
    shape(d, [(0, 8), (7, 2), (16, 4), (20, 8), (16, 12), (7, 14)], HULL_DARK)
    shape(d, [(3, 8), (8, 4), (15, 5), (17, 8), (15, 11), (8, 12)], HULL)
    shape(d, [(0, 8), (6, 6), (6, 10)], MAGENTA_DARK)
    line(d, [(7, 4), (15, 5)], MAGENTA)
    line(d, [(7, 12), (15, 11)], MAGENTA)
    d.rectangle([3, 7, 5, 9], fill=RED)
    d.point((4, 8), fill=WHITE)
    line(d, [(15, 7), (18, 6)], AMBER)
    line(d, [(15, 9), (18, 10)], AMBER)
    return im


def darter():
    im = new(24, 14)
    d = ImageDraw.Draw(im)
    shape(d, [(0, 7), (8, 2), (22, 5), (24, 7), (22, 9), (8, 12)], HULL_DARK)
    shape(d, [(2, 7), (9, 4), (20, 6), (22, 7), (20, 8), (9, 10)], HULL)
    shape(d, [(0, 7), (9, 6), (9, 8)], AMBER)
    line(d, [(4, 6), (19, 7)], AMBER)
    line(d, [(4, 8), (19, 7)], AMBER)
    d.rectangle([9, 6, 11, 8], fill=WHITE)
    line(d, [(20, 5), (23, 3)], AMBER_DARK)
    line(d, [(20, 9), (23, 11)], AMBER_DARK)
    return im


def fighter():
    im = new(28, 20)
    d = ImageDraw.Draw(im)
    shape(d, [(0, 10), (7, 3), (16, 1), (26, 6), (28, 10), (26, 14), (16, 19), (7, 17)], HULL_DARK)
    shape(d, [(3, 10), (8, 5), (16, 4), (23, 7), (25, 10), (23, 13), (16, 16), (8, 15)], HULL)
    shape(d, [(0, 10), (8, 7), (8, 13)], VIOLET_DARK)
    shape(d, [(17, 4), (26, 7), (23, 10), (17, 10)], VIOLET_DARK)
    shape(d, [(17, 16), (26, 13), (23, 10), (17, 10)], VIOLET_DARK)
    line(d, [(8, 4), (22, 7)], VIOLET)
    line(d, [(8, 16), (22, 13)], VIOLET)
    d.rectangle([6, 9, 9, 11], fill=MAGENTA)
    d.point((7, 10), fill=WHITE)
    line(d, [(11, 10), (23, 10)], VIOLET)
    return im


def gunner():
    im = new(32, 24)
    d = ImageDraw.Draw(im)
    shape(d, [(0, 12), (6, 5), (18, 2), (28, 6), (32, 12), (28, 18), (18, 22), (6, 19)], HULL_DARK)
    shape(d, [(3, 12), (8, 7), (18, 5), (26, 8), (29, 12), (26, 16), (18, 19), (8, 17)], HULL)
    # Twin cannons
    box(d, 0, 7, 12, 9, STEEL)
    box(d, 0, 15, 12, 17, STEEL)
    line(d, [(0, 8), (10, 8)], GREEN)
    line(d, [(0, 16), (10, 16)], GREEN)
    # Armour and core
    shape(d, [(10, 10), (18, 8), (24, 12), (18, 16), (10, 14)], GREEN_DARK)
    box(d, 14, 11, 19, 13, GREEN)
    d.point((16, 12), fill=WHITE)
    line(d, [(8, 4), (24, 7)], GREEN)
    line(d, [(8, 20), (24, 17)], GREEN)
    # Engine
    line(d, [(28, 9), (31, 8)], CYAN)
    line(d, [(28, 12), (31, 12)], CYAN)
    line(d, [(28, 15), (31, 16)], CYAN)
    return im


def asteroid(variant):
    im = new(24, 22)
    d = ImageDraw.Draw(im)
    if variant == 1:
        shape(d, [(9, 0), (18, 3), (23, 9), (21, 17), (14, 22), (5, 20), (0, 13), (2, 5)], ROCK_DARK)
        shape(d, [(9, 3), (16, 5), (20, 9), (19, 15), (13, 19), (6, 17), (3, 12), (4, 6)], ROCK)
        shape(d, [(9, 5), (14, 6), (16, 9), (13, 12), (8, 11), (6, 8)], ROCK_LIGHT)
        line(d, [(9, 8), (12, 10), (10, 14), (7, 16)], CYAN_DARK)
        line(d, [(15, 12), (18, 14)], CYAN_DARK)
        d.point((14, 7), fill=CYAN)
        d.point((6, 14), fill=CYAN)
    else:
        shape(d, [(10, 0), (19, 4), (23, 12), (18, 20), (9, 22), (2, 17), (0, 8), (4, 3)], ROCK_DARK)
        shape(d, [(10, 3), (17, 6), (20, 12), (16, 17), (9, 19), (4, 15), (3, 8), (6, 5)], ROCK)
        shape(d, [(8, 6), (13, 5), (16, 8), (15, 11), (10, 12), (7, 9)], ROCK_LIGHT)
        line(d, [(6, 6), (9, 9), (8, 14), (11, 16)], CYAN_DARK)
        line(d, [(15, 6), (17, 10), (15, 15)], CYAN_DARK)
        d.point((8, 8), fill=CYAN)
        d.point((16, 16), fill=CYAN)
    return im


def meteor():
    im = new(24, 22)
    d = ImageDraw.Draw(im)
    shape(d, [(9, 1), (18, 3), (23, 9), (21, 17), (14, 21), (5, 19), (0, 13), (2, 5)], ROCK_DARK)
    shape(d, [(9, 4), (16, 6), (20, 10), (19, 15), (13, 18), (6, 16), (3, 11), (4, 6)], ROCK)
    shape(d, [(8, 7), (13, 6), (16, 9), (14, 12), (9, 11), (6, 9)], ROCK_LIGHT)
    line(d, [(7, 7), (10, 10), (8, 14), (12, 16)], AMBER)
    line(d, [(14, 7), (16, 10), (14, 13)], RED)
    line(d, [(2, 10), (0, 8)], AMBER_DARK)
    line(d, [(22, 12), (24, 10)], AMBER_DARK)
    d.point((10, 9), fill=WHITE)
    d.point((15, 12), fill=AMBER)
    return im


def boss():
    im = new(96, 64)
    d = ImageDraw.Draw(im)
    # Main hull
    shape(d, [(4, 32), (14, 18), (34, 10), (66, 12), (90, 22), (92, 42), (66, 52), (34, 54), (14, 46)], HULL_DARK)
    shape(d, [(12, 32), (20, 22), (38, 16), (64, 18), (82, 26), (84, 38), (64, 46), (38, 48), (20, 42)], HULL)
    # Top and bottom armour pods
    shape(d, [(18, 20), (34, 10), (54, 12), (54, 22), (34, 24)], HULL_LIGHT)
    shape(d, [(18, 44), (34, 54), (54, 52), (54, 42), (34, 40)], HULL_LIGHT)
    line(d, [(20, 20), (52, 13)], CYAN)
    line(d, [(20, 44), (52, 51)], CYAN)
    # Central spine
    shape(d, [(26, 26), (60, 22), (72, 32), (60, 42), (26, 38)], HULL_DARK)
    shape(d, [(34, 28), (58, 26), (66, 32), (58, 38), (34, 36)], MAGENTA_DARK)
    # Core
    for radius, color in ((10, OUTLINE), (8, MAGENTA), (5, VIOLET), (2, WHITE)):
        d.ellipse([29 - radius, 32 - radius, 29 + radius, 32 + radius], fill=color)
    # Nose cannons
    box(d, 0, 18, 16, 24, STEEL)
    box(d, 0, 40, 16, 46, STEEL)
    line(d, [(0, 20), (14, 20)], CYAN)
    line(d, [(0, 44), (14, 44)], CYAN)
    # Side greebles
    for x in (20, 28, 46, 54, 62):
        line(d, [(x, 26), (x, 20)], MAGENTA_DARK)
        line(d, [(x, 38), (x, 44)], MAGENTA_DARK)
    for x in (38, 44, 50):
        line(d, [(x, 30), (x, 34)], WHITE)
    # Engines
    box(d, 82, 24, 95, 40, HULL_DARK)
    for y in (27, 31, 35, 39):
        line(d, [(86, y), (95, y)], CYAN_DARK)
    line(d, [(87, 27), (95, 27)], CYAN)
    line(d, [(87, 35), (95, 35)], MAGENTA)
    # Wing tips
    shape(d, [(40, 12), (54, 6), (70, 12), (54, 16)], HULL_LIGHT)
    shape(d, [(40, 52), (54, 58), (70, 52), (54, 48)], HULL_LIGHT)
    line(d, [(44, 10), (66, 8)], MAGENTA)
    line(d, [(44, 54), (66, 56)], MAGENTA)
    return im


def boss_laser():
    im = new(96, 64)
    d = ImageDraw.Draw(im)
    # Tall gate prongs at the front; the beams emerge from here.
    box(d, 2, 2, 12, 62, HULL_DARK)
    box(d, 4, 6, 10, 58, HULL)
    line(d, [(6, 4), (6, 60)], MAGENTA)
    line(d, [(9, 4), (9, 60)], CYAN_DARK)
    # Crossbar and spine.
    box(d, 12, 26, 30, 38, HULL_LIGHT)
    line(d, [(12, 30), (30, 30)], MAGENTA)
    line(d, [(12, 34), (30, 34)], CYAN)
    # Main hull.
    shape(d, [(24, 32), (36, 18), (66, 14), (88, 24), (90, 40), (66, 50), (36, 46)], HULL_DARK)
    shape(d, [(30, 32), (40, 22), (64, 20), (82, 28), (84, 36), (64, 44), (40, 42)], HULL)
    # Core at x=29 (the game draws its hit/phase ring there).
    for radius, color in ((9, OUTLINE), (7, MAGENTA), (4, VIOLET), (2, WHITE)):
        d.ellipse([29 - radius, 32 - radius, 29 + radius, 32 + radius], fill=color)
    # Neon detail.
    line(d, [(34, 18), (78, 20)], CYAN)
    line(d, [(34, 46), (78, 44)], MAGENTA)
    for x in (44, 52, 60):
        line(d, [(x, 26), (x, 38)], MAGENTA_DARK)
    # Engines.
    box(d, 84, 26, 95, 38, HULL_DARK)
    for y in (29, 32, 35):
        line(d, [(88, y), (95, y)], MAGENTA_DARK)
    line(d, [(88, 32), (95, 32)], CYAN)
    return im


def boss_missile():
    im = new(96, 64)
    d = ImageDraw.Draw(im)
    # Main carrier hull.
    shape(d, [(10, 32), (22, 18), (64, 14), (90, 22), (92, 42), (64, 50), (22, 46)], HULL_DARK)
    shape(d, [(18, 32), (28, 22), (62, 20), (84, 26), (86, 38), (62, 44), (28, 42)], HULL)
    # Missile pods above and below.
    for cy in (8, 56):
        box(d, 26, cy - 7, 48, cy + 7, HULL_DARK)
        box(d, 29, cy - 5, 45, cy + 5, HULL_LIGHT)
        d.ellipse([31, cy - 4, 39, cy + 4], fill=AMBER_DARK, outline=OUTLINE)
        d.ellipse([33, cy - 2, 37, cy + 2], fill=AMBER)
        line(d, [(42, cy - 4), (46, cy)], AMBER)
    # Front launch tubes.
    box(d, 0, 24, 18, 30, STEEL)
    box(d, 0, 34, 18, 40, STEEL)
    line(d, [(0, 26), (16, 26)], AMBER)
    line(d, [(0, 38), (16, 38)], AMBER)
    # Core at x=29 (the game draws its hit/phase ring there).
    for radius, color in ((9, OUTLINE), (7, AMBER), (4, AMBER_DARK), (2, WHITE)):
        d.ellipse([29 - radius, 32 - radius, 29 + radius, 32 + radius], fill=color)
    # Details.
    line(d, [(36, 20), (80, 24)], AMBER_DARK)
    line(d, [(36, 44), (80, 40)], AMBER_DARK)
    for x in (54, 62, 70):
        line(d, [(x, 28), (x, 36)], WHITE)
    # Engines.
    box(d, 86, 26, 95, 38, HULL_DARK)
    for y in (29, 32, 35):
        line(d, [(89, y), (95, y)], AMBER_DARK)
    line(d, [(89, 32), (95, 32)], AMBER)
    return im


def boss_storm():
    im = new(96, 64)
    d = ImageDraw.Draw(im)
    # Storm carrier hull: a ringed core with electric spines and a heavy engine block.
    shape(d, [(16, 32), (26, 20), (48, 14), (78, 18), (92, 28), (94, 42), (78, 52), (48, 50), (26, 44)], HULL_DARK)
    shape(d, [(24, 32), (34, 24), (50, 20), (74, 22), (86, 30), (88, 38), (74, 46), (50, 44), (34, 40)], HULL)
    for radius, color in ((17, OUTLINE), (14, VIOLET_DARK), (11, CYAN_DARK),
                          (8, VIOLET), (5, MAGENTA), (2, WHITE)):
        d.ellipse([29 - radius, 32 - radius, 29 + radius, 32 + radius],
                  outline=color, width=2 if radius > 8 else 1)
    for x in (20, 32, 44, 56):
        line(d, [(x, 20), (x - 4, 7)], CYAN)
        line(d, [(x, 44), (x - 4, 57)], CYAN)
        d.point((x - 4, 7), fill=WHITE)
        d.point((x - 4, 57), fill=WHITE)
    line(d, [(38, 18), (80, 22)], CYAN)
    line(d, [(38, 46), (80, 42)], MAGENTA)
    box(d, 84, 25, 95, 39, HULL_DARK)
    for y in (28, 32, 36):
        line(d, [(88, y), (95, y)], CYAN_DARK)
    line(d, [(88, 32), (95, 32)], CYAN)
    return im


def boss_null():
    im = new(96, 64)
    d = ImageDraw.Draw(im)
    # Final angular hull with crown blades and an exposed white/magenta core.
    shape(d, [(10, 32), (20, 14), (44, 8), (72, 12), (92, 24), (94, 40), (72, 54), (44, 56), (20, 48)], HULL_DARK)
    shape(d, [(18, 32), (28, 20), (46, 14), (70, 18), (84, 26), (86, 38), (70, 46), (46, 50), (28, 44)], HULL)
    shape(d, [(40, 10), (58, 4), (76, 12), (58, 16)], HULL_LIGHT)
    shape(d, [(40, 54), (58, 60), (76, 52), (58, 48)], HULL_LIGHT)
    for radius, color in ((12, OUTLINE), (10, MAGENTA), (7, VIOLET), (4, WHITE)):
        d.ellipse([29 - radius, 32 - radius, 29 + radius, 32 + radius], fill=color)
    line(d, [(44, 10), (70, 8)], MAGENTA)
    line(d, [(44, 54), (70, 56)], MAGENTA)
    for x in (50, 60, 70):
        line(d, [(x, 24), (x, 40)], WHITE)
    box(d, 84, 24, 95, 40, HULL_DARK)
    for y in (27, 32, 37):
        line(d, [(88, y), (95, y)], MAGENTA_DARK)
    line(d, [(88, 32), (95, 32)], WHITE)
    return im


def bullet_player():
    im = new(12, 4)
    d = ImageDraw.Draw(im)
    d.rectangle([0, 1, 11, 2], fill=CYAN_DARK)
    d.rectangle([2, 0, 9, 3], fill=CYAN)
    d.rectangle([4, 1, 10, 2], fill=WHITE)
    return im


def bullet_enemy():
    im = new(8, 8)
    d = ImageDraw.Draw(im)
    d.ellipse([0, 0, 7, 7], fill=MAGENTA_DARK, outline=OUTLINE)
    d.ellipse([1, 1, 6, 6], fill=MAGENTA)
    d.ellipse([3, 3, 5, 5], fill=WHITE)
    return im


def bullet_boss():
    im = new(12, 12)
    d = ImageDraw.Draw(im)
    d.ellipse([0, 0, 11, 11], fill=VIOLET_DARK, outline=OUTLINE)
    d.ellipse([1, 1, 10, 10], fill=VIOLET)
    d.ellipse([3, 3, 8, 8], fill=MAGENTA)
    d.ellipse([5, 5, 7, 7], fill=WHITE)
    return im


def capsule(kind):
    im = new(16, 16)
    d = ImageDraw.Draw(im)
    colors = {
        "power": (GREEN, GREEN_DARK),
        "shield": (CYAN, CYAN_DARK),
        "bomb": (MAGENTA, MAGENTA_DARK),
        "life": (RED, RED_DARK),
    }
    bright, dark = colors[kind]
    d.polygon([(8, 0), (15, 4), (15, 11), (8, 15), (1, 11), (1, 4)], fill=dark, outline=OUTLINE)
    d.polygon([(8, 2), (13, 5), (13, 10), (8, 13), (3, 10), (3, 5)], fill=HULL_DARK)
    d.line([(8, 2), (13, 5), (13, 10), (8, 13), (3, 10), (3, 5), (8, 2)], fill=bright, width=1)
    if kind == "power":
        d.line([(5, 8), (7, 5), (7, 8), (10, 5), (10, 10), (8, 10)], fill=WHITE, width=2)
    elif kind == "shield":
        d.polygon([(8, 4), (11, 6), (10, 10), (8, 12), (6, 10), (5, 6)], fill=bright, outline=WHITE)
    elif kind == "bomb":
        d.ellipse([5, 6, 10, 11], fill=WHITE, outline=OUTLINE)
        d.line([(8, 5), (9, 3), (11, 3)], fill=bright)
    elif kind == "life":
        d.rectangle([7, 5, 8, 11], fill=WHITE)
        d.rectangle([5, 7, 10, 9], fill=WHITE)
    return im


def bomb_icon():
    im = new(10, 10)
    d = ImageDraw.Draw(im)
    d.ellipse([1, 2, 8, 9], fill=MAGENTA_DARK, outline=OUTLINE)
    d.ellipse([3, 4, 7, 8], fill=MAGENTA)
    d.line([(6, 2), (8, 0)], fill=CYAN)
    d.point((8, 0), fill=WHITE)
    return im


def explosion(size, frame):
    im = new(size, size)
    d = ImageDraw.Draw(im)
    c = size // 2
    base = size * (0.18 + frame * 0.14)
    outer = int(base)
    inner = max(1, outer - max(2, size // 16))
    colors = [WHITE, AMBER, MAGENTA, VIOLET]
    color = colors[min(frame, len(colors) - 1)]
    d.ellipse([c - outer, c - outer, c + outer, c + outer], outline=color, width=max(1, size // 20))
    if frame < 3:
        d.ellipse([c - inner, c - inner, c + inner, c + inner], outline=OUTLINE, width=1)
    rng = random.Random(100 + frame + size)
    for i in range(6 + frame * 3):
        angle = rng.randrange(0, 360)
        distance = rng.randrange(outer // 3, outer + size // 8)
        x = c + int(distance * 0.7071)
        y = c + int(distance * 0.7071)
        # cheap directional shards; deterministic enough for the atlas
        dx = rng.choice((-1, 1)) * rng.randrange(1, max(2, size // 8))
        dy = rng.choice((-1, 1)) * rng.randrange(1, max(2, size // 8))
        d.line([(x, y), (x + dx, y + dy)], fill=color)
    return im


def background():
    width, height = 512, 180
    image = Image.new("RGBA", (width, height), (5, 7, 16, 255))
    draw = ImageDraw.Draw(image)

    # Deep vertical gradient.
    for y in range(height):
        t = y / (height - 1)
        r = int(5 + 10 * t)
        g = int(7 + 5 * t)
        b = int(16 + 14 * t)
        draw.line([(0, y), (width, y)], fill=(r, g, b, 255))

    # Big, soft, dark nebulae. Duplicate across the seam so the tile wraps.
    nebulae = [
        (90, 58, 150, 54, (22, 8, 38, 255)),
        (310, 95, 190, 60, (8, 18, 38, 255)),
        (430, 40, 110, 38, (30, 8, 30, 255)),
        (210, 30, 120, 34, (10, 24, 36, 255)),
    ]
    for cx, cy, rx, ry, color in nebulae:
        for shift in (-width, 0, width):
            draw.ellipse([cx + shift - rx, cy - ry, cx + shift + rx, cy + ry], fill=color)

    # A dim, distant planet with a thin ring.
    px, py, pr = 392, 58, 30
    draw.ellipse([px - 48, py - 15, px + 48, py + 15], outline=(22, 62, 82, 255), width=2)
    draw.ellipse([px - pr, py - pr, px + pr, py + pr], fill=(18, 24, 44, 255))
    draw.ellipse([px - pr + 6, py - pr + 4, px + pr + 6, py + pr + 4], fill=(34, 56, 78, 255))
    draw.ellipse([px - pr - 4, py - pr - 4, px + pr - 4, py + pr - 4], fill=(18, 24, 44, 255))
    draw.arc([px - 48, py - 15, px + 48, py + 15], 190, 350, fill=(48, 150, 172, 255), width=2)

    # Star dust at several brightnesses.
    rng = random.Random(4417)
    for i in range(220):
        x = rng.randrange(0, width)
        y = rng.randrange(0, height)
        if rng.random() < 0.75:
            color = (80, 90, 120, 255)
        elif rng.random() < 0.5:
            color = (0, 150, 160, 255)
        else:
            color = (130, 40, 110, 255)
        draw.point((x, y), fill=color)
        if rng.random() < 0.06:
            draw.line([(x, y), (x + rng.randrange(2, 7), y)], fill=color)

    # Dark foreground debris / derelict structures near the bottom. It repeats across
    # the tile seam because each shape is drawn at x, x - width and x + width.
    shapes = [
        (52, 164, 54, 24),
        (180, 172, 72, 20),
        (312, 158, 46, 30),
        (452, 176, 84, 16),
    ]
    for cx, base, rx, height_ in shapes:
        points = [
            (cx - rx, base),
            (cx - rx + 10, base - height_),
            (cx - 8, base - height_ - 5),
            (cx + rx - 12, base - height_ + 2),
            (cx + rx, base),
        ]
        for shift in (-width, 0, width):
            shifted = [(x + shift, y) for x, y in points]
            draw.polygon(shifted, fill=(10, 14, 26, 255), outline=(18, 26, 42, 255))
            draw.line([(cx + shift - 20, base - height_ + 5), (cx + shift + 20, base - height_ + 5)],
                      fill=(0, 90, 100, 255))
            draw.point((cx + shift - 5, base - height_ + 8), fill=(255, 120, 40, 255))

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    image.save(OUT_DIR / "background.png")
    image.save(OUT_DIR / "background.tga")
    print("background: 512x180")


def main():
    frames = [
        ("player", player()),
        ("player_kite", player_kite()),
        ("player_bulwark", player_bulwark()),
        ("flame1", flame(1)),
        ("flame2", flame(2)),
        ("drone", drone()),
        ("darter", darter()),
        ("fighter", fighter()),
        ("gunner", gunner()),
        ("asteroid1", asteroid(1)),
        ("asteroid2", asteroid(2)),
        ("meteor", meteor()),
        ("boss", boss()),
        ("boss_laser", boss_laser()),
        ("boss_missile", boss_missile()),
        ("boss_storm", boss_storm()),
        ("boss_null", boss_null()),
        ("player_bullet", bullet_player()),
        ("enemy_bullet", bullet_enemy()),
        ("boss_bullet", bullet_boss()),
        ("capsule_power", capsule("power")),
        ("capsule_shield", capsule("shield")),
        ("capsule_bomb", capsule("bomb")),
        ("capsule_life", capsule("life")),
        ("bomb_icon", bomb_icon()),
    ]
    for i in range(1, 5):
        frames.append((f"explosion{i}", explosion(32, i - 1)))
    for i in range(1, 5):
        frames.append((f"explosion_big{i}", explosion(64, i - 1)))

    # Shelf pack, tallest first, with a little padding.
    padding = 1
    width = 256
    items = sorted(frames, key=lambda item: (-item[1].height, -item[1].width))
    placed = []
    x = y = row_height = 0
    for name, image in items:
        if x + image.width > width:
            x = 0
            y += row_height + padding
            row_height = 0
        placed.append((name, image, x, y))
        x += image.width + padding
        row_height = max(row_height, image.height)
    height = y + row_height
    if height > 320:
        raise SystemExit(f"atlas is {height}px tall; increase the height constant")

    atlas = Image.new("RGBA", (width, height), TRANSPARENT)
    for name, image, px, py in placed:
        atlas.alpha_composite(image, (px, py))

    OUT_DIR.mkdir(parents=True, exist_ok=True)
    atlas.save(OUT_DIR / "hypersonic-atlas.png")
    atlas.save(OUT_DIR / "hypersonic-atlas.tga")
    with open(OUT_DIR / "hypersonic-atlas.txt", "w", newline="\n") as f:
        f.write("# name x y width height\n")
        for name, image, px, py in placed:
            f.write(f"{name} {px} {py} {image.width} {image.height}\n")
    print(f"atlas: {width}x{height}, {len(placed)} frames -> {OUT_DIR}")
    background()


if __name__ == "__main__":
    main()
