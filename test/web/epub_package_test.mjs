#!/usr/bin/env node
// Tests how the web pages find a book's package document (its .opf). META-INF/container.xml gives the path as an
// address, so a folder "My Book" is "My%20Book" there; some books give the name in the zip as it is. Asked are all that
// look for it: the File Manager's optimizer and image picker (FilesPage.html), its Details dialog
// (js/metadata-editor.js) and the organize-by-author plugin. The Font Manager's reading of a book has its own test,
// epub_fonts_test.mjs.
//
//   node test/web/epub_package_test.mjs <dir with node_modules/jsdom and node_modules/jszip>
// (the folder CI installs them into, see .github/workflows/ci.yml). Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/epub_package_test.mjs <dir with node_modules/jsdom and node_modules/jszip>');
  process.exit(2);
}
const require = createRequire(path.join(path.resolve(deps), 'noop.js'));
const { JSDOM, VirtualConsole } = require('jsdom');
const JSZip = require('jszip');

const REPO = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const HTML_DIR = path.join(REPO, 'src', 'network', 'html');

let failures = 0;
function same(actual, expected, what) {
  const ok = actual === expected;
  console.log((ok ? 'ok   ' : 'FAIL ') + what + (ok ? '' : ` (got ${JSON.stringify(actual)}, want ${JSON.stringify(expected)})`));
  if (!ok) failures++;
}

// What the page's start-up asks a device that is not there is not under test.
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

// ---- The books ------------------------------------------------------------------------------------------------------

const PACKAGE = (path) => `<rootfile full-path="${path}" media-type="application/oebps-package+xml"/>`;

// Each names its package document's path in container.xml, and holds documents at the paths of `opfs`, each with an
// author of its own. The right one is "Wanted Author"'s; its spine shows b.png before a.png.
const BOOKS = [
  ['a path without escapes', 'OEBPS/content.opf', { 'OEBPS/content.opf': 'Wanted Author' }],
  ['a space as %20', 'My%20Book/content.opf', { 'A/other.opf': 'Other', 'My Book/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' }],
  ['letters past ASCII, # and a comma', 'B%C3%BCcher%23%2C/content.opf',
    { 'A/other.opf': 'Other', 'Bücher#,/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' }],
  ['the name in the zip as it is, before the decoded one', 'My%20Book/content.opf',
    { 'My Book/content.opf': 'Other', 'My%20Book/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' }],
  ['a % that is no escape beside one that is', '100%/My%20Book/content.opf',
    { 'A/other.opf': 'Other', '100%/My Book/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' }],
  ['a backslash', 'O\\content.opf', { 'A/other.opf': 'Other', 'O/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' }, undefined, 'no plugin'],
  ['an & in the XML', 'You &amp; Me/content.opf',
    { 'A/other.opf': 'Other', 'You & Me/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' }],
  // Other renditions may be listed beside it, before it too (OCF 2.0.1, 3.5.1).
  ['a PDF of the book listed first', 'O/content.opf', { 'A/other.opf': 'Other', 'O/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' },
    '<rootfile full-path="book.pdf" media-type="application/pdf"/>' + PACKAGE('O/content.opf')],
  ['two package documents, the first is the book', 'O/content.opf', { 'A/other.opf': 'Other', 'O/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' },
    PACKAGE('O/content.opf') + PACKAGE('Z/other.opf')],
  ['no media-type', 'O/content.opf', { 'A/other.opf': 'Other', 'O/content.opf': 'Wanted Author', 'Z/other.opf': 'Other' },
    '<rootfile full-path="O/content.opf"/><rootfile full-path="Z/other.opf"/>'],
];

async function makeBook(fullPath, opfs, rootfiles = PACKAGE(fullPath)) {
  const zip = new JSZip();
  zip.file('mimetype', 'application/epub+zip');
  zip.file('META-INF/container.xml', '<?xml version="1.0"?><container version="1.0" ' +
    'xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles>' + rootfiles + '</rootfiles></container>');
  for (const [name, author] of Object.entries(opfs)) {
    const pictures = author === 'Wanted Author' ? ['b', 'a'] : ['a', 'b'];
    zip.file(name, `<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="2.0">
      <metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:title>T</dc:title><dc:creator>${author}</dc:creator>
      </metadata><manifest><item id="c" href="c.xhtml" media-type="application/xhtml+xml"/></manifest>
      <spine><itemref idref="c"/></spine></package>`);
    zip.file(name.replace(/[^/]*$/, 'c.xhtml'), '<html xmlns="http://www.w3.org/1999/xhtml"><body>' +
      pictures.map((p) => `<img src="${p}.png"/>`).join('') + '</body></html>');
  }
  zip.file('a.png', 'a');
  zip.file('b.png', 'b');
  zip.file('book.pdf', '%PDF-');
  return zip.generateAsync({ type: 'uint8array' });
}

