#!/usr/bin/env bash
# Prueba del servidor MCP de Deathcore Studio.
#
# Le manda peticiones JSON-RPC por la entrada estándar de la aplicación y
# comprueba las respuestas. Es el equivalente de lo que hace un cliente MCP
# de verdad, así que verifica el protocolo y no solo la interna.
#
# Uso: bash tools/mcp_test.sh "/ruta/a/Deathcore Studio"
set -uo pipefail

APP="${1:-}"
if [[ -z "$APP" || ! -x "$APP" ]]; then
    echo "Uso: tools/mcp_test.sh /ruta/al/ejecutable" >&2
    exit 2
fi

work="$(mktemp -d)"
# La captura de prueba se escribe en la carpeta de capturas de la app: se
# borra al terminar para no dejar nada en el disco de la persona.
trap 'rm -rf "$work"; rm -f "$HOME/Pictures/Deathcore Studio/prueba-puerta.png"' EXIT

req="$work/req.jsonl"
{
  echo '{"jsonrpc":"2.0","id":1,"method":"initialize","params":{"clientInfo":{"protocolVersions":["2025-06-18","2024-11-05"]}}}'
  echo '{"jsonrpc":"2.0","method":"notifications/initialized"}'
  echo '{"jsonrpc":"2.0","id":2,"method":"tools/list"}'
  echo '{"jsonrpc":"2.0","id":3,"method":"tools/call","params":{"name":"list_commands","arguments":{"filter":"blend"}}}'
  echo '{"jsonrpc":"2.0","id":4,"method":"tools/call","params":{"name":"get_project"}}'
  echo '{"jsonrpc":"2.0","id":5,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"set_blend_mode","params":{"clip":1,"mode":"modo_que_no_existe"}}}}'
  echo '{"jsonrpc":"2.0","id":6,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"set_blend_mode","params":{"clip":1,"mode":"overlay","parametro_inventado":1}}}}'
  echo '{"jsonrpc":"2.0","id":7,"method":"metodo_que_no_existe"}'
  echo '{"jsonrpc":"2.0","id":8,"method":"resources/read","params":{"uri":"deathcore://commands"}}'
  # Percepción: un agente tiene que poder VER el material, no solo manejarlo.
  echo '{"jsonrpc":"2.0","id":9,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"look_at_viewer","params":{"timeout":20}}}}'
  echo '{"jsonrpc":"2.0","id":10,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"read_scopes","params":{"timeout":20}}}}'
  echo '{"jsonrpc":"2.0","id":11,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"watch_clip","params":{"frames":4,"listen":false,"timeout":40}}}}'
  # La puerta de las rutas: un cliente MCP no puede ni leer un archivo de
  # cualquier sitio del disco ni escribir fuera de la zona del proyecto.
  printf 'archivo de prueba' > "$work/puerta-de-prueba.mp4"
  echo "{\"jsonrpc\":\"2.0\",\"id\":12,\"method\":\"tools/call\",\"params\":{\"name\":\"execute_command\",\"arguments\":{\"command\":\"capture_window\",\"params\":{\"path\":\"$work/captura-fuera.png\"}}}}"
  echo "{\"jsonrpc\":\"2.0\",\"id\":13,\"method\":\"tools/call\",\"params\":{\"name\":\"execute_command\",\"arguments\":{\"command\":\"capture_window\",\"params\":{\"path\":\"$HOME/Pictures/Deathcore Studio/prueba-puerta.png\"}}}}"
  echo "{\"jsonrpc\":\"2.0\",\"id\":14,\"method\":\"tools/call\",\"params\":{\"name\":\"execute_command\",\"arguments\":{\"command\":\"import_media\",\"params\":{\"path\":\"$work/puerta-de-prueba.mp4\"}}}}"
  echo '{"jsonrpc":"2.0","id":15,"method":"tools/call","params":{"name":"get_project"}}'
  # Cobertura completa de espacio de trabajo, proyectos y puerta de rutas en open/save_project.
  echo '{"jsonrpc":"2.0","id":16,"method":"tools/call","params":{"name":"list_commands","arguments":{"filter":"keyframe"}}}'
  echo "{\"jsonrpc\":\"2.0\",\"id\":17,\"method\":\"tools/call\",\"params\":{\"name\":\"execute_command\",\"arguments\":{\"command\":\"open_project\",\"params\":{\"path\":\"$work/fuera.dcproj\"}}}}"
  echo "{\"jsonrpc\":\"2.0\",\"id\":18,\"method\":\"tools/call\",\"params\":{\"name\":\"execute_command\",\"arguments\":{\"command\":\"save_project\",\"params\":{\"path\":\"$work/fuera.dcproj\"}}}}"
  echo '{"jsonrpc":"2.0","id":19,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"set_layer_mode","params":{"enabled":true}}}}'
  echo '{"jsonrpc":"2.0","id":20,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"set_proxy_mode","params":{"mode":"half"}}}}'
  echo '{"jsonrpc":"2.0","id":21,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"step_frames","params":{"frames":2}}}}'
  echo '{"jsonrpc":"2.0","id":22,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"set_solo","params":{"clips":[]}}}}'
  echo '{"jsonrpc":"2.0","id":23,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"cancel_export","params":{}}}}'
  echo '{"jsonrpc":"2.0","id":24,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"cancel_tracking","params":{}}}}'
  # Las acciones que solo existen en la interfaz, y el transporte.
  echo '{"jsonrpc":"2.0","id":25,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"run_action","params":{}}}}'
  echo '{"jsonrpc":"2.0","id":26,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"run_action","params":{"id":"tool.cut"}}}}'
  echo '{"jsonrpc":"2.0","id":27,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"run_action","params":{"id":"no.existe"}}}}'
  echo '{"jsonrpc":"2.0","id":28,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"play","params":{}}}}'
  echo '{"jsonrpc":"2.0","id":29,"method":"tools/call","params":{"name":"execute_command","arguments":{"command":"pause","params":{}}}}'
} > "$req"

