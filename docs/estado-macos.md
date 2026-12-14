# Estado · macOS

> Se edita SOLO desde macOS: así un commit hecho en la otra máquina no choca con lo
> anotado aquí. Código compartido y reglas: `PROJECT_MAP.md` y `docs/PARIDAD.md`.
> Estado medido: `tools/paridad.macos.json` (`py tools/paridad.py`).

- **Verificado en Mac** (6-dic, `build-atajos`, `39d49a8`): **39/39** suites ✓ (incluidos `dcore_lottie_tests` `157`, `dcore_shape_tests`, `dcore_mesh3d_gpu_tests`, `dcore_studio_ui_tests`, `dcore_mcp_tests`) · `118` golden ✓ · `capas: ok` ✓ · `atajos: 76/76` ✓.
- **App instalada en `/Applications/Deathcore Studio.app`** (6-dic `13:24`, compilación `39d49a8`, `195M`, `285` binarios `@rpath`, firma estricta `codesign` y Vulkan comprobado) ✓.

- **Verificado en Mac** (11-dic, `build-atajos`, HEAD con los cambios de Windows 1.1.0): **41/41** suites con GPU exigida · golden **120/120** · atajos 77/77 · capas ok · traducciones ok. Arranque real por MCP: `color_match`, texto 3D, formas y exportación H.264 1080p verificados. Corregidos dos iconos inexistentes del inspector de clip (`refresh`→`sync`, `audio`→`volume`).
- **App 1.1.0 instalada en `/Applications`** (firma estricta ok, MCP 181 órdenes). Empaquetar SIEMPRE con `DIST` en APFS: `zsh tools/preparar_macos.sh` ya lo hace (`~/DeathcoreDist/macos`).

(Mac sin tocar desde aquí: al verificar en el Mac, añade sus líneas y actualiza `tools/paridad.macos.json`.)

- **Verificado en Mac** (14-dic, `build-ssd`, rama `nucleo-interfaz-20261214`): 41/41 en normal, ASan+UBSan y TSan · golden 120/120 · interfaz After Effects y correcciones del núcleo instaladas en `/Applications` (firma estricta ok; anterior a la Papelera). Relevo: `docs/RELEVO_WINDOWS.md`.
