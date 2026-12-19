#!/usr/bin/env bash
set -euo pipefail

# Build and launch the native macOS SDL2 LVGL simulator for Home Control.
# Reuses compiled LVGL objects in /tmp/home_control_sim so UI rebuilds take ~2s.

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
FW="$ROOT/firmware"
SIM="$ROOT/sim"
LVGL="$FW/managed_components/lvgl__lvgl"
OUT="/tmp/home_control_sim"
OBJ="$OUT/obj"
SDL_DIR="/opt/homebrew/opt/sdl2"

mkdir -p "$OBJ/lvgl"

INCLUDES=(
  "-I$SIM"
  "-I$SIM/stubs"
  "-I$FW/main"
  "-I$LVGL"
  "-I$LVGL/src"
  "-I$SDL_DIR/include"
)
CFLAGS=(-O2 -DLV_CONF_INCLUDE_SIMPLE=1 -DLV_LVGL_H_INCLUDE_SIMPLE=1 "${INCLUDES[@]}")
CXXFLAGS=(-std=c++17 -O2 -DLV_CONF_INCLUDE_SIMPLE=1 -DLV_LVGL_H_INCLUDE_SIMPLE=1 "${INCLUDES[@]}")

if [ ! -f "$OUT/liblvgl_sim.a" ]; then
  echo "[sim] Compiling LVGL 9.6.0 (one-time, cached in $OUT)..."
  JOBS="$(sysctl -n hw.ncpu)"
  ACTIVE=0
  while IFS= read -r src; do
    rel="${src#$LVGL/src/}"
    obj="$OBJ/lvgl/${rel//\//_}.o"
    clang "${CFLAGS[@]}" -w -c "$src" -o "$obj" &
    ACTIVE=$((ACTIVE + 1))
    if [ "$ACTIVE" -ge "$JOBS" ]; then
      wait -n 2>/dev/null || wait
      ACTIVE=0
    fi
  done < <(find "$LVGL/src" -name '*.c' ! -path '*/demos/*' ! -path '*/examples/*' ! -path '*/test/*' | sort)
  wait
  ar rcs "$OUT/liblvgl_sim.a" "$OBJ"/lvgl/*.o
fi

echo "[sim] Compiling Home Control UI..."
clang "${CFLAGS[@]}" -w -c "$FW/main/ui_fonts.c" -o "$OBJ/ui_fonts.o"
clang++ "${CXXFLAGS[@]}" -w -c "$FW/main/navigation.cpp" -o "$OBJ/navigation.o"
clang++ "${CXXFLAGS[@]}" -w -c "$FW/main/ui.cpp" -o "$OBJ/ui.o"
clang++ "${CXXFLAGS[@]}" -w -c "$SIM/sim_main.cpp" -o "$OBJ/sim_main.o"

clang++ -O2 \
  "$OBJ/sim_main.o" "$OBJ/ui.o" "$OBJ/ui_fonts.o" "$OBJ/navigation.o" \
  "$OUT/liblvgl_sim.a" \
  -L"$SDL_DIR/lib" -lSDL2 \
  -o "$OUT/home_control_sim"

if [ "${SIM_BUILD_ONLY:-0}" = "1" ]; then
  echo "[sim] Built $OUT/home_control_sim"
  exit 0
fi

echo "[sim] Launching $OUT/home_control_sim $*"
exec "$OUT/home_control_sim" "$@"
