#!/bin/sh
# Build zeus2host with MinGW g++. Needs a MAME checkout (for the generated
# CPU and Zeus 2 sources); pass its path as $1 (default ../mame-src).
set -e
cd "$(dirname "$0")/.."
MAME=${1:-../mame-src}
python -I tools/c3x/port_mame_core.py "$MAME" build/gen
python -I tools/c3x/port_mame_zeus2.py "$MAME" build/gen
python -I tools/dcs/port_mame_adsp.py "$MAME" build/gen
mkdir -p build/obj
CXX="g++ -std=c++20 -O2 -Ihost -Ibuild/gen"
$CXX -c build/gen/tms320c3x.cpp -o build/obj/tms320c3x.o
$CXX -c build/gen/zeus2.cpp -o build/obj/zeus2.o
$CXX -c build/gen/adsp2100.cpp -o build/obj/adsp2100.o
$CXX -c host/dcs2.cpp -o build/obj/dcs2.o
$CXX -c host/board.cpp -o build/obj/board.o
$CXX -c host/controls.cpp -o build/obj/controls.o
$CXX -c host/menu.cpp -o build/obj/menu.o
$CXX -c host/title_text.cpp -o build/obj/title_text.o
$CXX -c host/touch.cpp -o build/obj/touch.o
$CXX -c host/audio_out.cpp -o build/obj/audio_out.o
$CXX -c host/main.cpp -o build/obj/main.o
$CXX -c host/frontend_win32.cpp -o build/obj/frontend_win32.o
g++ -o build/zeus2host.exe build/obj/*.o -lgdi32 -luser32 -lwinmm -static
echo built build/zeus2host.exe
