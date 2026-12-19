#!/usr/bin/env python3
"""Generate Flash-resident LVGL RGB565 (LV_COLOR_16_SWAP=1) boot splash asset.

Usage:
    python3 scripts/gen_splash_asset.py
"""

from pathlib import Path
from PIL import Image

REPO_ROOT = Path(__file__).resolve().parent.parent
SRC_PNG = REPO_ROOT / "docs" / "assets" / "bikebridge-logo.png"
OUT_H = REPO_ROOT / "src" / "assets" / "splash_logo.h"
OUT_CPP = REPO_ROOT / "src" / "assets" / "splash_logo.cpp"

WIDTH = 240
HEIGHT = 240
BG_RGB = (0x0D, 0x0D, 0x0D)
BG_THRESHOLD = 24


def rgb_to_rgb565_swapped(r: int, g: int, b: int) -> tuple[int, int]:
    """Encode 24-bit RGB as big-endian RGB565 bytes for LV_COLOR_16_SWAP=1."""
    val = ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)
    return (val >> 8) & 0xFF, val & 0xFF


def main() -> None:
    if not SRC_PNG.is_file():
        raise FileNotFoundError(f"Missing source logo PNG: {SRC_PNG}")

    img = Image.open(SRC_PNG).convert("RGB").resize((WIDTH, HEIGHT), Image.Resampling.LANCZOS)
    raw = bytearray(WIDTH * HEIGHT * 2)

    idx = 0
    for y in range(HEIGHT):
        for x in range(WIDTH):
            r, g, b = img.getpixel((x, y))
            if r < BG_THRESHOLD and g < BG_THRESHOLD and b < BG_THRESHOLD:
                r, g, b = BG_RGB
            hi, lo = rgb_to_rgb565_swapped(r, g, b)
            raw[idx] = hi
            raw[idx + 1] = lo
            idx += 2

    assert len(raw) == WIDTH * HEIGHT * 2

    OUT_H.parent.mkdir(parents=True, exist_ok=True)
    OUT_H.write_text(
        """#pragma once

#include <lvgl.h>

namespace bikebridge::assets {

// 240x240 RGB565 (LV_COLOR_16_SWAP=1) Chainlink Signal boot splash stored in Flash (.rodata).
extern const lv_img_dsc_t kSplashLogo;

}  // namespace bikebridge::assets
""",
        encoding="utf-8",
    )

    lines = [
        '#include "assets/splash_logo.h"',
        "",
        "#include <cstdint>",
        "",
        "static_assert(LV_COLOR_DEPTH == 16, \"kSplashLogo requires LV_COLOR_DEPTH == 16\");",
        "static_assert(LV_COLOR_16_SWAP == 1, \"kSplashLogo requires LV_COLOR_16_SWAP == 1\");",
        "",
        "namespace bikebridge::assets {",
        "namespace {",
        "",
        f"alignas(4) const uint8_t kSplashLogoMap[{len(raw)}] = {{",
    ]

    row_bytes = 16
    for offset in range(0, len(raw), row_bytes):
        chunk = ", ".join(f"0x{b:02X}" for b in raw[offset : offset + row_bytes])
        lines.append(f"    {chunk},")

    lines.extend(
        [
            "};",
            "",
            "}  // namespace",
            "",
            "const lv_img_dsc_t kSplashLogo = {",
            "    {",
            "        LV_IMG_CF_TRUE_COLOR,",
            "        0,",
            "        0,",
            f"        {WIDTH},",
            f"        {HEIGHT},",
            "    },",
            "    sizeof(kSplashLogoMap),",
            "    kSplashLogoMap,",
            "};",
            "",
            "}  // namespace bikebridge::assets",
            "",
        ]
    )

    OUT_CPP.write_text("\n".join(lines), encoding="utf-8")

    # Sanity-check expected RGB565 byte encodings.
    bg_bytes = rgb_to_rgb565_swapped(*BG_RGB)
    white_bytes = rgb_to_rgb565_swapped(0xFF, 0xFF, 0xFF)
    cyan_bytes = rgb_to_rgb565_swapped(0x00, 0xD4, 0xFF)
    print(f"Generated {OUT_H.relative_to(REPO_ROOT)} and {OUT_CPP.relative_to(REPO_ROOT)}")
    print(f"Size: {len(raw)} bytes ({WIDTH}x{HEIGHT} RGB565 swapped)")
    print(
        f"Spot-check: #0D0D0D=({bg_bytes[0]:#04x},{bg_bytes[1]:#04x}) "
        f"#FFFFFF=({white_bytes[0]:#04x},{white_bytes[1]:#04x}) "
        f"#00D4FF=({cyan_bytes[0]:#04x},{cyan_bytes[1]:#04x})"
    )


if __name__ == "__main__":
    main()
