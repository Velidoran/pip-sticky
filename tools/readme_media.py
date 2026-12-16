#!/usr/bin/env python3
"""Builds the README's pictures in media/ from Pip's own screen renders.

Usage: tools/readme_media.py RENDERS PHOTO OUT_DIR

  RENDERS  the folder `host/build/pip_render RENDERS` wrote. Every screen
           comes from the firmware's own drawing code, run on the host.
  PHOTO    a photo of Pip on a Sticky, with its metadata already stripped
           (the registry's assets/preview.jpg).
  OUT_DIR  usually media/

It writes the screens in a Sticky-like frame, inked on e-paper gray, the
holiday outfits as an animated PNG, the banner (also GitHub's social preview,
1280 x 640) and the photo, cropped. Needs Pillow.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

INK = (38, 38, 36)
PAPER = (234, 232, 224)
BEZEL = (250, 250, 247)
EDGE = (198, 196, 190)
BACKDROP = (243, 241, 234)
FONT_BOLD = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
FONT = "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf"

# The gallery: (render, file name in media/screens).
SCREENS = [
    ("portrait_companion", "companion"),
    ("portrait_journal", "journal"),
    ("portrait_sleep", "sleep"),
    ("portrait_tools_all", "tools"),
    ("portrait_reader_page", "reader-page"),
    ("portrait_reader_library", "reader-library"),
    ("portrait_notes_list", "notes-list"),
    ("portrait_voice_open", "voice-note"),
    ("portrait_focus_running", "focus"),
    ("portrait_environment", "environment"),
    ("portrait_environment_history", "environment-history"),
    ("portrait_sudoku", "sudoku"),
    ("portrait_life", "life-counter"),
    ("portrait_wifi_listen", "wifi-listen"),
    ("portrait_wifi_check", "wifi-connection"),
    ("portrait_wifi", "wifi-nearby"),
    ("portrait_nearby", "nearby"),
    ("portrait_phone", "phone-page"),
    ("portrait_setup", "wifi-setup"),
    ("portrait_settings", "settings"),
]

OUTFITS = ["birthday", "new_year", "valentines", "st_patricks", "easter", "fourth",
           "halloween", "thanksgiving", "winter", "hatch_day"]


def inked(render: Image.Image) -> Image.Image:
    """The render's grays as ink on e-paper."""
    gray = render.convert("L")
    lut = []
    for channel in range(3):
        lut += [round(INK[channel] + (PAPER[channel] - INK[channel]) * v / 255) for v in range(256)]
    return Image.merge("RGB", (gray, gray, gray)).point(lut)


def framed(render: Image.Image, bezel: int = 20, radius: int = 28) -> Image.Image:
    """A screen in a white, rounded Sticky-like frame, transparent outside."""
    screen = inked(render)
    w, h = screen.width + 2 * bezel, screen.height + 2 * bezel
    scale = 4  # draw the corners large, then shrink, for smooth edges
    mask = Image.new("L", (w * scale, h * scale), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, w * scale - 1, h * scale - 1), radius * scale, fill=255)
    mask = mask.resize((w, h), Image.LANCZOS)
    body = Image.new("RGB", (w * scale, h * scale), EDGE)
    ImageDraw.Draw(body).rounded_rectangle((2 * scale, 2 * scale, w * scale - 1 - 2 * scale, h * scale - 1 - 2 * scale),
                                           (radius - 2) * scale, fill=BEZEL)
    body = body.resize((w, h), Image.LANCZOS)
    body.paste(screen, (bezel, bezel))
    ImageDraw.Draw(body).rectangle((bezel - 1, bezel - 1, bezel + screen.width, bezel + screen.height), outline=EDGE)
    out = body.convert("RGBA")
    out.putalpha(mask)
    return out


def save_png(image: Image.Image, path: Path) -> None:
    image.save(path, optimize=True)


def banner(renders: Path) -> Image.Image:
    """1280 x 640: the name and the pitch on the left, three screens on the right."""
    w, h = 1280, 640
    scale = 2
    canvas = Image.new("RGBA", (w * scale, h * scale), BACKDROP + (255,))
    draw = ImageDraw.Draw(canvas)
    title = ImageFont.truetype(FONT_BOLD, 150 * scale)
    pitch = ImageFont.truetype(FONT, 33 * scale)
    small = ImageFont.truetype(FONT, 24 * scale)
    x = 72 * scale
    draw.text((x, 118 * scale), "Pip", font=title, fill=INK)
    lines = ["A little creature who lives on", "your reTerminal Sticky, with", "a real toolkit around it."]
    for i, line in enumerate(lines):
        draw.text((x, (318 + 46 * i) * scale), line, font=pitch, fill=INK)
    draw.text((x, 488 * scale), "Books · voice lists · focus · weather", font=small, fill=(90, 90, 86))
    draw.text((x, 522 * scale), "Wi-Fi monitor · Pip meets Pip", font=small, fill=(90, 90, 86))

    shots = [("portrait_reader_page", 652, 92), ("portrait_wifi_listen", 1004, 92), ("portrait_companion", 806, 52)]
    for name, left, top in shots:
        frame = framed(Image.open(renders / f"{name}.png"))
        height = (h - 2 * top) * scale
        frame = frame.resize((round(frame.width * height / frame.height), height), Image.LANCZOS)
        shadow = Image.new("RGBA", frame.size, (0, 0, 0, 0))
        shadow.putalpha(frame.getchannel("A").point(lambda a: a * 40 // 255))
        canvas.alpha_composite(shadow, (left * scale + 8 * scale, top * scale + 10 * scale))
        canvas.alpha_composite(frame, (left * scale, top * scale))
    canvas = canvas.resize((w, h), Image.LANCZOS)
    return canvas.convert("RGB")


def main() -> int:
    if len(sys.argv) != 4:
        print(__doc__, file=sys.stderr)
        return 2
    renders, photo, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    (out / "screens").mkdir(parents=True, exist_ok=True)

    for render, name in SCREENS:
        save_png(framed(Image.open(renders / f"{render}.png")), out / "screens" / f"{name}.png")

    frames = [framed(Image.open(renders / f"portrait_holiday_{o}.png")) for o in OUTFITS]
    frames[0].save(out / "outfits.png", save_all=True, append_images=frames[1:], duration=1400, loop=0,
                   optimize=True)

    banner(renders).save(out / "banner.png", optimize=True)

    picture = Image.open(photo).convert("RGB")
    # The device and the hand holding it, without most of the window behind.
    crop = picture.crop((120, 210, 1080, 1650))
    crop.resize((600, 900), Image.LANCZOS).save(out / "pip-on-sticky.jpg", quality=86, optimize=True,
                                                 progressive=True)

    for path in sorted(out.rglob("*")):
        if path.is_file():
            print(f"{path.stat().st_size // 1024:5d} KB  {path.relative_to(out)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
