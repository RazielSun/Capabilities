#!/usr/bin/env python3
# Copyright (c) 2026 Aleksandr Kardakov. Licensed under the MIT License. See LICENSE.
"""Draws docs/images/schedule.png (one frame of the world schedule (docs/contract.md, "Scheduling")) and Resources/Icon128.png.

    python3 Tools/lib/cap_draw_schedule.py [out.png]

Needs Pillow and the DejaVu fonts. The phases and tick groups are the plugin's (ECapabilityTickGroup,
GetCapabilityPhase); the two actors and their capabilities are an example.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

FONT_DIR = "/usr/share/fonts/truetype/dejavu/"
W, H = 1600, 720
INK, MUTED, LINE = (34, 38, 46), (110, 116, 128), (200, 205, 214)
PHASE_FILL = [(232, 240, 252), (234, 246, 236), (250, 241, 228)]
ACTOR = {"Player": (52, 110, 200), "Guard": (196, 96, 52)}
# (phase, engine group, [(tick group, [(actor, capability, state)])]) in schedule order.
FRAME = [
    ("PrePhysics", "TG_PrePhysics", [
        ("Input", [("Player", "UMoveInputCapability", "active")]),
        ("Movement", [("Player", "UMyDashCapability", "blocked: Move"), ("Guard", "UPatrolCapability", "active")]),
    ]),
    ("PostPhysics", "TG_PostPhysics", [
        ("Gameplay", [("Guard", "UStunCapability", "active, blocks Move on Player"), ("Player", "UFireCapability", "sleeping")]),
    ]),
    ("LateUpdate", "TG_PostUpdateWork", [
        ("AfterGameplay", [("Player", "UFootstepCapability", "active")]),
    ]),
]


def font(size, bold=False):
    return ImageFont.truetype(FONT_DIR + ("DejaVuSans-Bold.ttf" if bold else "DejaVuSans.ttf"), size)


def main():
    out = Path(sys.argv[1]) if len(sys.argv) > 1 else Path(__file__).resolve().parents[2] / "docs/images/schedule.png"
    image = Image.new("RGB", (W, H), "white")
    draw = ImageDraw.Draw(image)
    draw.text((40, 28), "One frame of UCapabilitySystem: every capability of the world, in one order", font=font(30, True), fill=INK)
    draw.text((40, 72), "order = tick group, then TickGroupOrder, then registration; actors interleave. "
              "Tags block across actors.", font=font(21), fill=MUTED)
    column, top, gap = (W - 80 - 2 * 30) // 3, 130, 30
    anchors = {}
    for index, (phase, engine, groups) in enumerate(FRAME):
        x = 40 + index * (column + gap)
        draw.rounded_rectangle((x, top, x + column, H - 90), 18, fill=PHASE_FILL[index], outline=LINE, width=2)
        draw.text((x + 20, top + 16), phase, font=font(26, True), fill=INK)
        draw.text((x + 20, top + 52), engine, font=font(19), fill=MUTED)
        y = top + 100
        for group, rows in groups:
            draw.text((x + 20, y), f"ECapabilityTickGroup::{group}", font=font(18, True), fill=MUTED)
            y += 32
            for actor, name, state in rows:
                faded = state.startswith(("blocked", "sleeping"))
                draw.rounded_rectangle((x + 20, y, x + column - 20, y + 74), 10, fill="white",
                                       outline=ACTOR[actor], width=2 if faded else 4)
                draw.rectangle((x + 20, y, x + 32, y + 74), fill=ACTOR[actor])
                draw.text((x + 46, y + 10), f"{actor}  {name}", font=font(19, True), fill=MUTED if faded else INK)
                draw.text((x + 46, y + 42), state, font=font(18), fill=MUTED)
                anchors[name] = (x + 20, x + column - 20, y + 37)
                y += 90
            y += 10
        if index < len(FRAME) - 1:
            ax = x + column + 4
            draw.polygon([(ax, H // 2 - 12), (ax + gap - 8, H // 2), (ax, H // 2 + 12)], fill=LINE)
    left, _, stun_y = anchors["UStunCapability"]
    _, right, dash_y = anchors["UMyDashCapability"]
    draw.line([(left, stun_y), (right + 30, stun_y), (right + 30, dash_y), (right, dash_y)], fill=ACTOR["Guard"], width=3)
    draw.polygon([(right, dash_y), (right + 14, dash_y - 8), (right + 14, dash_y + 8)], fill=ACTOR["Guard"])
    draw.text((40, H - 70), "A blocked capability does not activate; a request-only one sleeps until RequestCapability(). "
              "capabilities.Dump prints this order.", font=font(19), fill=MUTED)
    out.parent.mkdir(parents=True, exist_ok=True)
    image.save(out, optimize=True)
    print(out)
    draw_icon(Path(__file__).resolve().parents[2] / "Resources/Icon128.png")


def draw_icon(out):
    """Three stacked capability bars in the phase colours, the middle one blocked by a tag (the diagram in small)."""
    icon = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    draw = ImageDraw.Draw(icon)
    draw.rounded_rectangle((4, 4, 124, 124), 24, fill=(34, 38, 46))
    for row, colour in enumerate(((120, 168, 240), (236, 140, 92), (130, 200, 140))):
        y = 22 + row * 32
        draw.rounded_rectangle((22, y, 106, y + 22), 6, fill=colour if row != 1 else (34, 38, 46), outline=colour, width=4)
    draw.line([(30, 64), (98, 64)], fill=(236, 140, 92), width=4)
    out.parent.mkdir(parents=True, exist_ok=True)
    icon.save(out, optimize=True)
    print(out)


if __name__ == "__main__":
    main()
