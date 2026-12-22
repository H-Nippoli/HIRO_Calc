#!/usr/bin/env python3
"""Patch Giac's staged kusual.cc for safe Dentaku initialization order."""
import argparse
from pathlib import Path


_REPLACEMENTS = (
    (b"cst_two_pi_storage(2*cst_pi)", b"cst_two_pi_storage(2*gen(_IDNT_pi()))"),
    (
        b"cst_pi_over_2_storage(cst_pi*gen_inv_2)",
        b"cst_pi_over_2_storage(gen(_IDNT_pi())*gen_inv_2)",
    ),
    (b"cst_inv_pi_storage(symb_inv(cst_pi))", b"cst_inv_pi_storage(symb_inv(gen(_IDNT_pi())))"),
)
_COMMENT_ANCHOR = b"  static const gen cst_two_pi_storage("
_DENTAKU_COMMENT = b"  // Dentaku change (2026-12-03): defer pi symbol construction to avoid cross-TU init order.\n"


def patch_constants(source: bytes) -> bytes:
    """Return a byte-preserving copy with only the three approved Pi fixes."""
    if not isinstance(source, bytes):
        raise TypeError("source must be bytes")
    for old, _ in _REPLACEMENTS:
        if source.count(old) != 1:
            raise ValueError(f"expected exactly one occurrence of {old.decode('ascii')}")
    if source.count(_COMMENT_ANCHOR) != 1:
        raise ValueError("expected exactly one cst_two_pi_storage declaration")
    if _DENTAKU_COMMENT in source:
        raise ValueError("source already contains the Dentaku port comment")

    patched = source
    for old, new in _REPLACEMENTS:
        patched = patched.replace(old, new, 1)
    patched = patched.replace(_COMMENT_ANCHOR, _DENTAKU_COMMENT + _COMMENT_ANCHOR, 1)
    return patched


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    source_path = args.source.resolve()
    output_path = args.output.resolve()
    if source_path == output_path:
        parser.error("source and output must differ; vendor sources are immutable")
    result = patch_constants(source_path.read_bytes())
    if not output_path.exists() or output_path.read_bytes() != result:
        output_path.parent.mkdir(parents=True, exist_ok=True)
        output_path.write_bytes(result)


if __name__ == "__main__":
    main()
