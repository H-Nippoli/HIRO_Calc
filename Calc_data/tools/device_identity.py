"""Codec and first-write planner for the calculator identity flash region."""

from __future__ import annotations

from dataclasses import dataclass
import re
import secrets
import zlib

IDENTITY_OFFSET = 0xC00000
REGION_BYTES = 0x10000
RECORD_BYTES = 96
COPY_OFFSETS = (0, 4096)
_LOT_RE = re.compile(r"[A-Za-z0-9_-]{1,23}\Z")


@dataclass(frozen=True)
class Record:
    lot: str
    serial: bytes

    @property
    def calculator_id(self) -> str:
        return "DNT-" + self.serial.hex().upper()


@dataclass(frozen=True)
class Inspection:
    state: str
    record: Record | None

    @property
    def lot(self) -> str | None:
        return self.record.lot if self.record else None

    @property
    def serial(self) -> bytes | None:
        return self.record.serial if self.record else None

    @property
    def calculator_id(self) -> str | None:
        return self.record.calculator_id if self.record else None


def _valid_serial(serial: bytes) -> bool:
    return len(serial) == 16 and serial[6] & 0xF0 == 0x40 and serial[8] & 0xC0 == 0x80


def encode_record(lot: str, serial: bytes) -> bytes:
    """Encode one 96-byte record. Serial must already be UUIDv4."""
    if not isinstance(lot, str) or not _LOT_RE.fullmatch(lot):
        raise ValueError("lot must be 1..23 ASCII letters, digits, '_' or '-'")
    if not isinstance(serial, bytes) or not _valid_serial(serial):
        raise ValueError("serial must be a 16-byte UUIDv4")
    out = bytearray(RECORD_BYTES)
    out[0:4] = b"DID1"
    out[4] = 1
    lot_bytes = lot.encode("ascii")
    out[5] = len(lot_bytes)
    out[8 : 8 + len(lot_bytes)] = lot_bytes
    out[32:48] = serial
    out[92:96] = (zlib.crc32(out[:92]) & 0xFFFFFFFF).to_bytes(4, "little")
    return bytes(out)


def decode_record(data: bytes) -> Record | None:
    if not isinstance(data, (bytes, bytearray, memoryview)) or len(data) != RECORD_BYTES:
        return None
    raw = bytes(data)
    if raw[:4] != b"DID1" or raw[4] != 1 or raw[6:8] != b"\0\0" or raw[31] != 0:
        return None
    n = raw[5]
    if not 1 <= n <= 23 or any(raw[8 + n : 31]) or any(raw[48:92]):
        return None
    try:
        lot = raw[8 : 8 + n].decode("ascii")
    except UnicodeDecodeError:
        return None
    if not _LOT_RE.fullmatch(lot):
        return None
    serial = raw[32:48]
    if not _valid_serial(serial):
        return None
    expected = zlib.crc32(raw[:92]) & 0xFFFFFFFF
    if int.from_bytes(raw[92:96], "little") != expected:
        return None
    return Record(lot, serial)


def inspect_region(region: bytes) -> Inspection:
    if not isinstance(region, (bytes, bytearray, memoryview)) or len(region) != REGION_BYTES:
        raise ValueError(f"region must be exactly {REGION_BYTES} bytes")
    a = decode_record(region[COPY_OFFSETS[0] : COPY_OFFSETS[0] + RECORD_BYTES])
    b = decode_record(region[COPY_OFFSETS[1] : COPY_OFFSETS[1] + RECORD_BYTES])
    if a and b:
        return Inspection("ready", a) if a == b else Inspection("invalid", None)
    if a or b:
        return Inspection("recovered", a or b)
    if all(value == 0xFF for value in region):
        return Inspection("unassigned", None)
    return Inspection("invalid", None)


def plan_provision(region: bytes, lot: str = "PROTO-001", random_bytes=secrets.token_bytes):
    """Return (identity record, full region image), only for a blank region."""
    status = inspect_region(region)
    if status.state in ("ready", "recovered"):
        return status.record, None
    if status.state == "invalid":
        raise ValueError("identity region is not blank; refusing overwrite")
    if not isinstance(lot, str) or not _LOT_RE.fullmatch(lot):
        raise ValueError("lot must be 1..23 ASCII letters, digits, '_' or '-'")
    raw = random_bytes(16)
    if not isinstance(raw, bytes) or len(raw) != 16 or raw in (b"\0" * 16, b"\xff" * 16):
        raise ValueError("random source must return 16 bytes other than all-zero/all-FF")
    serial = bytearray(raw)
    serial[6] = (serial[6] & 0x0F) | 0x40
    serial[8] = (serial[8] & 0x3F) | 0x80
    record = encode_record(lot, bytes(serial))
    image = bytearray(b"\xff" * REGION_BYTES)
    for offset in COPY_OFFSETS:
        image[offset : offset + RECORD_BYTES] = record
    return decode_record(record), bytes(image)
