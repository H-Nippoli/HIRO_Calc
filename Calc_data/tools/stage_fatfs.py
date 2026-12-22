#!/usr/bin/env python3
"""Stage the pinned ESP-IDF FatFs component with exFAT enabled.

The installed ESP-IDF tree is treated as read-only. The staged component is a
project-local IDF component override, so the SDK's own source is never patched.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import tempfile


SUPPORTED_IDF_VERSION = "5.5.5"
_VERSION_RE = re.compile(r"^set\(IDF_VERSION_(MAJOR|MINOR|PATCH)\s+(\d+)\s*\)$", re.M)
_EXFAT_RE = re.compile(r"^(\s*#\s*define\s+FF_FS_EXFAT\s+)0(\s*(?:/\*.*\*/)?\s*)$", re.M)
_LABEL_RE = re.compile(r"^\s*#\s*define\s+FF_USE_LABEL\s+CONFIG_FATFS_USE_LABEL\s*$", re.M)
_LFN_HOOK_RE = re.compile(
    r"#if\s+defined\(CONFIG_FATFS_LFN_STACK\).*?"
    r"#define\s+FF_USE_LFN\s+2.*?"
    r"#elif\s+defined\(CONFIG_FATFS_LFN_HEAP\).*?"
    r"#define\s+FF_USE_LFN\s+3.*?"
    r"#else\s*/\*\s*CONFIG_FATFS_LFN_NONE\s*\*/.*?"
    r"#define\s+FF_USE_LFN\s+0",
    re.S,
)


class FatFsStageError(RuntimeError):
    """Raised when the selected IDF component is not the supported source."""


def _idf_version(idf_path: Path) -> str:
    version_file = idf_path / "tools/cmake/version.cmake"
    try:
        source = version_file.read_text(encoding="utf-8")
    except OSError as exc:
        raise FatFsStageError(f"Cannot read ESP-IDF version file: {version_file}") from exc
    values = dict(_VERSION_RE.findall(source))
    if set(values) != {"MAJOR", "MINOR", "PATCH"}:
        raise FatFsStageError(f"Unrecognized ESP-IDF version file: {version_file}")
    return ".".join(values[key] for key in ("MAJOR", "MINOR", "PATCH"))


def _digest_tree(root: Path) -> str:
    digest = hashlib.sha256()
    for path in sorted(p for p in root.rglob("*") if p.is_file()):
        relative = path.relative_to(root).as_posix().encode("utf-8")
        digest.update(len(relative).to_bytes(4, "big"))
        digest.update(relative)
        with path.open("rb") as stream:
            for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                digest.update(chunk)
    return digest.hexdigest()


def _ignore_generated(_directory: str, names: list[str]) -> set[str]:
    return {name for name in names if name in {"__pycache__", "build", ".pytest_cache"}}


def stage_fatfs(idf_path: Path, destination: Path) -> None:
    """Copy IDF 5.5.5 FatFs to *destination* and enable exFAT in the copy.

    Validation is completed before the destination is touched. On success the
    destination directory is replaced as a unit and gets a provenance.json.
    """
    idf_path = Path(idf_path).expanduser().resolve()
    destination = Path(destination).expanduser().resolve()

    version = _idf_version(idf_path)
    if version != SUPPORTED_IDF_VERSION:
        raise FatFsStageError(
            f"Unsupported ESP-IDF version {version}; expected {SUPPORTED_IDF_VERSION}"
        )

    source = idf_path / "components/fatfs"
    config_path = source / "src/ffconf.h"
    try:
        config = config_path.read_bytes().decode("utf-8")
    except OSError as exc:
        raise FatFsStageError(f"Cannot read FatFs configuration: {config_path}") from exc

    matches = list(_EXFAT_RE.finditer(config))
    if len(matches) != 1:
        raise FatFsStageError("Expected exactly one '#define FF_FS_EXFAT 0' in FatFs ffconf.h")
    if not _LFN_HOOK_RE.search(config):
        raise FatFsStageError("FatFs ffconf.h is missing the expected SDK-configured LFN hooks")
    label_matches = list(_LABEL_RE.finditer(config))
    if len(label_matches) != 1:
        raise FatFsStageError("Expected exactly one SDK-configured FF_USE_LABEL definition")
    if not (source / "CMakeLists.txt").is_file() or not (source / "Kconfig").is_file():
        raise FatFsStageError(f"Incomplete FatFs component: {source}")

    # Keep the whole upstream component, including its license and notices.
    temp_parent = destination.parent
    temp_parent.mkdir(parents=True, exist_ok=True)
    staged = Path(tempfile.mkdtemp(prefix=f".{destination.name}.stage-", dir=temp_parent))
    try:
        component_copy = staged / "component"
        shutil.copytree(source, component_copy, ignore=_ignore_generated)
        staged_config_path = component_copy / "src/ffconf.h"
        staged_config = staged_config_path.read_bytes().decode("utf-8")
        staged_config, count = _EXFAT_RE.subn(r"\g<1>1\g<2>", staged_config)
        if count != 1:
            raise FatFsStageError("Staged FatFs configuration changed while copying")
        staged_config, count = _LABEL_RE.subn(
            "#if defined(CONFIG_FATFS_USE_LABEL)\n"
            "#define FF_USE_LABEL CONFIG_FATFS_USE_LABEL\n"
            "#else\n"
            "#define FF_USE_LABEL 0\n"
            "#endif",
            staged_config,
        )
        if count != 1:
            raise FatFsStageError("Staged FF_USE_LABEL definition changed while copying")
        staged_config_path.write_bytes(staged_config.encode("utf-8"))

        metadata = {
            "component": "ESP-IDF FatFs",
            "source_version": version,
            "source_component": str(source),
            "patch": (
                "src/ffconf.h: FF_FS_EXFAT 0 -> 1; guard optional CONFIG_FATFS_USE_LABEL "
                "so FF_USE_LABEL is numeric when the option is unset; SDK-derived FF_USE_LFN unchanged"
            ),
            "patched_component_sha256": _digest_tree(component_copy),
        }
        (component_copy / "provenance.json").write_text(
            json.dumps(metadata, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )

        # Keep the component root directly at destination. The intermediate
        # directory is a sibling so a failed copy/patch leaves the old target.
        publish = staged / "publish"
        os.replace(component_copy, publish)
        backup = staged / "previous"
        had_destination = destination.exists()
        if had_destination:
            os.replace(destination, backup)
        try:
            os.replace(publish, destination)
        except Exception:
            if had_destination and backup.exists():
                os.replace(backup, destination)
            raise
    finally:
        shutil.rmtree(staged, ignore_errors=True)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("idf_path", type=Path, help="ESP-IDF 5.5.5 source root")
    parser.add_argument("destination", type=Path, help="Project components/fatfs directory")
    args = parser.parse_args()
    try:
        stage_fatfs(args.idf_path, args.destination)
    except FatFsStageError as exc:
        parser.error(str(exc))


if __name__ == "__main__":
    main()
