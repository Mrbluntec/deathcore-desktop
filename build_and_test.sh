#!/bin/bash
# Deathcore Studio — compilar, probar y medir regresión.
# INCREMENTAL a propósito: build/ contiene la línea base de golden.sh, los
# barridos del catálogo y los artefactos de pruebas — NUNCA se borra desde
# aquí. CMake reconfigura solo lo que haga falta.
set -euo pipefail
cd "$(dirname "$0")"

GREEN='\033[0;32m'; RED='\033[0;31m'; BLUE='\033[0;34m'; NC='\033[0m'

echo -e "${BLUE}======================================================${NC}"
echo -e "${BLUE}   DEATHCORE STUDIO — COMPILAR Y PROBAR              ${NC}"
echo -e "${BLUE}======================================================${NC}"

echo -e "\n${BLUE}[1/3] Configurando CMake (incremental)…${NC}"
cmake -S . -B build

echo -e "\n${BLUE}[2/3] Compilando…${NC}"
CORES=$(sysctl -n hw.ncpu 2>/dev/null || nproc 2>/dev/null || echo 8)
cmake --build build -j "$CORES"

echo -e "\n${BLUE}[3/3] Pruebas (ctest)…${NC}"
if ctest --test-dir build --output-on-failure; then
    echo -e "\n${GREEN}✅ Pruebas en verde. Regresión visual aparte:${NC}"
    echo -e "${GREEN}   ./build/golden.sh after && ./build/golden_cmp.sh${NC}"
else
    echo -e "${RED}❌ Fallaron pruebas. Si el fallo documenta el comportamiento${NC}"
    echo -e "${RED}   viejo de un cambio deliberado (recorte izquierdo con ripple,${NC}"
    echo -e "${RED}   capas dentro de un tramo borrado), actualiza la expectativa en${NC}"
    echo -e "${RED}   tests/ y vuelve a correr.${NC}"
    exit 1
fi