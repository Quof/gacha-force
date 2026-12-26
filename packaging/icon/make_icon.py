#!/usr/bin/env python3
"""Draws the icon of Gatcha Force (icon.ico, icon.png): a toy robot in a vending machine capsule, over a
gear. An original drawing: nothing in it comes from the game. Usage: make_icon.py (needs Pillow)"""
import math
import os

from PIL import Image, ImageChops, ImageDraw, ImageFilter

S = 2048
C = S / 2
NAVY, BLUE, BLUE_DARK, BLUE_LIGHT = (16, 28, 84), (38, 104, 214), (22, 62, 150), (120, 186, 255)
YELLOW, ORANGE, PALE = (255, 206, 40), (244, 132, 24), (255, 242, 176)
RED, RED_DARK, RED_LIGHT = (222, 48, 40), (150, 22, 26), (255, 120, 96)


def gear(radius, teeth, depth, turn=0.0):
    points = []
    for i in range(teeth):
        a = 2 * math.pi * (i + turn) / teeth
        w = 2 * math.pi / teeth
        for f, r in ((-0.30, radius - depth), (-0.20, radius), (0.20, radius), (0.30, radius - depth)):
            points.append((C + r * math.cos(a + f * w), C + r * math.sin(a + f * w)))
    return points


def disc(r, cx=C, cy=C):
    return (cx - r, cy - r, cx + r, cy + r)


def mask(draw):
    m = Image.new("L", (S, S), 0)
    draw(ImageDraw.Draw(m))
    return m


def vertical(top, bottom, y0, y1):
    g = Image.new("RGB", (1, S))
    for y in range(S):
        t = min(max((y - y0) / (y1 - y0), 0), 1)
        g.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip(top, bottom)))
    return g.resize((S, S))


def draw_icon(small=False):
    im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    teeth, depth = (8, 210) if small else (10, 170)
    border = 70 if small else 46

    def put(colour, m):
        layer = colour if isinstance(colour, Image.Image) else Image.new("RGB", (S, S), colour)
        im.paste(layer, (0, 0), m)

    # Gear, with a dark outline
    outer = 1000
    shape = mask(lambda d: d.polygon(gear(outer, teeth, depth, 0.5), fill=255))
    put(NAVY, shape)
    inner = mask(lambda d: d.polygon(gear(outer - border, teeth, depth - 6, 0.5), fill=255))
    put(vertical(RED_LIGHT, RED_DARK, 60, S - 120), inner)
    put(RED, mask(lambda d: d.ellipse(disc(outer - depth - border - 6), fill=255)))
    # Capsule: a clear lid over a blue cup, a little tilted
    r = 700 if small else 676
    tilt = -14
    turn = lambda m: m.rotate(tilt, center=(C, C), resample=Image.BICUBIC)
    put(NAVY, mask(lambda d: d.ellipse(disc(r + border), fill=255)))
    ball = mask(lambda d: d.ellipse(disc(r), fill=255))
    put(vertical((226, 246, 255), (150, 208, 246), C - r, C + 200), ball)

    # The robot: helmet with a crest, face, eyes
    red, dark = (232, 52, 42), (164, 24, 28)
    e = 34 if not small else 46  # outline
    hx, hy = C, C - 60
    w, h = (372, 400) if not small else (420, 430)
    robot = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(robot)

    def shape_(points, colour):
        d.polygon(points, fill=colour)
        d.line(points + points[:2], fill=NAVY, width=e, joint="curve")

    for side in (-1, 1):  # ears
        x0, x1 = sorted((hx + side * (w - 20), hx + side * (w + 108)))
        d.rounded_rectangle((x0, hy - 96, x1, hy + 150), 40, fill=YELLOW, outline=NAVY, width=e)
    d.rounded_rectangle((hx - w, hy - h, hx + w, hy + 420), 250, fill=red, outline=NAVY, width=e)
    if not small:
        d.rounded_rectangle((hx + w - 150, hy - h + 190, hx + w - e, hy + 300), 60, fill=dark)
    d.rounded_rectangle((hx - w + 92, hy - 88, hx + w - 92, hy + 420), 90, fill=(240, 244, 250), outline=NAVY, width=e)
    d.rounded_rectangle((hx - w + 92, hy - 88, hx + w - 92, hy + 128), 60, fill=NAVY)
    for side in (-1, 1):  # eyes: open, a little slanted
        x, q = hx + side * 142, 84 if not small else 104
        inner, outer_ = (hx + side * (142 - q), hx + side * (142 + q))
        d.polygon([(inner, hy + 8), (outer_, hy - 40), (outer_, hy + 58), (inner, hy + 84)], fill=(120, 255, 236))
    m, t = (124, 34) if not small else (140, 50)  # a slight smile
    box = (hx - m, hy + 96, hx + m, hy + 96 + m * 1.25)
    d.arc(box, 25, 155, fill=NAVY, width=t)
    shape_([(hx - 84, hy - 96), (hx - 60, hy - h - 130), (hx + 60, hy - h - 130), (hx + 84, hy - 96)], YELLOW)
    robot = robot.rotate(tilt, center=(C, C), resample=Image.BICUBIC)
    im.paste(robot, (0, 0), ImageChops.multiply(robot.getchannel("A"), ball))

    # The cup, in front
    cut = C + (270 if not small else 290)
    band = 40 if not small else 56
    put(NAVY, ImageChops.multiply(ball, turn(mask(lambda d: d.rectangle((-S, cut - band, 2 * S, 2 * S), fill=255)))))
    cup = ImageChops.multiply(ball, turn(mask(lambda d: d.rectangle((-S, cut + band, 2 * S, 2 * S), fill=255))))
    put(vertical(BLUE, BLUE_DARK, C, C + r), cup)
    if not small:
        rim = ImageChops.subtract(ball, mask(lambda d: d.ellipse(disc(r - 30, C - 24, C - 40), fill=255)))
        put(BLUE_LIGHT, ImageChops.multiply(rim, cup).point(lambda v: v * 6 // 10))
        # Shine of the clear lid
        shine = ImageChops.subtract(mask(lambda d: d.ellipse(disc(r - 50), fill=255)),
                                    mask(lambda d: d.ellipse(disc(r - 40, C + 64, C + 78), fill=255)))
        shine = ImageChops.multiply(shine, mask(lambda d: d.rectangle((0, 0, C + 40, C + 20), fill=255)))
        put((255, 255, 255), shine.filter(ImageFilter.GaussianBlur(8)).point(lambda v: v * 8 // 10))
    return im


if __name__ == "__main__":
    here = os.path.dirname(os.path.abspath(__file__))
    big, small = draw_icon(), draw_icon(True)
    sizes = [256, 128, 64, 48, 32, 24, 20, 16]
    images = [(big if n >= 48 else small).resize((n, n), Image.LANCZOS) for n in sizes]
    images[0].save(os.path.join(here, "icon.png"))
    images[0].save(os.path.join(here, "icon.ico"), sizes=[(n, n) for n in sizes], append_images=images[1:])
