#!/usr/bin/env node
// Tests the File Manager's conversion of Kindle books to EPUB (src/network/html/js/mobi-converter.js, which reads them
// with js/foliate-mobi.js):
//
//   * the converter alone, on the books of test/web/fixtures/mobi and on damaged copies: the text, the links, the table of
//     contents, the pictures, and that every file of the EPUB is well-formed XML and is listed;
//   * the File Manager's upload: what goes to the card, and what is said about a book that cannot be converted;
//   * its Optimize action on Kindle books already on the card, above all when the original is deleted.
//
// The page is loaded into jsdom and runs its own scripts (includes resolved, no copy of the code); fetch and the uploads
// are fakes that keep a card in memory. jsdom loads no modules, so foliate-mobi.js runs as a plain script there.
//
//   node test/web/mobi_converter_test.mjs <dir with node_modules/jsdom and node_modules/jszip> [book.azw3 ...]
// (the folder CI installs them into, see .github/workflows/ci.yml). Books given are converted too, and their EPUBs get the
// checks that need no original. Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const [deps, ...moreBooks] = process.argv.slice(2);
if (!deps) {
  console.error('usage: node test/web/mobi_converter_test.mjs <dir with node_modules/jsdom and node_modules/jszip> [book.azw3 ...]');
  process.exit(2);
}
const requireFromDeps = createRequire(path.join(path.resolve(deps), 'noop.js'));
const { JSDOM, VirtualConsole } = requireFromDeps('jsdom');
const JSZip = requireFromDeps('jszip');

const HERE = path.dirname(fileURLToPath(import.meta.url));
const HTML_DIR = path.resolve(HERE, '..', '..', 'src', 'network', 'html');
const script = (name) => fs.readFileSync(path.join(HTML_DIR, 'js', name), 'utf8');
const CONVERTER = script('mobi-converter.js');
const PARSER = `(() => { ${script('foliate-mobi.js').replace(/^export (?=const|class)/gm, '')}\n return { MOBI, isMOBI }; })()`;
const JSZIP = script('jszip.min.js');

let failures = 0;
function check(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
  return ok;
}
function same(actual, expected, what) {
  const [a, b] = [actual, expected].map((v) => JSON.stringify(v));
  check(a === b, what + (a === b ? '' : ` (got ${a}, want ${b})`));
}

// Unhandled rejections from the page's start-up (requests the fake refuses) are not under test.
process.on('unhandledRejection', () => {});

const fixture = (name) => fs.readFileSync(path.join(HERE, 'fixtures', 'mobi', name));
const AZW3 = fixture('sample.azw3');
const MOBI6 = fixture('sample.mobi');
const CHAPTERS = fixture('sample.txt').toString().trim().split('\n');

// ---------------------------------------------------------------------------------------------
// The page, with a card in memory
// ---------------------------------------------------------------------------------------------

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
const PAGE = resolveIncludes(fs.readFileSync(path.join(HTML_DIR, 'FilesPage.html'), 'utf8'));

const tick = () => new Promise((resolve) => setTimeout(resolve, 5));
async function until(condition, ms = 10000) {
  for (const end = Date.now() + ms; Date.now() < end; await tick()) if (condition()) return true;
  return !!condition();
}
const bytesOf = (w, blob) => new Promise((resolve, reject) => {
  const reader = new w.FileReader();
  reader.onload = () => resolve(Buffer.from(new Uint8Array(reader.result)));
  reader.onerror = () => reject(reader.error);
  reader.readAsArrayBuffer(blob);
});

