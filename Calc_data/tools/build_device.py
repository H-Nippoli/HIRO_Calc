#!/usr/bin/env python3
"""Build a packaged device, or build/upload S3/P4 from the shared source."""
import argparse
import configparser
import contextlib
from datetime import datetime
import json
import hashlib
import struct
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parent))
from transport_settings import load_settings, settings_path
from device_identity import IDENTITY_OFFSET, REGION_BYTES
from identity_transport import provision_on_connection, validate_identity_parameters

SCRIPT_VERSION = "upload-config-v8-device-identity"


def make_parser():
    settings = load_settings()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "package", type=Path, nargs="?", help="Generated package (optional with --board)"
    )
    parser.add_argument(
        "--board", choices=["s3", "p4"], help="Build directly from the shared source"
    )
    parser.add_argument(
        "--backend",
        choices=["auto", "arduino", "idf"],
        default="auto",
        help="Build backend (auto: S3 Arduino, P4 ESP-IDF)",
    )
    parser.add_argument(
        "--dev-usb-reset",
        action="store_true",
        help="Development build only: enable native USB reset",
    )
    parser.add_argument(
        "--wiring",
        choices=["pcb", "prototype"],
        help="Override shared-source peripheral wiring for this build",
    )
    parser.add_argument("--cli", help="Arduino CLI path (automatically detected by default)")
    parser.add_argument("--config-file", type=Path)
    parser.add_argument(
        "--esptool-config",
        type=Path,
        default=settings_path().with_name("esptool.cfg"),
        help="Project esptool timing configuration (not the Arduino CLI configuration)",
    )
    parser.add_argument(
        "--trace-upload", action="store_true", help="Record esptool packet diagnostics (large log)"
    )
    parser.add_argument(
        "--analyze-upload-log",
        type=Path,
        nargs="+",
        help="Analyze existing upload logs without accessing the serial port",
    )
    parser.add_argument("--build-path", type=Path)
    parser.add_argument(
        "--build-root", type=Path, help="Shared-source build root (default: .build)"
    )
    for name in ["arduino", "gfx", "busio", "ili9341"]:
        parser.add_argument("--" + name, type=Path, help="ESP-IDF build dependency directory")
    parser.add_argument("--library", action="append", default=[])
    parser.add_argument("--jobs", default="4")
    parser.add_argument(
        "--lot",
        default="PROTO-001",
        help="Manufacturing lot for a blank identity region; existing identity is retained",
    )
    parser.add_argument("--port", help="Serial upload port (automatically selected if unique)")
    action = parser.add_mutually_exclusive_group()
    action.add_argument("--build-only", action="store_true", help="Compile without uploading")
    action.add_argument(
        "--upload-only",
        action="store_true",
        help="Upload the selected existing build without compiling",
    )
    parser.add_argument(
        "--baud",
        type=int,
        choices=[115200, 230400, 460800, 921600],
        default=settings["s3_baud"],
        help="Upload speed (default: project-root upload_config.json, 115200)",
    )
    parser.add_argument(
        "--uploader",
        choices=["auto", "legacy", "current"],
        default=settings["s3_uploader"],
        help="auto uses the configured version; legacy forces 4.5.1; current uses the active core tool",
    )
    parser.add_argument(
        "--no-stub",
        action="store_true",
        default=settings["s3_no_stub"],
        help="Use the chip ROM uploader instead of the RAM stub (slower, smaller transfers)",
    )
    parser.add_argument(
        "--show-upload-config",
        action="store_true",
        help="Show the effective uploader/configuration without accessing a serial port",
    )
    parser.add_argument(
        "--manual-boot",
        action="store_true",
        help="Enter download mode with BOOT/RESET; do not automatically reset before upload",
    )
    return parser


def find_arduino_cli(args):
    candidates = [args.cli, os.environ.get("ARDUINO_CLI"), shutil.which("arduino-cli")]
    ide_relative_path = "Contents/Resources/app/lib/backend/resources/arduino-cli"
    candidates += [
        str(Path("/Applications/Arduino IDE.app") / ide_relative_path),
        str(Path.home() / "Applications/Arduino IDE.app" / ide_relative_path),
    ]
    for candidate in candidates:
        if not candidate:
            continue
        resolved = shutil.which(str(Path(candidate).expanduser()))
        if resolved:
            return resolved
        if candidate == args.cli:
            raise RuntimeError(f"Arduino CLI not found or not executable: {candidate}")
    raise RuntimeError(
        "Arduino CLI was not found. Install Arduino IDE or pass --cli /path/to/arduino-cli"
    )


def fqbn_for_board(board, upload_baud=None, wiring="pcb"):
    fqbn = (
        "esp32:esp32:esp32p4:ChipVariant=postv3,FlashSize=32M,PSRAM=enabled"
        if board == "p4"
        else "esp32:esp32:esp32s3:FlashSize=16M,PSRAM=opi,CPUFreq=240,LoopCore=1,EventsCore=0"
    )
    baud = load_settings()["s3_baud"] if upload_baud is None else upload_baud
    usb_mode = "default"  # Native OTG for MSC; prototype console still uses Serial0.
    return fqbn + f",PartitionScheme=custom,USBMode={usb_mode},CDCOnBoot=default,UploadSpeed={baud}"


def cli_base(args):
    command = [find_arduino_cli(args)]
    if args.config_file:
        command += ["--config-file", str(args.config_file.resolve())]
    return command


