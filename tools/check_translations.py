#!/usr/bin/env python3
# Deathcore Studio · puerta de traducciones.
#
#   py tools/check_translations.py           comprueba y falla si faltan cadenas
#   py tools/check_translations.py --info    solo informa
#   py tools/check_translations.py --update  regenera los .ts en su sitio
#
# POR QUÉ NO ES UN "git diff --exit-code". El CI comparaba el .ts byte a byte
# contra el que hay en el repositorio. Eso ata la puerta a la VERSIÓN de lupdate
# que use cada máquina: el Windows tiene Qt 6.10.3 y el Mac 6.11.2, así que un
# .ts regenerado en uno nunca coincidía con el del otro, y la puerta acababa
# midiendo el lupdate y no las traducciones. Aquí se compara lo que importa:
# el conjunto de CADENAS que la interfaz usa hoy contra el que está en el
# catálogo.
#
#   - falta una cadena en el catálogo  -> FALLA (la interfaz la mostraría en el
#     idioma de origen)
#   - sobra una cadena (obsoleta)      -> avisa, no falla (es limpieza)
#   - cadena sin traducir              -> informa (hay que traducirla)
#
# Sin dependencias: sólo la biblioteca estándar.

import argparse
import os
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = os.path.join(ROOT, "app", "studio")
TR = os.path.join(SRC, "translations")
CATALOGS = ["deathcore_es.ts", "deathcore_en.ts"]

try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
except AttributeError:
    pass


def find_lupdate():
    """El lupdate de esta máquina: el del Qt con el que se compila."""
    exe = "lupdate.exe" if os.name == "nt" else "lupdate"
    candidatas = []
    if os.environ.get("LUPDATE"):
        candidatas.append(os.environ["LUPDATE"])
    pref = os.environ.get("CMAKE_PREFIX_PATH")
    if pref:
        for p in pref.split(os.pathsep):
            candidatas.append(os.path.join(p, "bin", exe))
    en_path = shutil.which(exe)
    if en_path:
        candidatas.append(en_path)
    # Rutas habituales: Windows (C:\Qt\*) y macOS (brew, aqt).
    for base in ("C:/Qt", os.path.expanduser("~/Qt"),
                 "/opt/homebrew/opt/qt", "/usr/local/opt/qt"):
        if not os.path.isdir(base):
            continue
        for root, dirs, files in os.walk(base):
            if exe in files:
                candidatas.append(os.path.join(root, exe))
            # No bajar hasta el fondo: con dos niveles basta.
            dirs[:] = [d for d in dirs if not d.startswith(".")]

    for c in candidatas:
        if c and os.path.isfile(c) and os.access(c, os.X_OK):
            return c
    return None


def fuentes(path):
    """Conjunto de cadenas <source> de un catálogo .ts."""
    if not os.path.isfile(path):
        return set()
    try:
        raiz = ET.parse(path).getroot()
    except ET.ParseError as e:
        raise SystemExit("catálogo ilegible: %s (%s)" % (path, e))
    out = set()
    for msg in raiz.iter("message"):
        s = msg.find("source")
        if s is not None and s.text:
            out.add(s.text)
    return out


def sin_traducir(path):
    """Cadenas del catálogo con traducción vacía."""
    raiz = ET.parse(path).getroot()
    out = []
    for msg in raiz.iter("message"):
        s = msg.find("source")
        t = msg.find("translation")
        if s is None or not s.text:
            continue
        texto = (t.text or "").strip() if t is not None else ""
        if not texto:
            out.append(s.text)
    return out


def lupdate_en_temporal(lupdate, destino):
    """Ejecuta lupdate sobre una COPIA de los catálogos y devuelve esa copia.

    Nunca escribe en el repositorio: el paso de comprobación no debe tocar
    los .ts (si los modificara, la comparación dejaría de tener sentido)."""
    for c in CATALOGS:
        origen = os.path.join(TR, c)
        if os.path.isfile(origen):
            shutil.copy2(origen, os.path.join(destino, c))
        else:
            ET.ElementTree(ET.Element("TS", {"version": "2.1"})).write(
                os.path.join(destino, c), encoding="utf-8", xml_declaration=True)
    cmd = [lupdate, "-locations", "relative", "-no-obsolete", SRC,
           "-ts"] + [os.path.join(destino, c) for c in CATALOGS]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
    return p.returncode, (p.stdout or "") + (p.stderr or "")


def main():
    ap = argparse.ArgumentParser(description="Puerta de traducciones.")
    ap.add_argument("--info", action="store_true", help="sólo informar")
    ap.add_argument("--update", action="store_true", help="regenerar los .ts")
    ap.add_argument("--ver-todas", action="store_true",
                    help="listar las cadenas sin traducir")
    args = ap.parse_args()

    lupdate = find_lupdate()
    if not lupdate:
        print("No se encontró lupdate: instala Qt (LinguistTools) o define LUPDATE.",
              file=sys.stderr)
        return 2
    print("lupdate: %s" % lupdate)

    if args.update:
        cmd = [lupdate, "-locations", "relative", "-no-obsolete", SRC,
               "-ts"] + [os.path.join(TR, c) for c in CATALOGS]
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        print((p.stdout or "") + (p.stderr or ""))
        return p.returncode

    with tempfile.TemporaryDirectory() as tmp:
        rc, salida = lupdate_en_temporal(lupdate, tmp)
        if rc != 0:
            print(salida, file=sys.stderr)
            print("lupdate falló (%d): no se puede comprobar." % rc, file=sys.stderr)
            return 2

        faltan = 0
        for c in CATALOGS:
            en_repo = fuentes(os.path.join(TR, c))
            en_actual = fuentes(os.path.join(tmp, c))
            ausentes = sorted(en_actual - en_repo)
            obsoletas = sorted(en_repo - en_actual)
            sin_tr = sin_traducir(os.path.join(TR, c))
            print("%-18s catálogo: %4d cadenas · %4d sin traducir"
                  % (c, len(en_repo), len(sin_tr)))
            if ausentes:
                faltan += len(ausentes)
                print("   ✗ FALTAN %d cadenas en el catálogo:" % len(ausentes))
                for a in ausentes[:40]:
                    print("       %s" % a.replace("\n", " / "))
                if len(ausentes) > 40:
                    print("       … y %d más" % (len(ausentes) - 40))
            if obsoletas:
                print("   · %d cadenas obsoletas (se limpian al regenerar)" % len(obsoletas))
            if args.ver_todas and sin_tr:
                print("   · cadenas sin traducir:")
                for s in sin_tr:
                    print("       %s" % s.replace("\n", " / "))

    if faltan:
        print("FALLO: faltan %d cadenas. Corré 'cmake --build build --target "
              "update_translations' y commiteá los .ts." % faltan, file=sys.stderr)
        return 1
    print("OK: los catálogos cubren todas las cadenas de la interfaz.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
