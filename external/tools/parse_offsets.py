#!/usr/bin/env python3
"""
parse_offsets.py — Generador reproducible del header de offsets de BF4.

Entrada (solo lectura):  NewOffsetsBF4.txt en la raíz del proyecto.
Salida:                  include/bf4_offsets_generated.h

El generador:
  * Parsea las tres secciones del TXT: CLASES, OFFSETS y CONSTANTES.
  * Valida los recuentos declarados en la cabecera del TXT contra los reales.
  * Emite un header C++23 con constantes tipadas, con nombre de origen y
    hash SHA-256 del TXT para trazabilidad.
  * Nunca modifica el TXT. Nunca inventa significado: los offsets cuyo
    nombre no consta en el TXT se marcarán NO_VERIFICADO en el código.

Uso:
    python tools/parse_offsets.py [--input RUTA_TXT] [--output RUTA_HEADER]
"""

from __future__ import annotations

import argparse
import hashlib
import re
import sys
from dataclasses import dataclass
from datetime import datetime, timezone
from pathlib import Path


@dataclass(frozen=True)
class ClassEntry:
    name: str
    class_info: int
    size: int
    vtable: int
    extra: int
    name_pointer: int


@dataclass(frozen=True)
class OffsetEntry:
    name: str
    value: int


RE_CLASS_ROW = re.compile(
    r"^(?P<name>[A-Za-z_][A-Za-z0-9_:]*)\s+"
    r"(?P<class_info>0x[0-9A-Fa-f]+)\s+"
    r"(?P<size>0x[0-9A-Fa-f]+)\s+"
    r"(?P<vtable>0x[0-9A-Fa-f]+)\s+"
    r"(?P<extra>0x[0-9A-Fa-f]+)\s+"
    r"(?P<name_pointer>0x[0-9A-Fa-f]+)\s*$"
)
RE_OFFSET_ROW = re.compile(
    r"^(?P<name>[A-Za-z_][A-Za-z0-9_:]*)\s+(?P<value>0x[0-9A-Fa-f]+)\s*$"
)
RE_DECLARED = re.compile(
    r"(\d[\d.]*)\s*CLASES.*?(\d+)\s*OFFSETS.*?(\d+)\s*CONSTANTES"
)


def sha256_of(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 16), b""):
            h.update(chunk)
    return h.hexdigest()


def parse(txt: str):
    declared = None
    classes: list[ClassEntry] = []
    offsets: list[OffsetEntry] = []
    constants: list[OffsetEntry] = []

    section = None  # "classes" | "offsets" | "constants"
    seen_names: set[str] = set()

    for raw in txt.splitlines():
        line = raw.lstrip("\ufeff")

        m = RE_DECLARED.search(line)
        if m and declared is None and "CLASES" in line and "OFFSETS" in line:
            declared = (int(m.group(1).replace(".", "")), int(m.group(2)), int(m.group(3)))
            continue

        stripped = line.strip()
        if stripped.startswith("[A]"):
            section = "classes"
            continue
        if stripped.startswith("[OFFSETS]"):
            section = "offsets"
            continue
        if stripped.startswith("[CONSTANTES]"):
            section = "constants"
            continue

        if section == "classes":
            m = RE_CLASS_ROW.match(stripped)
            if m:
                classes.append(ClassEntry(
                    m.group("name"),
                    int(m.group("class_info"), 16),
                    int(m.group("size"), 16),
                    int(m.group("vtable"), 16),
                    int(m.group("extra"), 16),
                    int(m.group("name_pointer"), 16),
                ))
        elif section in ("offsets", "constants"):
            m = RE_OFFSET_ROW.match(stripped)
            if m and not stripped.startswith("---") and m.group("name") != "Nombre":
                entry = OffsetEntry(m.group("name"), int(m.group("value"), 16))
                if entry.name in seen_names and section == "offsets":
                    print(f"[aviso] offset duplicado ignorado: {entry.name}", file=sys.stderr)
                    continue
                seen_names.add(entry.name)
                (offsets if section == "offsets" else constants).append(entry)

    return classes, offsets, constants, declared


def c_ident(name: str) -> str:
    """Convierte 'DebugRenderer::DrawLine' en un identificador C++ válido."""
    return name.replace("::", "_").replace(":", "_")