def upload_port(args):
    if args.port:
        if not Path(args.port).exists():
            raise RuntimeError(f"Upload port does not exist: {args.port}")
        return args.port
    if args.board == "p4" or resolved_backend(args) == "idf":
        try:
            from serial.tools import list_ports
        except ImportError as error:
            raise RuntimeError(
                "Activate the ESP-IDF Python environment for IDF port detection"
            ) from error
        ports = [p.device for p in list_ports.comports() if p.vid is not None and p.pid is not None]
        if len(ports) != 1:
            raise RuntimeError(
                f"Expected one USB serial port; found {ports}. Pass --port explicitly"
            )
        return ports[0]
    result = subprocess.run(
        cli_base(args) + ["board", "list", "--format", "json"],
        check=True,
        capture_output=True,
        text=True,
    )
    try:
        detected_ports = json.loads(result.stdout)["detected_ports"]
    except (ValueError, KeyError) as error:
        raise RuntimeError(f"Could not read Arduino port list: {error}") from error
    usb_ports = []
    for detected in detected_ports:
        port = detected["port"]
        if port.get("protocol") != "serial":
            continue
        if port.get("properties", {}).get("vid") and port.get("properties", {}).get("pid"):
            usb_ports.append(port["address"])
    if len(usb_ports) != 1:
        ports = ", ".join(usb_ports) if usb_ports else "none"
        raise RuntimeError(
            f"Expected one USB serial port; found {ports}. Connect the S3 or pass --port /dev/cu.xxx"
        )
    return usb_ports[0]


def resolved_backend(args):
    backend = getattr(args, "backend", "auto")
    if backend == "auto":
        return "idf" if args.board == "p4" else "arduino"
    if backend == "arduino" and args.board != "s3":
        raise RuntimeError("The Arduino backend is supported for S3 only; P4 requires ESP-IDF")
    return backend


def check_port_available(port):
    """Read-only preflight. Never terminate another program or open/reset the device."""
    lsof = shutil.which("lsof")
    if not lsof:
        return
    result = subprocess.run([lsof, "-t", port], capture_output=True, text=True)
    if result.stdout.strip():
        raise RuntimeError(
            f"{port} は使用中です（PID: {result.stdout.split()}). "
            "シリアルモニターを終了してから再実行してください。"
        )


def upload_properties(args):
    result = subprocess.run(
        cli_base(args)
        + [
            "board",
            "details",
            "--fqbn",
            fqbn_for_board("s3"),
            "--json",
            "--show-properties=unexpanded",
        ],
        check=True,
        capture_output=True,
        text=True,
    )
    return dict(
        line.split("=", 1) for line in json.loads(result.stdout)["build_properties"] if "=" in line
    )


def without_auto_reset(pattern):
    pattern, count = re.subn(
        r"(--before(?:\s+|=))default([-_])reset",
        lambda match: match[1] + "no" + match[2] + "reset",
        pattern,
        count=1,
    )
    if count != 1:
        raise RuntimeError(
            "Unsupported ESP32 reset recipe; cannot safely change it for manual boot"
        )
    return pattern


def manual_upload_pattern(args):
    pattern = upload_properties(args).get("tools.esptool_py.upload.pattern_args")
    if not pattern:
        raise RuntimeError("Installed ESP32 core has no upload recipe; manual boot is unavailable")
    return without_auto_reset(pattern)


def legacy_arguments(pattern):
    # v4 uses underscore spellings; retain every address, binary and flash setting.
    names = {
        "write-flash": "write_flash",
        "--flash-mode": "--flash_mode",
        "--flash-freq": "--flash_freq",
        "--flash-size": "--flash_size",
        "default-reset": "default_reset",
        "hard-reset": "hard_reset",
        "no-reset": "no_reset",
    }
    for old, new in names.items():
        pattern = re.sub(r"(?<!\S)" + re.escape(old) + r"(?=\s|$)", new, pattern)
    return pattern


def transfer_configuration(args):
    path = args.esptool_config.expanduser().resolve()
    config = configparser.ConfigParser()
    if (
        not path.is_file()
        or not config.read(path, encoding="utf-8")
        or not config.has_section("esptool")
    ):
        raise RuntimeError(f"Valid [esptool] configuration was not found: {path}")
    timeout = config.getfloat("esptool", "timeout", fallback=3)
    serial_timeout = config.getfloat("esptool", "serial_write_timeout", fallback=10)
    if not (0 < timeout <= 240 and 0 < serial_timeout <= 240):
        raise ValueError(
            "esptool timeout and serial_write_timeout must be within 0 < seconds <= 240"
        )
    return {"path": str(path), "timeout_s": timeout, "serial_write_timeout_s": serial_timeout}


def upload_environment(args):
    # Bind the config in the child environment. Arduino CLI forwards it to the
    # uploader; do not depend on its working directory or change the parent env.
    env = os.environ.copy()
    env["ESPTOOL_CFGFILE"] = transfer_configuration(args)["path"]
    return env


def rom_upload_arguments(pattern, properties):
    # 'keep' preserves the image header but esptool 4 does not send the ROM its
    # SPI capacity in that mode. A 5 MB image needs the N16R8's full 16 MB range.
    flash_size = properties.get("build.flash_size")
    if flash_size != "16MB":
        raise RuntimeError(
            "S3 N16R8 ROM upload requires build.flash_size=16MB; check the board profile"
        )
    pattern, count = re.subn(
        r"(--flash[-_]size(?:\s+|=))(?:keep|\{build.flash_size\}|16MB)(?=\s|$)",
        lambda match: match[1] + flash_size,
        pattern,
    )
    if count != 1:
        raise RuntimeError("Unsupported flash-size recipe; cannot safely configure S3 ROM upload")
    # Arduino forces -z even with --no-stub. Use the ROM's default uncompressed
    # protocol explicitly, avoiding a compressed-begin command on a large image.
    pattern = re.sub(r"(?<!\S)(?:-z|--compress)(?=\s|$)", "", pattern)
    if not re.search(r"(?<!\S)(?:-u|--no-compress)(?=\s|$)", pattern):
        pattern, count = re.subn(
            r"(?<!\S)write[-_]flash(?=\s|$)",
            lambda match: match[0] + " --no-compress",
            pattern,
            count=1,
        )
        if count != 1:
            raise RuntimeError(
                "Unsupported flash-write recipe; cannot safely disable ROM compression"
            )
    return "--no-stub " + pattern


