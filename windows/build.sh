#!/bin/sh
# Cross-compile from Linux/WSL (needs: g++-mingw-w64-x86-64)
set -e
x86_64-w64-mingw32-windres app.rc -O coff -o app.res
x86_64-w64-mingw32-g++ -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ \
  main.cpp app.res -o EarSplit.exe -lole32 -lcomctl32 -lshell32 -luuid -s
echo "Built EarSplit.exe"
