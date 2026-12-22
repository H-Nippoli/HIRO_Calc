#!/usr/bin/env python3
"""Internal staging of common libraries and the shared calculator sketch."""
import argparse
from pathlib import Path
import shutil
from patch_giac_constants import patch_constants

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("destination", type=Path)
args = parser.parse_args()
root = Path(__file__).resolve().parents[1]
destination = args.destination.resolve()
if destination == root or (
    root in destination.parents and root / ".build" not in destination.parents
):
    parser.error("Choose an output directory outside the source tree")
destination.mkdir(parents=True, exist_ok=True)
library = destination / "libraries" / "DentakuPortable"
for name in ("core", "ui", "graph"):
    target = library / "src" / name
    if target.exists():
        shutil.rmtree(target)
    shutil.copytree(root / name, target, ignore=shutil.ignore_patterns(".*", "*.o", "*.a"))
(library / "src" / "DentakuPortable.h").write_text(
    """#pragma once
#include "core/engine/calculator_engine.hpp"
#include "core/symbolic/ast_utils.hpp"
#include "ui/math_editor.hpp"
#include "ui/math_layout.hpp"
#include "graph/graph.hpp"
"""
)
(library / "library.properties").write_text(
    """name=DentakuPortable
version=0.1.0
author=Dentaku project
maintainer=Dentaku project
sentence=Portable AST calculator, layout and graph demo.
paragraph=Shared LaTeX-free core for ESP32-S3 and ESP32-P4.
category=Data Processing
architectures=esp32
includes=DentakuPortable.h
depends=LibTomMath
"""
)
shutil.make_archive(
    str(destination / "DentakuPortable"), "zip", destination / "libraries", "DentakuPortable"
)
shutil.copytree(root / "platform/esp32/dentaku", destination / "dentaku", dirs_exist_ok=True)
# Giac and its integer arithmetic dependency are shipped as source, not stubs.
for name, source in (
    ("DentakuGiac", root / "adapters/giac"),
    ("Giac", root / "third_party/giac"),
    ("LibTomMath", root / "third_party/libtommath"),
):
    target = destination / "libraries" / name
    if target.exists():
        shutil.rmtree(target)
    (target / "src").mkdir(parents=True)
    if name == "DentakuGiac":
        for f in source.iterdir():
            if f.is_file():
                shutil.copy2(f, target / "src" / f.name)
        (target / "src/DentakuGiac.h").write_text('#pragma once\n#include "giac_backend.hpp"\n')
    elif name == "Giac":
        for f in source.iterdir():
            if f.is_file():
                shutil.copy2(f, target / f.name)
        for f in (source / "src").rglob("*"):
            if not f.is_file():
                continue
            if f.suffix in (".cc", ".cpp", ".c") and f.name.startswith(
                ("kdisplay", "k_", "fx", "ti", "Xcas", "Fl_", "Graph", "hist", "test.cpp")
            ):
                continue
            relative = f.relative_to(source / "src")
            # Arduino reliably recognizes .cpp; retain original .cc in the full source package.
            if f.suffix == ".cc":
                relative = relative.with_suffix(".cpp")
            dest = target / "src" / relative
            dest.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(f, dest)
        staged_kusual = target / "src" / "kusual.cpp"
        staged_kusual.write_bytes(patch_constants(staged_kusual.read_bytes()))
        shutil.copy2(root / "adapters/giac/PORT_CHANGES.md", target / "DENTAKU_CHANGES.md")
        shutil.copy2(root / "third_party/GIAC_GPL_3.txt", target / "COPYING")
    else:
        for f in source.iterdir():
            if f.is_file():
                shutil.copy2(f, target / ("src/" + f.name if f.suffix in (".h", ".c") else f.name))
    depends = (
        "DentakuPortable,Giac"
        if name == "DentakuGiac"
        else ("LibTomMath" if name == "Giac" else "")
    )
    (target / "library.properties").write_text(
        f"name={name}\nversion=0.2.0\nauthor=See bundled source notices\nmaintainer=Dentaku project\nsentence=Dentaku Giac integration dependency.\nparagraph=Source and license included.\ncategory=Data Processing\narchitectures=esp32\n"
        + (f"depends={depends}\n" if depends else "")
    )
    shutil.make_archive(str(destination / name), "zip", destination / "libraries", name)
shutil.copy2(root / "third_party/GIAC_GPL_3.txt", destination / "GIAC_GPL_3.txt")
print(destination)
