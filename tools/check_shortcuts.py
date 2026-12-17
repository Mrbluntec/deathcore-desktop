#!/usr/bin/env python3
"""El registro de atajos y los `Shortcut {}` del QML no pueden separarse.

El editor tenía 77 atajos con la secuencia escrita a mano en cuatro ficheros
de la interfaz y, al lado, un diálogo con una lista de atajos ALSO escrita a
mano —que además mentía—: nadie podía buscar un atajo ni cambiarlo.

Ahora hay una sola fuente de verdad (app/studio/ShortcutRegistry.qml) y los
`Shortcut {}` piden ahí su secuencia. Este script lo vigila:

  · ningún `Shortcut {}` puede escribir una secuencia a mano;
  · todo atajo enlazado tiene que existir en el registro;
  · todo atajo del registro tiene que estar enlazado en el QML (si no, el
    diálogo ofrecería un atajo que el teclado no tiene).

Uso:  python3 tools/check_shortcuts.py [RAÍZ]
Salida: 0 si todo bien, 1 si el registro y la interfaz se separaron.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

REGISTRY = "app/studio/ShortcutRegistry.qml"
DIALOG = "app/studio/ShortcutsDialog.qml"
# Los ficheros con `Shortcut {}`: los cuatro que usan el registro.
QML_FILES = [
    "app/studio/Main.qml",
    "app/studio/LayerTimeline.qml",
    "app/studio/TimelinePanel.qml",
    "app/studio/LogWindow.qml",
]

# Una entrada del registro. Las secuencias se leen como lista de cadenas: una
# tecla puede ser «]» o «[» y el corchete no puede cerrar la lista.
ENTRY = re.compile(
    r'\{\s*id:\s*"(?P<id>[^"]+)"\s*,\s*'
    r'scope:\s*"(?P<scope>[^"]+)"\s*,\s*'
    r'description:\s*qsTr\("(?P<desc>[^"]*)"\)\s*,\s*'
    r'defaultSequences:\s*\[(?P<seqs>(?:"[^"]*"\s*,?\s*)*)\]\s*\}'
)

# El enlace de un `Shortcut {}` con el registro.
BOUND = re.compile(r'ShortcutRegistry\.sequences\(\s*"(?P<id>[^"]+)"\s*\)')

# Una secuencia escrita a mano (un literal, no el registro).
LITERAL = re.compile(r'(?<![\w.])sequences?\s*:\s*(?:"[^"]*"|\[[^\]]*\])')

# Los ámbitos que el registro conoce: si sale uno nuevo, el diálogo tiene que
# saber qué grupo es.
SCOPES = {"general", "linea", "capas", "log"}

# Los atajos de la línea de tiempo que TOCAN el proyecto (recortar, dividir,
# área de trabajo). Sólo pueden dispararse con la vista de pistas a la vista y
# sin que se esté escribiendo: si no, «Ctrl+Shift+I» limpiaba el área de
# trabajo en silencio mientras la persona escribía en el Inspector.
GUARDED = {
    "timeline.trimIn", "timeline.trimOut", "timeline.split",
    "timeline.workMarkIn", "timeline.workMarkOut",
    "timeline.workMoveIn", "timeline.workMoveOut",
    "timeline.workClearIn", "timeline.workClearOut",
}

# Modificadores y teclas que QKeySequence entiende.
MODIFIERS = {"Ctrl", "Alt", "Shift", "Meta"}
KEYS = {
    "Space", "Tab", "Backspace", "Return", "Enter", "Insert", "Delete",
    "Home", "End", "Left", "Right", "Up", "Down", "PgUp", "PgDown",
    "Escape", "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10",
    "F11", "F12",
}


def block_end(text: str, start: int) -> int:
    """Fin de un bloque `Shortcut {…}`: cuenta llaves fuera de comillas."""
    depth, j, in_str = 0, start, False
    while j < len(text):
        c = text[j]
        if in_str:
            if c == "\\":
                j += 2
                continue
            if c == '"':
                in_str = False
        elif c == '"':
            in_str = True
        elif c == "{":
            depth += 1
        elif c == "}":
            depth -= 1
            if depth == 0:
                return j
        j += 1
    raise ValueError("bloque sin cerrar")


def check_sequence(seq: str) -> str | None:
    """Devuelve el motivo por el que una secuencia no vale, o None."""
    if not seq:
        return "vacía"
    # Los modificadores van delante; el resto es la tecla («Ctrl++» es la tecla
    # «+» con Ctrl, no un modificador vacío).
    m = re.fullmatch(r'(?:(Ctrl|Alt|Shift|Meta)\+)*(?P<key>.+)', seq)
    if not m:
        return "no se entiende"
    key = m.group("key")
    if not key:
        return "termina en «+»"
    if len(key) == 1 and key.isalnum():
        return None
    if key in KEYS:
        return None
    if re.fullmatch(r"[^\s]{1,2}", key):
        return None
    return f"tecla desconocida «{key}»"


def main() -> int:
    root = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT
    problems: list[str] = []

    reg_path = root / REGISTRY
    if not reg_path.is_file():
        print(f"x no está el registro {REGISTRY}")
        return 1
    reg_text = reg_path.read_text(encoding="utf-8")

    # ── El registro ────────────────────────────────────────────────────────
    entries: dict[str, dict] = {}
    for m in ENTRY.finditer(reg_text):
        sid = m.group("id")
        if sid in entries:
            problems.append(f"el registro repite el id «{sid}»")
        seqs = re.findall(r'"([^"]*)"', m.group("seqs"))
        entries[sid] = {
            "scope": m.group("scope"),
            "desc": m.group("desc"),
            "seqs": seqs,
        }
    if not entries:
        problems.append(f"{REGISTRY} no tiene entradas (¿cambió el formato?)")
    for sid, e in entries.items():
        if e["scope"] not in SCOPES:
            problems.append(f"el atajo «{sid}» tiene un ámbito desconocido «{e['scope']}»")
        if not e["desc"].strip():
            problems.append(f"el atajo «{sid}» no tiene descripción")
        if not e["seqs"]:
            problems.append(f"el atajo «{sid}» no tiene secuencia por defecto")
        for s in e["seqs"]:
            why = check_sequence(s)
            if why:
                problems.append(f"el atajo «{sid}» tiene la secuencia inválida «{s}»: {why}")

    # ── Los `Shortcut {}` ─────────────────────────────────────────────────
    used: dict[str, list[str]] = {}
    for rel in QML_FILES:
        path = root / rel
        if not path.is_file():
            problems.append(f"no está el fichero {rel}")
            continue
        text = path.read_text(encoding="utf-8")
        pos = 0
        while True:
            m = re.search(r"\bShortcut\s*\{", text[pos:])
            if not m:
                break
            start = pos + m.start()
            end = block_end(text, start)
            block = text[start:end + 1]
            line = text.count("\n", 0, start) + 1
            bound = BOUND.search(block)
            literal = LITERAL.search(block)
            if literal and not bound:
                problems.append(f"{rel}:{line} escribe la secuencia a mano ({literal.group(0).strip()})")
            elif not bound:
                problems.append(f"{rel}:{line} no toma la secuencia del registro")
            else:
                sid = bound.group("id")
                used.setdefault(sid, []).append(f"{rel}:{line}")
                if sid not in entries:
                    problems.append(f"{rel}:{line} usa «{sid}», que no está en el registro")
                elif sid in GUARDED and not ("textEditing" in block or "shortcutsLive" in block):
                    problems.append(
                        f"{rel}:{line} es un atajo que toca el proyecto («{sid}») y no "
                        f"comprueba que no se esté escribiendo (le falta el guardián "
                        f"Studio.textEditing o «shortcutsLive»): se dispararía mientras se escribe")
            pos = end + 1

    # ── Los dos lados ─────────────────────────────────────────────────────
    for sid in sorted(entries):
        if sid not in used:
            problems.append(f"el atajo «{sid}» está en el registro pero no está enlazado en ningún QML")
    for sid in sorted(used):
        if len(used[sid]) > 1:
            problems.append(f"el atajo «{sid}» está enlazado {len(used[sid])} veces: {', '.join(used[sid])}")

    # ── El guardián de los atajos de la línea de tiempo ────────────────────
    # La vista de pistas (y sólo ella) es la que tiene los atajos; y no
    # mientras se escribe. Las dos condiciones viven en una propiedad (el
    # guardián): si alguien la quita, el atajo vuelve a dispararse con el
    # texto enfocado o en las pestañas de Marcadores/Subtítulos.
    tl_path = root / "app/studio/TimelinePanel.qml"
    if tl_path.is_file():
        tl = tl_path.read_text(encoding="utf-8")
        m = re.search(r"property\s+bool\s+shortcutsLive\s*:\s*([^\n]+)", tl)
        if not m:
            problems.append("app/studio/TimelinePanel.qml no declara el guardián «shortcutsLive»")
        else:
            guard = m.group(1)
            if "Studio.textEditing" not in guard:
                problems.append(
                    "app/studio/TimelinePanel.qml: el guardián «shortcutsLive» no "
                    "comprueba que no se esté escribiendo (Studio.textEditing)")
            if "tracksView" not in guard:
                problems.append(
                    "app/studio/TimelinePanel.qml: el guardián «shortcutsLive» no "
                    "comprueba que la vista de pistas esté a la vista (tracksView)")
        m = re.search(r"property\s+bool\s+tracksView\s*:\s*([^\n]+)", tl)
        if not m:
            problems.append("app/studio/TimelinePanel.qml no declara «tracksView»")
        else:
            vis = m.group(1)
            if "viewMode" not in vis or "layerMode" not in vis:
                problems.append(
                    "app/studio/TimelinePanel.qml: «tracksView» tiene que mirar la "
                    "pestaña (viewMode) y el modo capas (layerMode)")

    # ── El diálogo ────────────────────────────────────────────────────────
    dlg_path = root / DIALOG
    if not dlg_path.is_file():
        problems.append(f"no está el fichero {DIALOG}")
    else:
        dlg = dlg_path.read_text(encoding="utf-8")
        if "ShortcutRegistry" not in dlg:
            problems.append(f"{DIALOG} no lee el registro")
        if re.search(r"readonly\s+property\s+var\s+entries\s*:", dlg):
            problems.append(f"{DIALOG} vuelve a llevar su propia lista de atajos")

    if problems:
        print("EL REGISTRO DE ATAJOS Y LA INTERFAZ NO CUADRAN:")
        for p in problems:
            print(f"  x {p}")
        print()
        print("Todo atajo se declara en el registro (app/studio/ShortcutRegistry.qml)")
        print("y su `Shortcut {}` toma la secuencia de ahí:")
        print("    sequences: ShortcutRegistry.sequences(\"edit.split\")")
        return 1

    print(f"atajos: ok ({len(entries)} en el registro, {sum(len(v) for v in used.values())} enlaces)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