// `card` maps the path of a file to its bytes. `uploadsCutTo`: how much of an upload arrives. `converter` is 'missing'
// for one that cannot be loaded.
async function openPage({ card = {}, uploadsCutTo = Infinity, deleteStatus = 200, converter = 'ok' } = {}) {
  const page = { card, uploads: [], deletes: [], scripts: 0 };
  const store = (folder, name, bytes) => {
    page.uploads.push({ folder, name, bytes });
    card[(folder === '/' ? '' : folder) + '/' + name] = bytes.subarray(0, uploadsCutTo);
  };
  const dom = new JSDOM(PAGE, {
    url: 'http://reader.test/files',
    runScripts: 'dangerously',
    virtualConsole: new VirtualConsole(),
    beforeParse(w) {
      w.fetch = async (u, init = {}) => {
        const url = new URL(u, 'http://reader.test');
        const at = url.searchParams.get('path');
        if (url.pathname === '/api/files') {
          const prefix = at === '/' ? '/' : at + '/';
          const names = Object.keys(card).filter((p) => p.startsWith(prefix) && !p.slice(prefix.length).includes('/'));
          return { ok: true, status: 200, json: async () => names.map((p) => ({ name: p.slice(prefix.length), size: card[p].length, isDirectory: false })) };
        }
        if (url.pathname === '/download' && card[at]) {
          return { ok: true, status: 200, blob: async () => new w.Blob([new w.Uint8Array(card[at])]) };
        }
        if (url.pathname === '/delete') {
          const paths = JSON.parse(new URLSearchParams(init.body).get('paths'));
          page.deletes.push(...paths);
          if (deleteStatus === 200) paths.forEach((p) => delete card[p]);
          return { ok: deleteStatus === 200, status: deleteStatus, text: async () => '' };
        }
        return { ok: false, status: 404, json: async () => ({}), text: async () => '' };
      };
      w.WebSocket = class {  // refused, so uploads go by HTTP
        constructor() { this.readyState = 3; w.setTimeout(() => this.onerror({}), 0); }
        close() {}
      };
      w.XMLHttpRequest = class {
        constructor() { this.upload = {}; }
        open(method, u) { this.folder = new URL(u, 'http://reader.test').searchParams.get('path'); }
        async send(body) {
          const file = body.get('file');
          store(this.folder, file.name, await bytesOf(w, file));
          this.status = 200;
          this.onload();
        }
        abort() {}
      };
      w.alert = () => {};
      // JSZip's own stand-in for setImmediate waits for message events that jsdom does not satisfy.
      Object.assign(w, { setImmediate, clearImmediate, DecompressionStream, Response, HostEncoder: TextEncoder, HostDecoder: TextDecoder });
      w.CSS = { escape: (s) => String(s).replace(/[^\w-]/g, (c) => '\\' + c) };
      // Older jsdom has neither. What they hand out must be the window's own Uint8Array, which JSZip checks for.
      w.eval(`window.TextEncoder ||= class { encode(text = '') { return Uint8Array.from(new HostEncoder().encode(String(text))); } };
        window.TextDecoder ||= class {
          constructor(...args) { this.host = new HostDecoder(...args); }
          decode(...args) { return this.host.decode(...args); }
        };`);
      const { prototype } = w.Blob;
      if (!prototype.arrayBuffer) prototype.arrayBuffer = async function () { return new w.Uint8Array(await bytesOf(w, this)).buffer; };
      if (!prototype.stream) {
        prototype.stream = function () {
          return new ReadableStream({ start: async (to) => { to.enqueue(new Uint8Array(await bytesOf(w, this))); to.close(); } });
        };
      }
    }
  });
  const w = dom.window;
  const run = (code) => new vm.Script(code).runInContext(dom.getInternalVMContext());
  run(JSZIP);
  // Pictures are not under test, and need a canvas.
  run(`processImage = async (data) => ({ parts: [{ data, suffix: '', width: 0, height: 0, size: data.byteLength }],
    meta: { origW: 0, origH: 0, origSize: data.byteLength, wasSplit: false, splitCount: 0, rotated: false, finalW: 0, finalH: 0, finalSize: data.byteLength } });`);
  const append = w.document.head.appendChild.bind(w.document.head);
  w.document.head.appendChild = (node) => {
    if (!/\/js\/mobi-converter\.js$/.test(node.src || '')) return append(node);
    page.scripts++;
    w.setTimeout(() => {
      if (converter !== 'ok') return node.onerror();
      run(CONVERTER);
      w.MobiConverter.loadParser = async () => run(PARSER);
      node.onload();
    }, 0);
    return node;
  };
  await tick();
  return Object.assign(page, {
    w, run, close: () => w.close(),
    el: (id) => w.document.getElementById(id),
    file: (bytes, name) => new w.File([new w.Uint8Array(bytes)], name)
  });
}

