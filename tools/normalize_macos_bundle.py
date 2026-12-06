#!/usr/bin/env python3
"""Normaliza un .app de macOS para que sea autónomo (sin Homebrew).

La usa tools/package_macos.sh, ANTES de firmar: install_name_tool invalida
la firma, así que esto tiene que ir antes del codesign.

Tres cosas, y las tres importan:

1. El ID de instalación de cada framework pasa a @rpath. macdeployqt reescribe
   las REFERENCIAS pero deja el id en la ruta de Homebrew; con los dos lados
   distintos, dyld no los reconoce como la misma biblioteca (doble carga) y en
   un Mac sin Homebrew el id absoluto sencillamente no existe.
2. Toda referencia a un framework DEL PAQUETE pasa a @rpath, para que coincida
   con el id. Cambiar sólo el id CREARÍA la doble carga. Los frameworks del
   SISTEMA (AppKit, Foundation…) se dejan como están: si se tocan, el proceso
   no arranca.
3. Cada binario recibe un RPATH que exista DENTRO del paquete. Los plugins
   arrastran el RPATH de Homebrew (@loader_path/../../../../../../lib), que
   dentro del .app no lleva a ninguna parte. Los del sistema (el runtime de
   Swift, en /usr/lib/swift) se respetan.

Uso:  python3 tools/normalize_macos_bundle.py "ruta/Deathcore Studio.app"
"""
import os
import re
import subprocess
import sys

APP = os.path.abspath(sys.argv[1])
FRAMEWORKS = os.path.join(APP, "Contents", "Frameworks")
SYSTEM_RPATHS = ("/usr/lib/swift", "/System/")


def run(*args):
    subprocess.run(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def is_macho(path):
    try:
        with open(path, "rb") as f:
            head = f.read(4)
    except OSError:
        return False
    return head in (b"\xcf\xfa\xed\xfe", b"\xce\xfa\xed\xfe", b"\xca\xfe\xba\xbe")


def macho_files():
    out = []
    for root, _dirs, files in os.walk(APP):
        for name in files:
            p = os.path.join(root, name)
            if name.endswith(".dylib") or is_macho(p):
                out.append(p)
    return out


def deps_of(path):
    try:
        out = subprocess.run(["otool", "-L", path], capture_output=True, text=True).stdout
    except OSError:
        return []
    res = []
    for line in out.splitlines()[1:]:
        line = line.strip()
        if line:
            res.append(line.split()[0])
    return res


def id_of(path):
    try:
        out = subprocess.run(["otool", "-D", path], capture_output=True, text=True).stdout
    except OSError:
        return None
    lines = [l.strip() for l in out.splitlines()[1:] if l.strip()]
    return lines[0] if lines else None


def rpaths_of(path):
    try:
        out = subprocess.run(["otool", "-l", path], capture_output=True, text=True).stdout
    except OSError:
        return []
    found = []
    lines = out.splitlines()
    for i, line in enumerate(lines):
        if "cmd LC_RPATH" in line:
            for j in range(i + 1, min(i + 4, len(lines))):
                m = re.search(r"path (.*) \(offset \d+\)", lines[j])
                if m:
                    found.append(m.group(1).strip())
                    break
    return found


def main():
    machos = macho_files()

    # ── 1. el id de cada framework ───────────────────────────────────────────
    bundled = set()
    if os.path.isdir(FRAMEWORKS):
        for name in sorted(os.listdir(FRAMEWORKS)):
            if not name.endswith(".framework"):
                continue
            base = name[: -len(".framework")]
            main_bin = os.path.join(FRAMEWORKS, name, "Versions", "A", base)
            if not os.path.isfile(main_bin):
                continue
            bundled.add(base)
            want = "@rpath/%s.framework/Versions/A/%s" % (base, base)
            if id_of(main_bin) != want:
                run("install_name_tool", "-id", want, main_bin)

    # ── 2. toda referencia a un framework del paquete ────────────────────────
    for p in machos:
        for dep in deps_of(p):
            m = re.search(r"([^/\s]*\.framework)/Versions/([A-Z])/([^/\s]+)$", dep)
            if not m:
                continue
            fwbase, ver, leaf = m.groups()
            base = fwbase[: -len(".framework")]
            if base not in bundled or not leaf.startswith(base):
                continue
            want = "@rpath/%s/Versions/%s/%s" % (fwbase, ver, leaf)
            if dep != want:
                run("install_name_tool", "-change", dep, want, p)

    # ── 3. los RPATH ─────────────────────────────────────────────────────────
    for p in machos:
        for rp in rpaths_of(p):
            if rp.startswith(SYSTEM_RPATHS):
                continue
            run("install_name_tool", "-delete_rpath", rp, p)
        if not os.path.isdir(FRAMEWORKS):
            continue
        rel = os.path.relpath(FRAMEWORKS, os.path.dirname(p)).replace(os.sep, "/")
        cands = ["@loader_path/" + rel]
        if not cands[0].startswith("@loader_path/.."):
            cands.append("@loader_path/..")
        for c in cands:
            run("install_name_tool", "-add_rpath", c, p)

    print("      normalizados %d binarios (ids y RPATH en @rpath/…)" % len(machos))


if __name__ == "__main__":
    main()
