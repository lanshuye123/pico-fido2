#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Generate the build-time brand layer, bitmap font and emblem masks.

Everything that identifies the token (organisation name, product name, logo,
USB descriptors) comes from a JSON configuration file.  Nothing in the checked
in sources names an organisation or embeds a logo.

The generator writes into the build directory:

    shield_brand.h / shield_brand.c   configured display strings
    shield_colors.h                   configured UI colour palette
    shield_fonts.c                    16px glyphs for the UI
    shield_emblem.c                   96/80/64/24px logos: 1-bit masks for
                                      one-colour marks, indexed colour with
                                      4-bit alpha for multi-colour artwork
    brand.cmake                       USB names/VID/PID for CMake

Usage:
    python3 tools/gen_ui_assets.py --config ../config/default.json
    python3 tools/gen_ui_assets.py --config ../config/default.json --out-dir build/generated
    python3 tools/gen_ui_assets.py --config ../config/default.json --cmake-only

``--cmake-only`` needs no Pillow/fontTools and is enough for a UI-less build,
which still needs the configured USB strings.
"""

from __future__ import annotations

import argparse
import json
import re
from pathlib import Path


ROOT = Path(__file__).resolve().parents[1]
DEFAULT_CONFIG = ROOT.parent / "config" / "default.json"
GLYPH_ROWS = 17
GLYPH_STRIDE = 2  # 16 pixels wide, one bit per pixel
EMBLEM_SIZES = (96, 80, 64, 24)

FIELDS = (
    "organization",
    "product",
    "tagline",
    "link_page_title",
    "usb_manufacturer",
    "usb_product",
    "usb_vid",
    "usb_pid",
    "emblem",
    "colors",
    "font",
    "extra_glyphs",
    "extra_glyphs_file",
)

COLOR_KEYS = (
    "background",
    "panel",
    "line",
    "accent",
    "accent_dim",
    "danger",
    "danger_dark",
    "text",
    "muted",
    "success",
)

DEFAULT_COLORS = {
    "background": (7, 9, 14),
    "panel": (14, 20, 30),
    "line": (35, 47, 63),
    "accent": (253, 207, 48),
    "accent_dim": (126, 99, 28),
    "danger": (210, 32, 48),
    "danger_dark": (82, 14, 23),
    "text": (244, 241, 232),
    "muted": (130, 143, 160),
    "success": (84, 224, 154),
}

DEFAULTS = {
    "organization": "Example Organization",
    "product": "USB Security Token",
    "tagline": "USB Security Token · FIDO2 · CCID",
    "link_page_title": "Secure Link",
    "usb_manufacturer": "DIY",
    "usb_product": "USB Security Token",
    "usb_vid": "0x1D50",
    "usb_pid": "0x619B",
    "emblem": None,
    "colors": None,
    "font": str(ROOT / "assets" / "wqy-bitmap-song-monospaced-16px-square.ttf"),
    "extra_glyphs": "",
    "extra_glyphs_file": str(ROOT / "assets" / "font-extra.txt"),
}

TEXT_FIELDS = (
    "organization",
    "product",
    "tagline",
    "link_page_title",
    "usb_manufacturer",
    "usb_product",
)


def parse_color(value: str) -> tuple[int, int, int]:
    text = value.strip()
    if text.startswith("#"):
        text = text[1:]
    elif text[:2].lower() == "0x":
        text = text[2:]
    if len(text) == 3:
        text = "".join(ch * 2 for ch in text)
    if re.fullmatch(r"[0-9A-Fa-f]{6}", text) is None:
        raise ValueError(value)
    return int(text[0:2], 16), int(text[2:4], 16), int(text[4:6], 16)


def resolve_colors(raw: object, label: str) -> dict[str, tuple[int, int, int]]:
    """Merge a JSON 'colors' object over the built-in palette."""
    colors = dict(DEFAULT_COLORS)
    if raw is None:
        return colors
    if not isinstance(raw, dict):
        raise SystemExit(f"{label}: 'colors' must be a JSON object")
    unknown = sorted(set(raw) - set(COLOR_KEYS))
    if unknown:
        raise SystemExit(f"{label}: unknown color(s): {', '.join(unknown)}")
    for key, value in raw.items():
        if value is None:
            continue
        if not isinstance(value, str):
            raise SystemExit(f"{label}: colors.{key} must be a string like #RRGGBB")
        try:
            colors[key] = parse_color(value)
        except ValueError:
            raise SystemExit(f"{label}: colors.{key} must look like #RRGGBB") from None
    return colors


def rgb565(color: tuple[int, int, int]) -> int:
    red, green, blue = color
    return ((red & 0xF8) << 8) | ((green & 0xFC) << 3) | (blue >> 3)


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--config",
        default=str(DEFAULT_CONFIG),
        help="Brand configuration JSON (paths inside it are relative to the file)",
    )
    parser.add_argument(
        "--out-dir",
        default=str(ROOT / "build-generated"),
        help="Directory for generated sources/headers",
    )
    parser.add_argument(
        "--cmake-only",
        action="store_true",
        help="Only emit brand.cmake (no Pillow/fontTools needed)",
    )
    parser.add_argument("--font", help="Override the font path from the config")
    parser.add_argument("--emblem", help="Override the emblem path from the config")
    parser.add_argument(
        "--sources",
        nargs="*",
        default=[
            str(ROOT / "src" / "shield" / "shield_ui.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "cbor_make_credential.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "cbor_get_assertion.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "cbor_selection.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "cbor_reset.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "cmd_register.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "cmd_authenticate.c"),
            str(ROOT / "pico-fido" / "src" / "fido" / "otp.c"),
            str(ROOT / "pico-openpgp" / "src" / "openpgp" / "cmd_pso.c"),
            str(ROOT / "pico-openpgp" / "src" / "openpgp" / "cmd_internal_aut.c"),
            str(ROOT / "pico-openpgp" / "src" / "openpgp" / "openpgp.c"),
            str(ROOT / "pico-openpgp" / "src" / "openpgp" / "piv.c"),
        ],
        help="UI source files whose non-ASCII characters should be included",
    )
    return parser.parse_args()


def resolve_path(base: Path, value: object) -> str | None:
    if value is None:
        return None
    text = str(value).strip()
    if not text:
        return None
    path = Path(text)
    if not path.is_absolute():
        path = (base / path).resolve()
    return str(path)


def load_config(path: Path) -> dict:
    if not path.is_file():
        raise SystemExit(f"brand config not found: {path}")
    try:
        raw = json.loads(path.read_text(encoding="utf-8"))
    except json.JSONDecodeError as exc:
        raise SystemExit(f"invalid JSON in {path}: {exc}") from exc
    if not isinstance(raw, dict):
        raise SystemExit(f"{path}: top level must be a JSON object")

    unknown = sorted(set(raw) - set(FIELDS))
    if unknown:
        raise SystemExit(f"{path}: unknown field(s): {', '.join(unknown)}")

    cfg = dict(DEFAULTS)
    cfg.update({key: value for key, value in raw.items() if value is not None or key == "emblem"})

    base = path.parent
    for key in ("emblem", "font", "extra_glyphs_file"):
        cfg[key] = resolve_path(base, cfg.get(key))
    if cfg["font"] is None:
        raise SystemExit(f"{path}: 'font' must point to a TTF/OTF file")
    cfg["config_path"] = str(path.resolve())

    for key in TEXT_FIELDS:
        value = cfg.get(key)
        if not isinstance(value, str) or not value.strip():
            raise SystemExit(f"{path}: '{key}' must be a non-empty string")
        if any(ch in value for ch in ('"', "\\")) or any(ord(ch) < 0x20 for ch in value):
            raise SystemExit(
                f"{path}: '{key}' must not contain quotes, backslashes or control characters"
            )
        if len(value) > 96:
            raise SystemExit(f"{path}: '{key}' is longer than 96 characters")

    for key in ("usb_vid", "usb_pid"):
        value = cfg.get(key)
        if not isinstance(value, str) or not re.fullmatch(r"0[xX][0-9A-Fa-f]{4}", value):
            raise SystemExit(f"{path}: '{key}' must look like 0x1D50")

    extra = cfg.get("extra_glyphs", "")
    if extra is None:
        extra = ""
    if not isinstance(extra, str):
        raise SystemExit(f"{path}: 'extra_glyphs' must be a string")
    cfg["extra_glyphs"] = extra

    cfg["colors"] = resolve_colors(raw.get("colors"), str(path))

    return cfg


def c_string(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"') + '"'


def cmake_string(value: str) -> str:
    return '"' + value.replace("\\", "\\\\").replace('"', '\\"').replace("$", "\\$") + '"'


def write_brand(args: argparse.Namespace, cfg: dict, out: Path) -> None:
    header = [
        "/* Generated by tools/gen_ui_assets.py from the brand config. Do not edit. */",
        "/* SPDX-License-Identifier: AGPL-3.0-or-later */",
        "#ifndef SHIELD_BRAND_H",
        "#define SHIELD_BRAND_H",
        "",
        "extern const char shield_brand_organization[];",
        "extern const char shield_brand_product[];",
        "extern const char shield_brand_tagline[];",
        "extern const char shield_brand_link_page_title[];",
        "",
        "#endif",
        "",
    ]
    (out / "shield_brand.h").write_text("\n".join(header), encoding="utf-8")

    source = [
        "/* Generated by tools/gen_ui_assets.py from the brand config. Do not edit. */",
        "/* SPDX-License-Identifier: AGPL-3.0-or-later */",
        '#include "shield_brand.h"',
        "",
        f"const char shield_brand_organization[] = {c_string(cfg['organization'])};",
        f"const char shield_brand_product[] = {c_string(cfg['product'])};",
        f"const char shield_brand_tagline[] = {c_string(cfg['tagline'])};",
        f"const char shield_brand_link_page_title[] = {c_string(cfg['link_page_title'])};",
        "",
    ]
    (out / "shield_brand.c").write_text("\n".join(source), encoding="utf-8")

    inputs = [
        cfg["config_path"],
        str(Path(__file__).resolve()),
        cfg["font"],
        *( [cfg["emblem"]] if cfg.get("emblem") else [] ),
        *( [cfg["extra_glyphs_file"]] if cfg.get("extra_glyphs_file") else [] ),
    ]
    cmake = [
        "# Generated by tools/gen_ui_assets.py from the brand config. Do not edit.",
        f"if(NOT DEFINED USB_PRODUCT_NAME)",
        f"  set(USB_PRODUCT_NAME {cmake_string(cfg['usb_product'])} CACHE STRING \"USB product name (UTF-8 supported)\")",
        "endif()",
        f"if(NOT DEFINED USB_MANUFACTURER_NAME)",
        f"  set(USB_MANUFACTURER_NAME {cmake_string(cfg['usb_manufacturer'])} CACHE STRING \"USB manufacturer name (UTF-8 supported)\")",
        "endif()",
        "if(NOT DEFINED USB_VID)",
        f"  set(USB_VID {cfg['usb_vid']} CACHE STRING \"USB vendor ID\")",
        "endif()",
        "if(NOT DEFINED USB_PID)",
        f"  set(USB_PID {cfg['usb_pid']} CACHE STRING \"USB product ID\")",
        "endif()",
        "set(SHIELD_BRAND_INPUTS",
        *[f"    {cmake_string(path)}" for path in inputs],
        ")",
        "",
    ]
    (out / "brand.cmake").write_text("\n".join(cmake), encoding="utf-8")

    color_lines = [
        "/* Generated by tools/gen_ui_assets.py from the brand config. Do not edit. */",
        "/* SPDX-License-Identifier: AGPL-3.0-or-later */",
        "#ifndef SHIELD_COLORS_H",
        "#define SHIELD_COLORS_H",
        "",
    ]
    for key in COLOR_KEYS:
        color_lines.append(
            f"#define SHIELD_COLOR_{key.upper()} 0x{rgb565(cfg['colors'][key]):04X}U"
        )
    color_lines += ["", "#endif", ""]
    (out / "shield_colors.h").write_text("\n".join(color_lines), encoding="utf-8")


def collect_codepoints(files: list[str], cfg: dict) -> list[int]:
    cps = set(range(0x20, 0x7F))
    for name in files:
        text = Path(name).read_text(encoding="utf-8")
        cps.update(ord(ch) for ch in text if ord(ch) > 0x7F and not ch.isspace())
    for key in ("organization", "product", "tagline", "link_page_title"):
        cps.update(ord(ch) for ch in cfg[key] if ord(ch) > 0x7F and not ch.isspace())
    cps.update(ord(ch) for ch in cfg["extra_glyphs"] if ord(ch) > 0x7F and not ch.isspace())
    extra_path = cfg.get("extra_glyphs_file")
    if extra_path and Path(extra_path).is_file():
        text = Path(extra_path).read_text(encoding="utf-8")
        cps.update(ord(ch) for ch in text if not ch.isspace())
    return sorted(cp for cp in cps if cp <= 0x10FFFF)


def render_glyph(font, ch: str) -> tuple[int, bytes]:
    from PIL import Image, ImageDraw

    advance = max(1, round(font.getlength(ch)))
    image = Image.new("1", (16, GLYPH_ROWS), 0)
    ImageDraw.Draw(image).text((0, 0), ch, font=font, fill=1)
    rgb = image.convert("L")
    rows = bytearray(GLYPH_ROWS * GLYPH_STRIDE)
    for y in range(GLYPH_ROWS):
        for x in range(16):
            if rgb.getpixel((x, y)) >= 128:
                rows[y * GLYPH_STRIDE + (x >> 3)] |= 1 << (7 - (x & 7))
    return advance, bytes(rows)


def write_font(path: Path, args: argparse.Namespace, cfg: dict) -> int:
    from fontTools.ttLib import TTFont
    from PIL import ImageFont

    font_path = Path(cfg["font"])
    if not font_path.is_file():
        raise SystemExit(f"font not found: {font_path}")
    face = TTFont(str(font_path))
    cmap = face.getBestCmap()
    font = ImageFont.truetype(str(font_path), 16)
    codepoints = collect_codepoints(args.sources, cfg)

    glyphs = []
    skipped = []
    for cp in codepoints:
        if cp not in cmap:
            skipped.append(cp)
            continue
        ch = chr(cp)
        advance, rows = render_glyph(font, ch)
        glyphs.append((cp, advance, rows))

    out = []
    out.append("/* Generated by tools/gen_ui_assets.py. Do not edit. */")
    out.append("/* SPDX-License-Identifier: AGPL-3.0-or-later */")
    out.append('#include "shield_fonts.h"')
    out.append("")
    out.append("const shield_glyph_t shield_font_glyphs[] = {")
    for cp, advance, rows in glyphs:
        chars = "".join(f"0x{byte:02X}," for byte in rows)
        out.append(f"    {{ 0x{cp:04X}u, {advance}u, {{ {chars} }} }}, /* U+{cp:04X} */")
    out.append("};")
    out.append("")
    out.append(
        "const size_t shield_font_glyph_count = sizeof(shield_font_glyphs) / sizeof(shield_font_glyphs[0]);"
    )
    out.append("")
    path.write_text("\n".join(out), encoding="utf-8")

    if skipped:
        print(
            "Font lacks these code points (they will render as '?'): "
            + ", ".join(f"U+{cp:04X}" for cp in skipped)
        )
    return len(glyphs)


def generic_emblem() -> "Image.Image":
    """Return a neutral placeholder mark (no real-world logo)."""
    from PIL import Image, ImageDraw

    size = 1024
    image = Image.new("L", (size, size), 0)
    draw = ImageDraw.Draw(image)

    def scaled(points):
        return [(round(x * size), round(y * size)) for x, y in points]

    draw.polygon(
        scaled([(0.50, 0.06), (0.88, 0.19), (0.85, 0.56), (0.50, 0.94),
                (0.15, 0.56), (0.12, 0.19)]),
        fill=255,
    )
    draw.polygon(
        scaled([(0.50, 0.18), (0.79, 0.27), (0.77, 0.54), (0.50, 0.83),
                (0.23, 0.54), (0.21, 0.27)]),
        fill=0,
    )
    radius = round(0.070 * size)
    cx = round(0.50 * size)
    cy = round(0.43 * size)
    draw.ellipse((cx - radius, cy - radius, cx + radius, cy + radius), fill=255)
    draw.rectangle(
        (round(0.462 * size), cy, round(0.538 * size), round(0.66 * size)),
        fill=255,
    )
    return image


def _limit_dimensions(image: "Image.Image", max_dim: int = 512) -> "Image.Image":
    from PIL import Image

    width, height = image.size
    longest = max(width, height)
    if longest <= max_dim:
        return image
    scale = max_dim / longest
    size = (max(1, round(width * scale)), max(1, round(height * scale)))
    return image.resize(size, Image.Resampling.LANCZOS)


def _color_distance(a, b) -> int:
    return max(abs(a[0] - b[0]), abs(a[1] - b[1]), abs(a[2] - b[2]))


def _border_background(rgb: "Image.Image") -> tuple[int, int, int] | None:
    width, height = rgb.size
    if width < 3 or height < 3:
        return None
    samples = []
    for x in range(width):
        samples.append(rgb.getpixel((x, 0)))
        samples.append(rgb.getpixel((x, height - 1)))
    for y in range(1, height - 1):
        samples.append(rgb.getpixel((0, y)))
        samples.append(rgb.getpixel((width - 1, y)))
    total = len(samples)
    average = tuple(sum(pixel[i] for pixel in samples) // total for i in range(3))
    close = sum(1 for pixel in samples if _color_distance(pixel, average) <= 24)
    return average if close * 10 >= total * 9 else None


def _key_out_background(rgba: "Image.Image") -> "Image.Image":
    """Make a uniform border background transparent by flooding from the edges."""
    from collections import deque

    rgb = rgba.convert("RGB")
    background = _border_background(rgb)
    if background is None:
        return rgba
    width, height = rgb.size
    source = rgb.load()
    alpha = rgba.getchannel("A").copy()
    alpha_pixels = alpha.load()
    visited = bytearray(width * height)
    queue = deque()

    def visit(x: int, y: int) -> None:
        index = y * width + x
        if visited[index]:
            return
        if _color_distance(source[x, y], background) > 28:
            return
        visited[index] = 1
        alpha_pixels[x, y] = 0
        queue.append((x, y))

    for x in range(width):
        visit(x, 0)
        visit(x, height - 1)
    for y in range(height):
        visit(0, y)
        visit(width - 1, y)
    while queue:
        x, y = queue.popleft()
        if x > 0:
            visit(x - 1, y)
        if x + 1 < width:
            visit(x + 1, y)
        if y > 0:
            visit(x, y - 1)
        if y + 1 < height:
            visit(x, y + 1)
    rgba.putalpha(alpha)
    return rgba


def _is_monochrome(rgba: "Image.Image") -> bool:
    red, green, blue, alpha = (band.tobytes() for band in rgba.split())
    total = 0
    sum_r = sum_g = sum_b = 0
    for index, value in enumerate(alpha):
        if value < 128:
            continue
        total += 1
        sum_r += red[index]
        sum_g += green[index]
        sum_b += blue[index]
    if total == 0:
        return True
    average = (sum_r / total, sum_g / total, sum_b / total)
    outliers = 0
    for index, value in enumerate(alpha):
        if value < 128:
            continue
        if max(
            abs(red[index] - average[0]),
            abs(green[index] - average[1]),
            abs(blue[index] - average[2]),
        ) > 32:
            outliers += 1
    return outliers * 1000 <= total


def prepare_emblem(cfg: dict) -> tuple["Image.Image", bool]:
    """Return the cropped source and whether it needs the colour representation.

    One-colour marks stay 1-bit masks and are tinted with the palette accent.
    Multi-colour artwork keeps its own colours and alpha.
    """
    from PIL import Image

    path = cfg.get("emblem")
    if not path:
        return generic_emblem(), False
    if not Path(path).is_file():
        raise SystemExit(f"emblem not found: {path}")
    with Image.open(path) as image:
        rgba = image.convert("RGBA")
    rgba = _limit_dimensions(rgba)
    if rgba.getchannel("A").getextrema()[0] >= 250:
        rgba = _key_out_background(rgba)
    bbox = rgba.getchannel("A").getbbox()
    if bbox is None:
        raise SystemExit(f"emblem has no visible pixels: {path}")
    rgba = rgba.crop(bbox)
    if _is_monochrome(rgba):
        return rgba.getchannel("A"), False
    return rgba, True


def _fit_into_square(image: "Image.Image", size: int) -> "Image.Image":
    from PIL import Image

    width, height = image.size
    scale = min(size / width, size / height)
    target_w = max(1, round(width * scale))
    target_h = max(1, round(height * scale))
    resized = image.resize((target_w, target_h), Image.Resampling.LANCZOS)
    offset = ((size - target_w) // 2, (size - target_h) // 2)
    if image.mode == "L":
        canvas = Image.new("L", (size, size), 0)
        canvas.paste(resized, offset)
    else:
        canvas = Image.new("RGBA", (size, size), (0, 0, 0, 0))
        canvas.alpha_composite(resized, offset)
    return canvas


def _pack_mask(alpha: "Image.Image", size: int) -> bytes:
    source = alpha.tobytes()
    stride = (size + 7) // 8
    out = bytearray(stride * size)
    for y in range(size):
        for x in range(size):
            if source[y * size + x] >= 96:
                out[y * stride + (x >> 3)] |= 1 << (7 - (x & 7))
    return bytes(out)


def _quantize_palette(rgba: "Image.Image", max_colors: int):
    from PIL import Image

    red, green, blue, alpha = (band.tobytes() for band in rgba.split())
    samples = [
        (red[index], green[index], blue[index])
        for index, value in enumerate(alpha)
        if value >= 128
    ]
    if not samples:
        samples = [(0, 0, 0)]
    strip = Image.new("RGB", (len(samples), 1))
    strip.putdata(samples)
    quantized = strip.quantize(
        colors=max_colors, method=Image.Quantize.MEDIANCUT, dither=Image.Dither.NONE
    )
    values = quantized.getpalette()
    palette = [
        (values[index * 3], values[index * 3 + 1], values[index * 3 + 2])
        for index in range(len(values) // 3)
    ]
    indices = quantized.tobytes()
    error = 0
    for index, color in zip(indices, samples):
        representative = palette[index]
        error += max(
            abs(color[0] - representative[0]),
            abs(color[1] - representative[1]),
            abs(color[2] - representative[2]),
        )
    return palette, error / len(samples)


def _build_palette(rgba: "Image.Image"):
    palette, error = _quantize_palette(rgba, 16)
    if error <= 6.0 and len(palette) <= 16:
        return palette, 4
    palette, _ = _quantize_palette(rgba, 256)
    return palette, 4 if len(palette) <= 16 else 8


def _palette_image(palette: list[tuple[int, int, int]]) -> "Image.Image":
    from PIL import Image

    values = []
    for red, green, blue in palette:
        values.extend((red, green, blue))
    values.extend([0] * (768 - len(values)))
    image = Image.new("P", (1, 1))
    image.putpalette(values)
    return image


def _pack_indices(indices: bytes, width: int, height: int, bpp: int) -> bytes:
    stride = (width * bpp + 7) // 8
    out = bytearray(stride * height)
    for y in range(height):
        for x in range(width):
            value = indices[y * width + x]
            position = y * stride + (x * bpp) // 8
            if bpp == 8:
                out[position] = value
            elif x & 1:
                out[position] |= value & 0x0F
            else:
                out[position] |= (value & 0x0F) << 4
    return bytes(out)


def _pack_alpha(alpha: "Image.Image", width: int, height: int) -> bytes:
    source = alpha.tobytes()
    stride = (width + 1) // 2
    out = bytearray(stride * height)
    for y in range(height):
        for x in range(width):
            value = source[y * width + x] >> 4
            position = y * stride + (x >> 1)
            if x & 1:
                out[position] |= value
            else:
                out[position] |= value << 4
    return bytes(out)


def _u8_array(name: str, data: bytes) -> str:
    lines = [f"static const uint8_t {name}[{len(data)}] = {{"]
    for offset in range(0, len(data), 16):
        chunk = data[offset : offset + 16]
        lines.append("    " + ", ".join(f"0x{value:02X}" for value in chunk) + ",")
    lines.append("};")
    return "\n".join(lines)


def write_emblem(path: Path, cfg: dict) -> str:
    from PIL import Image

    source, color_mode = prepare_emblem(cfg)
    chunks = [
        "/* Generated by tools/gen_ui_assets.py. Do not edit. */",
        "/* SPDX-License-Identifier: AGPL-3.0-or-later */",
        '#include "shield_emblem.h"',
        "",
    ]
    descriptors = []
    if color_mode:
        palette, bpp = _build_palette(source)
        indexed_palette = _palette_image(palette)
        palette_lines = [f"static const uint16_t emblem_palette[{len(palette)}] = {{"]
        for offset in range(0, len(palette), 8):
            chunk = palette[offset : offset + 8]
            palette_lines.append(
                "    " + ", ".join(f"0x{rgb565(color):04X}" for color in chunk) + ","
            )
        palette_lines.append("};")
        chunks.append("\n".join(palette_lines))
        chunks.append("")
        for size in EMBLEM_SIZES:
            target = _fit_into_square(source, size)
            quantized = target.convert("RGB").quantize(
                palette=indexed_palette, dither=Image.Dither.NONE
            )
            data = _pack_indices(quantized.tobytes(), size, size, bpp)
            alpha = target.getchannel("A")
            if min(alpha.tobytes()) >= 250:
                alpha_name = "NULL"
            else:
                alpha_name = f"emblem_{size}_alpha"
                chunks.append(_u8_array(alpha_name, _pack_alpha(alpha, size, size)))
                chunks.append("")
            chunks.append(_u8_array(f"emblem_{size}_data", data))
            chunks.append("")
            stride = (size * bpp + 7) // 8
            descriptors.append(
                "const shield_emblem_t shield_emblem_"
                f"{size} = {{ emblem_{size}_data, {alpha_name}, emblem_palette, "
                f"{size}, {size}, {stride}, {len(palette)}, {bpp} }};"
            )
        info = f"colour, {len(palette)}-colour palette, {bpp}-bit indices"
    else:
        for size in EMBLEM_SIZES:
            target = _fit_into_square(source, size)
            chunks.append(_u8_array(f"emblem_{size}_data", _pack_mask(target, size)))
            chunks.append("")
            stride = (size + 7) // 8
            descriptors.append(
                f"const shield_emblem_t shield_emblem_{size} = {{ emblem_{size}_data, "
                f"NULL, NULL, {size}, {size}, {stride}, 0, 1 }};"
            )
        info = "single-colour mask"
    chunks.extend(descriptors)
    chunks.append("")
    path.write_text("\n".join(chunks), encoding="utf-8")
    return info


def main() -> None:
    args = parse_args()
    config_path = Path(args.config).resolve()
    cfg = load_config(config_path)
    if args.font:
        cfg["font"] = str(Path(args.font).resolve())
    if args.emblem is not None:
        cfg["emblem"] = str(Path(args.emblem).resolve()) if args.emblem else None

    out = Path(args.out_dir).resolve()
    out.mkdir(parents=True, exist_ok=True)
    write_brand(args, cfg, out)

    if args.cmake_only:
        print(f"generated brand.cmake in {out}")
        return

    glyph_count = write_font(out / "shield_fonts.c", args, cfg)
    emblem_info = write_emblem(out / "shield_emblem.c", cfg)
    emblem = cfg.get("emblem")
    emblem_note = Path(emblem).name if emblem else "built-in placeholder"
    print(
        f"generated {glyph_count} glyphs and 4 emblems in {out} "
        f"({emblem_note}, {emblem_info})"
    )


if __name__ == "__main__":
    main()