// ---------------------------------------------------------------------------------------------
// Changed copies of the books
// ---------------------------------------------------------------------------------------------

function records(book) {
  const count = book.readUInt16BE(76);
  const at = (i) => (i < count ? book.readUInt32BE(78 + 8 * i) : book.length);
  return Array.from({ length: count }, (_, i) => Buffer.from(book.subarray(at(i), at(i + 1))));
}
function withRecords(book, list) {
  const head = Buffer.alloc(78 + 8 * list.length + 2);
  book.copy(head, 0, 0, 76);
  head.writeUInt16BE(list.length, 76);
  let at = head.length;
  list.forEach((r, i) => { head.writeUInt32BE(at, 78 + 8 * i); head.writeUInt32BE(i, 82 + 8 * i); at += r.length; });
  return Buffer.concat([head, ...list]);
}
function withHeader(book, change) {
  const list = records(book);
  change(list[0]);
  return withRecords(book, list);
}
// The book with its text changed and no longer compressed. The text keeps its length, or no position in it would be right.
async function withText(page, book, change) {
  const { MOBI } = await page.w.MobiConverter.loadParser();
  const { mobi } = Object.assign({}, await new MOBI({}).open(page.file(book, 'x')));
  const count = mobi.headers.palmdoc.numTextRecords;
  const parts = [];
  for (let i = 0; i < count; i++) parts.push(Buffer.from(await mobi.loadText(i)));
  const before = Buffer.concat(parts);
  const after = Buffer.from(change(before.toString('latin1')), 'latin1');
  if (after.length !== before.length || after.equals(before)) throw new Error('test: the change must keep the length, and change something');
  const list = records(book);
  let at = 0;
  parts.forEach((p, i) => { list[i + 1] = after.subarray(at, at += p.length); });
  list[0].writeUInt16BE(1, 0);     // no compression
  list[0].writeUInt32BE(0, 240);   // nothing behind a record's text
  return withRecords(book, list);
}
const swap = (from, to) => (text) => text.split(from).join(to.padEnd(from.length));

// ---------------------------------------------------------------------------------------------
// The EPUB that comes out
// ---------------------------------------------------------------------------------------------

const squeeze = (text) => text.replace(/\s+/g, '');
const { DOMParser } = new JSDOM('').window;