def upload_recipe(args):
    properties = upload_properties(args)
    pattern = properties.get("tools.esptool_py.upload.pattern_args")
    if not pattern:
        raise RuntimeError("Installed ESP32 core has no upload argument recipe")
    if args.manual_boot:
        pattern = without_auto_reset(pattern)
    if args.no_stub:
        pattern = rom_upload_arguments(pattern, properties)
    if args.trace_upload:
        pattern = "--trace " + pattern
    version = "4.5.1" if args.uploader == "legacy" else load_settings()["esptool_version"]
    configured_dir = properties.get("runtime.tools.esptool_py-" + version + ".path")
    executable = (
        Path(configured_dir) / ("esptool.exe" if os.name == "nt" else "esptool")
        if configured_dir
        else None
    )
    usable = executable and executable.is_file() and os.access(executable, os.X_OK)
    if args.uploader != "current" and usable:
        # Version lookup does not open a serial device; catches unsupported executables.
        try:
            check = subprocess.run(
                [str(executable), "version"],
                capture_output=True,
                text=True,
                timeout=15,
                env=upload_environment(args),
            )
            usable = check.returncode == 0 and version in check.stdout
        except (OSError, subprocess.TimeoutExpired):
            usable = False
    if args.uploader == "legacy" and not usable:
        raise RuntimeError(
            "esptool 4.5.1 is unavailable; use --uploader current or install the legacy Arduino tools"
        )
    if args.uploader != "current" and usable:
        return {
            "pattern": legacy_arguments(pattern) if version == "4.5.1" else pattern,
            "command": '"' + str(executable) + '" {upload.pattern_args}',
            "name": f"esptool {version} / classic",
        }
    # Direct invocation avoids the 3.3.12 differential-reflash wrapper/cache.
    return {
        "pattern": pattern,
        "command": '"{path}/{cmd}" {upload.pattern_args}',
        "name": "active core esptool / classic",
    }


def upload_command(args, build, port, baud, pattern=None, recipe=None):
    wiring = json.loads((build / "package/BUILD_SELECTION.json").read_text()).get("wiring", "pcb")
    command = cli_base(args) + [
        "upload",
        "--fqbn",
        fqbn_for_board("s3", baud, wiring),
        "--build-path",
        str(build / "firmware"),
        "--port",
        port,
        "--upload-property",
        f"upload.speed={baud}",
    ]
    if recipe is not None:
        command += ["--upload-property", "upload.pattern=" + recipe["command"]]
        pattern = recipe["pattern"]
    if pattern is not None:
        # Bind the baud here as well as in the board profile/property so a core
        # default cannot silently change 115200 into 921600.
        command += [
            "--upload-property",
            "upload.pattern_args=" + pattern.replace("{upload.speed}", str(baud)),
        ]
    return command + [str(build / "package" / "dentaku")]


def upload_message(line):
    """Remove log decoration; never interpret a transmitted hex dump as an error."""
    message = re.sub(r"\x1b\[[0-?]*[ -/]*[@-~]", "", line).strip()
    message = re.sub(r"^\[\d+(?:\.\d+)?s\]\s*", "", message)
    return re.sub(r"^TRACE\s+\+\d+(?:\.\d+)?\s+", "", message).strip()


class UploadDiagnostics:
    def __init__(self):
        self.last_flash_address = None
        self.last_acknowledged_flash_address = None
        self.last_acknowledged_elapsed_s = None
        self.verified_files = 0
        self.transfer_started = False
        self.first_failure = None
        self.command = None
        self.command_timeout_s = None
        self.command_address = None

    def consume(self, line, elapsed_s=None):
        message = upload_message(line)
        # A line in a firmware hex dump may contain any diagnostic-looking text.
        if re.match(r"^[0-9a-fA-F]{8,}(?:\s|$)", message):
            return
        if elapsed_s is None:
            stamp = re.match(r"^\[(\d+(?:\.\d+)?)s\]", line)
            elapsed_s = float(stamp[1]) if stamp else None
        address = re.match(r"Writing at (0x[0-9a-fA-F]+)", message)
        if address:
            self.last_flash_address = address[1]
        if transfer_started(message) and not self.transfer_started:
            self.transfer_started = True
            self.first_failure = None  # Discard recovered initial sync failures.
        if message.startswith("Hash of data verified"):
            self.verified_files += 1
        command = re.match(r"--- Cmd (\w+) \(0x[0-9a-fA-F]+\).*?timeout (\d+(?:\.\d+)?)", message)
        if command:
            self.command = command[1]
            self.command_timeout_s = float(command[2])
            self.command_address = self.last_flash_address
        packet = re.fullmatch(r"Received full packet:\s*([0-9a-fA-F]{20,32})", message)
        if packet and len(packet[1]) % 2 == 0:
            data = bytes.fromhex(packet[1])
            if (
                data[:2] == b"\x01\x03"
                and data[2:4] == b"\x04\x00"
                and data[8:10] == b"\x00\x00"
                and self.command == "FLASH_DATA"
            ):
                self.last_acknowledged_flash_address = self.command_address
                self.last_acknowledged_elapsed_s = elapsed_s
        failure = re.match(
            r"(?:Serial data stream stopped|Packet content transfer stopped|No serial data received|"
            r"Read invalid data|Invalid head of packet|A fatal error occurred|"
            r"A serial exception error occurred|The chip stopped responding)",
            message,
        )
        if failure and self.first_failure is None:
            self.first_failure = {
                "message": message,
                "elapsed_s": elapsed_s,
                "pending_command": self.command,
                "timeout_s": self.command_timeout_s,
            }

    def summary(self):
        return {
            "last_flash_address": self.last_flash_address,
            "last_acknowledged_flash_address": self.last_acknowledged_flash_address,
            "last_acknowledged_elapsed_s": self.last_acknowledged_elapsed_s,
            "verified_files": self.verified_files,
            "transfer_started": self.transfer_started,
            "first_failure": self.first_failure,
        }


def analyze_upload_log(path):
    diagnostics = UploadDiagnostics()
    recorded = None
    with path.open(encoding="utf-8", errors="replace") as source:
        for line in source:
            diagnostics.consume(line)
            if line.startswith("UPLOAD_DIAGNOSTICS "):
                recorded = json.loads(line.partition(" ")[2])
    return {"path": str(path.resolve()), **diagnostics.summary(), "recorded_diagnostics": recorded}


