# Firma de código Windows · SignPath Foundation

Cómo se firma el instalador de Deathcore Studio en Windows sin pagar un
certificado: **SignPath Foundation** firma gratis los binarios de proyectos
open source. Lo que hace falta, lo que hay que decidir ANTES de pedir nada, y
qué se puede y qué no se puede prometer al usuario final.

> Documentación oficial: <https://docs.signpath.io> · Solicitud: <https://signpath.org/apply>
> Consola de SignPath: <https://app.signpath.io>
> Política de firma publicada: [`CODE_SIGNING_POLICY.md`](../CODE_SIGNING_POLICY.md)
> Cableado en el repo: `.github/workflows/release-windows.yml`

---

## 1. Qué es y cuánto cuesta

**SignPath Foundation** es el brazo gratuito de SignPath para proyectos open
source: la Fundación emite y paga el certificado, y la **clave privada vive en
un HSM de SignPath que nunca sale de allí**. Nadie —ni el maintainer, ni
MOGA— ve la clave ni puede exportar un `.pfx`.

- **Coste: 0.** No hay cuota, no hay renovación pagada, no hay contrato anual.
- Lo que se firma lo firma el HSM de la Fundación: por eso el certificado
  aparece en Windows a nombre de **«SignPath Foundation»**, no de
  «Deathcore Studio». Es el precio de la firma gratuita y hay que decirlo
  antes de que lo descubra el usuario.
- La Fundación exige que **todo** el pipeline que llega hasta la firma corra
  en **runners alojados de GitHub Actions**. Por eso el build y la firma están
  en el mismo job de `release-windows.yml` (y por eso la firma no se puede
  probar en un Windows local: ver §9).
- La edición **Open Source Code Signing** exige además **verificación de
  origen** (*origin verification*): es obligatoria, no opcional. SignPath
  comprueba que el binario firmado salió de un build reproducible y
  verificable en GitHub (ver §5.6).
- Exige además **aprobación manual de cada release** (ver §7.2).

---

## 2. Decisión previa (BLOQUEANTE)

**Antes de solicitar nada**, hay que cerrar esta pregunta:

> ¿MOGA Agencia Digital va a vender una edición propietaria (cerrada) de
> Deathcore Studio?

**Si la respuesta es SÍ, el certificado no vale.** Vender una edición
propietaria del mismo código es **dual licensing**, y la Fundación lo trata
como incumplimiento: la Fundación se reserva el derecho de *«pause or
terminate the subscription»* y de *«revoke the certificate effective
immediately»*. Es decir, no se avisa con meses: el certificado deja de firmar
de un día para otro, y las instalaciones ya firmadas quedan con una firma
revocada (Windows las marca como no confiables).

Por tanto:

| Escenario | ¿Se puede firmar gratis? |
|---|---|
| AGPL-3.0 puro, sin edición cerrada, sin venta del código | **Sí** |
| AGPL-3.0 + edición propietaria / «Pro» de pago / venta del código | **No** — la Fundación revoca |

**Decisión que tiene que tomar el usuario, antes de mandar el formulario:**
MOGA NO vende una edición cerrada de Deathcore Studio. El proyecto se queda
AGPL-3.0 puro y el negocio, si lo hay, va por otro lado (soporte, formación,
servicios) sin tocar la licencia del editor.

Ojo con el matiz que hoy existe en el repo: la licencia del **código** es
AGPL-3.0 (`LICENSE`). Lo que la Fundación evalúa es el proyecto que se firma,
no una eventual línea de negocio paralela. Pero en cuanto exista una edición
cerrada del mismo producto, el proyecto deja de cumplir la condición y hay
que migrar a la alternativa de §10 (Certum, clave propia).

---

## 3. Cómo cumple Deathcore cada condición

