"""Safe file-backed transport orchestration for first-time identity provisioning."""

from __future__ import annotations

import json
import os
from pathlib import Path
import re
import sys
import tempfile
from typing import Callable

sys.path.insert(0, str(Path(__file__).resolve().parent))
import device_identity

_LOT_RE = re.compile(r"[A-Za-z0-9_-]{1,23}\Z")
_EXPECTED_LAYOUT = {
    "offset": device_identity.IDENTITY_OFFSET,
    "size": device_identity.REGION_BYTES,
    "subtype": 0x40,
    "label": "identity",
    "version": 1,
}


def validate_identity_parameters(layout: dict, lot: str) -> None:
    if not isinstance(layout, dict) or set(layout) != set(_EXPECTED_LAYOUT):
        raise ValueError("identity partition layout is incomplete or has unexpected fields")
    for key, expected in _EXPECTED_LAYOUT.items():
        actual = layout[key]
        if type(actual) is not type(expected) or actual != expected:
            raise ValueError(f"identity partition layout mismatch: {key}")
    if not isinstance(lot, str) or not _LOT_RE.fullmatch(lot):
        raise ValueError("lot must be 1..23 ASCII letters, digits, '_' or '-'")


def _create_private_file(path: Path, data: bytes | None = None) -> None:
    flags = os.O_WRONLY | os.O_CREAT | os.O_EXCL
    fd = os.open(path, flags, 0o600)
    try:
        if data is not None:
            with os.fdopen(fd, "wb") as stream:
                fd = -1
                stream.write(data)
                stream.flush()
                os.fsync(stream.fileno())
        else:
            os.close(fd)
            fd = -1
    finally:
        if fd >= 0:
            os.close(fd)


def _read_exact(path: Path) -> bytes:
    try:
        data = path.read_bytes()
    except OSError as exc:
        raise RuntimeError(
            f"identity transfer did not produce a readable file: {path.name}"
        ) from exc
    if len(data) != device_identity.REGION_BYTES:
        raise ValueError(
            f"identity read length was {len(data)}, expected {device_identity.REGION_BYTES}"
        )
    return data


def provision_on_connection(
    layout: dict,
    lot: str,
    directory: Path,
    transfer: Callable[[str, Path], None],
) -> device_identity.Inspection:
    """Inspect and, only when blank, provision and verify the protected region.

    The supplied transfer callback owns all hardware access. This function only
    prepares private files, invokes it, and validates the resulting readback.
    """
    validate_identity_parameters(layout, lot)
    if not callable(transfer):
        raise ValueError("transfer must be callable")
    directory = Path(directory)
    directory.mkdir(parents=True, exist_ok=True, mode=0o700)
    run_dir = Path(tempfile.mkdtemp(prefix="identity-", dir=directory))
    os.chmod(run_dir, 0o700)
    receipt = {
        "success": False,
        "lot": lot,
        "calculator_id": None,
        "state": "unknown",
        "write_performed": False,
    }

    def save_receipt() -> None:
        path = run_dir / "receipt.json"
        payload = (json.dumps(receipt, sort_keys=True, indent=2) + "\n").encode("utf-8")
        if path.exists():
            path.unlink()
        _create_private_file(path, payload)

    try:
        before_path = run_dir / "read-before.bin"
        _create_private_file(before_path)
        transfer("read", before_path)
        os.chmod(before_path, 0o600)
        before = _read_exact(before_path)
        inspection = device_identity.inspect_region(before)
        receipt["state"] = inspection.state
        if inspection.state == "invalid":
            raise ValueError("identity region is nonblank or inconsistent; refusing overwrite")
        if inspection.state in ("ready", "recovered"):
            receipt["lot"] = inspection.lot
            receipt["calculator_id"] = inspection.calculator_id
            receipt["success"] = True
            save_receipt()
            return inspection

        record, image = device_identity.plan_provision(before, lot=lot)
        image_path = run_dir / "write-image.bin"
        _create_private_file(image_path, image)
        receipt["calculator_id"] = record.calculator_id
        receipt["state"] = "provisioning"
        receipt["write_performed"] = True
        transfer("write", image_path)

        after_path = run_dir / "read-after.bin"
        _create_private_file(after_path)
        transfer("read", after_path)
        os.chmod(after_path, 0o600)
        after = _read_exact(after_path)
        verified = device_identity.inspect_region(after)
        if verified.state != "ready" or verified.record != record:
            raise ValueError("identity readback did not match the provisioned identity")
        if after != image:
            raise ValueError("identity readback bytes do not match the programmed image")
        receipt["lot"] = verified.lot
        receipt["calculator_id"] = verified.calculator_id
        receipt["state"] = verified.state
        receipt["success"] = True
        save_receipt()
        return verified
    except Exception as exc:
        receipt["error"] = f"{type(exc).__name__}: {exc}"
        try:
            save_receipt()
        except OSError:
            pass
        raise
