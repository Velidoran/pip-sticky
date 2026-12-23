#!/usr/bin/env python3
"""Builds the README's pictures in media/ from Pip's own screen renders.

Usage: tools/readme_media.py RENDERS PHOTO OUT_DIR

  RENDERS  the folder `host/build/pip_render RENDERS` wrote. Every screen
           comes from the firmware's own drawing code, run on the host.
  PHOTO    a photo of Pip on a Sticky, with its metadata already stripped
           (design/pip-on-sticky.jpg).
  OUT_DIR  usually media/

It writes the screens in a Sticky-like frame, inked on e-paper gray, the
holiday outfits as an animated PNG, the README's banner, the social preview
(1280 x 640, for GitHub's Settings -> Social preview, which has no API), the
Playground card's picture (playground-preview.jpg, 1600 x 1200; copy it to
release/registry/pip/assets/preview.jpg) and the photo, cropped. Needs Pillow.
"""
import sys
from pathlib import Path

from PIL import Image, ImageDraw, ImageFilter, ImageFont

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
    ("portrait_companion_book", "continue-reading"),
    ("portrait_welcome_name", "welcome"),
    ("portrait_journal", "journal"),
    ("portrait_sleep", "sleep"),
    ("portrait_sleep_pinned", "sleep-day"),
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


ACCENT = (242, 222, 156)  # the one color: a warm butter yellow behind the screens
DOT = (228, 225, 214)
MUTED = (96, 95, 90)


