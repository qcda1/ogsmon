#!/usr/bin/env python3
"""Efface les valeurs écrêtées (±32767) des fichiers d'historique de la carte SD.

Usage : python3 nettoyer_sd.py /Volumes/CARTE_SD/H
Chaque valeur -32767 ou 32767 devient « pas de donnée » (-32768). Les fichiers sont
modifiés sur place ; faire une copie du dossier H avant, par prudence.
"""
import struct
import sys
from pathlib import Path

HEADER = 128


def nettoyer(path: Path) -> int:
    data = bytearray(path.read_bytes())
    if data[:4] != b"OGS1":
        return 0
    n = data[4]
    rec = 4 + 2 * n
    changes = 0
    for off in range(HEADER, len(data) - rec + 1, rec):
        for i in range(n):
            p = off + 4 + 2 * i
            (v,) = struct.unpack_from("<h", data, p)
            if v in (-32767, 32767):
                struct.pack_into("<h", data, p, -32768)
                changes += 1
    if changes:
        path.write_bytes(bytes(data))
    return changes


if __name__ == "__main__":
    dossier = Path(sys.argv[1] if len(sys.argv) > 1 else ".")
    total = 0
    for f in sorted(dossier.glob("*.BIN")):
        c = nettoyer(f)
        if c:
            print(f"{f.name} : {c} valeur(s) effacée(s)")
        total += c
    print(f"Terminé : {total} valeur(s) effacée(s).")
