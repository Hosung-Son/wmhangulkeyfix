#!/bin/bash
set -e
DIR="$(cd "$(dirname "$0")" && pwd)"
clang -O2 -Wall -Wextra "$DIR/synergy_hangul_mac.c" -o "$DIR/synergy_hangul_mac" \
    -framework Carbon -framework CoreFoundation
echo "[OK] Built: $DIR/synergy_hangul_mac"
echo "Run with: $DIR/synergy_hangul_mac"