| Requisito de SignPath Foundation | Estado real en este repo | Dónde se demuestra |
|---|---|---|
| Licencia aprobada por la OSI, sin doble licencia comercial | **✓** AGPL-3.0 puro | `LICENSE` (GNU AGPL-3.0); `PROJECT_MAP.md` línea de la licencia pública (`9678402`) |
| El proyecto se distribuye ya en forma que se va a firmar | **✓** | Releases de GitHub (`v0.1.0` … `v1.1.0`, `v1.1.0-beta.1`) |
| Sin código propietario dentro del proyecto | **✓** | Los plugins de After Effects de referencia están FUERA de git (`.gitignore:23`, `efectos de adobe after/`); `third_party/` sólo contiene cabeceras de Vulkan y el FFmpeg LGPL |
| Terceros dentro del paquete firmado | **✓** (System Libraries) | Cabeceras Vulkan y DLL de FFmpeg LGPL: son «System Libraries», pueden ir dentro del paquete firmado SIN firmar |
| Proyecto mantenido | **✓** | Historial activo, releases y bitácora por plataforma en `docs/estado-windows.md` y `docs/estado-macos.md` |
| Funcionalidad documentada en la página de descarga | **✓** | Sección **«Instalar»** del [`README.md`](../README.md) y la pestaña **Releases** del repositorio (ahí es donde se descarga). `website/` es opcional y aún no está versionado |
| Condiciones de firma adicionales | **✓** | Sólo se firman binarios propios construidos desde este repo. Las DLL de terceros van dentro del paquete sin firmar, y el desinstalador y las copias de Setup también quedan sin firma (§8) |
| Metadatos del binario restringidos y coherentes | **✓** (cableado) | La artifact configuration restringe `product-name` y `product-version` (§5.5); el `.iss` emite `VersionInfoProductName=Deathcore Studio` y `VersionInfoVersion={#NumVersion}` |
| Política de firma publicada | **✓** | [`CODE_SIGNING_POLICY.md`](../CODE_SIGNING_POLICY.md), enlazada desde el README y desde las notas de cada release |
| Build verificable y en runners alojados (origin verification) | **✓** (cableado) | `.github/workflows/release-windows.yml`: job único `build_y_firma` sobre `windows-latest`, sin caché de compilaciones |
| Pipeline completo en runners alojados de GitHub | **✓** (cableado) | `.github/workflows/release-windows.yml`, job único `build_y_firma` sobre `windows-latest` |

---

## 4. Paso 1 — Solicitud

La solicitud se hace en **<https://signpath.org/apply>**: es un formulario
**HubSpot incrustado** en esa página. Es un acto de **identidad y aceptación de
condiciones**: lo hace **el usuario**, no el agente. Nadie de MOGA rellena ese
formulario en nombre del proyecto.

La Fundación comprueba, contra sus términos, cuatro cosas:

1. **Licencia aprobada por la OSI, sin doble licencia comercial.**
2. **Ausencia de código propietario** en el proyecto.
3. **Proyecto mantenido y ya publicado** (con releases).
4. **Funcionalidad documentada** en la página de descarga.

Datos que hay que dar en el formulario:

- **Nombre** del proyecto: Deathcore Studio.
- **Email** de contacto del maintainer.
- **URL del repositorio**: <https://github.com/Mrbluntec/deathcore-desktop>
- **Licencia**: AGPL-3.0.
- **Descripción del proyecto** y **de qué hace la app**: editor de animación
  todo en uno — línea de tiempo multicapa, máscaras vectoriales en GPU,
  efectos, audio con ducking, exportación H.264 y Lottie; núcleo C++/Vulkan
  e interfaz Qt 6.
- **Cómo se distribuye**: releases de GitHub.
- **Enlace a la página donde se documenta la funcionalidad y se descarga**:
  la sección «Instalar» del `README.md` y la pestaña *Releases* del
  repositorio. (El sitio `website/` serviría, pero **no está versionado**:
  no lo cites hasta que esté subido.)

Qué adjuntar o tener a mano:

- El `LICENSE` del repositorio.
- Una descripción corta del proyecto y de su estado (proyecto activo, con
  releases, licencia clara).
- El compromiso de que **no** habrá edición propietaria del mismo código
  (§2). Si eso cambia después, hay que avisar a la Fundación.

---

## 5. Paso 2 — Configurar SignPath

Todo esto se hace en la consola de SignPath, <https://app.signpath.io>. El
orden importa: cada objeto se referencia al anterior.

**Organization → Trusted Build System (GitHub.com) → Project → Artifact
Configuration → Signing Policy → Pipeline Policies → API token.**

### 5.1 Organization

