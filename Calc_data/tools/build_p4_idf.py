#!/usr/bin/env python3
"""Build P4 or S3 firmware from source with ESP-IDF 5.5.5. Never flashes."""
import argparse
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def selected_board(package: Path) -> str:
    selection = package / "BUILD_SELECTION.json"
    if not selection.is_file():
        # Small historical guard fixtures predate package selection metadata.
        return "p4"
    try:
        value = json.loads(selection.read_text(encoding="utf-8")).get("board")
    except (OSError, json.JSONDecodeError) as error:
        raise ValueError(f"Cannot read package build selection: {selection}") from error
    if value not in ("p4", "s3"):
        raise ValueError(f"Unsupported package board in {selection}: {value!r}")
    return value


def validate_existing_config(config_path: Path, defaults_path: Path, board: str) -> None:
    if not config_path.exists():
        return
    previous = config_path.read_text(encoding="utf-8")
    defaults = defaults_path.read_text(encoding="utf-8")
    if board == "p4":
        flags = (
            "CONFIG_ESP32P4_SELECTS_REV_LESS_V3=y",
            "CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_360=y",
            "CONFIG_TINYUSB_ENABLED=y",
            "CONFIG_ESP_CONSOLE_NONE=y",
            "CONFIG_TINYUSB_MSC_ENABLED=y",
            "CONFIG_ARDUINO_SELECTIVE_FFat=y",
            "CONFIG_I2C_ISR_IRAM_SAFE=y",
        )
        mismatch = any((flag in previous) != (flag in defaults) for flag in flags)
        message = "Existing sdkconfig targets a different P4 revision or USB configuration"
    else:
        flags = (
            'CONFIG_IDF_TARGET="esp32s3"',
            "CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ_240=y",
            "CONFIG_ESPTOOLPY_FLASHSIZE_16MB=y",
            "CONFIG_SPIRAM=y",
            "CONFIG_SPIRAM_MODE_OCT=y",
            "CONFIG_TINYUSB_ENABLED=y",
            "CONFIG_ESP_CONSOLE_NONE=y",
            "CONFIG_TINYUSB_MSC_ENABLED=y",
            "CONFIG_ARDUINO_SELECTIVE_FFat=y",
            "CONFIG_I2C_ISR_IRAM_SAFE=y",
        )
        mismatch = any((flag in previous) != (flag in defaults) for flag in flags)
        message = "Existing sdkconfig targets a different S3 target, memory, or USB configuration"
    if mismatch:
        raise ValueError(message + "; use a new --build-path to preserve the previous build")


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("package", type=Path)
parser.add_argument("--build-path", type=Path, required=True)
parser.add_argument("--jobs", type=int, default=4, help="Parallel compile jobs")
parser.add_argument(
    "--arduino", type=Path, required=True, help="Arduino ESP32 3.3.12 source directory"
)
parser.add_argument("--gfx", type=Path, required=True)
parser.add_argument("--busio", type=Path, required=True)
parser.add_argument("--ili9341", type=Path, required=True)
args = parser.parse_args()
if args.jobs < 1:
    parser.error("--jobs must be at least 1")
if not os.environ.get("IDF_PATH"):
    parser.error("Source ESP-IDF export.sh before running this script")
package = args.package.resolve()
build = args.build_path.resolve()
project = build / "project"
try:
    board = selected_board(package)
except ValueError as error:
    parser.error(str(error))
target = "esp32p4" if board == "p4" else "esp32s3"
project_name = "dentaku_p4" if board == "p4" else "dentaku_s3"
source = package / "esp32p4_idf"
if not source.exists():
    source = ROOT / "platform/esp32p4_idf"
defaults_path = source / ("sdkconfig.defaults" if board == "p4" else "sdkconfig.defaults.s3")
if not defaults_path.is_file():
    parser.error(f"Missing {board.upper()} ESP-IDF defaults: {defaults_path}")
try:
    validate_existing_config(project / "sdkconfig", defaults_path, board)
except ValueError as error:
    parser.error(str(error))
if (package / "dentaku/app.cpp").is_file():
    defaults = defaults_path.read_text(encoding="utf-8")
    if "CONFIG_FATFS_LFN_HEAP=y" not in defaults:
        parser.error(f"{board.upper()} exFAT package requires CONFIG_FATFS_LFN_HEAP=y")
shutil.copytree(source, project, dirs_exist_ok=True)
(project / "components").mkdir(exist_ok=True)
arduino = project / "components/arduino"
if arduino.is_symlink():
    if arduino.resolve() != args.arduino.resolve():
        parser.error("Build directory already refers to a different Arduino version")
elif arduino.exists():
    parser.error("Expected no existing components/arduino directory")
else:
    arduino.symlink_to(args.arduino.resolve(), target_is_directory=True)
shutil.copy2(package / "dentaku/partitions.csv", project / "partitions.csv")
# The project-local component override is built together with VFS and Arduino
# SD_MMC, keeping FatFs headers, structs and compiled objects ABI-consistent.
sys.path.insert(0, str(Path(__file__).resolve().parent))
from stage_fatfs import FatFsStageError, stage_fatfs

try:
    stage_fatfs(Path(os.environ["IDF_PATH"]), project / "components/fatfs")
except (FatFsStageError, KeyError) as error:
    parser.error(str(error) if isinstance(error, FatFsStageError) else "IDF_PATH is not set")
env = os.environ.copy()
# Only the selected Arduino libraries are enabled; no optional managed services are used.
env["IDF_COMPONENT_MANAGER"] = "0"
command = [
    "cmake",
    "-G",
    "Ninja",
    "-S",
    str(project),
    "-B",
    str(build / "firmware"),
    "-DIDF_TARGET=" + target,
    "-DSDKCONFIG_DEFAULTS=" + str(project / defaults_path.name),
    "-DDENTAKU_PROJECT_NAME=" + project_name,
    "-DPYTHON=" + sys.executable,
    "-DDENTAKU_PACKAGE_DIR=" + str(package),
    "-DADAFRUIT_GFX_DIR=" + str(args.gfx.resolve()),
    "-DADAFRUIT_BUSIO_DIR=" + str(args.busio.resolve()),
    "-DADAFRUIT_ILI9341_DIR=" + str(args.ili9341.resolve()),
]
subprocess.run(command, env=env, check=True)
subprocess.run(
    ["cmake", "--build", str(build / "firmware"), "-j", str(args.jobs)], env=env, check=True
)
