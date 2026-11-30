#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
docker build -t strummm-builder - < Dockerfile
mkdir -p dist/strummm
docker run --rm -v "$PWD:/build" -w /build strummm-builder \
    aarch64-linux-gnu-gcc -std=c11 -O2 -Wall -Wextra -Werror -shared -fPIC \
    strummm.c -o dist/strummm/dsp.so -lm
cp module.json dist/strummm/module.json
cp help.json dist/strummm/help.json
tar -czf dist/strummm-module.tar.gz -C dist strummm
printf 'Built %s\n' "$PWD/dist/strummm-module.tar.gz"