def recovery_command(args, port, force_rom=False):
    command = [
        "python3",
        str(Path(__file__).resolve()),
        "--board",
        "s3",
        "--upload-only",
        "--port",
        port,
        "--baud",
        "115200",
        "--manual-boot",
        "--uploader",
        args.uploader,
        "--lot",
        args.lot,
        "--esptool-config",
        str(args.esptool_config.expanduser().resolve()),
    ]
    if args.build_root:
        command += ["--build-root", str(args.build_root.resolve())]
    if args.no_stub or force_rom:
        command.append("--no-stub")
    if args.trace_upload:
        command.append("--trace-upload")
    if args.cli:
        command += ["--cli", args.cli]
    if args.config_file:
        command += ["--config-file", str(args.config_file.expanduser().resolve())]
    return shlex.join(command)


def run_logged(command, log, env=None, port=None):
    # Stream progress to the terminal and preserve the original esptool diagnosis.
    lines = []
    started = time.monotonic()
    stop = threading.Event()
    port_states = []
    diagnostics = UploadDiagnostics()

    def monitor_port():
        previous = None
        while not stop.is_set():
            present = Path(port).exists()
            if present != previous:
                port_states.append(
                    {"elapsed_s": round(time.monotonic() - started, 3), "present": present}
                )
                previous = present
            stop.wait(0.25)

    monitor = threading.Thread(target=monitor_port, daemon=True) if port else None
    with subprocess.Popen(
        command,
        stdout=subprocess.PIPE,
        stderr=subprocess.STDOUT,
        text=True,
        errors="replace",
        bufsize=1,
        env=env,
    ) as process:
        if monitor:
            monitor.start()
        try:
            for line in process.stdout:
                print(line, end="", flush=True)
                prefix = f"[{time.monotonic() - started:.3f}s] " if port else ""
                log.write(prefix + line)
                log.flush()
                diagnostics.consume(line, round(time.monotonic() - started, 3))
                lines.append(line)
                if len(lines) > 256:
                    del lines[:128]
            code = process.wait()
        finally:
            stop.set()
            if monitor:
                monitor.join(timeout=1)
    if port:
        disappeared = any(
            before["present"] and not after["present"]
            for before, after in zip(port_states, port_states[1:])
        )
        summary = {
            "elapsed_s": round(time.monotonic() - started, 3),
            "exit_code": code,
            **diagnostics.summary(),
            "port_states": port_states,
            "port_disappeared": disappeared,
        }
        log.write("UPLOAD_DIAGNOSTICS " + json.dumps(summary) + "\n")
        log.flush()
        print(
            f"Upload diagnostics: last_address={diagnostics.last_flash_address} verified_files={diagnostics.verified_files} "
            f"port_disappeared={int(disappeared)}",
            flush=True,
        )
        if diagnostics.first_failure:
            print("First upload failure: " + diagnostics.first_failure["message"], flush=True)
    # Packet traces can push every progress line out of the bounded tail. Keep
    # the phase signal so a late failure never becomes a pre-upload retry.
    failure = (
        "\n" + diagnostics.first_failure["message"] + "\n" if diagnostics.first_failure else ""
    )
    return code, "".join(lines) + failure + (
        "\nTRANSFER_STARTED=1\n" if diagnostics.transfer_started else ""
    )


def connection_failure(output):
    return any(
        message in output.lower()
        for message in [
            "failed to connect",
            "no serial data received",
            "wrong boot mode",
            "invalid head of packet",
        ]
    )


def transfer_started(output):
    text = output.lower()
    return any(
        marker in text
        for marker in [
            "writing at ",
            "flash will be erased from",
            "wrote ",
            "fast reflashing",
            "transfer_started=1",
        ]
    )


def protect_identity_range(address, size):
    if address < IDENTITY_OFFSET + REGION_BYTES and address + size > IDENTITY_OFFSET:
        raise RuntimeError("Firmware overlaps the protected calculator identity region")


def protect_named_memory_range(address, size):
    if address < 0xC00000 and address + size > 0xBF0000:
        raise RuntimeError("Firmware overlaps the protected named memory region")


def validate_identity_partition(selection, path):
    if "identity_layout" not in selection:
        return False  # Legacy firmware can update without modifying an existing identity.
    validate_identity_parameters(selection["identity_layout"], "PROTO-001")
    named_layout = selection.get("named_memory_layout")
    if named_layout is not None:
        expected_named_layout = {
            "offset": 0xBF0000,
            "size": 0x10000,
            "subtype": 2,
            "label": "namedmem",
            "version": 1,
            "app_maximum_size": 0xBE0000,
        }
        if (
            not isinstance(named_layout, dict)
            or set(named_layout) != set(expected_named_layout)
            or any(
                type(named_layout[key]) is not type(value) or named_layout[key] != value
                for key, value in expected_named_layout.items()
            )
        ):
            raise RuntimeError("Named memory partition layout mismatch; rebuild the package")
    raw = path.read_bytes()
    entries = []
    for offset in range(0, len(raw) - 31, 32):
        row = raw[offset : offset + 32]
        if row[:2] == b"\xeb\xeb":
            if (
                row[:16] != b"\xeb\xeb" + b"\xff" * 14
                or hashlib.md5(raw[:offset]).digest() != row[16:]
            ):
                raise RuntimeError("Partition table MD5 mismatch")
            break
        if row == b"\xff" * 32:
            break
        magic, kind, subtype, start, size, label, flags = struct.unpack("<HBBII16sI", row)
        if magic != 0x50AA:
            raise RuntimeError("Invalid binary partition table")
        entries.append((kind, subtype, start, size, label.rstrip(b"\0"), flags))
    else:
        raise RuntimeError("Unterminated binary partition table")
    wanted = (1, 0x40, IDENTITY_OFFSET, REGION_BYTES, b"identity", 0)
    if entries.count(wanted) != 1:
        raise RuntimeError("Compiled firmware lacks the protected identity partition; rebuild")
    for entry in entries:
        if entry != wanted:
            protect_identity_range(entry[2], entry[3])
    app = next((entry for entry in entries if entry[0:2] == (0, 0)), None)
    if named_layout is None:
        expected_app = 0xBF0000
    else:
        named = (1, 2, 0xBF0000, 0x10000, b"namedmem", 0)
        if entries.count(named) != 1:
            raise RuntimeError("Compiled firmware lacks the named memory partition; rebuild")
        expected_app = named_layout["app_maximum_size"]
    storage = next((entry for entry in entries if entry[4] == b"storage"), None)
    if not app or app[2:4] != (0x10000, expected_app) or not storage or storage[2] != 0xC10000:
        raise RuntimeError("Identity partition would relocate application/storage data")
    ordered = sorted((entry[2], entry[2] + entry[3]) for entry in entries)
    if any(start < previous_end for (_, previous_end), (start, _) in zip(ordered, ordered[1:])):
        raise RuntimeError("Compiled partitions overlap")
    return True