async function readEpub(bytes) {
  const zip = await JSZip.loadAsync(bytes);
  const problems = [];
  const xml = async (name) => {
    const doc = new DOMParser().parseFromString(await zip.file(name).async('string'), 'application/xml');
    if (doc.querySelector('parsererror')) problems.push(name + ' is not well-formed');
    return doc;
  };
  const opf = await xml('OEBPS/content.opf');
  const items = [...opf.querySelectorAll('manifest > item')].map((i) => ({
    id: i.getAttribute('id'), path: 'OEBPS/' + i.getAttribute('href'), type: i.getAttribute('media-type'), properties: i.getAttribute('properties')
  }));
  const listed = new Set(items.map((i) => i.path));
  for (const name of Object.keys(zip.files)) {
    if (name.startsWith('OEBPS/') && !zip.files[name].dir && name !== 'OEBPS/content.opf' && !listed.has(name)) problems.push(name + ' is not in the manifest');
  }
  for (const name of listed) if (!zip.file(name)) problems.push(name + ' is in the manifest only');
  const spine = [...opf.querySelectorAll('spine > itemref')].map((r) => items.find((i) => i.id === r.getAttribute('idref')).path);
  const docs = new Map();
  for (const item of items) if (item.type === 'application/xhtml+xml') docs.set(item.path, await xml(item.path));
  const lead = (from, href) => {
    const url = new URL(href, 'http://book/' + from);
    const name = decodeURIComponent(url.pathname.slice(1));
    const id = decodeURIComponent(url.hash.slice(1));
    const doc = docs.get(name);
    return { name, id, el: id && doc ? [...doc.querySelectorAll('[id]')].find((e) => e.getAttribute('id') === id) : null };
  };
  for (const [name, doc] of docs) {
    const seen = new Set();
    for (const el of doc.querySelectorAll('*')) {
      const id = el.getAttribute('id');
      if (id && seen.has(id)) problems.push(`${name} has the id ${id} twice`);
      if (id) seen.add(id);
      for (const a of el.attributes) {
        if (/kindle:|filepos|recindex/.test(a.name + '=' + a.value)) problems.push(`${name}: ${a.name}="${a.value}" was left`);
        if (!/^(src|href|xlink:href)$/.test(a.name) || /^[a-z]+:/i.test(a.value)) continue;
        const to = lead(name, a.value);
        if (!zip.file(to.name) || (to.id && !to.el)) problems.push(`${name}: ${a.value} leads nowhere`);
      }
    }
  }
  const css = {};
  for (const item of items.filter((i) => i.type === 'text/css')) {
    css[item.path] = await zip.file(item.path).async('string');
    for (const [, href] of css[item.path].matchAll(/url\(["']?([^"')]+)/g)) if (!zip.file(lead(item.path, href).name)) problems.push(`${item.path}: ${href} leads nowhere`);
  }
  const nav = items.find((i) => i.properties === 'nav').path;
  const entries = (ol) => (ol ? [...ol.children].map((li) => {
    const a = li.querySelector('a, span');
    return { label: a.textContent, to: a.hasAttribute('href') ? lead(nav, a.getAttribute('href')) : null, children: entries([...li.children].find((c) => c.localName === 'ol')) };
  }) : []);
  const chapters = spine.filter((name) => !name.endsWith('/cover.xhtml')).map((name) => docs.get(name));
  return {
    zip, opf, items, spine, docs, chapters, css, problems, lead,
    toc: entries(docs.get(nav).querySelector('ol')),
    text: chapters.map((doc) => squeeze(doc.querySelector('body').textContent)),
    find: (selector, text) => chapters.flatMap((doc) => [...doc.querySelectorAll(selector)]).find((el) => el.textContent.includes(text))
  };
}

const pictures = (epub) => epub.chapters.flatMap((doc) => [...doc.querySelectorAll('img')]).length;

async function convertOn(page, bytes, name = 'A Book.azw3', options) {
  const file = await (await page.run('loadMobiConverter()')).convert(page.file(bytes, name), options);
  return { file, epub: await readEpub(await bytesOf(page.w, file)) };
}
async function refusal(page, bytes, options) {
  try { await convertOn(page, bytes, undefined, options); } catch (e) { return e.message; }
  return 'converted';
}
// The text of the page from where an entry of the contents leads.
function textFrom(to) {
  const doc = to.el.ownerDocument;
  const range = doc.createRange();
  range.setStartBefore(to.el);
  range.setEndAfter(doc.querySelector('body').lastChild);
  return range.toString().trim();
}

const page = await openPage();

console.log('- the converter');
let palmDocText = null;
for (const [name, what] of [['sample.azw3', 'AZW3 (KF8)'], ['sample.mobi', 'MOBI'], ['sample-huff.mobi', 'MOBI in HUFF/CDIC']]) {
  const { file, epub } = await convertOn(page, fixture(name), name);
  console.log(`  ${what}`);
  same(file.name, name.replace(/\.\w+$/, '.epub'), 'the EPUB keeps the name');
  same(epub.problems, [], 'every file is well formed and listed, and every address in it leads somewhere');
  const text = epub.text.join('');
  check(text.startsWith(CHAPTERS.join('')), 'the text is that of the book');
  const flat = epub.toc.flatMap((e) => [e.label, ...e.children.map((c) => '- ' + c.label)]);
  const sub = name.endsWith('.azw3') ? '- ' : '';  // Calibre's MOBI lists them without levels
  same(flat, ['Part One', sub + 'A Smaller & Nested Heading', 'Part Two', sub + 'Back and Forth', 'Notes'], 'the contents are complete');
  const entry = (label) => epub.toc.flatMap((e) => [e, ...e.children]).find((e) => e.label === label);
  check(textFrom(entry('A Smaller & Nested Heading').to).startsWith('A Smaller Heading'), 'and lead to the headings');
  check(textFrom(entry('Back and Forth').to).startsWith('Back and Forth'), 'in the middle of a chapter too');
  const note = epub.find('a', '1');
  const chapterOf = (el) => [...epub.docs].find(([, d]) => d === el.ownerDocument)[0];
  const noteAt = epub.lead(chapterOf(note), note.getAttribute('href'));
  check(textFrom(noteAt).startsWith('The only note.'), 'the note mark leads to the note');
  check(textFrom(epub.lead(noteAt.name, epub.find('a', 'Back').getAttribute('href'))).startsWith('1'), 'and the note back to its mark');
  same(epub.find('a', 'elsewhere').getAttribute('href'), 'https://example.org/', 'a link out of the book stays');
  same(pictures(epub), name.endsWith('.azw3') ? 2 : 3, 'the pictures are there');  // the MOBI has one of the drawing
  same(epub.items.filter((i) => i.properties === 'cover-image').length, 1, 'the cover is named');
  check(epub.spine[0].endsWith('/cover.xhtml'), 'and has a page');
  const meta = (tag) => [...epub.opf.getElementsByTagNameNS('*', tag)].map((e) => e.textContent);
  same([meta('title'), meta('creator'), meta('language'), meta('publisher')],
    [['Sample & Test'], ['Ann Author', 'Ben Writer'], ['de'], ['Nobody']], 'title, authors, language and publisher are the book\'s');
  if (name === 'sample.mobi') palmDocText = text;
  if (name === 'sample-huff.mobi') same(text, palmDocText, 'the text is the same as from the other compression');
  if (name.endsWith('.mobi')) {
    check(/text-indent:-[\d.]+\w+;margin-left:[\d.]/.test(epub.find('p', 'Hanging').getAttribute('style')), 'a hanging indent stays on the page');
    check(/margin-top:[1-9]/.test(epub.find('p', 'After a gap').getAttribute('style')), 'a gap above a paragraph stays');
    check(!/margin-top:[1-9]/.test(epub.find('p', 'The ferry left').getAttribute('style')), 'and there is none where the book has none');
    same(epub.find('p', 'After a gap').querySelectorAll('br').length, 1, 'a break, which is written <br></br>, is one break');
  } else {
    const font = epub.items.find((i) => i.type === 'font/ttf');
    check(font && Object.values(epub.css).some((c) => c.includes(font.path.slice('OEBPS/'.length))), 'the style sheet names the embedded font');
    same((await epub.zip.file(font.path).async('nodebuffer')).subarray(0, 4).toString('hex'), '00010000', 'which is a font again');
    check(epub.chapters.some((d) => d.getElementsByTagNameNS('http://www.w3.org/2000/svg', 'rect').length === 1), 'the drawing is there');
  }
}

console.log('- books that are not as they should be');
{
  const protect = (header) => header.writeUInt16BE(2, 12);
  for (const book of [AZW3, MOBI6]) {
    same(await refusal(page, withHeader(book, protect)), 'it is copy-protected (DRM) and cannot be converted', 'a protected book is refused, with the reason');
  }
  same(await refusal(page, Buffer.from('CONT' + ' '.repeat(400))), 'it is not a MOBI or AZW3 book', 'so is another Kindle format');
  same(await refusal(page, Buffer.alloc(0)), 'it is not a MOBI or AZW3 book', 'and an empty file');
  for (const book of [AZW3, MOBI6]) {
    check(/^it could not be converted: /.test(await refusal(page, book.subarray(0, book.length >> 2))), 'a download that broke off gives an error');
  }
  same(await refusal(page, AZW3, { isCancelled: () => true }), 'Cancelled by user', 'Cancel stops the conversion');

  // An end tag that is missing, an entity XML does not know, <a/>, and a prefix of no namespace.
  const broken = await withText(page, AZW3, (t) => [['</i>', ''], ['</blockquote>', '<a/>&nbsp;'], [' alt="A dot"', ' x:alt="dot"']]
    .reduce((text, [from, to]) => swap(from, to)(text), t));
  const { epub } = await convertOn(page, broken).catch(() => ({}));
  check(!!epub, 'an AZW3 with a chapter that is no XHTML is converted');
  if (epub) {
    same(epub.problems, [], 'to files that are');
    same(epub.text.join('').slice(0, CHAPTERS.join('').length), CHAPTERS.join(''), 'with all of its text');
    same(epub.toc.length, 3, 'and its contents');
  }

  const control = await withText(page, MOBI6, swap('nobody', 'n\u00c2\u0085y  '));
  check((await convertOn(page, control)).epub.text.join('').includes('n…y'), 'a control code is the character that Windows-1252 has there');
  const dead = await withText(page, MOBI6, (t) => t.replace(/recindex="0*1"/, (m) => m.replace(/\d+/, (n) => '9'.repeat(n.length))));
  const deadEpub = (await convertOn(page, dead)).epub;
  same([deadEpub.problems, pictures(deadEpub)], [[], 2], 'a picture that is not in the file is left out');

  const noIndex = withHeader(MOBI6, (header) => header.writeUInt32BE(0xffffffff, 244));
  same((await convertOn(page, noIndex)).epub.toc.map((e) => e.label),
    ['Part One', 'A Smaller & Nested Heading', 'Part Two', 'Back and Forth', 'Notes'], 'with no index the contents come from the book\'s contents page');
}
page.close();

for (const [i, name] of moreBooks.entries()) {
  const other = await openPage();
  const { epub } = await convertOn(other, fs.readFileSync(name), 'x.azw3').catch((e) => ({ epub: { problems: [e.message], toc: [], text: [] } }));
  same(epub.problems, [], `book ${i + 1}: ${epub.text.length} chapters, ${epub.text.join('').length} characters, ${epub.toc.length} entries at the top of the contents`);
  other.close();
}

// ---------------------------------------------------------------------------------------------

function startUpload(on, files) {
  Object.defineProperty(on.el('fileInput'), 'files', { value: files.map(([b, n]) => on.file(b, n)), configurable: true });
  on.w.validateFile();
  on.w.uploadFile();
}
const isEpub = async (bytes) => (await JSZip.loadAsync(bytes)).file('OEBPS/content.opf') !== null;

console.log('- File Manager uploads');
{
  const on = await openPage();
  startUpload(on, [[MOBI6, 'One.mobi'], [Buffer.from('PK'), 'book.xtc'], [AZW3, 'Two.AZW3']]);
  check(!on.el('kindleInfo').hidden, 'the dialog says that Kindle books are converted');
  check(await until(() => /^All uploads complete/.test(on.el('progress-text').textContent)), 'Kindle books and others upload together');
  same(on.uploads.map((u) => u.name), ['One.epub', 'book.xtc', 'Two.epub'], 'the Kindle books as EPUBs');
  check(await isEpub(on.uploads[0].bytes) && await isEpub(on.uploads[2].bytes), 'which they are');
  same(on.scripts, 1, 'the converter is loaded once');
  on.w.openUploadModal();
  check(on.el('kindleInfo').hidden, 'and the next time the dialog opens it says nothing of them');
  on.close();
}
{
  const on = await openPage();
  startUpload(on, [[Buffer.from('PK'), 'book.xtc']]);
  check(on.el('kindleInfo').hidden, 'nothing is said about Kindle books when there are none');
  await until(() => on.uploads.length);
  same(on.scripts, 0, 'nor is the converter loaded');
  on.close();
}
{
  const on = await openPage();
  startUpload(on, [[withHeader(AZW3, (h) => h.writeUInt16BE(2, 12)), 'Locked.azw3'], [MOBI6, 'Open.mobi']]);
  await until(() => on.el('failedUploadsBanner').classList.contains('show'));
  same(on.uploads.map((u) => u.name), ['Open.epub'], 'a protected book is not sent, the next one is');
  const failed = on.el('failedFilesList').textContent;
  check(failed.includes('Locked.azw3') && failed.includes('copy-protected (DRM)') && !failed.includes('Open'), 'and the list of failures gives the reason');
  on.close();
}
{
  const on = await openPage({ converter: 'missing' });
  startUpload(on, [[MOBI6, 'One.mobi']]);
  await until(() => on.el('failedUploadsBanner').classList.contains('show'));
  check(!on.uploads.length && on.el('failedFilesList').textContent.includes('could not be loaded'), 'with no converter the book counts as failed');
  on.close();
}
{
  const on = await openPage({ card: { '/One.epub': Buffer.from('old') } });
  startUpload(on, [[MOBI6, 'One.mobi']]);
  check(await until(() => on.el('clashModal').classList.contains('open')), 'an EPUB of that name on the card is asked about');
  same(on.el('clashName').textContent, 'One.epub', 'by its name');
  on.w.answerUploadClash('keep');
  await until(() => on.uploads.length);
  same(on.uploads.map((u) => u.name), ['One (2).epub'], 'and Keep both keeps both');
  on.close();
}
{
  const on = await openPage();
  on.el('convertBeforeUpload').checked = true;
  startUpload(on, [[MOBI6, 'One.mobi']]);
  same(on.el('convertOptions').style.display, 'block', 'the options of Optimize EPUB are offered');
  await until(() => on.uploads.length);
  const epub = on.uploads.length ? await readEpub(on.uploads[0].bytes) : { problems: ['not sent'], text: [] };
  same(epub.problems, [], 'and an optimized book is still whole');
  check(epub.text.join('').startsWith(CHAPTERS.join('')), 'with its text');
  on.close();
}

// ---------------------------------------------------------------------------------------------

function optimizeOnCard(on, paths) {
  on.el('file-table').innerHTML = paths.map((p) =>
    `<input type="checkbox" class="select-item" checked data-path="${encodeURIComponent(p)}" data-name="${p.split('/').pop()}" data-type="file">`).join('');
  on.w.openOptimizeSelectedModal();
  on.w.optimizeSelected();
}
const states = (on) => [...on.w.document.querySelectorAll('.optimize-state')].map((s) => s.textContent);
const finished = (on) => until(() => on.el('optimizeStartBtn').textContent === 'Done');

console.log('- Optimize on the card');
{
  const on = await openPage({ card: { '/Books/One.mobi': MOBI6, '/Books/Two.azw3': AZW3 } });
  optimizeOnCard(on, ['/Books/One.mobi', '/Books/Two.azw3']);
  check(await finished(on), 'Kindle books can be optimized');
  same(Object.keys(on.card).sort(), ['/Books/One.epub', '/Books/Two.epub'], 'EPUBs in the same folder take their places');
  check(await isEpub(on.card['/Books/One.epub']) && states(on).every((s) => / → EPUB, /.test(s)), 'and the list says so');
  on.close();
}
for (const [what, options, want] of [
  ['an upload that was cut', { uploadsCutTo: 100 }, 'did not arrive in full'],
  ['a converter that cannot be loaded', { converter: 'missing' }, 'could not be loaded']
]) {
  const on = await openPage({ card: { '/One.mobi': MOBI6 }, ...options });
  optimizeOnCard(on, ['/One.mobi']);
  await finished(on);
  check(!on.deletes.length && on.card['/One.mobi'], `after ${what} the original stays`);
  check(states(on)[0].includes(want), 'and the list says why');
  on.close();
}
{
  const on = await openPage({ card: { '/One.mobi': MOBI6 }, deleteStatus: 500 });
  optimizeOnCard(on, ['/One.mobi']);
  await finished(on);
  check(on.card['/One.epub'] && states(on)[0].includes('the original could not be deleted'), 'an original that cannot be deleted is reported');
  on.close();
}
{
  const on = await openPage({ card: { '/One.mobi': MOBI6, '/one.EPUB': Buffer.from('mine') } });
  optimizeOnCard(on, ['/One.mobi']);
  check(await until(() => on.el('clashModal').classList.contains('open')), 'an EPUB that is there already is asked about');
  on.w.answerUploadClash('skip');
  await finished(on);
  same([on.uploads.length, on.deletes.length, states(on)], [0, 0, ['Left as it was']], 'and Skip changes nothing');
  on.close();
}
{
  const on = await openPage({ card: { '/One.mobi': MOBI6, '/Two.mobi': MOBI6 } });
  optimizeOnCard(on, ['/One.mobi', '/Two.mobi']);
  on.w.closeOptimizeModal();
  await finished(on);
  same([on.uploads.length, on.deletes.length, states(on)], [0, 0, ['Stopped', 'Not started']], 'Stop leaves the books alone');
  on.close();
}

console.log(failures ? `\n${failures} failed` : '\nall passed');
process.exit(failures ? 1 : 0);
