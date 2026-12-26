#!/usr/bin/env node
// Tests which folder the File Manager (src/network/html/FilesPage.html) opens for a link to it: names with a
// percent sign, a plus or an umlaut have to arrive at the reader as the card has them.
//
// The page is loaded into jsdom at the address its own list links to, and runs its own scripts (includes
// resolved, no copy of the code). The reader is a fake that notes which folder it is asked for.
//
//   node test/web/files_page_path_test.mjs <dir with node_modules/jsdom>
// (the folder CI installs jsdom into, see .github/workflows/ci.yml). Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/files_page_path_test.mjs <dir with node_modules/jsdom>');
  process.exit(2);
}
const { JSDOM, VirtualConsole } = createRequire(path.join(path.resolve(deps), 'noop.js'))('jsdom');

const HTML_DIR = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'src', 'network', 'html');

let failures = 0;
function check(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
  return ok;
}

// Unhandled rejections from the page's start-up (requests the fake refuses) are not under test.
process.on('unhandledRejection', () => {});

function resolveIncludes(html) {
  for (let depth = 0; depth < 8; depth++) {
    let count = 0;
    html = html.replace(/<!--\s*#include\s+file="([^"]+)"\s*-->/g, (_, rel) => {
      count++;
      return fs.readFileSync(path.join(HTML_DIR, rel), 'utf8');
    });
    if (!count) break;
  }
  return html;
}
const page = resolveIncludes(fs.readFileSync(path.join(HTML_DIR, 'FilesPage.html'), 'utf8'));

const reply = (status, body) => ({
  ok: status >= 200 && status < 300,
  status,
  json: async () => body,
  text: async () => String(body),
});

// Opens the page at `address`. The card holds `folders`, each with one book in it.
async function open(address, folders) {
  const asked = [];
  const virtualConsole = new VirtualConsole();
  const dom = new JSDOM(page, {
    url: new URL(address, 'http://reader.test').href,
    runScripts: 'dangerously',
    virtualConsole,
    beforeParse(w) {
      w.fetch = async (u) => {
        const url = new URL(String(u), 'http://reader.test');
        if (url.pathname !== '/api/files') return reply(404, '');
        const folder = url.searchParams.get('path');
        asked.push(folder);
        if (folder === '/') return reply(200, folders.map((name) => ({ name, isDirectory: true, size: 0, isEpub: false })));
        return reply(200, [{ name: 'a 5% b.epub', isDirectory: false, size: 1, isEpub: true }]);
      };
      // Every browser has these; the jsdom CI pins (24.x) has not.
      if (!w.TextEncoder) w.TextEncoder = TextEncoder;
      if (!w.TextDecoder) w.TextDecoder = TextDecoder;
    },
  });
  for (let i = 0; i < 40; i++) await new Promise((resolve) => setTimeout(resolve, 1));
  return { asked, dom, doc: dom.window.document };
}

const names = ['Plain', '100%', 'a%20b', '50%25 off', 'C++', 'A & B #1', 'Bücher', "It's"];

const root = await open('/files', names);
check(root.asked[0] === '/', 'without a path the page lists the root');
const links = new Map([...root.doc.querySelectorAll('a.folder-link')].map((a) => [a.textContent, a.getAttribute('href')]));
check(links.size === names.length, 'every folder has a link');
root.dom.window.close();

for (const name of names) {
  const at = await open(links.get(name), names);
  check(at.asked[0] === '/' + name, `the link to "${name}" lists it (asked for ${JSON.stringify(at.asked[0])})`);
  const box = at.doc.querySelector('.select-item[data-type="file"]');
  if (check(!!box, '  and shows the book in it')) {
    box.checked = true;
    const picked = at.dom.window.getSelectedItems();
    check(picked[0]?.path === `/${name}/a 5% b.epub`, `  whose path is right when ticked (${picked[0]?.path})`);
  }
  at.dom.window.close();
}

console.log(failures ? `${failures} check(s) FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
