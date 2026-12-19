#!/usr/bin/env bash
set -euo pipefail

repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_dir"

export PLATFORMIO_CORE_DIR="${PLATFORMIO_CORE_DIR:-$repo_dir/.platformio}"
pio_bin="${PIO_BIN:-$repo_dir/.platformio/penv/bin/pio}"

"$pio_bin" run -e xuegao
"$pio_bin" run -e murphy_m4

echo
echo "Built firmware:"
printf '  xuegao    %s\n' "$repo_dir/.pio/build/xuegao/firmware.bin"
printf '  murphy_m4 %s\n' "$repo_dir/.pio/build/murphy_m4/firmware.bin"