def provision_upload_identity(args, root, selection, transfer):
    layout = selection.get("identity_layout")
    if layout is None:
        return False
    identity = provision_on_connection(layout, args.lot, root / ".build/device-identity", transfer)
    print(
        f"Calculator identity verified: {identity.state}; lot={identity.lot}; private receipt saved",
        flush=True,
    )
    return True


def upload_s3(args, root, port):
    build = (args.build_root.resolve() if args.build_root else root / ".build") / "s3-arduino"
    for suffix in ["bin", "bootloader.bin", "partitions.bin"]:
        if not (build / "firmware" / ("dentaku.ino." + suffix)).is_file():
            raise RuntimeError(
                "Existing S3 firmware is incomplete; first run python3 tools/build_device.py --board s3"
            )
    selection = json.loads((build / "package" / "BUILD_SELECTION.json").read_text())
    if selection["board"] != "s3":
        raise RuntimeError("Existing package is not an S3 build")
    if getattr(args, "wiring", None) and selection.get("wiring", "pcb") != args.wiring:
        raise RuntimeError(
            "Existing firmware wiring differs from --wiring; rebuild before uploading"
        )
    app_size = (build / "firmware/dentaku.ino.bin").stat().st_size
    protect_identity_range(0x10000, app_size)
    protect_named_memory_range(0x10000, app_size)
    validate_identity_partition(selection, build / "firmware/dentaku.ino.partitions.bin")
    print("Uploading wiring profile: " + selection.get("wiring", "pcb"), flush=True)
    recipe = upload_recipe(args)
    if re.search(r"erase[-_]flash|--erase-all|erase[-_]all", recipe["pattern"]):
        raise RuntimeError("Full-flash erase would destroy calculator identity")
    timing = transfer_configuration(args)
    env = upload_environment(args)
    if args.manual_boot:
        print(
            "手動書き込み: BOOT（GPIO0）を押したままRESET/ENを押して離します。\n"
            "BOOTは「Chip is ESP32-S3」または「Connected to ESP32-S3」の表示まで押したままにしてください。",
            flush=True,
        )
        if sys.stdin.isatty():
            input("BOOTを押したままEnter（接続表示が出たらBOOTを離す）: ")
    directory = root / ".build" / "device-upload"
    directory.mkdir(parents=True, exist_ok=True)
    latest = directory / "latest.log"
    if latest.exists():
        shutil.copy2(latest, directory / (datetime.now().strftime("%Y%m%d-%H%M%S-%f") + ".log"))
    with latest.open("w") as log:
        print(f"Uploading existing S3 firmware to {port} at {args.baud} baud", flush=True)
        print("Uploader: " + recipe["name"], flush=True)
        print(
            f'Flash response timeout: {timing["timeout_s"]:g}s; serial write timeout: {timing["serial_write_timeout_s"]:g}s',
            flush=True,
        )
        if args.no_stub:
            print("Transfer: ROM / uncompressed / Flash=16MB", flush=True)
        log.write(
            f"port={port} baud={args.baud} manual_boot={args.manual_boot} no_stub={args.no_stub} uploader={recipe['name']}\n"
        )
        log.write(
            f"script={Path(__file__).resolve()} version={SCRIPT_VERSION} config={settings_path()}\n"
        )
        log.write(
            f'esptool_config={timing["path"]} timeout_s={timing["timeout_s"]} '
            f'serial_write_timeout_s={timing["serial_write_timeout_s"]} trace={args.trace_upload}\n'
        )
        if args.no_stub:
            log.write("transfer=rom compression=off flash_size=16MB\n")

        def transfer_identity(operation, path):
            legacy = "write_flash" in recipe["pattern"]
            before = "no-reset" if args.manual_boot else "default-reset"
            pattern = ("--no-stub " if args.no_stub else "") + (
                '--chip {build.mcu} --port "{serial.port}" --baud {upload.speed} '
                f"--before {before} --after no-reset "
            )
            if operation == "read":
                pattern += f"read-flash {hex(IDENTITY_OFFSET)} {hex(REGION_BYTES)} {shlex.quote(str(path))}"
            else:
                pattern += (
                    "write-flash --no-compress --flash-size 16MB "
                    f"{hex(IDENTITY_OFFSET)} {shlex.quote(str(path))}"
                )
            if legacy:
                pattern = legacy_arguments(pattern).replace("read-flash", "read_flash")
            command = upload_command(
                args, build, port, args.baud, recipe={**recipe, "pattern": pattern}
            )
            code, _ = run_logged(command, log, env=env, port=port)
            if code:
                raise RuntimeError("Calculator identity transfer failed; no automatic retry")

        provision_upload_identity(args, root, selection, transfer_identity)
        code, output = run_logged(
            upload_command(args, build, port, args.baud, recipe=recipe), log, env=env, port=port
        )
        if (
            code
            and not args.manual_boot
            and args.baud > 115200
            and connection_failure(output)
            and not transfer_started(output)
        ):
            message = "接続に失敗したため115200 baudで一度だけ再試行します。\n"
            print(message, end="", flush=True)
            log.write(message)
            code, output = run_logged(
                upload_command(args, build, port, 115200, recipe=recipe), log, env=env, port=port
            )
    if code:
        recovery = recovery_command(args, port)
        if "failed to enter compressed flash mode" in output.lower():
            raise RuntimeError(
                "フラッシュの圧縮開始命令が拒否されました。通常の通信タイムアウトとは異なります。\n"
                "ROM転送は非圧縮・16MB指定が必要です。最新のスクリプトで再実行してください。\n"
                f"{recovery_command(args, port, force_rom=True)}\n書き込みは未完了です。ログ: {latest}"
            )
        if transfer_started(output):
            missing_port = (
                f"ポート {port} が消えています。USBの再接続後にポート名を確認してください。\n"
                if not Path(port).exists()
                else ""
            )
            smaller_transfers = (
                f"通常転送でもタイムアウトする場合、{recovery_command(args, port, force_rom=True)} でROM転送を試せます（低速）。\n"
                if not args.no_stub
                else ""
            )
            raise RuntimeError(
                f"S3には接続できましたが、フラッシュ転送中に通信が停止しました。\n"
                f"{missing_port}"
                f"再接続後、BOOT/RESETでダウンロードモードへ戻して再実行してください。\n"
                f"{recovery}\n{smaller_transfers}部分的な書き込みを成功扱いにはしていません。ログ: {latest}"
            )
        if connection_failure(output):
            raise RuntimeError(
                f"S3が書き込み開始に応答しませんでした。BOOT/RESETで手動復旧してください。\n"
                f"{recovery}\nケーブル・電源・UART配線も確認してください。ログ: {latest}"
            )
        raise RuntimeError(
            f"S3 upload failed on {port}; 詳細: {latest}\n"
            "使用中のモニター・ポート・アクセス権限を確認してください。"
        )
    print(f"S3 upload completed. Log: {latest}", flush=True)


