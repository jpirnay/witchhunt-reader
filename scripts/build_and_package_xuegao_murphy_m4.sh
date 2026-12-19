#!/usr/bin/env bash
set -euo pipefail

repo_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$repo_dir"

export PLATFORMIO_CORE_DIR="${PLATFORMIO_CORE_DIR:-$repo_dir/.platformio}"
pio_bin="${PIO_BIN:-$repo_dir/.platformio/penv/bin/pio}"
stage_dir="$(mktemp -d "${TMPDIR:-/tmp}/witch-reader-pio.XXXXXX")"
trap 'rm -rf "$stage_dir"' EXIT

"$pio_bin" run -e xuegao
"$pio_bin" run -e murphy_m4

cp .pio/build/xuegao/firmware.bin "$stage_dir/firmware-xuegao.bin"
cp .pio/build/murphy_m4/firmware.bin "$stage_dir/firmware-murphy_m4.bin"

site_dir="$repo_dir/deliverables/xuegao-murphy-m4-flasher"
mkdir -p "$site_dir/downloads"
cp "$stage_dir/firmware-xuegao.bin" "$site_dir/downloads/"
cp "$stage_dir/firmware-murphy_m4.bin" "$site_dir/downloads/"
cp .pio/build/xuegao/firmware.factory.bin "$site_dir/downloads/full-install-xuegao.bin"
cp .pio/build/murphy_m4/firmware.factory.bin "$site_dir/downloads/full-install-murphy_m4.bin"
cp .pio/build/xuegao/web-*.bin "$site_dir/downloads/"
cp "$repo_dir"/deliverables/xuegao-flasher/downloads/zh.cplang "$site_dir/downloads/"
python3 scripts/stage_flasher_site.py --assets "$site_dir/downloads" --tag local --name "XueGao / Murphy M4" --out "$site_dir/flasher"
cp scripts/start-flasher.command "$site_dir/"

python3 - <<'PY'
from pathlib import Path
import hashlib
import json

root = Path("deliverables/xuegao-murphy-m4-flasher")
downloads = root / "downloads"
manifest = {}
for path in sorted(downloads.iterdir()):
    if path.is_file():
        data = path.read_bytes()
        manifest[path.name] = {
            "size": len(data),
            "sha256": hashlib.sha256(data).hexdigest(),
        }
(root / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
PY

cat > deliverables/xuegao-murphy-m4-flasher/index.html <<'HTML'
<!doctype html>
<html lang="zh-CN">
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>Witch Reader XueGao / Murphy M4 固件烧写</title>
  <style>
    :root { color-scheme: light dark; font: 16px/1.6 system-ui, sans-serif; }
    body { max-width: 900px; margin: 0 auto; padding: 20px; }
    h1 { font-size: 1.5rem; }
    iframe { width: 100%; height: 1500px; border: 0; }
    li { margin: .4rem 0; }
    code { overflow-wrap: anywhere; }
  </style>
</head>
<body>
  <h1>Witch Reader XueGao / Murphy M4 固件</h1>
  <p>在刷机工具中选择对应机型。完整安装镜像用于从头安装，firmware 镜像用于已有 Witch Reader 分区表的设备更新。</p>
  <ul>
    <li><a href="downloads/full-install-xuegao.bin" download>XueGao 完整安装镜像</a></li>
    <li><a href="downloads/firmware-xuegao.bin" download>XueGao 更新镜像</a></li>
    <li><a href="downloads/full-install-murphy_m4.bin" download>Murphy M4 完整安装镜像</a></li>
    <li><a href="downloads/firmware-murphy_m4.bin" download>Murphy M4 更新镜像</a></li>
    <li><a href="downloads/zh.cplang" download>简体中文语言包</a></li>
  </ul>
  <p>固件文件 SHA-256 和字节数见 <a href="manifest.json">manifest.json</a>。烧写需使用支持 Web Serial 的 Chromium 浏览器。</p>
</body>
</html>
HTML
python3 scripts/file_flasher.py "$site_dir"
python3 scripts/standalone_flashers.py "$site_dir"

printf 'Built XueGao and Murphy M4. Local flasher files are in %s\n' "$repo_dir/deliverables/xuegao-murphy-m4-flasher"
