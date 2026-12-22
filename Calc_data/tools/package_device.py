#!/usr/bin/env python3
"""Package the common S3/P4 calculator. Does not flash any hardware."""
import argparse
import json
import re
from pathlib import Path
import shutil
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path)
parser.add_argument("--board", choices=["s3", "p4"])
parser.add_argument("--lcd", choices=["2807", "3520"])
parser.add_argument("--wiring", choices=["pcb", "prototype"])
parser.add_argument("--without-giac", action="store_true")
parser.add_argument("--dev-usb-reset", action="store_true")
parser.add_argument(
    "--backend", choices=["arduino", "idf"], help="Firmware backend represented by this package"
)
parser.add_argument("--embed-gifs", type=Path, help="Private GIF directory")
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
dest = args.destination.resolve()
if args.board is None:
    match = re.search(
        r"^#define DENTAKU_BOARD DENTAKU_ESP32_(S3_N16R8|P4_NRW32X)$",
        (root / "dentaku_config.hpp").read_text(),
        re.MULTILINE,
    )
    if not match:
        parser.error("Set DENTAKU_BOARD in dentaku_config.hpp or pass --board")
    args.board = "p4" if match[1] == "P4_NRW32X" else "s3"
if args.lcd is None:
    match = re.search(
        r"^#define DENTAKU_LCD DENTAKU_LCD_MSP(2807|3520)$",
        (root / "dentaku_config.hpp").read_text(),
        re.MULTILINE,
    )
    if not match:
        parser.error("Set DENTAKU_LCD in dentaku_config.hpp or pass --lcd")
    args.lcd = match[1]
if dest == root or (root in dest.parents and root / ".build" not in dest.parents):
    parser.error("Destination must be outside the source tree")
# Existing packager preserves third-party source and license notices.
subprocess.run([sys.executable, str(root / "tools/stage_libraries.py"), str(dest)], check=True)
(dest / "dentaku/partitions.csv").write_text(
    "# Name,Type,SubType,Offset,Size\nnvs,data,nvs,0x9000,0x5000\nphy_init,data,phy,0xe000,0x1000\nfactory,app,factory,0x10000,0xBE0000\nnamedmem,data,nvs,0xBF0000,0x10000\nidentity,data,0x40,0xC00000,0x10000\nstorage,data,fat,0xC10000,"
    + ("0x13F0000" if args.board == "p4" else "0x3F0000")
    + "\n"
)
# Always regenerate this file so a normal build cannot inherit private GIFs.
lines = ["#pragma once"]
if args.embed_gifs:
    lines += ["#include <cstdint>", "#define DENTAKU_EMBEDDED_GIFS 1",
              "namespace dentaku::embedded {"]
    for name in ("idle", "shutdown"):
        path = args.embed_gifs / (name + ".gif")
        data = path.read_bytes()
        if not (13 <= len(data) <= 2 * 1024 * 1024 and data[:6] in (b"GIF87a", b"GIF89a")):
            parser.error(f"Invalid GIF header or size: {path.name}")
        w, h = int.from_bytes(data[6:8], "little"), int.from_bytes(data[8:10], "little")
        max_w, max_h = (320, 240) if args.lcd == "2807" else (480, 320)
        if not (0 < w <= max_w and 0 < h <= max_h):
            parser.error(f"GIF exceeds LCD bounds: {path.name}")
        lines.append(f"inline constexpr std::uint8_t {name}[] = {{")
        for i in range(0, len(data), 24):
            lines.append(",".join(map(str, data[i:i + 24])) + ",")
        lines.append("};")
        print(f"Embedding {path.name}: {len(data)} bytes")
    lines.append("}")
(dest / "dentaku/private_gifs.hpp").write_text("\n".join(lines) + "\n")
config = (root / "dentaku_config.hpp").read_text()
if args.backend is None:
    args.backend = "idf" if args.board == "p4" else "arduino"