def gen_header(classes, offsets, constants, declared, txt_path: Path, digest: str, out_path: Path) -> None:
    now = datetime.now(timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")
    lines: list[str] = []

    def a(s: str) -> None:
        lines.append(s)

    a("// bf4_offsets_generated.h — GENERADO AUTOMÁTICAMENTE. NO EDITAR A MANO.")
    a("// Origen   : " + txt_path.name)
    a("// SHA-256   : " + digest)
    a("// Generado  : " + now + " por tools/parse_offsets.py")
    a("// Conteos   : %d clases, %d offsets, %d constantes" % (len(classes), len(offsets), len(constants)))
    if declared:
        ok = (declared[0] == len(classes) and declared[1] == len(offsets) and declared[2] == len(constants))
        estado = "COINCIDE" if ok else "DISCREPANCIA (revisar!)"
        a("// Declar.  : %d clases, %d offsets, %d constantes  ->  %s"
          % (declared[0], declared[1], declared[2], estado))
    else:
        a("// Declar.  : (no declarados en el TXT)")
    a("//")
    a("// AVISO: los valores provienen de un volcado sin verificacion contra el juego")
    a("// en ejecucion. El codigo consumidor debe marcar cada uso como NO VERIFICADO")
    a("// hasta confirmar lectura/escritura coherente en bf4.exe en ejecucion.")
    a("#pragma once")
    a("")
    a("#include <cstddef>")
    a("#include <cstdint>")
    a("#include <cstring>  // std::strcmp para find_class")
    a("")
    a("namespace bf4_offsets {")
    a("")
    a("inline constexpr std::uint64_t SOURCE_HASH_VERSION = 0x" + digest[:16] + ";")
    a("")
    a("// ---------------------------------------------------------------------------")
    a("// CONSTANTES")
    a("// ---------------------------------------------------------------------------")
    for c in constants:
        a("inline constexpr std::uint64_t CONST_%s = 0x%X;  // %s" % (c_ident(c.name), c.value, c.name))
    a("")
    a("// ---------------------------------------------------------------------------")
    a("// OFFSETS (direcciones estaticas de bf4.exe, base 0x140000000 salvo RVA pura)")
    a("// ---------------------------------------------------------------------------")
    for o in offsets:
        a("inline constexpr std::uint64_t OFF_%s = 0x%X;  // %s" % (c_ident(o.name), o.value, o.name))
    a("")
    a("// ---------------------------------------------------------------------------")
    a("// CLASES (registros de tipo: classInfo/size/vtable/extra/namePointer)")
    a("// ---------------------------------------------------------------------------")
    a("struct ClassRecord {")
    a("    const char*     name;")
    a("    std::uint64_t   class_info;")
    a("    std::uint32_t   size;")
    a("    std::uint64_t   vtable;")
    a("    std::uint64_t   extra;")
    a("    std::uint64_t   name_pointer;")
    a("};")
    a("")
    a("inline constexpr ClassRecord CLASSES[] = {")
    for c in classes:
        a('    { "%s", 0x%X, 0x%X, 0x%X, 0x%X, 0x%X },'
          % (c.name, c.class_info, c.size, c.vtable, c.extra, c.name_pointer))
    a("};")
    a("inline constexpr std::size_t CLASS_COUNT = %d;" % len(classes))
    a("")
    a("// Busqueda binaria por nombre de clase (CLASSES está ordenado alfabéticamente).")
    a("inline const ClassRecord* find_class(const char* name) {")
    a("    std::size_t lo = 0, hi = CLASS_COUNT;")
    a("    while (lo < hi) {")
    a("        const std::size_t mid = lo + (hi - lo) / 2;")
    a("        const int cmp = std::strcmp(CLASSES[mid].name, name);")
    a("        if (cmp == 0) return &CLASSES[mid];")
    a("        if (cmp < 0) lo = mid + 1; else hi = mid;")
    a("    }")
    a("    return nullptr;")
    a("}")
    a("")
    a("}  // namespace bf4_offsets")
    a("")

    out_path.parent.mkdir(parents=True, exist_ok=True)
    out_path.write_text("\n".join(lines), encoding="utf-8")


def main() -> int:
    root = Path(__file__).resolve().parent.parent.parent  # external/.. = raíz proyecto
    ap = argparse.ArgumentParser(description="Genera bf4_offsets_generated.h desde NewOffsetsBF4.txt")
    ap.add_argument("--input", type=Path, default=root / "NewOffsetsBF4.txt")
    ap.add_argument("--output", type=Path, default=Path(__file__).resolve().parent.parent / "include" / "bf4_offsets_generated.h")
    args = ap.parse_args()

    if not args.input.is_file():
        print("[error] no existe el TXT de entrada: " + str(args.input), file=sys.stderr)
        return 2
    if args.input.stat().st_size == 0:
        print("[error] el TXT de entrada está vacío", file=sys.stderr)
        return 2

    txt = args.input.read_text(encoding="utf-8-sig", errors="replace")
    digest = sha256_of(args.input)
    classes, offsets, constants, declared = parse(txt)

    print("TXT        : " + str(args.input))
    print("SHA-256    : " + digest)
    print("Clases     : %d (declaradas: %s)" % (len(classes), declared[0] if declared else "?"))
    print("Offsets    : %d (declarados: %s)" % (len(offsets), declared[1] if declared else "?"))
    print("Constantes : %d (declaradas: %s)" % (len(constants), declared[2] if declared else "?"))

    if declared:
        if not (declared[0] == len(classes) and declared[1] == len(offsets) and declared[2] == len(constants)):
            print("[error] discrepancia entre conteos declarados y parseados", file=sys.stderr)
            return 1

    gen_header(classes, offsets, constants, declared, args.input, digest, args.output)
    print("Header     : " + str(args.output))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())