def idf_upload_command(args, root, port, board):
    target = "esp32p4" if board == "p4" else "esp32s3"
    flash_size = "32MB" if board == "p4" else "16MB"
    capacity = 32 if board == "p4" else 16
    build = (args.build_root.resolve() if args.build_root else root / ".build") / (board + "-idf")
    firmware = build / "idf/firmware"
    try:
        selection = json.loads((build / "package/BUILD_SELECTION.json").read_text())
        description = json.loads((firmware / "project_description.json").read_text())
        manifest = json.loads((firmware / "flasher_args.json").read_text())
    except (OSError, ValueError) as error:
        raise RuntimeError(
            f"Existing {board.upper()} IDF build is incomplete; run --board {board} --backend idf --build-only first"
        ) from error
    if (
        selection.get("board") != board
        or description.get("target") != target
        or manifest.get("extra_esptool_args", {}).get("chip") != target
    ):
        raise RuntimeError(f"Existing firmware is not a {board.upper()} build")
    if args.wiring and selection.get("wiring", "pcb") != args.wiring:
        raise RuntimeError(
            "Existing firmware wiring differs from --wiring; rebuild before uploading"
        )
    # Consume the offsets produced by this IDF build; never substitute addresses.
    files = manifest.get("flash_files", {})
    app_image = "dentaku_p4.bin" if board == "p4" else "dentaku_s3.bin"
    required = {"bootloader/bootloader.bin", "partition_table/partition-table.bin", app_image}
    if set(files.values()) != required or len(files) != 3:
        raise RuntimeError(
            "P4 flash manifest must contain bootloader, partition table and application"
        )
    command = [
        sys.executable,
        "-m",
        "esptool",
        "--chip",
        target,
        "--port",
        port,
        "--baud",
        str(args.baud),
        "--before",
        "no-reset" if args.manual_boot else "default-reset",
        "--after",
        "hard-reset",
    ]
    if args.trace_upload:
        command.append("--trace")
    if args.no_stub:
        command.append("--no-stub")
    command += ["write-flash", "--no-compress" if args.no_stub else "--compress"]
    settings = manifest.get("flash_settings", {})
    allowed = {
        "flash_mode": {"dio", "dout", "qio", "qout"},
        "flash_freq": {"20m", "40m", "80m", "120m"},
        "flash_size": {flash_size},
    }
    for name, values in allowed.items():
        if settings.get(name) not in values:
            raise RuntimeError(f"Unsupported {board.upper()} flash setting: {name}")
        command += ["--" + name.replace("_", "-"), settings[name]]
    previous_end = 0
    firmware_root = firmware.resolve()
    for offset, name in sorted(files.items(), key=lambda item: int(item[0], 0)):
        address = int(offset, 0)
        image = (firmware / name).resolve()
        if (
            not image.is_relative_to(firmware_root)
            or not image.is_file()
            or image.stat().st_size == 0
            or not 0 <= address < capacity * 1024 * 1024
            or address + image.stat().st_size > capacity * 1024 * 1024
        ):
            raise RuntimeError(
                f"{board.upper()} flash image is missing or out of range (unsafe path rejected): "
                + str(image)
            )
        protect_identity_range(address, image.stat().st_size)
        protect_named_memory_range(address, image.stat().st_size)
        if address % 4096 or address < previous_end:
            raise RuntimeError(f"{board.upper()} flash images overlap or have an unaligned offset")
        previous_end = address + image.stat().st_size
        command += [offset, str(image)]
    validate_identity_partition(selection, firmware / "partition_table/partition-table.bin")
    return command


def p4_upload_command(args, root, port):
    return idf_upload_command(args, root, port, "p4")


