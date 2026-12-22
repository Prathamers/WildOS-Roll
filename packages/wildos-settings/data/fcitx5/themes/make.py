#!/usr/bin/python3
"""Draws the themes for Fcitx's list of suggested words (needs rsvg-convert).

    make.py     writes wildos-light and wildos-dark beside this file

The colours are the menus' own (glassContextMenu, borderContextMenu and
surfaceHover in wildos-ui's Style.qml, on an opaque ground: Fcitx has no
blur here). The highlighted word is a soft fill and not the accent colour,
as Fcitx keeps one text colour for every accent and white on a pale blue
could not be read.
"""

import os
import subprocess

HERE = os.path.dirname(os.path.abspath(__file__))
# The panel's image: a shadow, then the panel with 10 px corners.
SHADOW, CORNER, SIZE = 10, 12, 56
LOOKS = {
    "wildos-light": dict(name="Wild OS Light", panel="#f7f7f7", edge="#000000", edge_alpha=0.14, shade=0.05,
                         row="#000000", row_alpha=0.08, ink="#1d1f23"),
    "wildos-dark": dict(name="Wild OS Dark", panel="#232529", edge="#ffffff", edge_alpha=0.14, shade=0.09,
                        row="#ffffff", row_alpha=0.12, ink="#ffffff"),
}


def svg(width, height, body):
    return f'<svg xmlns="http://www.w3.org/2000/svg" width="{width}" height="{height}">{body}</svg>'


def panel(look):
    body = ""
    for i in range(SHADOW - 1):
        # Rings of a soft shadow, a little lower than the panel.
        inset = i + 1
        body += (f'<rect x="{inset}" y="{inset + 1}" width="{SIZE - 2 * inset}" height="{SIZE - 2 * inset - 1}" '
                 f'rx="{10 + SHADOW - inset}" fill="#000000" fill-opacity="{look["shade"] * (i + 1) / SHADOW:.4f}"/>')
    side = SIZE - 2 * SHADOW
    body += f'<rect x="{SHADOW}" y="{SHADOW}" width="{side}" height="{side}" rx="10" fill="{look["panel"]}"/>'
    body += (f'<rect x="{SHADOW + 0.5}" y="{SHADOW + 0.5}" width="{side - 1}" height="{side - 1}" rx="9.5" fill="none" '
             f'stroke="{look["edge"]}" stroke-opacity="{look["edge_alpha"]}"/>')
    return svg(SIZE, SIZE, body)


def row(look):
    return svg(20, 20, f'<rect width="20" height="20" rx="6" fill="{look["row"]}" fill-opacity="{look["row_alpha"]}"/>')


def line(look, points, size=16):
    return svg(size, size, f'<path d="{points}" fill="none" stroke="{look["ink"]}" stroke-width="1.5" '
                           'stroke-linecap="round" stroke-linejoin="round"/>')


def margin(section, value):
    if isinstance(value, int):
        value = (value,) * 4
    return f"[{section}]\n" + "".join(f"{k}={v}\n" for k, v in zip(("Left", "Right", "Top", "Bottom"), value)) + "\n"


def conf(look):
    text = f"""# Drawn by make.py.
[Metadata]
Name={look["name"]}
Version=1
Author=Wild OS
Description=The list of suggested words, like Wild OS's own menus
ScaleWithDPI=True

"""
    for part in ("InputPanel", "Menu"):
        ink = look["ink"]
        text += f"[{part}]\nNormalColor={ink}\nHighlightCandidateColor={ink}\n"
        if part == "InputPanel":
            text += (f"HighlightColor={ink}\nHighlightBackgroundColor={look['panel']}\n"
                     "PageButtonAlignment=Last Candidate\nFullWidthHighlight=True\n")
        text += "\n"
        text += f"[{part}/Background]\nImage=panel.png\n\n" + margin(f"{part}/Background/Margin", SHADOW + CORNER)
        text += margin(f"{part}/ContentMargin", SHADOW + 5)
        text += f"[{part}/Highlight]\nImage=row.png\n\n" + margin(f"{part}/Highlight/Margin", (9, 9, 7, 7))
        text += margin(f"{part}/TextMargin", (9, 9, 7, 7))
        if part == "InputPanel":
            text += margin("InputPanel/ShadowMargin", SHADOW)
            for name in ("PrevPage", "NextPage"):
                text += f"[InputPanel/{name}]\nImage={name[:4].lower()}.png\n\n" + margin(f"InputPanel/{name}/ClickMargin", 4)
        else:
            text += "[Menu/CheckBox]\nImage=check.png\n\n[Menu/SubMenu]\nImage=next.png\n\n"
            text += f"[Menu/Separator]\nColor={'#d9d9d9' if look['ink'] != '#ffffff' else '#3d3f43'}\n\n"
    return text.rstrip("\n") + "\n"


for folder, look in LOOKS.items():
    os.makedirs(os.path.join(HERE, folder), exist_ok=True)
    for name, picture in (("panel", panel(look)), ("row", row(look)),
                          ("prev", line(look, "M9.5 4.5 6 8l3.5 3.5")), ("next", line(look, "M6.5 4.5 10 8l-3.5 3.5")),
                          ("check", line(look, "M3.5 8.5l3 3 6-7"))):
        subprocess.run(["rsvg-convert", "-o", os.path.join(HERE, folder, name + ".png")], input=picture.encode(), check=True)
    with open(os.path.join(HERE, folder, "theme.conf"), "w", encoding="utf-8") as f:
        f.write(conf(look))