out="$work/out.jsonl"

# El servidor sale solo cuando stdin se cierra (fin del archivo de peticiones).
# Se espera al proceso de verdad —con un watchdog por si se queda colgado—
# en vez de comprobar con "kill -0", que también da "vivo" para un zombie.
run_server() {
    QT_QPA_PLATFORM=offscreen "$APP" --mcp < "$req" > "$out" 2> "$work/err.txt" &
    local pid=$!
    # el watchdog no debe heredar la salida: si la mantiene abierta, quien
    # lee la salida (un pipe, un test de CTest) espera a que expire el sleep.
    ( sleep 30; kill -9 "$pid" 2>/dev/null ) >/dev/null 2>&1 &
    local watchdog=$!
    wait "$pid" 2>/dev/null
    # -9 y no -TERM: el subshell está esperando al «sleep» y aplaza la señal
    # hasta que el watchdog termina, y la prueba se comía medio minuto.
    kill -9 "$watchdog" 2>/dev/null
    wait "$watchdog" 2>/dev/null
}

run_server
# Si la instancia anterior de la aplicación (otra prueba, o la del usuario)
# todavía no ha soltado el dispositivo de audio o la GPU, el arranque se
# queda esperando. Se reintenta una vez: es un fallo de entorno, no del
# protocolo.
if [[ ! -s "$out" ]]; then
    echo "  (sin respuestas: se reintenta)"
    sleep 3
    run_server
fi