def upload_idf_identity_session(args, root, selection, command):
    """Keep native USB open throughout registration, verification and flashing.

    Even closing a no-reset stub connection can reset a P4 USB-OTG device.
    Pass the same externally owned esptool loader to the final CLI so its
    normal manifest handling, image checks and hash verification are retained.
    """
    import esptool
    from esptool import cmds

    def option(name):
        return command[command.index(name) + 1]

    with cmds.connect_esp(
        port=option("--port"),
        chip=option("--chip"),
        initial_baud=min(115200, args.baud),
        before=option("--before"),
        trace=args.trace_upload,
    ) as connection:
        esp = connection if args.no_stub else cmds.run_stub(connection)
        if args.baud > 115200:
            esp.change_baud(args.baud)
        cmds.attach_flash(esp)
        flash_size = option("--flash-size")

        def transfer_identity(operation, path):
            if operation == "read":
                data = cmds.read_flash(esp, IDENTITY_OFFSET, REGION_BYTES, flash_size=flash_size)
                path.write_bytes(data)
            else:
                cmds.write_flash(
                    esp,
                    [(IDENTITY_OFFSET, str(path))],
                    flash_size=flash_size,
                    no_compress=True,
                )

        provision_upload_identity(args, root, selection, transfer_identity)
        final = command[3:]  # Omit Python's '-m esptool' prefix.
        final[final.index("--before") + 1] = "no-reset"
        if "--no-stub" not in final:
            final.insert(0, "--no-stub")  # Already loaded once above.
        esptool.main(final, esp=esp)


@contextlib.contextmanager
def patch_upload_environment(environment):
    previous = os.environ.get("ESPTOOL_CFGFILE")
    os.environ["ESPTOOL_CFGFILE"] = environment["ESPTOOL_CFGFILE"]
    try:
        yield
    finally:
        if previous is None:
            os.environ.pop("ESPTOOL_CFGFILE", None)
        else:
            os.environ["ESPTOOL_CFGFILE"] = previous


class UploadTee:
    def __init__(self, console, log):
        self.console, self.log = console, log

    def write(self, value):
        self.log.write(value)
        self.log.flush()
        return self.console.write(value)

    def flush(self):
        self.console.flush()
        self.log.flush()


def upload_idf(args, root, port):
    board = args.board
    command = idf_upload_command(args, root, port, board)
    # Verify the active IDF environment without opening the device.
    subprocess.run(
        [sys.executable, "-m", "esptool", "version"], check=True, env=upload_environment(args)
    )
    actual_port = p4_bootloader_port(args, root, port) if board == "p4" else port
    command[command.index("--port") + 1] = actual_port
    if args.manual_boot and board == "p4":
        print(
            "P4: hold BOOT, press/release RESET, then release BOOT before retrying the upload.",
            flush=True,
        )
        if sys.stdin.isatty():
            input("ダウンロードモードへ切り替えたらEnter: ")
    directory = root / ".build" / ("device-upload-" + board)
    directory.mkdir(parents=True, exist_ok=True)
    latest = directory / "latest.log"
    if latest.exists():
        shutil.copy2(latest, directory / (datetime.now().strftime("%Y%m%d-%H%M%S-%f") + ".log"))
    with latest.open("w") as log:
        build = (args.build_root.resolve() if args.build_root else root / ".build") / (
            board + "-idf"
        )
        selection = json.loads((build / "package/BUILD_SELECTION.json").read_text())

        if board == "p4" and selection.get("dev_usb_reset"):
            command[command.index("--before") + 1] = "no-reset"
        log.write(shlex.join(command) + "\n")
        if "identity_layout" in selection:
            # esptool is now in-process: preserve the same timeout config used
            # by subprocess uploads before its first import/connection.
            environment = upload_environment(args)
            with patch_upload_environment(environment), contextlib.redirect_stdout(
                UploadTee(sys.stdout, log)
            ), contextlib.redirect_stderr(UploadTee(sys.stderr, log)):
                upload_idf_identity_session(args, root, selection, command)
            code = 0
        else:
            code, _ = run_logged(command, log, env=upload_environment(args), port=actual_port)
    if code:
        label = "P4 upload" if board == "p4" else "S3 IDF upload"
        raise RuntimeError(f"{label} failed; 書き込みは未完了です。ログ: {latest}")
    label = "P4" if board == "p4" else "S3 IDF"
    print(f"{label} upload completed. Log: {latest}", flush=True)


def upload_p4(args, root, port):
    if args.uploader == "legacy":
        raise RuntimeError("P4 requires the ESP-IDF esptool; --uploader legacy is for S3 only")
    upload_idf(args, root, port)


def p4_bootloader_port(args, root, port):
    build = (args.build_root.resolve() if args.build_root else root / ".build") / "p4-idf"
    selection = json.loads((build / "package/BUILD_SELECTION.json").read_text())
    if not selection.get("dev_usb_reset") or args.manual_boot:
        return port
    from serial import Serial, SerialException
    from serial.tools import list_ports

    original = next((p for p in list_ports.comports() if p.device == port), None)
    if original is None:
        raise RuntimeError("Selected P4 USB port disappeared before reset")
    if (original.vid, original.pid) != (0x303A, 0x0002):
        return port  # Already in ROM, or an explicitly selected UART adapter.
    if not original.location:
        raise RuntimeError("Cannot identify USB location for safe automatic reset; use BOOT/RESET")
    print("Development USB reset: entering P4 ROM bootloader", flush=True)
    connection = Serial(port=None, baudrate=115200, timeout=0.1)
    # Match the validated P4 CDC session from the moment the port opens;
    # avoid a transient DTR-low state before requesting the development reset.
    connection.dtr = True
    connection.rts = False
    connection.port = port
    try:
        connection.open()
        # Arduino 3.3.12 usb_persist_restart handles only S2/S3. P4 needs
        # the development-only firmware command to select its ROM boot mode.
        time.sleep(0.2)
        connection.write(b"dev bootloader\n")
        connection.flush()
        # Closing CDC immediately can deassert DTR before the firmware's input
        # task reads the request. Keep the session alive until acknowledgement
        # (or the expected USB removal), bounded by 50 x 0.1-second reads.
        for _ in range(50):
            response = connection.readline().decode(errors="replace").strip()
            if response.startswith("DEV_BOOTLOADER "):
                print(response, flush=True)
                break
            if response.startswith("ERROR "):
                raise RuntimeError("Development reset rejected: " + response[6:])
    except (OSError, SerialException):
        # Removal during the final line-state transition is expected. Confirm
        # ROM enumeration below instead of assuming reset succeeded.
        pass
    finally:
        connection.close()
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        candidates = [
            p.device
            for p in list_ports.comports()
            if (p.vid, p.pid) == (0x303A, 0x0012) and p.location == original.location
        ]
        if len(candidates) == 1:
            print("P4 ROM USB port: " + candidates[0], flush=True)
            return candidates[0]
        time.sleep(0.2)
    raise RuntimeError("P4 ROM did not reappear at the selected USB location; use BOOT/RESET")


