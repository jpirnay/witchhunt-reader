#!/usr/bin/env node
// Tests the File Manager's Delete dialog (src/network/html/FilesPage.html): what it says a folder holds
// before anything is deleted, that a folder with something in it is deleted only after that warning, and
// that it keeps asking while the reader answers that there is more to delete.
//
// The page is loaded into jsdom and runs its own scripts (includes resolved, no copy of the code). The
// reader is a fake with a card of its own: /api/files leaves dot names out and /delete refuses a folder
// that is not empty unless asked with recursive=1, as CrossPointWebServer does.
//
//   node test/web/delete_dialog_test.mjs <dir with node_modules/jsdom>
// (the folder CI installs jsdom into, see .github/workflows/ci.yml). Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/delete_dialog_test.mjs <dir with node_modules/jsdom>');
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

// ---- The fake reader ---------------------------------------------------------------------------

let card = new Set();       // the files, by path; a path that ends in '/' is a folder
let deletes = [];           // the form of every /delete request
let slices = 0;             // how many recursive requests are answered "more to delete" first
let offline = false;        // /delete finds no reader
let listing = null;         // when set, /api/files waits for this promise
let alerts = [];
let reloads = 0;

const below = (folder) => [...card].filter((p) => p.startsWith(folder + '/') && p !== folder + '/');
const isFolder = (p) => card.has(p + '/') || below(p).length > 0;

function children(folder) {
  const found = new Map();
  for (const p of below(folder === '/' ? '' : folder)) {
    const rest = p.slice(folder === '/' ? 1 : folder.length + 1);
    const name = rest.split('/')[0];
    if (name) found.set(name, rest.includes('/'));
  }
  return [...found].map(([name, isDirectory]) => ({ name, isDirectory, size: 1, isEpub: false }));
}

const reply = (status, body) => ({
  ok: status >= 200 && status < 300,
  status,
  json: async () => body,
  text: async () => String(body),
});

function handleDelete(form) {
  const recursive = form.get('recursive') === '1';
  if (recursive && !form.has('path')) return reply(400, "'recursive' takes one 'path'");
  const paths = form.has('paths') ? JSON.parse(form.get('paths')) : [form.get('path')];
  let failed = '';
  for (const p of paths) {
    if (isFolder(p)) {
      if (below(p).length > 0) {
        if (!recursive) {
          failed += p + ' (folder not empty); ';
          continue;
        }
        if (slices > 0) {
          slices--;
          return reply(202, 'More to delete: send the same request again');
        }
      }
      for (const q of below(p)) card.delete(q);
      card.delete(p + '/');
    } else if (!card.delete(p)) {
      failed += p + ' (not found); ';
    }
  }
  return failed ? reply(500, 'Failed to delete some items: ' + failed) : reply(200, 'All items deleted successfully');
}

const virtualConsole = new VirtualConsole();
// jsdom has no navigation: a reload is reported as an error of this kind.
virtualConsole.on('jsdomError', (e) => {
  if (/navigation/i.test(e.message)) reloads++;
});

const dom = new JSDOM(resolveIncludes(fs.readFileSync(path.join(HTML_DIR, 'FilesPage.html'), 'utf8')), {
  url: 'http://reader.test/files',
  runScripts: 'dangerously',
  virtualConsole,
  beforeParse(w) {
    w.fetch = async (u, init) => {
      const url = new URL(String(u), 'http://reader.test');
      if (url.pathname === '/api/files') {
        if (listing) await listing;
        return reply(200, children(url.searchParams.get('path') || '/').filter((e) => !e.name.startsWith('.')));
      }
      if (url.pathname === '/delete') {
        const form = new URLSearchParams(String(init.body));
        deletes.push(Object.fromEntries(form));
        await new Promise((resolve) => setTimeout(resolve, 0));  // as over a network: never in the same turn
        if (offline) throw new TypeError('Failed to fetch');
        return handleDelete(form);
      }
      return reply(404, '');
    };
    w.alert = (text) => alerts.push(String(text));
    // Every browser has these; the jsdom CI pins (24.x) has not.
    if (!w.TextEncoder) w.TextEncoder = TextEncoder;
    if (!w.TextDecoder) w.TextDecoder = TextDecoder;
  },
});
const w = dom.window;
const doc = w.document;
const run = (code) => new vm.Script(code).runInContext(dom.getInternalVMContext());

const settle = async () => {
  for (let i = 0; i < 20; i++) await new Promise((resolve) => setTimeout(resolve, 1));
};
await settle();
await settle();

// ---- The dialog as the user sees it --------------------------------------------------------------

const modal = doc.getElementById('deleteModal');
const isOpen = () => modal.classList.contains('open');
const listText = () => doc.getElementById('deleteItemList').textContent;
const button = () => modal.querySelector('.delete-btn-confirm');
const cancel = () => modal.querySelector('.delete-btn-cancel');
const warns = () => {
  const p = doc.getElementById('deleteFolderWarning');
  return !!p && !p.hidden;
};

