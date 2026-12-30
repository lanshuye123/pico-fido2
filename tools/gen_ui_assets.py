#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Generate the build-time brand layer, bitmap font and emblem masks.

Everything that identifies the token (organisation name, product name, logo,
USB descriptors) comes from a JSON configuration file.  Nothing in the checked
in sources names an organisation or embeds a logo.

The generator writes into the build directory:

    shield_brand.h / shield_brand.c   configured display strings
    shield_fonts.c                    16px glyphs for the UI
    shield_emblem.c                   96/80/64/24px logo masks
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
    "font",
    "extra_glyphs",
    "extra_glyphs_file",
)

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


def load_emblem_source(cfg: dict) -> "Image.Image":
    from PIL import Image, ImageOps

    path = cfg.get("emblem")
    if not path:
        return generic_emblem()
    if not Path(path).is_file():
        raise SystemExit(f"emblem not found: {path}")
    with Image.open(path) as image:
        rgba = image.convert("RGBA")
    alpha = rgba.getchannel("A")
    if alpha.getextrema()[0] < 250:
        return alpha
    # Opaque artwork: treat dark pixels as the foreground mark.
    return ImageOps.invert(rgba.convert("L"))


def write_mask(name: str, data: bytes, width: int) -> str:
    stride = (width + 7) // 8
    out = []
    for y in range(width):
        row = data[y * stride : (y + 1) * stride]
        out.append("    " + ", ".join(f"0x{b:02X}" for b in row) + ",")
    return "\n".join([f"static const uint8_t {name}_data[{width * stride}] = {{"] + out + ["};"])


def write_emblem(path: Path, cfg: dict) -> None:
    from PIL import Image

    source = load_emblem_source(cfg)
    chunks = []
    chunks.append("/* Generated by tools/gen_ui_assets.py. Do not edit. */")
    chunks.append("/* SPDX-License-Identifier: AGPL-3.0-or-later */")
    chunks.append('#include "shield_emblem.h"')
    chunks.append("")
    for size in EMBLEM_SIZES:
        alpha = source.resize((size, size), Image.Resampling.LANCZOS)
        bits = bytearray((size + 7) // 8 * size)
        stride = (size + 7) // 8
        for y in range(size):
            for x in range(size):
                if alpha.getpixel((x, y)) >= 96:
                    bits[y * stride + (x >> 3)] |= 1 << (7 - (x & 7))
        chunks.append(write_mask(f"emblem_{size}", bytes(bits), size))
        chunks.append("")
    for size in EMBLEM_SIZES:
        stride = (size + 7) // 8
        chunks.append(
            f"const shield_mask_t shield_emblem_{size} = {{ emblem_{size}_data, {size}, {size}, {stride} }};"
        )
    chunks.append("")
    path.write_text("\n".join(chunks), encoding="utf-8")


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
    write_emblem(out / "shield_emblem.c", cfg)
    emblem = cfg.get("emblem")
    emblem_note = Path(emblem).name if emblem else "built-in placeholder"
    print(f"generated {glyph_count} glyphs and 4 emblem masks in {out} ({emblem_note})")


if __name__ == "__main__":
    main()
