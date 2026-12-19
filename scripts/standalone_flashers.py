"""Package one offline USB flasher per board and shared SD resources separately."""
import base64
import hashlib
import json
import re
import sys
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

site = Path(sys.argv[1])
source = site / 'flasher'
out = site.parent
manifest = json.loads((source / 'releases.json').read_text())
release, = manifest['releases']
web = release['web']['name']
with ZipFile(out / 'WitchReader-SD.zip', 'w', ZIP_DEFLATED) as archive:
    archive.write(site / 'downloads' / web, web)
    archive.write(site / 'downloads/zh.cplang', '.crosspoint/lang/zh.cplang')

# Reuse the inline module map generated for the combined offline flasher.
combined = (site / 'index.html').read_text()
module_map = re.search(r'<script type="importmap">.*?</script>', combined, re.S)[0]
page = (source / 'index.html').read_text()
head = page.index('  <!-- Only this site')
body = page.index('</head>')
for board, label in [('xuegao', '雪糕 XueGao'), ('murphy_m4', 'Murphy M4')]:
    firmware = release['boards'][board]
    entries = [firmware['full'], firmware['app'], release['otadata']]
    images = {}
    for entry in entries:
        data = (source / entry['file']).read_bytes()
        if hashlib.sha256(data).hexdigest() != entry['sha256'] or len(data) != entry['size']:
            raise ValueError(entry['file'])
        images[entry['file']] = base64.b64encode(data).decode('ascii')
    local = dict(release, boards={board: firmware}, name=label, web=None)
    scripts = ('<script>const offlineRelease = ' + json.dumps({'releases': [local]}) + ';\n'
               'const offlineImages = ' + json.dumps(images) + ';</script>\n' + module_map +
               '\n<script type="module">import "reader-flasher";</script>\n')
    html = (page[:head] + f'<title>{label} 本地刷机</title>\n<style>' +
            (source / 'style.css').read_text() + '</style>\n' + scripts + page[body:])
    intro = f'''<h1>{label} 本地刷机</h1>
  <p>在电脑上用 Chrome 或 Edge 打开本文件，以 USB 数据线连接 {label}。首次安装选 Full install；已有兼容分区的 Witch Reader 选 Update only。页面已内置两种镜像。</p>
  <details><summary>SD 卡升级和公共文件放置位置</summary>
    <p>卡刷时，<a id="sd-download" download="firmware-{board}.bin">导出本机型升级固件</a>到 SD 卡根目录，在阅读器选择「设置 → 系统 → SD 卡固件更新」。完整镜像用于 USB 完整安装。</p>
    <p>两款机型共用单独提供的 WitchReader-SD.zip。将压缩包内容解压到 SD 卡根目录，保留目录结构：</p>
    <ul><li>简体中文语言包：<code>/.crosspoint/lang/zh.cplang</code>，重启后选择简体中文。</li>
    <li>阅读器 Web 界面：<code>/{web}</code>。</li></ul>
    <p>如使用自己的票券锁屏模板，将任意命名的 480×800 PNG 放进 SD 卡的 <code>/.crosspoint/ticketcover/</code>，每次书票锁屏随机显示一张。</p></details>'''
    intro += ('<script>document.getElementById("sd-download").href = "data:application/octet-stream;base64," + '
              'offlineImages[' + json.dumps(firmware['app']['file']) + '];</script>')
    html = html.replace('<h1>Witch Reader flasher</h1>', intro)
    (out / f'WitchReader-{board}.html').write_text(html)
