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
trap 'rm -rf "$work"' EXIT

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
} > "$req"

out="$work/out.jsonl"

# El servidor sale solo cuando stdin se cierra (fin del archivo de peticiones).
# Se espera al proceso de verdad —con un watchdog por si se queda colgado—
# en vez de comprobar con "kill -0", que también da "vivo" para un zombie.
run_server() {
    QT_QPA_PLATFORM=offscreen "$APP" --mcp < "$req" > "$out" 2> "$work/err.txt" &
    local pid=$!
    ( sleep 25; kill -9 "$pid" 2>/dev/null ) &
    local watchdog=$!
    wait "$pid" 2>/dev/null
    kill "$watchdog" 2>/dev/null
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

echo "mcp_test: protocolo MCP"
check "initialize responde con la versión del protocolo" '"protocolVersion":"2025-06-18"' 1
check "tools/list devuelve herramientas" '"execute_command"' 2
check "list_commands encuentra la orden de fusión" 'set_blend_mode' 3
check "get_project devuelve el estado" 'tracks_top_to_bottom' 4
check "un modo inválido se explica" 'no es válido para mode' 5
check "un parámetro desconocido se rechaza" 'parámetro desconocido' 6
check "un método desconocido da error JSON-RPC" '"code":-32601' 7
check "resources/read devuelve el registro" 'set_blend_mode' 8

if [[ $fail -gt 0 ]]; then
    echo ""
    echo "mcp_test: $fail comprobaciones fallaron"
    echo "--- salida del servidor (stderr) ---"
    tail -20 "$work/err.txt" 2>/dev/null
    echo "--- respuestas recibidas: $(wc -l < "$out") ---"
    exit 1
fi
echo "mcp_test: 8 comprobaciones, 0 fallos"
