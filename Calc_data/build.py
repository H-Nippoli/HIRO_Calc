#!/usr/bin/env python3
"""Build the single Dentaku source tree for the selected S3/P4 target. Never flashes."""
import argparse
import os
from pathlib import Path
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parent


def selection():
    text = (ROOT / "dentaku_config.hpp").read_text()

    def read(name, pattern):
        match = re.search(r"^#define " + name + r" (" + pattern + r")$", text, re.MULTILINE)
        if not match:
            raise ValueError(f"Check {name} in dentaku_config.hpp")
        return match[1]

    board = read("DENTAKU_BOARD", r"DENTAKU_ESP32_(?:S3_N16R8|P4_NRW32X)")
    return (
        "s3" if board.endswith("S3_N16R8") else "p4",
        read("DENTAKU_P4_LP_KEYS", "[01]") == "1",
        read("DENTAKU_WITH_GIAC", "[01]") == "1",
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--board", choices=["s3", "p4"], help="Override the root flag for this build"
    )
    parser.add_argument(
        "--wiring",
        choices=["pcb", "prototype"],
        help="Prototype uses the verified S3 experimental LCD pins",
    )
    parser.add_argument("--embed-gifs", type=Path, help="Private directory with idle.gif and shutdown.gif")
    parser.add_argument("--backend", choices=["auto", "arduino", "idf"], default="auto")
    parser.add_argument("--build-root", type=Path, default=ROOT / ".build")
    parser.add_argument(
        "--prepare-only", action="store_true", help="Generate build inputs without compiling"
    )
    parser.add_argument(
        "--dev-usb-reset",
        action="store_true",
        help="Development only: enable USB CDC bootloader reset",
    )
    parser.add_argument("--cli", help="Arduino CLI path (automatically detected by default)")
    parser.add_argument("--config-file", type=Path)
    parser.add_argument("--library", action="append", default=[])
    parser.add_argument("--jobs", type=int, default=4, help="Parallel compile jobs (S3 and P4)")
    parser.add_argument("--arduino", type=Path, help="Arduino ESP32 source directory for P4 IDF")
    parser.add_argument("--gfx", type=Path)
    parser.add_argument("--busio", type=Path)
    parser.add_argument("--ili9341", type=Path)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be at least 1")
    try:
        default_board, lp_keys, giac = selection()
    except ValueError as error:
        parser.error(str(error))
    board = args.board or default_board
    if args.wiring == "prototype" and board != "s3":
        parser.error("Prototype wiring is for the S3 experimental LCD only")
    backend = args.backend
    if backend == "auto":
        backend = "idf" if board == "p4" else "arduino"
    if backend == "arduino" and board != "s3":
        parser.error("The Arduino backend is supported for S3 only; P4 requires ESP-IDF")
    if not args.prepare_only and backend == "idf":
        if not os.environ.get("IDF_PATH"):
            parser.error("Activate ESP-IDF 5.5.5 before building with ESP-IDF")
        if not all([args.arduino, args.gfx, args.busio, args.ili9341]):
            parser.error("ESP-IDF builds require --arduino, --gfx, --busio, --ili9341")
    build = args.build_root.resolve() / (board + "-" + backend)
    package = build / "package"
    command = [
        sys.executable,
        str(ROOT / "tools/package_device.py"),
        str(package),
        "--board",
        board,
        "--backend",
        backend,
    ]
    if args.embed_gifs:
        command += ["--embed-gifs", str(args.embed_gifs.resolve())]
    if args.dev_usb_reset:
        command.append("--dev-usb-reset")
    if args.wiring:
        command += ["--wiring", args.wiring]
    if not giac:
        command.append("--without-giac")
    subprocess.run(command, check=True)
    print(f"{board.upper()} / {backend}: generated from the shared source in {build}", flush=True)
    if args.prepare_only:
        return
    if backend == "idf":
        command = [
            sys.executable,
            str(ROOT / "tools/build_p4_idf.py"),
            str(package),
            "--build-path",
            str(build / "idf"),
            "--jobs",
            str(args.jobs),
        ]
        for name in ["arduino", "gfx", "busio", "ili9341"]:
            command += ["--" + name, str(getattr(args, name).resolve())]
    else:
        command = [
            sys.executable,
            str(ROOT / "tools/build_device.py"),
            str(package),
            "--build-path",
            str(build / "firmware"),
        ]
        if args.cli:
            command += ["--cli", args.cli]
        command += ["--jobs", str(args.jobs)]
        if args.config_file:
            command += ["--config-file", str(args.config_file.resolve())]
        for library in args.library:
            command += ["--library", library]
    subprocess.run(command, check=True)


if __name__ == "__main__":
    main()