function start(paths) {
  card = new Set(paths);
  deletes = [];
  alerts = [];
  reloads = 0;
  slices = 0;
  offline = false;
  listing = null;
}
const item = (p, folder) => ({ name: p.split('/').pop(), path: p, isFolder: folder });
async function ask(...items) {
  run(`openDeleteModalForItems(${JSON.stringify(items)})`);
  await settle();
}
async function press(b) {
  b.click();
  await settle();
}

console.log('- Files alone');
start(['/a.epub', '/b.epub', '/c.epub']);
await ask(item('/a.epub', false), item('/b.epub', false));
check(isOpen() && !warns() && !button().disabled, 'the dialog asks without a word about folders');
await press(button());
check(deletes.length === 1 && deletes[0].paths === '["/a.epub","/b.epub"]' && !deletes[0].recursive,
  'they go in one request');
check([...card].join() === '/c.epub' && reloads === 1, 'they are gone and the list is loaded again');

console.log('- A folder that holds something');
start(['/Old/a.epub', '/Old/b.epub', '/Old/In/c.epub', '/kept.epub']);
await ask(item('/Old', true));
check(/1 folder and 2 files/.test(listText()), `the dialog says what it holds (${listText()})`);
check(warns(), 'it warns that everything in the folder goes');
check(/everything/i.test(button().textContent), `so does the button (${button().textContent})`);
check(deletes.length === 0, 'nothing is deleted before the answer');
await press(cancel());
check(!isOpen() && deletes.length === 0 && card.size === 4 && reloads === 0, 'Cancel leaves it all as it was');
await ask(item('/Old', true));
await press(button());
check(deletes.length === 1 && deletes[0].path === '/Old' && deletes[0].recursive === '1',
  'the approved delete asks for the folder with its content');
check([...card].join() === '/kept.epub' && reloads === 1, 'the folder is gone and the list is loaded again');

console.log('- While the folder is looked into');
start(['/Old/a.epub']);
let listed;
listing = new Promise((resolve) => { listed = resolve; });
await ask(item('/Old', true));
check(button().disabled, 'Delete waits until the dialog can say what the folder holds');
await press(cancel());
await ask(item('/kept.epub', false));
listed();
listing = null;
await settle();
check(!/Old/.test(listText()) && !warns() && !button().disabled,
  'an answer for a dialog that was closed does not reach the next one');
await press(cancel());

console.log('- An empty folder');
start(['/Bare/']);
await ask(item('/Bare', true));
check(/empty/i.test(listText()) && !warns() && !button().disabled, 'the dialog says it is empty, without a warning');
await press(button());
check(deletes.length === 1 && !deletes[0].recursive && card.size === 0 && reloads === 1,
  'it goes without asking for its content');

console.log('- A folder with hidden files only');
start(['/Mac/.DS_Store', '/Empty/']);
await ask(item('/Mac', true), item('/Empty', true));
await press(button());
check(card.has('/Mac/.DS_Store'), 'hidden files are not deleted unannounced');
check(isOpen() && warns() && /hidden/i.test(listText()) && !/Empty/.test(listText()) && alerts.length === 0,
  'the dialog asks again about that folder and names the hidden files');
await press(button());
check(card.size === 0 && deletes.at(-1).recursive === '1' && reloads === 1, 'approved, it goes with them');

start(['/Mac/.DS_Store', '/Empty/']);
await ask(item('/Mac', true), item('/Empty', true));
await press(button());
await press(cancel());
check(!isOpen() && card.has('/Mac/.DS_Store') && reloads === 1, 'cancelled, the list still shows what did go');

console.log('- A folder that takes the reader several answers');
start(['/Big/a.epub', '/b.epub']);
slices = 3;
await ask(item('/Big', true), item('/b.epub', false));
await press(button());
check(deletes.filter((d) => d.path === '/Big' && d.recursive === '1').length === 4,
  'the page asks again while there is more to delete');
check(card.size === 0 && reloads === 1 && alerts.length === 0, 'then everything is gone');

start(['/Big/a.epub']);
slices = 1e9;
await ask(item('/Big', true));
button().click();
await settle();
check(button().disabled && /deleting/i.test(button().textContent), 'the dialog says that it is deleting');
await press(cancel());
const asked = deletes.length;
await settle();
check(deletes.length === asked && reloads === 1, 'Cancel stops it and shows what is left');

console.log('- When it goes wrong');
start(['/Old/a.epub']);
await ask(item('/Old', true));
offline = true;
await press(button());
check(alerts.length === 1 && reloads === 1, 'a lost connection is said, and the list loaded again');

start(['/Old/a.epub']);
await ask(item('/gone.epub', false), item('/Old', true));
await press(button());
check(alerts.length === 1 && /gone\.epub \(not found\)/.test(alerts[0]) && card.size === 0 && reloads === 1,
  'one item that fails is named and the others still go');

dom.window.close();
console.log(failures ? `${failures} check(s) FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
