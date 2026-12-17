#!/bin/sh
# Regenerate the CJK subset fonts from all non-ASCII characters used in src/*.c
set -e
cd "$(dirname "$0")/.."
python3 - <<'PY'
import re,glob
chars=set()
for p in glob.glob('src/*.c'):
    s=open(p,encoding='utf-8').read()
    for m in re.findall(r'"((?:[^"\\]|\\.)*)"', s):
        for ch in m:
            if ord(ch)>127: chars.add(ch)
chars.update('·×—…↑↓→←•●○◆◇■□▲▼')
chars.discard('"'); chars.discard('\\')
open('/tmp/vigil_syms.txt','w',encoding='utf-8').write(''.join(sorted(chars)))
print('symbols:', len(chars))
PY
for sz in 14 16; do
  tools/node_modules/.bin/lv_font_conv --bpp 4 --size $sz --font tools/NotoSansCJKsc-Regular.otf \
    -r 0x20-0x7F --symbols "$(cat /tmp/vigil_syms.txt)" --format lvgl --lv-include lvgl.h --no-compress \
    -o src/font_cjk$sz.c --lv-font-name font_cjk$sz
done
