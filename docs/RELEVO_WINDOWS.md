# Relevo Mac → Windows (14-dic-2026)

Léelo al abrir el proyecto en Windows. Lo que se verifique allí se anota en `docs/estado-windows.md`.

## Dónde está el código

- Rama **`nucleo-interfaz-20261214`** (subida a `origin`), commits `bbdcd5c`, `da653cb`, `77273e3` y `994c835`. **`main` no los tiene**: la fusión está en espera hasta probar en Windows.
- Con el disco compartido, el árbol ya está en esa rama: no hace falta `git pull`.
- `app/studio/mcp_server.cpp` sale modificado solo por finales de línea. No se incluyó en ningún commit.
- Este archivo y las notas en `PROJECT_MAP.md` y `docs/estado-macos.md` están subidos en la misma rama.

## Qué se hizo

### Interfaz (lógica After Effects)
- La línea de tiempo se ve siempre completa; el alto de fila se ajusta solo.
- Disposición propia por espacio de trabajo (ajustes `workspaceLayoutV4`: la disposición guardada antes no se reutiliza).
- Audio y Color ya no rebotan a Editar; se quitaron los osciloscopios duplicados en Color.
- Texto mínimo 12 px; pestañas y barras que envuelven en vez de cortarse; barra superior compacta por debajo de 1600 px.
- Capas y archivos de la biblioteca se borran con el teclado; deshacer recupera el medio borrado.
- Acción de prueba nueva: `--action mediaclick:i`.

### Núcleo
- Importar un Lottie con una capa anterior a la composición **cerraba la app**. Corregido, con prueba.
- Números absurdos en proyecto, presets y Lottie: se convierten con `json::Value::asInt` (nunca cast directo).
- Mezclador de audio: de 22–88 reservas de memoria por bloque a 0.
- Caché de fotogramas: copia sin relleno de ceros (ganancia pequeña, ~1 % del fotograma 4K).
- `compositor.h`: índice de modo de fusión acotado.

### Arreglos posteriores (14-dic, tarde) — subidos a la rama (994c835); incluidos en el paquete de la run 49365570036
- `DockArea.qml`: las pestañas ya no saltan de fila (afectaba a Motion Tools); la X ocupa el sitio del icono en la pestaña activa.
- `Insp3DTab.qml`: sección **Color** para objetos 3D (tinte; cara y costado en letras y formas extruidas). Textos nuevos sin traducir.
- `CurvesEditor.qml`: el panel ya no roba el arrastre de los puntos.
- Mac: 41/41 y app instalada. En Windows: probar los tres a mano.

## Qué está comprobado y qué no

| Dónde | Resultado |
|---|---|
| Mac (M3 Pro, Qt 6.11.2) | 41/41 normal, ASan+UBSan y TSan; golden 120/120; app instalada en `/Applications` |
| CI Windows ([run 49365570036](https://github.com/Mrbluntec/deathcore-desktop/actions/runs/49365570036)) | Núcleo y app completa en verde. Las pruebas con GPU **se omiten** allí |
| PC Windows con GPU | **Sin probar** |

Los cambios de interfaz solo se han visto funcionar en Mac: en Windows (Qt 6.10.3) compilan, pero nadie los ha abierto. Ya hubo antes fallos de QML propios de Qt 6.10.

## Pasos en Windows

```
cmake -S . -B build-win
cmake --build build-win -j 8
set DCORE_REQUIRE_GPU=1
ctest --test-dir build-win --output-on-failure
```

(En PowerShell: `$env:DCORE_REQUIRE_GPU=1`.)

Instalador:

```
powershell -ExecutionPolicy Bypass -File tools\build_installer_windows.ps1
```

Paquete portátil ya hecho: artefacto `DeathcoreStudio-Windows-x64` de la run de arriba (119 MB, caduca 13-ene-2027, ya con los arreglos de la tarde).

### Probar a mano
1. Los cinco espacios (Editar, Animar, Color, Audio, Subtítulos): timeline completo y sin controles cortados.
2. Escalado de Windows al 100, 125 y 150 %, y ventana pequeña.
3. Borrar capas y medios con `Supr` y `Retroceso`, y deshacer.
4. Reproducir con audio e importar un Lottie.
5. Golden con AMD: `BUILD=build-win bash tools/golden.sh` (no se espera ningún cambio de píxeles).

Si todo pasa: fusionar la rama en `main` (pedirlo primero).

## Pendiente conocido

- La vista previa copia cada fotograma a la CPU y el render es síncrono (es la mejora de rendimiento grande; requiere rediseño).
- 21 avisos del análisis estático (15 de relleno de estructuras) y ~18 de compilación.
- TSan necesita suprimir `race:QtPrivate::QCallableObject` (falso positivo de Qt).
- El CI de macOS se canceló tras 6 h en la última ejecución y el CI (GPU) programado se cancela a las 24 h; no se revisaron.
- `engine.cpp` (Android) no se compila en escritorio y no se probó.
