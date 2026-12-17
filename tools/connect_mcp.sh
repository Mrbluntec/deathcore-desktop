#!/usr/bin/env bash
# Conectar el editor con un agente por MCP.
#
# Deathcore Studio habla MCP por la entrada/salida estándar (`--mcp`), así que
# cualquier cliente MCP puede manejar el editor: las mismas 109 órdenes que
# tiene la interfaz, más la percepción del material.
#
# Este script registra el servidor en Claude Code y, si se pide, también en
# Claude Desktop. NO lo ejecuta él mismo: el registro lo hace el usuario,
# porque toca su configuración.
#
#   bash tools/connect_mcp.sh                 → busca el binario y registra en Claude Code
#   bash tools/connect_mcp.sh <ruta_al_app>   → con la ruta explícita
#   bash tools/connect_mcp.sh --desktop       → además, en Claude Desktop
#   bash tools/connect_mcp.sh --remove        → quita el registro
#   En Windows, el equivalente es tools/connect_mcp.ps1 (powershell -File).
#
# La ruta del repo tiene un espacio ("/Volumes/Miguel SSD"), así que TODAS
# las rutas se citan: el shell parte las que no.
set -uo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NAME="deathcore"
DESKTOP=0
REMOVE=0
FORZAR=0
APP=""

for arg in "$@"; do
  case "$arg" in
    --desktop) DESKTOP=1 ;;
    --remove)  REMOVE=1 ;;
    --forzar)  FORZAR=1 ;;
    *) APP="$arg" ;;
  esac
done

# ── El binario ─────────────────────────────────────────────────────────────
# El más RECIENTE de los que haya: un build viejo en build/ no sirve de nada,
# porque el agente se conectaría a un binario anterior al código actual.
if [[ -z "$APP" ]]; then
  newest=""
  newest_t=0
  for cand in "$ROOT"/build*/app/studio/"Deathcore Studio.app/Contents/MacOS/Deathcore Studio"; do
    [[ -x "$cand" ]] || continue
    t=$(stat -f %m "$cand" 2>/dev/null || stat -c %Y "$cand" 2>/dev/null || echo 0)
    if [[ "$t" -gt "$newest_t" ]]; then newest="$cand"; newest_t="$t"; fi
  done
  APP="$newest"
fi
if [[ -z "$APP" || ! -x "$APP" ]]; then
  echo "No se encontró el ejecutable. Compila primero y pásalo por argumento:" >&2
  echo "  bash tools/connect_mcp.sh \"/ruta/a/Deathcore Studio.app/Contents/MacOS/Deathcore Studio\"" >&2
  exit 2
fi

# ── Quitar ────────────────────────────────────────────────────────────────
if [[ $REMOVE -eq 1 ]]; then
  claude mcp remove "$NAME" 2>/dev/null && echo "Registro quitado de Claude Code."
  exit 0
fi

# ── Claude Code ───────────────────────────────────────────────────────────
# Si ya hay un REGISTRO GLOBAL por HTTP, no se toca: lo escribe la propia app
# cuando el agente se conecta desde Magic, y habla con la VENTANA VIVA (el
# proyecto que la persona tiene abierto). El de stdio de este guion abriría una
# SEGUNDA instancia del editor y, además, al ser del ámbito del proyecto,
# eclipsaría al global. Con --forzar se cambia igualmente.
HTTP_EXISTE=$(python3 - "$NAME" <<'PY'
import json, os, pathlib, sys
name = sys.argv[1]
p = pathlib.Path(os.path.expanduser("~/.claude.json"))
try:
    d = json.loads(p.read_text())
except Exception:
    print("0"); raise SystemExit
e = (d.get("mcpServers") or {}).get(name) or {}
print("1" if e.get("type") == "http" else "0")
PY
)
if [[ "$HTTP_EXISTE" == "1" && $FORZAR -eq 0 ]]; then
  echo "«${NAME}» ya está registrado por HTTP (habla con la ventana viva de Deathcore Studio)."
  echo "No se añade el de stdio: abriría una segunda instancia. Con --forzar se cambia."
else
  echo "Registrando «${NAME}» en Claude Code…"
  echo "  ejecutable: $APP"
  if claude mcp add --transport stdio "$NAME" -- "$APP" --mcp; then
    echo "Listo. En Claude Code, el editor aparece como el servidor «${NAME}»."
  else
    echo "No se pudo registrar. El registro manual es:" >&2
    echo "  claude mcp add --transport stdio $NAME -- \"$APP\" --mcp" >&2
    exit 1
  fi
fi

# ── Claude Desktop (opcional) ─────────────────────────────────────────────
if [[ $DESKTOP -eq 1 ]]; then
  cfg="$HOME/Library/Application Support/Claude/claude_desktop_config.json"
  if [[ ! -f "$cfg" ]]; then
    echo "No se encontró la configuración de Claude Desktop ($cfg)." >&2
    echo "Añade a mano esta entrada en mcpServers:" >&2
    echo "  \"$NAME\": { \"command\": \"$APP\", \"args\": [\"--mcp\"] }" >&2
    exit 0
  fi
  python3 - "$cfg" "$NAME" "$APP" <<'PY'
import json, sys
path, name, app = sys.argv[1], sys.argv[2], sys.argv[3]
with open(path, encoding="utf-8") as f:
    cfg = json.load(f)
servers = cfg.setdefault("mcpServers", {})
prev = servers.get(name) or {}
# Si la app ya se registró con --bridge (puente a la ventana viva), NO se le
# quitan esos argumentos: se actualiza solo el ejecutable. Sin ellos,
# Claude Desktop abriría una segunda instancia del editor.
args = [a for a in (prev.get("args") or []) if a]
if "--bridge" in args:
    if "--mcp" not in args:
        args = ["--mcp"] + args
else:
    args = ["--mcp"]
servers[name] = {"command": app, "args": args}
with open(path, "w", encoding="utf-8") as f:
    json.dump(cfg, f, indent=2, ensure_ascii=False)
print("Añadido a la configuración de Claude Desktop:", path, "args=", args)
PY
fi