// ---- The File Manager, with a device that holds one book and cannot read its metadata itself ------------------------

let bookBytes = null;
const answers = (url) => {
  if (url.startsWith('/api/files')) return { json: [{ name: 'Book.epub', isDirectory: false, isEpub: true }] };
  if (url.startsWith('/download')) return { bytes: bookBytes };
  return null;
};

const html = resolveIncludes(fs.readFileSync(path.join(HTML_DIR, 'FilesPage.html'), 'utf8'));
const main = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)].map((m) => m[1])
  .reduce((a, b) => (b.length > a.length ? b : a), '');
const dom = new JSDOM(html, { url: 'http://127.0.0.1:8770/files', runScripts: 'outside-only', virtualConsole: new VirtualConsole() });
const w = dom.window;
w.alert = () => {};
w.setImmediate = setImmediate;  // JSZip's, which jsdom's messages never satisfy
w.clearImmediate = clearImmediate;
if (!w.TextEncoder) w.TextEncoder = TextEncoder;  // every browser has these; the jsdom CI pins has not
if (!w.TextDecoder) w.TextDecoder = TextDecoder;
w.fetch = async (url) => {
  const answer = answers(String(url));
  if (!answer) return { ok: false, status: 503, text: async () => '', json: async () => ({}) };
  return {
    ok: true,
    status: 200,
    json: async () => answer.json,
    text: async () => JSON.stringify(answer.json),
    blob: async () => answer.bytes,
  };
};
const run = (code) => new vm.Script(code).runInContext(dom.getInternalVMContext());
w.JSZip = { loadAsync: (bytes) => JSZip.loadAsync(bytes) };
run(main);
run(fs.readFileSync(path.join(HTML_DIR, 'js', 'metadata-editor.js'), 'utf8'));
// The pictures are no pictures, and jsdom draws none.
run(`URL.createObjectURL = () => 'blob:picture';
  getImageDimensions = async () => ({ width: 300, height: 300 });
  isSeparatorImage = async () => false;`);

async function until(done) {
  for (let i = 0; i < 400 && !done(); i++) await new Promise((resolve) => setTimeout(resolve, 5));
  return done();
}

async function detailsAuthor() {
  w.MetadataEditor.open('/Book.epub', () => {});
  const dialog = w.document.querySelector('body > .modal-overlay:last-child');
  const form = dialog.querySelector('#md-form');
  await until(() => dialog.querySelector('#md-f-author') || /Could not/.test(form.textContent));
  const author = dialog.querySelector('#md-f-author');
  const shown = author ? author.value : form.textContent;
  dialog.querySelector('#md-close').click();
  return shown;
}

const plugin = fs.readFileSync(path.join(REPO, 'plugins', 'organize-by-author', 'plugin.js'), 'utf8');
async function pluginAuthor() {
  const container = w.document.createElement('div');
  run(plugin);
  w.CrossPoint._pending(container, { title: 'Organize by Author', currentPath: '/' });
  container.querySelector('#oba-scan').click();
  const row = await until(() => container.querySelectorAll('#oba-out tr')[1]);
  return row ? row.cells[1].textContent + ', ' + row.cells[2].textContent : container.textContent;
}

for (const [what, fullPath, opfs, rootfiles, noPlugin] of BOOKS) {
  console.log('- ' + what);
  bookBytes = await makeBook(fullPath, opfs, rootfiles);
  const wanted = Object.keys(opfs).find((name) => opfs[name] === 'Wanted Author');
  same(await w.findOPFPath(await JSZip.loadAsync(bookBytes)), wanted, 'the optimizer finds it');
  same((await w.extractImagesForPreview(bookBytes)).map((image) => image.path).join(), 'b.png,a.png',
    'the image picker shows the pictures in its order');
  same(await detailsAuthor(), 'Wanted Author', 'the Details dialog shows its author');
  // The plugin has a lookup of its own, which takes a backslash for a letter.
  if (!noPlugin) same(await pluginAuthor(), 'Wanted Author, in book', 'organize-by-author files the book under its author');
}

