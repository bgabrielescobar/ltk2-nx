#!/usr/bin/env python3
"""Inspecciona funciones calientes en los archivos recomp_*.c generados por gc-recomp.

Uso:
    python inspect_hot_funcs.py <carpeta_game_recomp> <addr1> [addr2 ...]
Ejemplo:
    python inspect_hot_funcs.py ../lostkingdoms2-switch/private/full-runtime/game 8014A978 80046E00
"""
import argparse
import os
import re
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("game_dir", type=Path, help="Directorio con recomp_*.c")
    parser.add_argument("addrs", nargs="+", help="Direcciones hex (ej. 8014A978 o f_8014A978)")
    args = parser.parse_args()

    targets = [a if a.startswith("f_") else f"f_{a.upper()}" for a in args.addrs]
    files = sorted(args.game_dir.glob("recomp_*.c"))
    if not files:
        print(f"No se encontraron recomp_*.c en {args.game_dir}")
        return 1

    for path in files:
        txt = path.read_text(encoding="utf-8", errors="replace")
        for t in targets:
            m = re.search(r"void " + re.escape(t) + r"\b.*?^\}", txt, re.M | re.S)
            if m:
                body = m.group(0)
                lines = body.splitlines()
                calls = sorted(set(re.findall(r"\b(f_[0-9A-F]+|gc_[a-z0-9_]+|hle_[A-Za-z0-9_]+)\(", body)))
                print(f"{t}: {len(lines)} lineas en {os.path.basename(path)} | calls={calls[:16]}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
