# Estado · macOS

> Se edita SOLO desde macOS: así un commit hecho en la otra máquina no choca con lo
> anotado aquí. Código compartido y reglas: `PROJECT_MAP.md` y `docs/PARIDAD.md`.
> Estado medido: `tools/paridad.macos.json` (`py tools/paridad.py`).

- **Verificado en Mac** (6-dic, `build-atajos`, `39d49a8`): **39/39** suites ✓ (incluidos `dcore_lottie_tests` `157`, `dcore_shape_tests`, `dcore_mesh3d_gpu_tests`, `dcore_studio_ui_tests`, `dcore_mcp_tests`) · `118` golden ✓ · `capas: ok` ✓ · `atajos: 76/76` ✓.
- **App instalada en `/Applications/Deathcore Studio.app`** (6-dic `13:24`, compilación `39d49a8`, `195M`, `285` binarios `@rpath`, firma estricta `codesign` y Vulkan comprobado) ✓.

- **Verificado en Mac** (11-dic, `build-atajos`, HEAD con los cambios de Windows 1.1.0): **41/41** suites con GPU exigida · golden **120/120** · atajos 77/77 · capas ok · traducciones ok. Arranque real por MCP: `color_match`, texto 3D, formas y exportación H.264 1080p verificados. Corregidos dos iconos inexistentes del inspector de clip (`refresh`→`sync`, `audio`→`volume`).
- **App 1.1.0 instalada en `/Applications`** (firma estricta ok, MCP 181 órdenes). Empaquetar SIEMPRE con `DIST` en APFS: `zsh tools/preparar_macos.sh` ya lo hace (`~/DeathcoreDist/macos`).

- **Verificado en Mac** (17-dic, `build-ssd`, `c961b4d`/`716f3c3`/`83298bc`): **41/41** suites con GPU exigida · golden **120/120** (`bash tools/golden.sh` con `BUILD=build-ssd`) · `capas: ok` · atajos **83/83** (`tools/check_shortcuts.py`; los 6 nuevos del área de trabajo no chocan con nada) · compilación sin avisos. Área de trabajo de Premiere completa: tiradores In/Out arrastrables en la vista de pistas (banderas en la regla + tramo fuera del rango apagado, comprobado por captura), atajos `I`/`O`/`Shift+I`/`Shift+O`/`Ctrl+Shift+I`/`Ctrl+Shift+O`, exportación del tramo **marcada por defecto** con el timecode y **verificada de punta a punta** (video 2,000 s · audio 2,006 s: el MP4 no se desincroniza) e inserción del subclip **en el cabezal** por MCP (start=2 s, src_in=0,5 s, src_out=1,5 s). `tools/check_format.sh` sigue en rojo por el estado previo del repo (**245** ficheros, incluidos todos los tocados aquí: no se reformateó en bloque para no ensuciar el diff; lo nuevo sí está en el formato de `.clang-format`).

(Mac sin tocar desde aquí: al verificar en el Mac, añade sus líneas y actualiza `tools/paridad.macos.json`.)