Crear la **Organization** que representa al proyecto. Es el contenedor de
todo lo demás (y a ella se le enganchan las Pipeline Policies).

### 5.2 Trusted Build System (GitHub.com)

Crear el objeto **Trusted Build System** de tipo **GitHub.com** y añadirlo a
la Organization. Es el «sistema de build de confianza» que SignPath usa para
la verificación de origen: le dice qué sistema de CI y qué repositorio
considera fiables. **Hay que enlazarlo al Project** (paso 5.3): un Trusted
Build System suelto, sin Project asociado, no verifica nada.

### 5.3 Project

Crear el **Project** apuntando al repositorio
`Mrbluntec/deathcore-desktop` y **enlazarle el Trusted Build System de
5.2**. El Project es donde vive la configuración de firmado de este proyecto.

### 5.4 GitHub App

Instalar la **SignPath GitHub App** en la cuenta de GitHub y darle acceso
**sólo** al repositorio `deathcore-desktop`. Hace falta para la evaluación
del *audit log* que sostiene la verificación de origen (§5.6).

### 5.5 Artifact Configuration

La Artifact Configuration es **qué** se firma y **cómo**. Crear una de tipo
**PE file** (no `zip-file`), con las **restricciones de metadatos** que la
Fundación exige (*«All signed binaries must have metadata attributes set and
enforced using file metadata restrictions. Set all product name attributes to
your project's name. Set all product version attributes to the same value in
each build»*):

```xml
<artifact-configuration xmlns="http://signpath.io/artifact-configuration/v1">
  <parameters>
    <parameter name="version" default-value="1.1.0" required="true"/>
  </parameters>
  <pe-file path="DeathcoreStudio-Setup-*-x64.exe"
           product-name="Deathcore Studio"
           product-version="${version}">
    <authenticode-sign/>
  </pe-file>
</artifact-configuration>
```

- El elemento raíz es exactamente un **elemento de fichero** (`pe-file`), con
  el espacio de nombres `http://signpath.io/artifact-configuration/v1`.
- `path` admite **comodines**: `DeathcoreStudio-Setup-*-x64.exe` casa con
  cualquier versión del instalador.
- `authenticode-sign` = firma Authenticode, la que Windows reconoce en el
  panel de propiedades y en el UAC.
- En la interfaz web se puede generar **lo mismo** sin escribir XML: se sube
  el propio instalador como **«artifact sample»** y la consola deduce la
  configuración.
- Por qué `pe-file` y no `zip-file`: el workflow sube el `.exe` **crudo**
  (`archive: false`), de modo que el artefacto de GitHub **es** el PE. Si la
  configuración fuese `zip-file`, SignPath esperaría un ZIP.

**Las restricciones de metadatos son obligatorias y el parámetro `version`
tiene que viajar en cada firma.** El `product-name` del instalador es
«Deathcore Studio» (así lo emite `VersionInfoProductName` en el `.iss`) y el
`product-version` debe ser **la versión binaria del build** — la misma que
`VersionInfoVersion`, que `tools/build_installer_windows.ps1` calcula como
`1.1.0` → `1.1.0.0` y `1.2.3-beta.4` → `1.2.3.4`. Por eso el workflow pasa
la versión como parámetro de la action:

```yaml
parameters: |
  version: "${{ steps.config.outputs.num_version }}"
```

Si se mandara la versión de texto (`1.1.0-beta.1`) en vez de la binaria
(`1.1.0.0`), la restricción no casaría con los metadatos PE del instalador y
SignPath rechazaría la firma. Los demás atributos restringibles (`file-version`,
`company-name`, `copyright`, `original-filename`) son opcionales.

El **slug** de esta configuración es el secreto
`SIGNPATH_ARTIFACT_CONFIG_SLUG`, y es **obligatorio**: sin él no hay
configuración con la que firmar (§6).

### 5.6 Signing Policy (con verificación de origen)

Crear la **Signing Policy**: dice **quién** puede pedir firmas y con qué
configuración. El firmante es **la CI de GitHub Actions** de este repositorio.

Dos ajustes **obligatorios** para la edición Open Source Code Signing:

- **«Verify origin»: ACTIVADO.** La documentación de SignPath lo marca como
  *«Available for Pipeline Integrity, Open Source Code Signing (required)»*:
  no es una opción, es un requisito del programa gratuito.
  Con la verificación de origen activa, SignPath exige que el binario salga de
  un build **reproducible y verificable**:
  * *«build settings fully determined by a configuration file under source
    control»* → en este repo, el build está enteramente definido por
    `.github/workflows/release-windows.yml`, versionado en git.
  * *«no manual overrides of critical build settings»* → el workflow no
    permite parámetros fuera de sus inputs (la versión se valida contra un
    formato estricto).
  * *«prevent caching from previous builds»* → **el workflow no usa caché de
    compilaciones**: cada ejecución compila desde cero, así que no se puede
    firmar un binario reutilizado de otra ejecución.
- **Allowed branch names: `main`** (la rama del repositorio). Si alguna vez
  se firma desde una rama de release, añadir `release/*` a la lista.

La página de la signing policy muestra el fragmento de PowerShell / API con
los **IDs** ya rellenos (organization id, project slug, signing policy slug y
artifact configuration slug). Es el bloque que hay que traducir a los cinco
secretos del §6: de ahí salen, sin inventar nada.

### 5.7 Pipeline Policies

En la sección de pipeline policies de la Organization:

**`github-build-policies`** — la del build:

```yaml
# github-build-policies
version: '1.0'
disallow_reruns: false
runners:
  require_github_hosted: true
```

`require_github_hosted: true` es la condición que la Fundación impone a los
proyectos open source: la construcción tiene que ocurrir en un runner
**alojado** por GitHub, nunca en uno propio ni en una máquina cualquiera. Sin
esto, la Organization no cumple el programa gratuito.

**`github-scm-policies`** — la del control de versiones:

```yaml
# github-scm-policies
version: '1.0'
ruleset_constraints:
- enforced_from: 2026-01-01
  allow_bypass_actors: true
  rules:
  - type: non_fast_forward
```

La regla **`non_fast_forward`** impide que se firme código reescrito por
fuerza: si alguien empuja un commit que reescribe el historial, la firma queda
anulada en lugar de venir un binario reescrito.

### 5.8 API token

Crear el **API token** en la cuenta de usuario de SignPath, con permisos de
**«submit signing requests»** (y los que necesite para descargar el binario
firmado). Es el valor del secreto `SIGNPATH_API_TOKEN`.

---

## 6. Paso 3 — Secretos en GitHub

En **Settings → Secrets and variables → Actions** del repositorio
`Mrbluntec/deathcore-desktop`, cinco secrets (repository secrets, no
environment):

| Secret | Qué es | ¿Obligatorio? |
|---|---|---|
| `SIGNPATH_API_TOKEN` | Token de API de SignPath con permiso de solicitar firmas | **Sí**. Si falta, el workflow NO falla: avisa en el log y publica el instalador **sin firmar** |
| `SIGNPATH_ORGANIZATION_ID` | Id de la Organization en SignPath | Sí |
| `SIGNPATH_PROJECT_SLUG` | Slug del Project | Sí |
| `SIGNPATH_SIGNING_POLICY_SLUG` | Slug de la Signing Policy | Sí |
| `SIGNPATH_ARTIFACT_CONFIG_SLUG` | Slug de la Artifact Configuration (`pe-file` con restricciones de metadatos) | **Sí**. Sin ella no hay configuración con la que firmar; si falta, el workflow avisa y publica **sin firmar** |

---

## 7. Paso 4 — Ejecutar

El workflow es **manual**: `.github/workflows/release-windows.yml` →
**Run workflow**. Dos inputs:

| Input | Qué hace | Qué pasa si se deja vacío |
|---|---|---|
| `version` | Fija la versión del instalador (`1.2.3` o `1.2.3-beta.4`) | Se usa la del proyecto: `project(DeathcoreDesktop VERSION …)` de `CMakeLists.txt` (hoy `1.1.0`). Es la única fuente de verdad: el instalador y la app nunca pueden decir cosas distintas |
| `tag` | Tag de GitHub Releases donde publicar el instalador firmado | **No se publica nada** en Releases; el instalador (firmado o no) queda sólo como artefacto de la ejecución |

