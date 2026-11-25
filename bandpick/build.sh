#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
docker build -t bandpick-builder - < Dockerfile
mkdir -p dist/bandpick
docker run --rm -v "$PWD:/build" -w /build bandpick-builder \
    aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Werror -shared -fPIC \
    bandpick.c -o dist/bandpick/dsp.so -lm
cp module.json dist/bandpick/module.json
cp help.json dist/bandpick/help.json
tar -czf dist/bandpick-module.tar.gz -C dist bandpick
printf 'Built %s\n' "$PWD/dist/bandpick-module.tar.gz"