fail=0
check() {  # check <descripción> <patrón> [id]
    local what="$1" pat="$2" id="${3:-}"
    local line=""
    if [[ -n "$id" ]]; then
        line="$(grep -F "\"id\":$id," "$out" | head -n 1)"
    else
        line="$(grep -F "$pat" "$out" | head -n 1)"
    fi
    if [[ -z "$line" ]]; then
        echo "  x $what (no llegó respuesta)"
        fail=$((fail + 1))
        return
    fi
    if [[ -n "$pat" && "$line" != *"$pat"* ]]; then
        echo "  x $what"
        echo "      esperaba: $pat"
        echo "      obtuvo:   ${line:0:200}"
        fail=$((fail + 1))
        return
    fi
    echo "  ✓ $what"
}
checkNot() {  # checkNot <descripción> <patrón que NO debe aparecer> <id>
    local what="$1" pat="$2" id="$3"
    local line="$(grep -F "\"id\":$id," "$out" | head -n 1)"
    if [[ -z "$line" ]]; then
        echo "  x $what (no llegó respuesta)"
        fail=$((fail + 1))
        return
    fi
    if [[ "$line" == *"$pat"* ]]; then
        echo "  x $what"
        echo "      no debía aparecer: $pat"
        echo "      obtuvo:   ${line:0:200}"
        fail=$((fail + 1))
        return
    fi
    echo "  ✓ $what"
}

echo "mcp_test: protocolo MCP"
check "initialize responde con la versión del protocolo" '"protocolVersion":"2025-06-18"' 1
check "tools/list devuelve herramientas" '"execute_command"' 2
check "list_commands encuentra la orden de fusión" 'set_blend_mode' 3
check "get_project devuelve el estado" 'tracks_top_to_bottom' 4
check "un modo inválido se explica" 'no es válido para mode' 5
check "un parámetro desconocido se rechaza" 'parámetro desconocido' 6
check "un método desconocido da error JSON-RPC" '"code":-32601' 7
check "resources/read devuelve el registro" 'set_blend_mode' 8
# El bloque de texto lleva el JSON escapado (\"mean_luma\"), así que se busca
# la clave sin comillas; la imagen va como bloque propio del protocolo.
check "look_at_viewer devuelve una imagen" 'image/png' 9
check "la imagen va como bloque de contenido" '"type":"image"' 9
check "read_scopes devuelve las cifras" 'mean_luma' 10
check "watch_clip devuelve los fotogramas" 'brightness' 11
check "watch_clip devuelve la hoja de contactos" '"type":"image"' 11
# La puerta de las rutas (el hallazgo grave de la auditoría): por MCP no se
# lee un archivo de cualquier sitio del disco ni se escribe fuera de casa.
check "escribir fuera de la zona del proyecto se rechaza" 'fuera de la zona del proyecto' 12
checkNot "escribir dentro de la zona del proyecto se permite" 'fuera de la zona del proyecto' 13
check "importar un archivo de fuera se rechaza" 'biblioteca del proyecto' 14
checkNot "el archivo rechazado no queda importado" 'puerta-de-prueba' 15
check "list_commands incluye edit_keyframe y move_keyframes" 'edit_keyframe' 16
check "open_project fuera de la zona del proyecto se rechaza" 'biblioteca del proyecto' 17
check "save_project fuera de la zona del proyecto se rechaza" 'fuera de la zona del proyecto' 18
check "set_layer_mode conmuta a modo capas" 'layer_mode' 19
check "set_proxy_mode acepta half" 'half' 20
check "step_frames responde ok" '\"ok\":true' 21
check "set_solo devuelve solo_count" 'solo_count' 22
check "cancel_export responde ok" 'cancelled' 23
check "cancel_tracking responde ok" 'cancelled' 24
check "run_action lista las acciones de la interfaz" 'view.zoomIn' 25
check "run_action activa una herramienta" '\"ok\":true' 26
check "run_action rechaza un id desconocido" 'desconocida' 27
check "play está disponible para el agente" '\"ok\":true' 28
check "pause está disponible para el agente" '\"ok\":true' 29

if [[ $fail -gt 0 ]]; then
    echo ""
    echo "mcp_test: $fail comprobaciones fallaron"
    echo "--- salida del servidor (stderr) ---"
    tail -20 "$work/err.txt" 2>/dev/null
    echo "--- respuestas recibidas: $(wc -l < "$out") ---"
    exit 1
fi
echo "mcp_test: 31 comprobaciones, 0 fallos"
