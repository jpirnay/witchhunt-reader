"""Generate the directly openable desktop flasher from the staged release."""
import base64
import json
from pathlib import Path
import re
import sys

site = Path(sys.argv[1])
flasher = site / 'flasher'
index = json.loads((flasher / 'releases.json').read_text())
images = {}
for path in (flasher / 'releases').rglob('*.bin'):
    images[path.relative_to(flasher).as_posix()] = base64.b64encode(path.read_bytes()).decode()
(site / 'offline-release.js').write_text('const offlineRelease = ' + json.dumps(index) + ';\nconst offlineImages = ' + json.dumps(images) + ';\n')

imports = {}
for name, filename in [('esptool-js', 'esptool-0.7.0.js'), ('reader-lib', 'lib.js'), ('reader-serial', 'serial-link.js'), ('reader-flasher', 'flasher.js')]:
    source = (flasher / filename).read_text().replace('from "./lib.js"', 'from "reader-lib"').replace('from "./serial-link.js"', 'from "reader-serial"')
    imports[name] = 'data:text/javascript;base64,' + base64.b64encode(source.encode()).decode()

page = (flasher / 'index.html').read_text()
page = re.sub(r'  <!-- Only this site.*?<title>', '  <title>', page, flags=re.S)
page = page.replace('href="style.css"', 'href="flasher/style.css"')
page = re.sub(r'  <!-- esptool-js.*?</script>\s*<script type="module" src="flasher.js"></script>',
              '<script src="offline-release.js"></script>\n<script type="importmap">' + json.dumps({'imports': imports}) + '</script>\n<script type="module">import "reader-flasher";</script>', page, flags=re.S)
landing = (site / 'index.html').read_text()
intro = landing.split('<body>', 1)[1].split('</body>', 1)[0]
page = page.replace('<h1>Witch Reader flasher</h1>', intro)
(site / 'index.html').write_text(page)