> La signing policy sólo permite `main`: una ejecución disparada desde otra
> rama no podrá firmarse (SignPath rechaza la signing request). Es
> intencionado — la verificación de origen exige que el binario venga de una
> rama de confianza.

Qué hace la ejecución, en orden:

1. Compila la app completa (MSVC + Qt 6.10.3 + Vulkan SDK + FFmpeg LGPL) y
   pasa `ctest`.
2. Empaqueta con `tools/package_windows.ps1` → `dist/windows/Deathcore Studio/`.
3. Compila el instalador con Inno Setup 6 →
   `dist/windows/DeathcoreStudio-Setup-<versión>-x64.exe`.
4. Sube ese `.exe` **crudo** como artefacto (`archive: false`).
5. SignPath lo firma (esperando al resultado) y deja el `.exe` firmado en
   `signpath-output/`.
6. Sube el instalador firmado como artefacto
   `DeathcoreStudio-Setup-<versión>-x64-signed`.
7. Si hay `tag`, publica en GitHub Releases.

### 7.1 Dos detalles de la action que no son opcionales

- **`actions/upload-artifact@v7` con `archive: false`.** El input `archive`
  existe en v7 y **no** existe en v4 (v4 archiva siempre en ZIP). Con
  `archive: false` se sube el `.exe` tal cual: un único fichero, sin
  comprimir, que es exactamente lo que espera una artifact configuration de
  tipo `pe-file`. Con el `.zip` por defecto no habría un PE que firmar.
- **`skip-decompress: true` en la action de SignPath.** En `index.js`, la
  descarga del artefacto firmado tiene dos caminos: si `skip-decompress` es
  falso, guarda la respuesta como ZIP temporal y la descomprime con
  `node-stream-zip`; si es cierto, **guarda la respuesta tal cual** usando el
  nombre de `content-disposition`. Como nuestra configuración es `pe-file`
  (fichero único, no `zip-file`), **la respuesta de SignPath ES el `.exe`
  firmado, no un ZIP**: sin `skip-decompress: true` la action intentaría
  descomprimir el `.exe` y fallaría.

### 7.2 La aprobación manual: el paso que hay que hacer de verdad

La edición Open Source Code Signing **exige aprobación manual de cada
release** (*«Every release needs manual approval for signing»*). Es una
condición del programa gratuito, no un fallo del pipeline.

Cómo se traduce en la práctica:

- La action va con `wait-for-completion: true` y
  `wait-for-completion-timeout-in-seconds: 3600`: **se queda esperando una
  hora** a que alguien apruebe. Ese margen es deliberado — el default son
  600 s, demasiado poco para una aprobación humana.
- Mientras espera, la URL de la solicitud de firma aparece en el log de la
  propia action; el workflow la deja además escrita en el **resumen del job**
  (junto al id de la solicitud), para el que llegue después.
- Al abrir esa URL en la web de SignPath se aprueba la solicitud. Sólo
  entonces SignPath firma y la CI publica.
- Si en una hora nadie aprueba, el job falla en ese paso. No es una
  catastrophe: el instalador sin firmar quedó subido como artefacto y la
  ejecución se puede relanzar.

**Orden completo de un release:** (1) lanzar el workflow (compila, empaqueta
y firma), (2) **aprobar la firma a mano** en la web de SignPath, (3) se
publica. No hay ningún paso intermedio: el desinstalador no se firma (§8).

### 7.3 Si falta algún secret

Mientras no exista `SIGNPATH_API_TOKEN` **o** `SIGNPATH_ARTIFACT_CONFIG_SLUG`,
el paso de firma se salta **con un aviso en el log** (no es un fallo) y el
paso de publicación publica el instalador **sin firmar, diciéndolo en las
notas del release**. Un release sin aviso que aparenta estar firmado sería
peor que no publicar.

---

## 8. El desinstalador y las copias de Setup: decisión (Opción A)

### 8.1 Qué ofrece Inno Setup y por qué aquí no se usa

Inno Setup ofrece dos vías para el **desinstalador** (`unins###.exe`) y para
las **copias temporales que Setup hace de sí mismo al arrancar**:

- `SignTool=<herramienta>`: Inno Setup firma en la propia compilación.
- `SignedUninstaller=yes`: Inno Setup incrusta en el desinstalador la firma de
  un fichero aparte, `uninst-<hash>.exe`, que hay que firmar **a mano**.

Aquí se firma **después** de compilar —SignPath Foundation firma el artefacto
ya construido, y su clave está en un HSM que no se puede exportar—, así que
**no hay `SignTool=` posible**.

Y `SignedUninstaller=yes` es **incompatible con la CI**. Sin el fichero ya
firmado, el compilador **aborta** (fuente:
`Projects/Src/Compiler.SetupCompiler.pas`, `SignSetupMemoryFile` →
`AbortCompileFmt(SCompilerSignatureNeeded)`, mensaje: *«Signed uninstaller
mode is enabled. Using an external code-signing tool, please attach your
digital signature to the following executable file: %s and compile again»*).
El nombre del fichero es determinista
(`uninst-<versión-del-compilador>-<10-hex-del-SHA256-del-desinstalador>.exe`),
pero ese SHA-256 **cambia en cada release**, porque cambia
`VersionInfoVersion={#NumVersion}`.

O sea: la CI no podría compilar **nunca** sin una firma manual previa de cada
versión, y la Fundación exige además **aprobación manual de cada firma**.
Encadenar dos firmas manuales por release (la del desinstalador y la del
instalador) no es automatizable ni operativamente viable.

**Decisión: Opción A.** `tools/installer_windows.iss` se queda **sin**
`SignTool=` y **sin** `SignedUninstaller`, con un comentario en el fichero que
explica la decisión para que nadie la «arregle» sin leer esta guía.

### 8.2 El coste real de la Opción A, con precisión

- **Qué queda sin firmar:** el desinstalador (`unins###.exe`) y las copias
  temporales que Setup hace de sí mismo al arrancar.
- **Qué es exactamente el riesgo:** la regla ASR de Defender *«Block
  executable files from running unless they meet a prevalence, age, or trusted
  list criterion»* puede bloquear esas copias en **equipos corporativos con ASR
  estricto**. En el caso general (usuario final, Windows 10/11 estándar) el
  instalador **arranca con normalidad**.
- **El coste menor:** el desinstalador sólo se ejecuta cuando el usuario
  desinstala; que aparezca como «editor desconocido» en ese momento es una
  molestia menor.
- **No es un retroceso:** el repo **ya se distribuye así desde hace meses**
  (el `.iss` nunca tuvo `SignTool=` ni `SignedUninstaller`) y el instalador
  arranca. Esta decisión no empeora el estado actual: **sólo acota el
  alcance de lo que cubre la firma de SignPath**, que se queda en el
  instalador.

### 8.3 La salida para quien sí sufre ese caso

Si el proyecto pasara a **distribución comercial** y el bloqueo de ASR en
entornos corporativos fuese un problema real, la salida no es pelearse con
`SignedUninstaller`, sino **cambiar de modelo de firma**: usar un **certificado
propio** con `SignTool=` en el `.iss`, de modo que Inno Setup firma en la
propia compilación (la clave en un token o un HSM local) y el desinstalador y
las copias salen firmados sin ningún paso manual. Ese camino es incompatible
con la firma gratuita de la Fundación (§11): son dos modelos distintos, no
dos etapas del mismo.

---

## 9. Paso 5 — Verificar

En un Windows, con el instalador descargado:

```powershell
Get-AuthenticodeSignature .\DeathcoreStudio-Setup-1.1.0-x64.exe
```

- `Status` debe ser **`Valid`**.
- `Subject` dirá **SignPath Foundation** (no «Deathcore Studio»): es lo
  correcto, no un error. En el UAC del instalador, el editor firmado será
  **«SignPath Foundation»**.

Con el SDK de Windows instalado:

```
signtool verify /pa /v DeathcoreStudio-Setup-1.1.0-x64.exe
```

También debe salir `Successfully Verified`.

La firma lleva **timestamp**, así que **sigue siendo válida aunque el
certificado caduque**: lo que caduca es la capacidad de emitir firmas nuevas,
no la validez de las ya emitidas.

---

## 10. Limitaciones honestas