# The large shared sketch can put Xtensa COMDAT literal pools beyond l32r
# reach. Keep each literal with its text for S3 Arduino; this is not a
# RISC-V option and must never reach the P4 compiler.
if args.board == "s3" and args.backend == "arduino":
    options = dest / "dentaku/build_opt.h"
    options.write_text(options.read_text().rstrip() + "\n-mtext-section-literals\n")
config = re.sub(
    r"^#define DENTAKU_EXFAT [01]$",
    "#define DENTAKU_EXFAT " + str(int(args.backend == "idf")),
    config,
    flags=re.MULTILINE,
)
config = re.sub(
    r"^#define DENTAKU_USB_DEV_REBOOT [01]$",
    "#define DENTAKU_USB_DEV_REBOOT " + str(int(args.dev_usb_reset)),
    config,
    flags=re.MULTILINE,
)
if args.wiring is None:
    match = re.search(
        r"^#define DENTAKU_WIRING DENTAKU_WIRING_(PCB|PROTOTYPE)$", config, re.MULTILINE
    )
    if not match:
        parser.error("Set DENTAKU_WIRING or pass --wiring")
    args.wiring = match[1].lower()
if args.wiring == "prototype" and args.board != "s3":
    parser.error("Prototype wiring is S3 only")
config = re.sub(
    r"^#define DENTAKU_WIRING DENTAKU_WIRING_(?:PCB|PROTOTYPE)$",
    "#define DENTAKU_WIRING DENTAKU_WIRING_" + args.wiring.upper(),
    config,
    flags=re.MULTILINE,
)
config = re.sub(
    r"^#define DENTAKU_BOARD DENTAKU_ESP32_(?:S3_N16R8|P4_NRW32X)$",
    "#define DENTAKU_BOARD "
    + ("DENTAKU_ESP32_P4_NRW32X" if args.board == "p4" else "DENTAKU_ESP32_S3_N16R8"),
    config,
    flags=re.MULTILINE,
)
config = re.sub(
    r"^#define DENTAKU_LCD DENTAKU_LCD_MSP(?:2807|3520)$",
    "#define DENTAKU_LCD DENTAKU_LCD_MSP" + args.lcd,
    config,
    flags=re.MULTILINE,
)
if args.without_giac:
    config = config.replace("#define DENTAKU_WITH_GIAC 1", "#define DENTAKU_WITH_GIAC 0")
    for name in ["Giac", "DentakuGiac"]:
        shutil.rmtree(dest / "libraries" / name)
        (dest / (name + ".zip")).unlink()
for location in [dest, dest / "libraries/DentakuPortable/src"]:
    (location / "dentaku_config.hpp").write_text(config)
    for header in ["dentaku_pins.hpp", "dentaku_keymap.hpp"]:
        shutil.copy2(root / header, location / header)
shutil.copy2(
    root / "third_party/adafruit_font/LICENSE",
    dest / "libraries/DentakuPortable/ADAFRUIT_FONT_LICENSE",
)
# Library include path is also visible to sketch compilation.
shutil.make_archive(str(dest / "DentakuPortable"), "zip", dest / "libraries", "DentakuPortable")
(dest / "BUILD_SELECTION.json").write_text(
    json.dumps(
        vars(args)
        | {
            "destination": str(dest),
            "embed_gifs": bool(args.embed_gifs),
            "identity_layout": {
                "offset": 0xC00000,
                "size": 0x10000,
                "subtype": 0x40,
                "label": "identity",
                "version": 1,
            },
            "named_memory_layout": {
                "offset": 0xBF0000,
                "size": 0x10000,
                "subtype": 2,
                "label": "namedmem",
                "version": 1,
                "app_maximum_size": 0xBE0000,
            },
        },
        indent=2,
    )
)
shutil.copy2(root / "tools/build_device.py", dest / "build_device.py")
shutil.copy2(root / "tools/transport_settings.py", dest / "transport_settings.py")
for helper in ("device_identity.py", "identity_transport.py"):
    shutil.copy2(root / "tools" / helper, dest / helper)
