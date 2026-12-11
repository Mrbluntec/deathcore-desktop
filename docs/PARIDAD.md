# PARIDAD ENTRE PLATAFORMAS

Deathcore Studio se compila para **macOS (Apple Silicon)** y **Windows 10/11 x64**
desde un solo repositorio. Este documento fija cómo conviven para que un cambio
hecho en una máquina no rompa la otra en silencio, y para que lo que se haga en
una llegue a la otra (o quede anotado como pendiente en el sistema que toca).

> El repositorio vive en un volumen **exFAT** («Miguel SSD») que montan las dos
> máquinas. El código es uno; las máquinas, las GPUs, los instaladores y los
> árboles de compilación son dos.

## 1. Qué es compartido y qué no

| Capa | Compartida | Dónde vive | Quién la verifica |
|---|---|---|---|
| Núcleo, motor, render, shaders | **Sí** | `core/ engine/ render/ platform/ shaders/` | Las dos (CI + local con GPU) |
| Interfaz Qt/QML | **Sí** | `app/studio/` | Las dos (CI compila la app) |
| Pruebas | **Sí** | `tests/` | Las dos |
| Formato de proyecto, Lottie, FCPXML | **Sí** | `core/` | Las dos (pruebas de núcleo) |
| **Golden** (hash de píxeles) | Referencia **por GPU** | `tests/golden/hashes.txt` (Mac) · `hashes-windows-amd.txt` (Windows) | Cada una en su máquina |
| Empaquetado | **No** | `tools/package_macos.sh` · `tools/package_windows.ps1` | Cada una |
| Instalador | **No** | `tools/installer_windows.iss` (Inno Setup) | Windows |
| Registro del MCP | **No** | `tools/connect_mcp.sh` (Mac) · `connect_mcp.ps1` (Windows) | Cada una |

## 2. Aislamiento: cada sistema en su cajón

El volumen compartido obliga a que nada de una plataforma escriba donde la otra
va a buscar lo suyo.

| Recurso | macOS | Windows |
|---|---|---|
| Árbol de compilación | `build/`, `build-atajos/`, `build-ssd/` | `build-win/`, `build-app/` |
| Paquete | `dist/macos/` | `dist/windows/` |
| Instalador | `.dmg` en `dist/macos/` | `.exe` en `dist/windows/` |
| Golden | `hashes.txt` | `hashes-windows-<gpu>.txt` |
| Herramientas | `tools/*.sh`, `*.py` | `tools/*.ps1`, `*.iss` |

Reglas que esto impone:

- `dist/` **no** se usa para paquetes: es el cajón de la documentación de release.
  Un paquete fuera de `dist/<plataforma>/` es un error (lo detecta
  `tools/paridad.py`).
- `tools/package_macos.sh` y `tools/build_installer_windows.ps1` escriben en su
  carpeta. El `.iss` recibe `OutputDir` desde PowerShell: si se deja fijo, el
  Windows escribe en `..\dist` y el Mac lo pisa.
- Los árboles con `CMakeCache.txt` guardan rutas ABSOLUTAS (`/Volumes/…` vs
  `F:\…`): no se pueden reutilizar entre sistemas, y está bien que no se pueda.

## 3. Propagación: un cambio, dos verificaciones

1. **Código compartido** (`core/ engine/ render/ platform/ app/ shaders/ tests/`):
   el cambio vive en git, pero **no está terminado** hasta que se verificó en las
   dos máquinas. El CI compila las dos; el golden, la UI y el MCP sólo los mide
   una máquina con GPU de verdad.
2. **Código de plataforma** (`tools/*.ps1`, `.iss`, hashes de Windows, o los
   `*.sh` y hashes del Mac): no requiere espejo. Si el cambio de una plataforma
   cambia *comportamiento* que la otra también tiene (p. ej. una ruta de
   empaquetado), hay que espejarlo a mano.
