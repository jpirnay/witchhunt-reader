#!/bin/sh
set -eu
cd "$(dirname "$0")"
printf '%s\n' '在 Chrome 中打开 http://127.0.0.1:8765/，刷机期间请保持此窗口打开。'
exec python3 -m http.server 8765 --bind 127.0.0.1
