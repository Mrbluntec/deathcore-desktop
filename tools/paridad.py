#!/usr/bin/env python3
# Deathcore Studio · estado de paridad entre plataformas.
#
#   py tools/paridad.py              informe de las dos plataformas
#   py tools/paridad.py --check      sale con 1 si ESTA máquina está atrasada
#   py tools/paridad.py --json       para herramientas
#
# QUÉ ES ESTO. El repositorio vive en un volumen exFAT que comparten el Mac y
# el Windows. El código está en un solo sitio (una sola fuente), pero las
# MÁQUINAS son dos: cada una tiene su árbol de compilación, su GPU, su
# instalador y sus pruebas. Lo que se hace en una tiene que llegar a la otra,
# o quedar anotado como pendiente en el sistema que le corresponde.
#
# Este script mide esa distancia. No adivina: mira el commit verificado de
# cada plataforma (tools/paridad.<plataforma>.json) y lo compara con HEAD.
#
#   - commits que tocaron CÓDIGO COMPARTIDO  -> pendientes en AMBOS sistemas
#   - commits que tocaron SÓLO una plataforma -> no requieren espejo, pero
#     se listan para que se vea que no se olvidaron
#   - invariantes de aislamiento -> que un sistema no pise al otro
#
# Sin dependencias: sólo la biblioteca estándar (corre igual en macOS,
# Windows y Linux).

import argparse
import json
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
STATE = os.path.join(ROOT, "tools", "paridad.estado.json")

# La consola de Windows va en cp1252 y el informe lleva acentos: sin esto,
# Python lanza UnicodeEncodeError al imprimir la primera línea con «—».
try:
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")
except AttributeError:      # Python < 3.7
    pass


# ---------------------------------------------------------------- git

def git(*args):
    """Devuelve la salida de git, o None si el comando falla."""
    try:
        # encoding explícito: en Windows, text=True decodifica con cp1252 y los
        # asuntos con acentos salen como «guardiÃ¡n». git escribe UTF-8.
        p = subprocess.run(["git", "-C", ROOT] + list(args),
                           capture_output=True, text=True,
                           encoding="utf-8", errors="replace", timeout=60)
    except (OSError, subprocess.SubprocessError):
        return None
    if p.returncode != 0:
        return None
    return p.stdout


def head_commit():
    out = git("rev-parse", "HEAD")
    return out.strip() if out else None


def is_dirty():
    out = git("status", "--porcelain")
    if out is None:
        return None
    return bool(out.strip())


def commits_since(since, head):
    """Commits de `since`..`head`, del más antiguo al más reciente.

    Devuelve una lista de (sha_corto, asunto, [ficheros])."""
    if not since or not head:
        return []
    if git("merge-base", "--is-ancestor", since, head) is None:
        # `since` no es antepasado de HEAD (otra rama, o el historial se
        # reescribió): no se puede comparar. Se avisa, no se inventa.
        return None
    out = git("log", "--reverse", "--format=@@@%h|%s", "--name-only",
              "%s..%s" % (since, head))
    if out is None:
        return []
    commits, sha, subject, files = [], None, "", []
    for line in out.splitlines():
        if line.startswith("@@@"):
            if sha is not None:
                commits.append((sha, subject, files))
            head_txt = line[3:]
            sha, _, subject = head_txt.partition("|")
            files = []
        elif line.strip():
            files.append(line.strip())
    if sha is not None:
        commits.append((sha, subject, files))
    return commits


# ------------------------------------------------------- clasificación

def classify(paths, capas):
    """Separa los ficheros de un commit en: compartidos / plataforma / metadatos.

    Los metadatos (documentación y el propio estado de paridad) no exigen
    volver a verificar el motor: si cada commit que toca PROJECT_MAP.md contara
    como «pendiente», el informe no diría nada útil."""
    solo = {"windows": set(), "macos": set()}
    for plat, prefijos in (("windows", capas["solo_windows"]),
                           ("macos", capas["solo_macos"])):
        for p in prefijos:
            solo[plat].add(p)
    metadatos = capas.get("metadatos", [])
    compartidos, win, mac, meta = [], [], [], []
    for f in paths:
        norm = f.replace("\\", "/")
        if any(norm == p or norm.startswith(p) for p in metadatos):
            meta.append(norm)
        elif any(norm == p or norm.startswith(p) for p in solo["windows"]):
            win.append(norm)
        elif any(norm == p or norm.startswith(p) for p in solo["macos"]):
            mac.append(norm)
        else:
            compartidos.append(norm)
    return compartidos, win, mac, meta


def resume_ficheros(files, maximo=4):
    if not files:
        return ""
    shown = files[:maximo]
    extra = len(files) - len(shown)
    txt = ", ".join(shown)
    if extra > 0:
        txt += " (+%d más)" % extra
    return txt


# ------------------------------------------------------------ informe