- **La firma cubre el instalador, no los binarios que se instalan dentro.**
  El `.exe` de Inno Setup queda firmado; los ficheros que se descomprimen
  dentro (`Deathcore Studio.exe`, DLL de Qt, FFmpeg…) **no** quedan firmados.
  Inno Setup sólo puede firmar los ficheros internos **al compilar**, mediante
  su directiva `SignTool=`, y eso exige un **certificado local** — imposible
  aquí, porque la clave vive en el HSM de SignPath y no se puede exportar.
  Las DLL de terceros (Qt, FFmpeg LGPL) van dentro sin firmar porque son
  «System Libraries», que es lo que permite la Fundación.
- **El desinstalador y las copias de Setup quedan SIN FIRMAR** (§8). No es un
  retroceso: el repo **ya se distribuye así desde hace meses** y el
  instalador arranca. La firma de SignPath acota su alcance al instalador.
  El coste real está en §8.2: la regla ASR de Defender *«Block executable
  files from running unless they meet a prevalence, age, or trusted list
  criterion»* puede bloquear esas copias en equipos corporativos con ASR
  estricto; en el caso general (usuario final, Windows 10/11 estándar) el
  instalador arranca con normalidad. La salida para distribución comercial es
  un certificado propio con `SignTool=` (§8.3).
- **Cada release necesita aprobación manual de la firma** (§7.2). Es un
  requisito de los términos de la Fundación, no una avería: la CI se queda
  esperando hasta una hora a que un Approver lo apruebe en la web de
  SignPath.
- **SmartScreen no se limpia solo**: desde 2024 Microsoft no da reputación
  inmediata a un binario firmado, **ni siquiera con un certificado EV**. La
  reputación se gana con **descargas reales** del binario. Un instalador
  recién firmado y sin descargas sigue mostrando el aviso de SmartScreen;
  con el tiempo (y las descargas) desaparece. No prometer «sin avisos de
  Windows» a nadie.
- **El certificado puede ser revocado** por la Fundación si el proyecto deja
  de cumplir las condiciones (sobre todo, la de §2: dual licensing).
- **La firma sólo funciona desde la CI**, no desde un Windows local: es la
  política de runners alojados que la Fundación exige a los proyectos open
  source, y la verificación de origen exige que el build esté en un workflow
  versionado. No hay firma local posible con este certificado.
- **El cupo es de la Fundación**: no es un certificado propio, es un
  certificado prestado. El coste es 0, la dependencia es real.

---

## 11. Alternativa si la Fundación no aprueba (o si MOGA quiere vender edición cerrada)

**Certum «Open Source Code Signing» en la nube.** No depende de la Fundación
y no se revoca por decisiones comerciales: es clave propia y aprobación
propia.

| Concepto | Valor |
|---|---|
| Precio | **199 zł net** (**244,77 zł bruto**) por año |
| Validez | 1 año |
| Firma | En la **nube**, con la app **SimplySign** (teléfono + escritorio) |
| Límite | **5.000 firmas/mes** |
| Titular del certificado | La **persona física** solicitante, con el sufijo **«Open Source Developer»** |
| Quién puede pedirlo | **Sólo personas físicas**: una empresa no puede solicitarlo |
| Variante física | Tarjeta + lector, **69 €** (un solo pago) |

La variante física (69 €) es **mala para CI**: es un pago único, obliga a
firmar desde el puesto del solicitante y no se automatiza. Para un pipeline
que firma en GitHub Actions, la variante en la nube con SimplySign es la
única razonable.

Ventaja frente a SignPath: al ser **clave propia y aprobación propia**, no
depende de la Fundación ni se revoca por decisiones comerciales — y permite
certificado a nombre de la **persona** (con su «Open Source Developer»), no de
una fundación.

Inconveniente frente a SignPath: **cuesta dinero cada año** (244,77 zł
brutos) y el titular del certificado es una persona concreta, no una entidad
neutra.

---

## Resumen en una línea

SignPath Foundation firma gratis mientras el proyecto sea AGPL-3.0 puro y sin
edición cerrada; la solicitud, los secrets y la aprobación de cada firma los
pone el usuario; y hasta entonces los instaladores salen sin firmar — con el
aviso puesto en el log y en las notas del release, que es como debe ser.
