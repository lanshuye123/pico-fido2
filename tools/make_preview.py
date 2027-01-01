#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Turn host-rendered PPM frames into GIF/PNG review material."""

from __future__ import annotations

import argparse
import json
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

from gen_ui_assets import resolve_colors


ROOT = Path(__file__).resolve().parents[1]
WORKSPACE = ROOT.parent
WIDTH = 240
HEIGHT = 135


SCREENS = {
    "01-idle-home": "idle-home",
    "02-confirm-fido2": "confirm-fido2",
    "03-result-confirmed": "result-confirmed",
    "04-confirm-openpgp": "confirm-openpgp",
    "05-result-canceled": "result-canceled",
    "06-result-timeout": "result-timeout",
    "07-idle-status": "idle-status",
    "08-idle-guide": "idle-guide",
    "09-idle-radar": "idle-radar",
}


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--frames", default=str(ROOT / "build-preview" / "frames"))
    parser.add_argument("--out", default=str(WORKSPACE / "preview"))
    parser.add_argument(
        "--config",
        default=str(WORKSPACE / "config" / "default.json"),
        help="Brand configuration used for preview captions and font selection",
    )
    parser.add_argument("--font", help="Override the preview caption font")
    return parser.parse_args()


def load_brand(path: Path) -> dict:
    try:
        data = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, json.JSONDecodeError):
        return {}
    return data if isinstance(data, dict) else {}


def load_ppm(frames: Path, stem: str) -> Image.Image:
    return Image.open(frames / f"{stem}.ppm").convert("RGB")


def scale(image: Image.Image) -> Image.Image:
    return image.resize((WIDTH * 2, HEIGHT * 2), Image.Resampling.NEAREST)


def make_sheet(
    out: Path,
    frames: Path,
    font_path: str,
    colors: dict[str, tuple[int, int, int]],
    name: str,
    title: str,
    entries: list[tuple[str, str]],
    columns: int,
    footer: str,
) -> None:
    image_gap = 18
    label_h = 34
    title_h = 58
    footer_h = 38
    margin = 22
    tile_w = WIDTH * 2
    rows = (len(entries) + columns - 1) // columns
    tile_h = HEIGHT * 2 + label_h
    width = margin * 2 + columns * tile_w + (columns - 1) * image_gap
    height = margin + title_h + rows * tile_h + (rows - 1) * image_gap + footer_h

    sheet = Image.new("RGB", (width, height), colors["background"])
    draw = ImageDraw.Draw(sheet)
    title_font = ImageFont.truetype(font_path, 30)
    label_font = ImageFont.truetype(font_path, 19)
    footer_font = ImageFont.truetype(font_path, 16)
    draw.text((margin, margin - 2), title, font=title_font, fill=colors["accent"])

    for index, (stem, label) in enumerate(entries):
        column = index % columns
        row = index // columns
        x = margin + column * (tile_w + image_gap)
        y = margin + title_h + row * (tile_h + image_gap)
        image = scale(load_ppm(frames, stem))
        sheet.paste(image, (x, y))
        draw.text((x + 3, y + HEIGHT * 2 + 5), label, font=label_font, fill=colors["text"])

    draw.text(
        (margin, height - footer_h + 4),
        footer,
        font=footer_font,
        fill=colors["muted"],
    )
    sheet.save(out / name)


def main() -> None:
    args = parse_args()
    config_path = Path(args.config)
    brand = load_brand(config_path)
    colors = resolve_colors(brand.get("colors"), str(config_path))
    product = brand.get("product", "USB 安全令牌")
    link_title = brand.get("link_page_title", "安全链路")
    font = args.font
    if not font:
        font = brand.get("font")
        if font:
            font_path = Path(font)
            if not font_path.is_absolute():
                font_path = (config_path.parent / font_path).resolve()
            font = str(font_path) if font_path.is_file() else None
    if not font:
        font = str(ROOT / "assets" / "wqy-bitmap-song-monospaced-16px-square.ttf")
    args.font = font
    frames = Path(args.frames)
    out = Path(args.out)
    screens_dir = out / "screens"
    screens_dir.mkdir(parents=True, exist_ok=True)

    for stem, name in SCREENS.items():
        load_ppm(frames, stem).resize((WIDTH * 3, HEIGHT * 3), Image.Resampling.NEAREST).save(
            screens_dir / f"{name}.png"
        )

    boot_paths = sorted(frames.glob("boot_*.ppm"))
    boot_frames = [Image.open(path).convert("RGB") for path in boot_paths]
    if boot_frames:
        boot_frames[0].save(
            out / "boot.gif",
            save_all=True,
            append_images=boot_frames[1:],
            duration=80,
            loop=0,
            optimize=True,
            disposal=2,
        )
        boot_frames[-1].resize((WIDTH * 3, HEIGHT * 3), Image.Resampling.NEAREST).save(
            screens_dir / "boot-final.png"
        )

    make_sheet(
        out,
        frames,
        args.font,
        colors,
        "idle-pages.png",
        "待机轮播",
        [
            ("01-idle-home", "待机 1 · 机构标识"),
            ("07-idle-status", "待机 2 · 运行状态"),
            ("08-idle-guide", "待机 3 · 操作指引"),
            ("09-idle-radar", f"待机 4 · {link_title}"),
        ],
        columns=2,
        footer="每 9 秒自动轮播 · 空闲 30 秒调暗 · 60 秒熄屏 · 主机渲染预览，非实机照片",
    )
    make_sheet(
        out,
        frames,
        args.font,
        colors,
        "confirmation-pages.png",
        "二次确认与结果反馈",
        [
            ("02-confirm-fido2", "FIDO2 · 请求确认"),
            ("04-confirm-openpgp", "CCID · 请求确认"),
            ("03-result-confirmed", "结果 · 已确认"),
            ("05-result-canceled", "结果 · 已取消"),
            ("06-result-timeout", "结果 · 已超时"),
        ],
        columns=3,
        footer="短按 BOOTSEL 确认 · 长按 1.2 秒取消 · 15 秒超时 · 主机渲染预览，非实机照片",
    )
    make_sheet(
        out,
        frames,
        args.font,
        colors,
        "overview.png",
        f"RP2350-GEEK · {product}",
        [
            ("boot_062", "上电 · 动画终帧"),
            ("01-idle-home", "待机 · 机构标识"),
            ("02-confirm-fido2", "确认 · FIDO2 注册"),
            ("03-result-confirmed", "结果 · 已确认"),
            ("04-confirm-openpgp", "确认 · CCID 签名"),
            ("05-result-canceled", "结果 · 已取消"),
            ("07-idle-status", "待机 · 运行状态"),
            ("08-idle-guide", "待机 · 操作指引"),
            ("09-idle-radar", f"待机 · {link_title}"),
        ],
        columns=3,
        footer="界面由固件同一份 UI 渲染代码生成 · 240×135 · 仅作屏幕内容预览",
    )


if __name__ == "__main__":
    main()
