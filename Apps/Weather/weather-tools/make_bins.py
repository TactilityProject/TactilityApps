#!/usr/bin/env python3
"""Convert the Weather source PNGs to LVGL RGB565A8 .bin images.

The app loads a .bin into PSRAM and draws it straight from memory. The firmware
has no decoded-image cache, so this avoids a PNG decode on every frame.

Usage (from the repository root):

    python Apps/Weather/weather-tools/make_bins.py

Source images live in Apps/Weather/weather-tools/source and are not packaged;
the generated assets go to Apps/Weather/assets.
"""

from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent
SOURCE = ROOT / "source"
ASSETS = ROOT.parent / "assets"

MAGIC = 0x19
COLOR_FORMAT_RGB565A8 = 0x14
HEADER_SIZE = 12

# The condition icons are used at the forecast (26/32) and hero (64/96) sizes.
# Only the sun and moon are also used at 20 px in the Details card, and the
# metric icons (humidity/wind/precipitation) are only used at 20 px.
WEATHER_SIZES = {"26", "32", "64", "96"}
DETAIL_ICONS = {"sun", "moon"}
METRIC_ICONS = {"humidity", "wind", "precipitation"}
TEMP_SIZES = {"40", "64"}


def wanted(group: str, name: str, size: str) -> bool:
    if group == "temp":
        return size in TEMP_SIZES
    if group != "weather":
        return False
    if name in METRIC_ICONS:
        return size == "20"
    if size == "20":
        return name in DETAIL_ICONS
    return size in WEATHER_SIZES


def rgb565(r: int, g: int, b: int) -> int:
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def convert(
    png_path: Path,
    output_path: Path,
    mono_value: int | None = None,
    darken: float | None = None,
) -> None:
    image = Image.open(png_path).convert("RGBA")
    width, height = image.size
    pixels = image.load()

    color = bytearray(width * height * 2)
    alpha = bytearray(width * height)
    index = 0
    alpha_index = 0
    for y in range(height):
        for x in range(width):
            r, g, b, a = pixels[x, y]
            if mono_value is not None:
                value = mono_value
            elif darken is not None:
                value = rgb565(int(r * darken), int(g * darken), int(b * darken))
            else:
                value = rgb565(r, g, b)
            color[index] = value & 0xFF
            color[index + 1] = value >> 8
            index += 2
            alpha[alpha_index] = a
            alpha_index += 1

    header = bytearray(HEADER_SIZE)
    header[0] = MAGIC
    header[1] = COLOR_FORMAT_RGB565A8
    header[4:6] = width.to_bytes(2, "little")
    header[6:8] = height.to_bytes(2, "little")
    header[8:10] = (width * 2).to_bytes(2, "little")

    output_path.parent.mkdir(parents=True, exist_ok=True)
    output_path.write_bytes(header + color + alpha)


def main() -> None:
    # Drop the previous output so unused combinations do not linger.
    if ASSETS.exists():
        for old in ASSETS.rglob("*.bin"):
            old.unlink()

    converted = 0
    for png_path in sorted(SOURCE.rglob("*.png")):
        relative = png_path.relative_to(SOURCE)
        group = relative.parts[0]
        name = png_path.stem.rsplit("-", 1)[0]
        size = png_path.stem.rsplit("-", 1)[-1]
        if not wanted(group, name, size):
            continue
        relative = relative.with_suffix(".bin")
        convert(png_path, ASSETS / relative)
        # The appearance settings mix light/dark with regular/mono. The app asks
        # for the set that contrasts with the current theme:
        # light regular: darkened colour art, mono light: black, mono dark: white.
        convert(png_path, ASSETS / "light" / relative, darken=0.5)
        convert(png_path, ASSETS / "mono" / relative, 0x0000)
        convert(png_path, ASSETS / "mono-white" / relative, 0xFFFF)
        converted += 1
    print("wrote", converted, "images to", ASSETS)


if __name__ == "__main__":
    main()
