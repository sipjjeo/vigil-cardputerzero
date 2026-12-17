#!/bin/sh
# usage: shot.sh name [args...]
cd "$(dirname "$0")/.." || exit 1
name=$1; shift
timeout 20 ./build/vigil-host --config /tmp/vigil_none --seconds 1 --shot "shots/${name}.ppm" "$@" >/dev/null 2>&1
python3 - "$name" <<'PY'
import sys
from PIL import Image
n=sys.argv[1]
im=Image.open(f'shots/{n}.ppm'); im.save(f'shots/{n}.png'); im.resize((960,510), Image.NEAREST).save(f'shots/{n}_x3.png')
PY