def place(canvas: Image.Image, art: Image.Image, center: tuple, blur: int, drop: tuple, strength: int) -> None:
    """Composites `art` centered on `center`, over a soft shadow."""
    left, top = center[0] - art.width // 2, center[1] - art.height // 2
    alpha = Image.new("L", canvas.size, 0)
    alpha.paste(art.getchannel("A").point(lambda a: a * strength // 255), (left + drop[0], top + drop[1]))
    shadow = Image.new("RGBA", canvas.size, (52, 46, 24, 255))
    shadow.putalpha(alpha.filter(ImageFilter.GaussianBlur(blur)))
    canvas.alpha_composite(shadow)
    layer = Image.new("RGBA", canvas.size, (0, 0, 0, 0))
    layer.paste(art, (left, top), art)
    canvas.alpha_composite(layer)


def button(draw: ImageDraw.ImageDraw, xy: tuple, text: str, font, filled: bool, s: int) -> int:
    """A button in Pip's own style (dark, or outlined); returns its width."""
    x, y = xy
    pad, height = 20 * s, 50 * s
    width = round(draw.textlength(text, font=font)) + 2 * pad
    box = (x, y, x + width, y + height)
    if filled:
        draw.rounded_rectangle(box, 14 * s, fill=INK)
    else:
        draw.rounded_rectangle(box, 14 * s, fill=BEZEL, outline=INK, width=3 * s)
    draw.text((x + width // 2, y + height // 2), text, font=font, fill=PAPER if filled else INK, anchor="mm")
    return width


def social(renders: Path) -> Image.Image:
    """1280 x 640 for GitHub's social preview and link cards: big type that
    still reads as a thumbnail, the name and the pitch on the left, Pip's
    screens fanned out over one warm circle on the right."""
    w, h, s = 1280, 640, 2
    canvas = Image.new("RGBA", (w * s, h * s), BACKDROP + (255,))
    draw = ImageDraw.Draw(canvas)
    for y in range(16, h, 32):
        for x in range(16, w, 32):
            draw.ellipse(((x - 1.6) * s, (y - 1.6) * s, (x + 1.6) * s, (y + 1.6) * s), fill=DOT)
    cx, cy, r = 962, 326, 342
    draw.ellipse(((cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s), fill=ACCENT)

    def device(name: str, height: int, angle: float) -> Image.Image:
        frame = framed(Image.open(renders / f"{name}.png"), bezel=22, radius=34)
        frame = frame.resize((round(frame.width * height * s / frame.height), height * s), Image.LANCZOS)
        return frame.rotate(angle, resample=Image.BICUBIC, expand=True) if angle else frame

    place(canvas, device("portrait_reader_page", 440, 8), (796 * s, 340 * s), 14 * s, (6 * s, 12 * s), 70)
    place(canvas, device("portrait_wifi_listen", 440, -8), (1128 * s, 340 * s), 14 * s, (6 * s, 12 * s), 70)
    place(canvas, device("portrait_companion", 530, 0), (962 * s, 320 * s), 18 * s, (8 * s, 16 * s), 90)

    draw = ImageDraw.Draw(canvas)
    x = 68 * s
    draw.text((x - 6 * s, 176 * s), "Pip", font=ImageFont.truetype(FONT_BOLD, 176 * s), fill=INK, anchor="ls")
    pitch = ImageFont.truetype(FONT, 35 * s)
    for i, line in enumerate(["A little creature for your", "reTerminal Sticky, with a", "real toolkit around it."]):
        draw.text((x, (262 + 46 * i) * s), line, font=pitch, fill=INK, anchor="ls")

    label = ImageFont.truetype(FONT_BOLD, 25 * s)
    rows = [[("E-reader", True), ("Voice-to-list notes", False)],
            [("Wi-Fi monitor", False), ("Pip meets Pip", True)]]
    for i, row in enumerate(rows):
        left = x
        for text, filled in row:
            left += button(draw, (left, (394 + 64 * i) * s), text, label, filled, s) + 12 * s
    draw.text((x, 574 * s), "Open source  ·  flash it from your browser", font=ImageFont.truetype(FONT, 22 * s),
              fill=MUTED, anchor="ls")
    return canvas.resize((w, h), Image.LANCZOS).convert("RGB")


def advert(renders: Path) -> Image.Image:
    """1600 x 1200 (4:3) for the Playground card, which fits a picture into a
    4:3 box: Pip large on the left, the four-player life counter above, and a
    book page, a voice note made into a list and the Wi-Fi monitor below. No
    words, because the card prints Pip's name and summary right under it."""
    w, h, s = 1600, 1200, 2
    canvas = Image.new("RGBA", (w * s, h * s), BACKDROP + (255,))
    draw = ImageDraw.Draw(canvas)
    for y in range(20, h, 40):
        for x in range(20, w, 40):
            draw.ellipse(((x - 2) * s, (y - 2) * s, (x + 2) * s, (y + 2) * s), fill=DOT)
    cx, cy, r = 700, 620, 560
    draw.ellipse(((cx - r) * s, (cy - r) * s, (cx + r) * s, (cy + r) * s), fill=ACCENT)

    # (render, height for upright screens or width for sideways ones, angle, center)
    devices = [
        ("portrait_companion", 920, -3, (400, 615)),
        ("life_four", 700, -3, (1150, 295)),
        ("portrait_reader_page", 480, 5, (870, 905)),
        ("portrait_wifi_listen", 480, -5, (1422, 905)),
        ("portrait_voice_open", 490, 0, (1148, 912)),
    ]
    for name, size, angle, (x, y) in devices:
        frame = framed(Image.open(renders / f"{name}.png"), bezel=22, radius=34)
        if frame.width > frame.height:
            frame = frame.resize((size * s, round(frame.height * size * s / frame.width)), Image.LANCZOS)
        else:
            frame = frame.resize((round(frame.width * size * s / frame.height), size * s), Image.LANCZOS)
        frame = frame.rotate(angle, resample=Image.BICUBIC, expand=True)
        place(canvas, frame, (x * s, y * s), 16 * s, (7 * s, 14 * s), 80)
    return canvas.resize((w, h), Image.LANCZOS).convert("RGB")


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
    social(renders).save(out / "social-preview.png", optimize=True)
    advert(renders).save(out / "playground-preview.jpg", quality=90, optimize=True, progressive=True)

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