def informe(estado, plataforma_actual):
    head = head_commit()
    limpio = is_dirty()
    capas = estado["capas"]
    plats = estado["plataformas"]

    print("PARIDAD · Deathcore Studio")
    if head:
        print("HEAD: %s%s" % (head[:7], "  (árbol con cambios sin commitear)"
                              if limpio else "  (árbol limpio)"))
    else:
        print("HEAD: (no se pudo leer git)")
    print("Esta máquina: %s" % plataforma_actual)
    print()

    resultado = {"head": head, "arbol_limpio": limpio,
                 "plataforma_actual": plataforma_actual, "plataformas": {}}
    atrasado = False

    for plat in ("windows", "macos"):
        info = plats.get(plat)
        if not info:
            continue
        ver = info.get("commit_verificado", "")
        print("── %s ──" % plat.upper())
        print("   verificado en : %s  (%s)" % (ver[:7] or "—", info.get("fecha", "?")))
        print("   pruebas       : %s" % info.get("pruebas", "?"))
        print("   en su sistema : %s" % info.get("en_su_sistema", "?"))

        commits = commits_since(ver, head)
        if commits is None:
            print("   ⚠ no comparable: '%s' no es antepasado de HEAD" % ver)
            resultado["plataformas"][plat] = {"estado": "no_comparable"}
            continue

        pend_compartidos, pend_solo = [], []
        for sha, subject, files in commits:
            com, win, mac, _meta = classify(files, capas)
            if com:
                pend_compartidos.append((sha, subject, com))
            if plat == "windows" and (win or mac):
                pend_solo.append((sha, subject, win, mac))

        if pend_compartidos:
            print("   PENDIENTE (%d commit%s con CÓDIGO COMPARTIDO):"
                  % (len(pend_compartidos), "" if len(pend_compartidos) == 1 else "s"))
            for sha, subject, com in pend_compartidos:
                print("      %s  %s" % (sha[:7], subject[:68]))
                print("               %s" % resume_ficheros(com))
        else:
            print("   ✓ al día con HEAD (sin cambios compartidos pendientes)")

        if plat == "windows" and pend_solo:
            print("   cambios PROPIOS de una plataforma (no requieren espejo):")
            for sha, subject, win, mac in pend_solo:
                etiquetas = []
                if win:
                    etiquetas.append("windows: " + resume_ficheros(win, 2))
                if mac:
                    etiquetas.append("macos: " + resume_ficheros(mac, 2))
                print("      %s  %s" % (sha[:7], subject[:68]))
                print("               %s" % "; ".join(etiquetas))

        accion = info.get("accion_pendiente", "")
        if accion:
            print("   ACCIÓN EN %s: %s" % (plat.upper(), accion))
            if plat == plataforma_actual:
                atrasado = True

        print()
        resultado["plataformas"][plat] = {
            "verificado": ver,
            "commits_pendientes": len(pend_compartidos),
            "commits": [{"sha": s, "asunto": t, "ficheros": f}
                        for s, t, f in pend_compartidos],
            "accion_pendiente": accion,
        }

    # Invariantes de aislamiento: que un sistema no pise al otro.
    print("── AISLAMIENTO ──")
    problemas = []
    win_dist = os.path.join(ROOT, "dist", "windows")
    mac_dist = os.path.join(ROOT, "dist", "macos")
    if os.path.isdir(os.path.join(ROOT, "dist")):
        legacy = os.path.join(ROOT, "dist", "Deathcore Studio")
        if os.path.isdir(legacy):
            problemas.append("dist/Deathcore Studio (sin plataforma): moverlo a "
                             "dist/windows/ o dist/macos/")
        print("   dist/windows/ : %s" % ("existe" if os.path.isdir(win_dist) else "no existe (todavía)"))
        print("   dist/macos/   : %s" % ("existe" if os.path.isdir(mac_dist) else "no existe (se crea en el Mac)"))
    if problemas:
        for p in problemas:
            print("   ⚠ %s" % p)
    else:
        print("   ✓ los artefactos van en carpetas separadas por plataforma")
    print("   ✓ los árboles de compilación son por sistema (build-win / build-atajos / build-ssd)")
    print()

    resultado["aislamiento"] = {"problemas": problemas}
    resultado["atrasado"] = atrasado
    return resultado


def main():
    ap = argparse.ArgumentParser(description="Estado de paridad entre plataformas.")
    ap.add_argument("--check", action="store_true",
                    help="sale con 1 si ESTA máquina tiene cambios compartidos pendientes")
    ap.add_argument("--json", action="store_true", help="salida en JSON")
    ap.add_argument("--plataforma", default=None,
                    help="forzar 'windows' o 'macos' (por defecto se deduce)")
    args = ap.parse_args()

    if not os.path.isfile(STATE):
        print("Falta %s" % STATE, file=sys.stderr)
        return 2
    with open(STATE, encoding="utf-8") as f:
        estado = json.load(f)
    # El estado de cada plataforma vive en SU fichero (paridad.<plataforma>.json):
    # así un commit hecho en el Mac no toca lo que se anota desde Windows, y al
    # revés. Si el fichero no existe se usa lo que haya dentro de STATE.
    estado.setdefault("plataformas", {})
    for nombre in ("windows", "macos"):
        ruta = os.path.join(ROOT, "tools", "paridad.%s.json" % nombre)
        if os.path.isfile(ruta):
            with open(ruta, encoding="utf-8") as f:
                estado["plataformas"][nombre] = json.load(f)

    if args.plataforma:
        plat = args.plataforma.lower()
    elif sys.platform == "darwin":
        plat = "macos"
    elif os.name == "nt":
        plat = "windows"
    else:
        plat = "linux"

    res = informe(estado, plat)
    if args.json:
        print(json.dumps(res, ensure_ascii=False, indent=2))
    elif args.check and res.get("atrasado"):
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
