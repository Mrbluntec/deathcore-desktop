#!/usr/bin/env python3
"""Chequeo de las capas del proyecto (patrón de crates/xtask en EffectCraft).

La regla del proyecto (CLAUDE.md) es:

    core/ → engine/ → render/ | platform/ → app/

y, sobre todo: «core/: lógica pura y datos. Restricción: sin dependencias de
GPU ni de plataforma — se prueba sin GPU».

Esa regla NO se cumplía: core/timeline/clip.h incluye render/vk/effect_node.h y
core/resilience/project_io.h incluye render/vk/vulkan_context.h, así que el
núcleo arrastra 1.245 cabeceras (incluido vulkan.h) y, peor, el COW de
snapshots crea pipelines de Vulkan desde dentro de la supposedly-pura capa
core.

Este script comprueba la regla sobre compile_commands.json (la lista real de
compilaciones, no un archivo de texto que se puede desincronizar) y falla si
aparece una dependencia NUEVA. Las violaciones conocidas están en una lista
blanca explícita: así la deuda queda a la vista y no se puede agrandar en
silencio.

Uso:  python3 tools/check_layers.py [--compile-commands RUTA]
Salida: 0 si todo bien, 1 si hay una dependencia prohibida no permitida.
"""

from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent

# Capa de cada carpeta de primer nivel.
LAYERS = {
    "core": 0,
    "engine": 1,
    "render": 2,
    "platform": 2,
    # media/android es el shim de Android: sus cabeceras apuntan a las de
    # platform/ (escritorio). Se cuenta como platform para que el núcleo no
    # pueda colarse por ahí.
    "media": 2,
    "app": 3,
    "tools": 3,
    "tests": 3,
}

# Capas que cada capa no puede usar.
FORBIDDEN = {
    0: {2},   # core: ni GPU ni plataforma
    1: {2},   # engine: solo lógica
    2: set(),  # render/platform: entre ellos, libres
    3: set(),
}

# Violaciones conocidas: (capa origen, carpeta destino) → descripción.
# Sacar una de aquí es un trabajo de refactor (p. ej. una interfaz de fábrica
# de efectos en core), no un retoque: el chequeo sigue verificando el resto.
KNOWN_DEBT = {
    # El núcleo ya NO depende de la GPU: los efectos se separaron en
    # core/timeline/effect_node.h (datos) y render/vk/effect_node.h (la
    # mitad con Vulkan), y el núcleo los crea por una fábrica abstracta
    # (core/timeline/effect_factory.h). Esta lista está vacía a propósito:
    # cualquier dependencia nueva que aparezca rompe el build.
}

INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"')


def layer_of(rel: str) -> int | None:
    parts = Path(rel).parts
    return LAYERS.get(parts[0]) if parts else None


def layer_name(layer: int) -> str:
    return {0: "core", 1: "engine", 2: "render/platform", 3: "app"}.get(layer, str(layer))


def includes_of(rel: Path) -> list[str]:
    """Includes (propios y transitivos) de un archivo, en rutas del proyecto."""
    out: list[str] = []
    seen: set[Path] = set()
    stack = [ROOT / rel]
    while stack:
        f = stack.pop()
        if f in seen or not f.exists():
            continue
        seen.add(f)
        try:
            for line in f.read_text(errors="replace").splitlines():
                m = INCLUDE_RE.match(line)
                if not m:
                    continue
                target = m.group(1)
                if target.startswith(".."):
                    resolved = (f.parent / target).resolve()
                    try:
                        resolved = resolved.relative_to(ROOT)
                    except ValueError:
                        continue
                    out.append(str(resolved))
                    stack.append(resolved)
                elif "/" in target:
                    out.append(target)          # p. ej. "render/vk/x.h"
                    stack.append(ROOT / target)
        except OSError:
            continue
    return out


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--compile-commands", default=str(ROOT / "build" / "compile_commands.json"))
    args = ap.parse_args()

    cc_path = Path(args.compile_commands)
    if not cc_path.exists():
        print(f"AVISO: {cc_path} no existe; se omite el chequeo", file=sys.stderr)
        return 0

    with cc_path.open() as fh:
        entries = json.load(fh)

    problems: list[str] = []
    debt_seen: set[str] = set()

    for entry in entries:
        src = Path(entry["file"])
        try:
            rel = src.relative_to(ROOT)
        except ValueError:
            continue
        layer = layer_of(str(rel))
        if layer is None:
            continue
        forbidden = FORBIDDEN.get(layer, set())
        if not forbidden:
            continue

        src_layer = str(rel).split("/")[0]
        for inc in includes_of(rel):
            target_layer = layer_of(inc)
            if target_layer is None or target_layer not in forbidden:
                continue
            tgt_name = inc.split("/")[0]
            key = (src_layer, tgt_name)
            if key in KNOWN_DEBT:
                debt_seen.add(KNOWN_DEBT[key])
                continue
            problems.append(f"{rel}: incluye {inc} (capa {layer_name(target_layer)}) desde la capa {layer_name(layer)}")

    if debt_seen:
        print("Deuda conocida de capas (pendiente de refactor, permitida por ahora):")
        for d in sorted(debt_seen):
            print(f"  · {d}")
        print()

    if problems:
        print("DEPENDENCIAS PROHIBIDAS:")
        for p in sorted(set(problems)):
            print(f"  x {p}")
        print()
        print("El núcleo (core/) no debe depender de la GPU ni de la plataforma.")
        return 1

    print("capas: ok")
    return 0


if __name__ == "__main__":
    sys.exit(main())