console.log('- pictures and chapters with escaped names');
{
  const zip = new JSZip();
  zip.file('META-INF/container.xml', `<container><rootfiles>${PACKAGE('O/content.opf')}</rootfiles></container>`);
  zip.file('O/content.opf', `<package xmlns="http://www.idpf.org/2007/opf" version="3.0"><manifest>
    <item id="front" href="img/das%20Bild.jpg" media-type="image/jpeg" properties="cover-image"/>
    <item id="one" href="text/kapitel%201.xhtml" media-type="application/xhtml+xml"/>
    <item id="two" href="./text/2.xhtml" media-type="application/xhtml+xml"/>
    </manifest><spine><itemref idref="one"/><itemref idref="two"/></spine></package>`);
  const pageOf = (...pictures) => `<html><body>${pictures.map((src) => `<img src="${src}"/>`).join('')}</body></html>`;
  for (const name of ['O/img/das Bild.jpg', 'O/text/11.jpg', 'O/text/1.jpg', 'O/img/zwölf.jpg', 'O/img/last.jpg']) zip.file(name, name);
  zip.file('O/text/kapitel 1.xhtml', pageOf('../img/zw%C3%B6lf.jpg', '1.jpg'));
  zip.file('O/text/2.xhtml', pageOf('./11.jpg', '/img/last.jpg'));
  const shown = await w.extractImagesForPreview(await zip.generateAsync({ type: 'uint8array' }));
  same(shown.map((image) => image.name).join(), 'zwölf.jpg,1.jpg,11.jpg,last.jpg,das Bild.jpg',
    'the image picker shows the pictures in reading order, the ones on no page last');
  same(shown.filter((image) => image.isCover).map((image) => image.name).join(), 'das Bild.jpg', 'and knows the cover');

  // The names in the zip have the escapes too.
  const raw = new JSZip();
  for (const name of Object.keys(zip.files)) {
    if (zip.files[name].dir) continue;
    raw.file(name.replace('das Bild', 'das%20Bild').replace('kapitel 1', 'kapitel%201').replace('zwölf', 'zw%C3%B6lf'),
      await zip.files[name].async('string'));
  }
  const shownRaw = await w.extractImagesForPreview(await raw.generateAsync({ type: 'uint8array' }));
  same(shownRaw.map((image) => (image.isCover ? '*' : '') + image.name).join(),
    'zw%C3%B6lf.jpg,1.jpg,11.jpg,last.jpg,*das%20Bild.jpg', 'also where the zip has the names as they are written');
}

console.log('- names with backslashes in the zip, as some Windows programs write them');
{
  const zip = await JSZip.loadAsync(await makeBook('My%20Book/content.opf', { 'A/other.opf': 'Other', 'My Book/content.opf': 'Wanted Author' }));
  const back = new JSZip();
  for (const [name, file] of Object.entries(zip.files)) if (!file.dir) back.file(name.replaceAll('/', '\\'), await file.async('string'));
  bookBytes = await back.generateAsync({ type: 'uint8array' });
  same(await detailsAuthor(), 'Wanted Author', 'the Details dialog shows its author');
  same((await w.extractImagesForPreview(bookBytes)).map((image) => image.path).join(), 'b.png,a.png', 'the image picker shows the pictures in its order');
}

console.log('- books that name none');
{
  const zip = new JSZip();
  zip.file('Only/one.opf', '<package/>');
  same(await w.findOPFPath(zip), 'Only/one.opf', 'without a container.xml the optimizer takes the .opf there is');
  bookBytes = await makeBook('Gone%ZZ/content.opf', { 'A/other.opf': 'Other' });
  same(await w.findOPFPath(await JSZip.loadAsync(bookBytes)), 'A/other.opf', 'and where it names one that is not there');
  same(/no OPF in the book/.test(await detailsAuthor()), true, 'the Details dialog says so');
}

dom.window.close();
console.log(failures ? `${failures} check(s) FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
