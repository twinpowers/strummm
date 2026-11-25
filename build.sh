#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
docker build -t guitar-pick-builder - < Dockerfile
mkdir -p dist/guitar_pick
docker run --rm -v "$PWD:/build" -w /build guitar-pick-builder \
    aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Werror -shared -fPIC \
    guitar_pick.c -o dist/guitar_pick/dsp.so
cp module.json dist/guitar_pick/module.json
tar -czf dist/guitar_pick-module.tar.gz -C dist guitar_pick
printf 'Built %s\n' "$PWD/dist/guitar_pick-module.tar.gz"