shutil.copy2(root / "upload_config.json", dest / "upload_config.json")
shutil.copy2(root / "esptool.cfg", dest / "esptool.cfg")
if args.board in ("s3", "p4"):
    shutil.copytree(root / "platform/esp32p4_idf", dest / "esp32p4_idf", dirs_exist_ok=True)
    shutil.copytree(
        root / "third_party/arduino_tinyusb",
        dest / "esp32p4_idf/components/arduino_tinyusb",
        dirs_exist_ok=True,
    )
    shutil.copy2(root / "tools/build_p4_idf.py", dest / "build_p4_idf.py")
    shutil.copy2(root / "tools/stage_fatfs.py", dest / "stage_fatfs.py")
if (root / "README_DEVICE_UI_JA.md").exists():
    shutil.copy2(root / "README_DEVICE_UI_JA.md", dest / "README_JA.md")
shutil.copytree(root / "sd_card", dest / "sd_card", dirs_exist_ok=True)
# Offline HTML manual is the user-facing entry point.
(dest / "docs").mkdir(exist_ok=True)
for page in (root / "docs").glob("*.md"):
    shutil.copy2(page, dest / "docs" / page.name)

for page in (root / "docs").glob("*.html"):
    shutil.copy2(page, dest / "docs" / page.name)
if (root / "docs/manual-pages").is_dir():
    shutil.copytree(root / "docs/manual-pages", dest / "docs/manual-pages", dirs_exist_ok=True)
# This is generated build input, not the editable source checkout. Do not copy
# the source AGENTS verbatim: its root-level build/test commands do not apply.
(dest / "AGENTS.md").write_text(
    """# Dentaku generated device package

このフォルダーは機種別の生成済みビルド入力であり、共通ソースの正本ではありません。
最初に BUILD_SELECTION.json の board / wiring / backend / dev_usb_reset を確認してください。
dentaku/ や libraries/ を直接編集して機能開発を完了したことにしないでください。
build.py・CMakeLists.txt・core/・ui/・tests/ が揃う、同じ版の共通ソース配布を取得してください。
キャッシュや元開発者の絶対パス、古い会話履歴を取得の代用にしないでください。

共通ソースの入口は AGENTS.md と [開発引継ぎガイド](docs/DEVELOPMENT_JA.md) です。
同梱ガイドのソース用リンクやコマンドは、共通ソースを取得した場所で使用します。
この生成パッケージだけでホストテスト一式が実行できるとは扱わないでください。
実機操作・書き込み・電源/電池設定・保存先への書込みは現在の依頼範囲を確認してください。
端末や別個体の過去の許可を流用せず、機種・配線・ポートを照合します。
OSSの本文・表示・出典を保持してください。生成成功はバイナリ頒布条件の確認ではありません。
"""
)
(dest / "AGENT.md").write_text(
    "# Compatibility entry point\n\nまず [AGENTS.md](AGENTS.md) を読んでください。このフォルダーは生成物です。\n"
)
for name in [
    "PROJECT_STATUS_JA.md",
    "README_P4_BUILD_JA.md",
    "README_P4_MEMORY_JA.md",
    "README_SHUTDOWN_JA.md",
    "README_STARTUP_JA.md",
    "README_RTC_JA.md",
    "README_INTERNAL_DRIVE_JA.md",
    "README_COLOR_UI_JA.md",
    "README_BACKLIGHT_JA.md",
    "README_SD_PROGRAMS_JA.md",
    "README_SCIENTIFIC_JA.md",
    "README_ARRAY_GRAPH_JA.md",
    "README_GRAPH_FEATURES_JA.md",
    "README_WORKSPACE_JA.md",
    "README_UPLOAD_RECOVERY_JA.md",
    "README_KEY_MODES_JA.md",
    "README_UNITS_JA.md",
    "README_USB_SD_JA.md",
    "README_SD_LAYOUT_JA.md",
    "BENCHMARKS_JA.md",
]:
    if (root / name).is_file():
        shutil.copy2(root / name, dest / name)
# Old S3 build report must never be presented as a report for this new package.
(dest / "BUILD_REPORT.md").unlink(missing_ok=True)
print(dest)