def main(argv=None):
    parser = make_parser()
    args = parser.parse_args(argv)
    if not re.fullmatch(r"[A-Za-z0-9_-]{1,23}", args.lot):
        parser.error("--lot must be 1..23 ASCII letters, digits, '_' or '-'")
    if args.analyze_upload_log:
        print(
            json.dumps(
                [analyze_upload_log(path.expanduser()) for path in args.analyze_upload_log],
                ensure_ascii=False,
                indent=2,
            )
        )
        return
    if args.show_upload_config:
        if args.board != "s3" or resolved_backend(args) != "arduino":
            parser.error("--show-upload-config requires the S3 Arduino backend")
        recipe = upload_recipe(args)
        print(
            json.dumps(
                {
                    "script": str(Path(__file__).resolve()),
                    "version": SCRIPT_VERSION,
                    "settings_file": str(settings_path()),
                    "upload_baud": args.baud,
                    "uploader": recipe["name"],
                    "no_stub": args.no_stub,
                    "compression": "off" if args.no_stub else "on",
                    "flash_size": "16MB" if args.no_stub else "keep",
                    "timing": transfer_configuration(args),
                    "trace": args.trace_upload,
                    "manual_boot": args.manual_boot,
                    "command": recipe["command"],
                    "arguments": recipe["pattern"].replace("{upload.speed}", str(args.baud)),
                },
                indent=2,
            )
        )
        return
    if args.manual_boot and (not args.board or args.build_only):
        parser.error("--manual-boot requires --board and an upload")
    if args.upload_only and not args.board:
        parser.error("--upload-only requires --board")
    if args.board == "p4" and args.wiring == "prototype":
        parser.error("Prototype wiring is for S3 only")
    if args.board:
        try:
            backend = resolved_backend(args)
        except RuntimeError as error:
            parser.error(str(error))
        if args.package or args.build_path:
            parser.error("--board builds from the shared source; omit package and --build-path")
        root = Path(__file__).resolve().parents[1]
        root_build = root / "build.py"
        if not root_build.is_file():
            parser.error(
                "Shared-source build.py was not found; run from the project tools directory"
            )
        port = None
        if not args.build_only:
            if backend == "arduino":
                print(
                    f"UPLOAD_CONFIG {SCRIPT_VERSION}: {settings_path()} baud={args.baud} "
                    f'uploader={args.uploader} version={load_settings()["esptool_version"]} no_stub={args.no_stub}',
                    flush=True,
                )
            else:
                print(
                    f"UPLOAD_CONFIG {args.board.upper()} IDF: active Python esptool, baud={args.baud} no_stub={args.no_stub}",
                    flush=True,
                )
            port = upload_port(args)
            check_port_available(port)
        if not args.upload_only:
            command = [
                sys.executable,
                str(root_build),
                "--board",
                args.board,
                "--backend",
                backend,
                "--jobs",
                args.jobs,
            ]
            if args.dev_usb_reset:
                command.append("--dev-usb-reset")
            if args.build_root:
                command += ["--build-root", str(args.build_root)]
            if backend == "idf":
                for name in ["arduino", "gfx", "busio", "ili9341"]:
                    if getattr(args, name):
                        command += ["--" + name, str(getattr(args, name))]
            if args.wiring:
                command += ["--wiring", args.wiring]
            if args.cli and backend == "arduino":
                command += ["--cli", args.cli]
            if args.config_file:
                command += ["--config-file", str(args.config_file)]
            for library in args.library:
                command += ["--library", library]
            subprocess.run(command, check=True)
        if port:
            if backend == "idf":
                upload_p4(args, root, port) if args.board == "p4" else upload_idf(args, root, port)
            else:
                upload_s3(args, root, port)
        return
    if not args.package or not args.build_path:
        parser.error("package and --build-path are required unless --board is specified")
    if args.port or args.build_only:
        parser.error("--port and --build-only are available with --board only")
    package = args.package.resolve()
    selection = json.loads((package / "BUILD_SELECTION.json").read_text())
    command = cli_base(args) + [
        "compile",
        "--fqbn",
        fqbn_for_board(selection["board"], wiring=selection.get("wiring", "pcb")),
        "--build-property",
        "upload.maximum_size="
        + str(
            selection["named_memory_layout"]["app_maximum_size"]
            if "named_memory_layout" in selection
            else 0xBF0000 if "identity_layout" in selection else 0xC00000
        ),
        "--build-path",
        str(args.build_path.resolve()),
        "--libraries",
        str(package / "libraries"),
        "--jobs",
        args.jobs,
    ]
    if selection["board"] == "p4":
        variant = package / "esp32p4_idf/variants/dentaku_p4"
        if not (variant / "pins_arduino.h").is_file():
            raise RuntimeError("P4 calculator variant is missing; regenerate the package")
        command += ["--build-property", "build.variant.path=" + str(variant)]
    for library in args.library:
        command += ["--library", library]
    command += [str(package / "dentaku")]
    subprocess.run(command, check=True)


if __name__ == "__main__":
    try:
        main()
    except (
        OSError,
        ValueError,
        KeyError,
        RuntimeError,
        configparser.Error,
        subprocess.CalledProcessError,
    ) as error:
        print(f"Device build/upload failed: {error}", file=sys.stderr)
        sys.exit(1)