3. **Si el sistema que toca no está delante**: se deja escrito aquí y en
   `tools/paridad.estado.json` con el comando exacto. Eso es «dejarlo listo para
   editar en el sistema que le corresponde».

### La herramienta

```bash
py tools/paridad.py            # informe de las dos plataformas (Windows también: py)
python3 tools/paridad.py       # macOS / Linux
py tools/paridad.py --check    # sale con 1 si ESTA máquina está atrasada
```

Lee `tools/paridad.estado.json` (el commit **verificado** de cada plataforma, con
sus pruebas y su artefacto) y compara con HEAD: lista los commits con código
compartido pendientes en cada sistema y comprueba los invariantes de aislamiento.

**Actualizar el estado** tras verificar una plataforma: `commit_verificado`,
`fecha`, `pruebas` y `en_su_sistema`. Un commit ahí es una afirmación medida, no
una intención.

## 4. Cómo se verifica cada una

**Windows** (máquina con Radeon RX 580):

```powershell
cmake --build build-win -j 8
$env:DCORE_REQUIRE_GPU="1"; ctest --test-dir build-win --output-on-failure   # 40/40
powershell -File tools\package_windows.ps1                                   # dist\windows\
powershell -File tools\build_installer_windows.ps1 -Version 1.1.0-beta.1 -SkipPackage
```

**macOS** (Apple Silicon):

```bash
zsh tools/preparar_macos.sh     # compila, 41/41 + golden, empaqueta en dist/macos/,
                                # instala en /Applications y registra el MCP
```

## 5. Lo que el CI NO puede afirmar

Es importante no confundir «CI en verde» con «probado»:

- **Las pruebas de GPU se OMITEN** en los runners de GitHub (no hay ICD de
  Vulkan): `dcore_golden`, `dcore_render_smoke`, `dcore_path_render_tests` y
  `dcore_blend_tests` salen con código 77 (OMITIDA, nunca aprobada). El golden de
  120 casos sólo corre en una máquina con GPU.
- El job de macOS compila la app desde que se corrigió la instalación de Qt
  (`aqt … -O $HOME/Qt -m qtmultimedia`). Antes `find_package(Qt6)` fallaba en
  silencio y la interfaz, sus pruebas y el catálogo de traducciones **no se
  comprobaban**.
- La puerta de traducciones compara el conjunto de **cadenas** de la interfaz
  (`tools/check_translations.py`), no el fichero byte a byte: Windows usa Qt
  6.10.3 y el Mac 6.11.2, y comparar bytes medía la versión de `lupdate`, no las
  traducciones.

## 6. Pendiente

- Verificar en el Mac el HEAD actual (`zsh tools/preparar_macos.sh`).
- **NVIDIA GTX 1660 Ti**: la app y la exportación funcionan (probado el 11-dic con
  el build del 10-dic), pero su **referencia golden no existe**, así que en esa
  GPU `dcore_golden` se OMITE y la regresión de píxeles no tiene red. Para
  cerrarla, en esa máquina (con el entorno de `tools/setup_windows_deps.ps1`):

  ```powershell
  cmake --build build-win -j 8
  $env:DCORE_REQUIRE_GPU="1"; ctest --test-dir build-win --output-on-failure  # 39/40 + golden OMITIDA
  bash tools/golden.sh --update      # crea tests/golden/hashes-windows-nvidia.txt
  ```

  y commitear el fichero. Sin `--update`, el script se niega a comparar contra la
  referencia de AMD: omitir es correcto, aprobar sin dibujar no.
- Confirmar en el Log de la máquina NVIDIA **qué codificador** usó el export
  (`h264_nvenc`, `h264_qsv`, `h264_amf`, `h264_mf`): el Administrador de tareas
  mostraba «Video Encode» a 0 %, lo que apunta a que NVENC no se activó.
- Probar en **Intel**.
- Traducir al inglés las cadenas nuevas (`tools/check_translations.py --info` las
  cuenta): la interfaz en inglés muestra el texto de origen en las que faltan.
