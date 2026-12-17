# Política de firma de código (Code signing policy)

> **Code signing policy**
>
> *Free code signing provided by SignPath.io, certificate by SignPath Foundation*

Este documento es la política de firma de código del proyecto **Deathcore
Studio** (`Mrbluntec/deathcore-desktop`). Está publicada en la página del
proyecto y en la página de descarga / releases, como exige SignPath
Foundation.

---

## Quién firma y quién aprueba

El proyecto es de un solo maintainer, así que los tres roles de la Fundación
—**Authors**, **Reviewers** y **Approvers**— recaen en el propietario del
repositorio. El proyecto es público, y los enlaces siguientes apuntan a los
miembros reales con ese rol:

| Rol | Función según los términos de la Fundación | Miembros |
|---|---|---|
| **Authors** | Personas autorizadas para modificar el código fuente del repositorio sin revisiones adicionales. | Propietario del repositorio — [owners de `Mrbluntec/deathcore-desktop`](https://github.com/Mrbluntec/deathcore-desktop/people?query=role%3Aowner) |
| **Reviewers** | Cada cambio propuesto por quien **no** sea committer (p. ej. un pull request externo) debe revisarlo un miembro del equipo antes de entrar. | Propietario del repositorio — [owners de `Mrbluntec/deathcore-desktop`](https://github.com/Mrbluntec/deathcore-desktop/people?query=role%3Aowner) |
| **Approvers** | Cada solicitud de firma debe aprobarla un miembro de confianza del equipo, que decide si una release concreta puede firmarse. | Propietario del repositorio — [owners de `Mrbluntec/deathcore-desktop`](https://github.com/Mrbluntec/deathcore-desktop/people?query=role%3Aowner) |

**El rol de Approver implica aprobación manual de cada firma.** No es
decorativo: la edición *Open Source Code Signing* de SignPath Foundation exige
que **cada release** se apruebe a mano antes de firmarse. En la práctica, el
flujo es:

1. La CI (`.github/workflows/release-windows.yml`) compila el instalador y
   envía la solicitud de firma a SignPath.
2. La CI **se queda esperando** (`wait-for-completion: true`, con una hora de
   margen) a que un Approver apruebe la solicitud en la web de SignPath. La
   URL de la solicitud queda en el log de la ejecución y en el resumen del
   job.
3. Sólo entonces SignPath firma el artefacto y la CI lo publica.

Sin esa aprobación, no hay firma: es una condición del programa gratuito, no
un fallo del pipeline.

## Política de privacidad

> This program will not transfer any information to other networked systems
> unless specifically requested by the user or the person installing or
> operating it.

**Aclaración para este proyecto.** Deathcore Studio es un **editor local**:
todo el trabajo (proyectos, medios, renders) ocurre en la máquina del usuario.
No se envía nada a ningún sistema en red.

La única excepción son las **integraciones MCP** (Claude Code, Claude
Desktop, Codex y Antigravity), que se conectan **en local** (el servidor MCP
del editor escucha en `127.0.0.1`) y **sólo actúan cuando el usuario las
invoca** de forma explícita. No hay telemetría, no hay analítica, no hay
servicios de terceros.

## Cómo se verifica una firma

El certificado lo emite **SignPath Foundation**; la clave privada vive en un
HSM de SignPath y nunca sale de él. Por eso el **editor de la firma aparece
como «SignPath Foundation»**, no como «Deathcore Studio»: es el precio de la
firma gratuita.

En un Windows, con el instalador descargado:

```powershell
Get-AuthenticodeSignature .\DeathcoreStudio-Setup-<versión>-x64.exe
```

- `Status` debe ser **`Valid`**.
- `Subject` debe decir **SignPath Foundation**.

O, con el SDK de Windows:

```
signtool verify /pa /v DeathcoreStudio-Setup-<versión>-x64.exe
```

La firma lleva **timestamp**: sigue siendo válida aunque el certificado
caduque (lo que caduca es la capacidad de emitir firmas nuevas).

## Qué cubre la firma

- **Cubre**: el instalador `DeathcoreStudio-Setup-<versión>-x64.exe`.
- **No cubre**: los binarios que el instalador deposita en `Archivos de
  programa` (la app, las DLL de Qt, las de FFmpeg LGPL). Las DLL de terceros
  van dentro **sin firmar** porque son *System Libraries*, que es lo que
  permite la Fundación.
- **Tampoco cubre**: el desinstalador (`unins###.exe`) y las copias
  temporales que Inno Setup hace de sí mismo al arrancar. Aquí se firma
  **después** de compilar (la clave de SignPath está en un HSM y no se puede
  exportar, así que no hay `SignTool=` posible), y activar
  `SignedUninstaller` abortaría la compilación en CI sin una firma manual
  previa por release. El instalador arranca con normalidad en el caso
  general; el riesgo acotado (Defender ASR en equipos corporativos) y la
  salida para distribución comercial están en
  [`docs/firma-windows-signpath.md`](docs/firma-windows-signpath.md) §8.

## Requisitos que el proyecto cumple (verificados en el repositorio)

| Requisito de la Fundación | Cómo lo cumple Deathcore Studio |
|---|---|
| Licencia aprobada por la OSI, sin doble licencia comercial | AGPL-3.0 puro (`LICENSE`) |
| Sin código propietario | Los plugins de After Effects de referencia están fuera de git (`.gitignore:23`); `third_party/` sólo tiene cabeceras Vulkan y FFmpeg LGPL |
| Proyecto mantenido y ya publicado | Historial activo y releases de GitHub (`v0.1.0` … `v1.1.0`) |
| Funcionalidad documentada en la página de descarga | Sección de descargas de este `README.md` y las releases del repositorio |
| Metadatos del binario restringidos y coherentes | La artifact configuration restringe `product-name` («Deathcore Studio») y `product-version` (la versión binaria del build, la misma que `VersionInfoVersion` del `.iss`) |
| Build verificable en runners alojados | Workflow versionado en `.github/workflows/`, sin caché de compilaciones, todo en runners GitHub-hosted (`windows-latest`) |

## Requisitos de cada release (checklist del maintainer)

1. Lanzar `.github/workflows/release-windows.yml` con el `tag` de la release.
2. **Aprobar la solicitud de firma** en la web de SignPath (paso manual
   exigido por los términos).
3. El instalador firmado se publica en la release, con el enlace a esta
   política en las notas.

No hay ningún paso intermedio: el desinstalador y las copias de Setup no se
firman (ver «Qué cubre la firma»).

Procedimiento completo, con el porqué de cada paso:
[`docs/firma-windows-signpath.md`](docs/firma-windows-signpath.md).
