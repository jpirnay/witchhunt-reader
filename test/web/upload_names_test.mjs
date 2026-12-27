#!/usr/bin/env node
// Tests that the web pages send the card file and folder names in NFC (shared/FileNames.js.inc).
// A Mac hands the browser NFD names ("e" + combining accent); sent as they are, they land on the FAT
// card as names Finder cannot see, which match no name typed elsewhere.
//
// Each page is loaded into jsdom and runs its own inline script (includes resolved, no copy of the
// code); fetch, WebSocket and XMLHttpRequest are fakes that record what the page sends:
//
//   * File Manager: a picked file over WebSocket (START line) and over HTTP (multipart filename);
//     a dropped folder's mkdir and destination; New folder; Rename (whose path, the card's own
//     name, must stay as it is, and which opens with the name before its extension selected);
//     the clash check against an NFD name already on the card, and what goes up when the folder
//     cannot be listed for it; which folder a file goes to that is sent again after a failed upload;
//   * Font Manager: a .cpfont upload's filename and the family taken from it;
//   * Plugins: the names of the files of a plugin installed from a zip.
//
//   node test/web/upload_names_test.mjs <dir with node_modules/jsdom>
// (the folder CI installs jsdom into, see .github/workflows/ci.yml). Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/upload_names_test.mjs <dir with node_modules/jsdom>');
  process.exit(2);
}
const { JSDOM, VirtualConsole } = createRequire(path.join(path.resolve(deps), 'noop.js'))('jsdom');

const HTML_DIR = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'src', 'network', 'html');

const NFD = 'Café';  // what a Mac sends: "e" and a combining acute accent
const NFC = 'Café';   // what the card should get: one "é"

let failures = 0;
function check(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
  return ok;
}
const show = (s) => JSON.stringify(s).replace(/[\u0080-￿]/g, (c) => '\\u' + c.charCodeAt(0).toString(16).padStart(4, '0'));
function same(actual, expected, what) {
  check(actual === expected, what + (actual === expected ? '' : ` (got ${show(actual)}, want ${show(expected)})`));
}

// Unhandled rejections from a page's start-up (requests the fakes refuse) are not under test.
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

function response(status, body) {
  return {
    ok: status >= 200 && status < 300,
    status,
    statusText: String(status),
    json: async () => (typeof body === 'string' ? JSON.parse(body) : body),
    text: async () => (typeof body === 'string' ? body : JSON.stringify(body)),
  };
}

// Loads a page with fakes in place of the network, installed before its scripts run, which then run
// as in a browser (external scripts are not fetched). `card` maps a folder to its /api/files listing, or to a
// function that answers the request;
// `answer(url, init)` may answer any other request (undefined: 404). `ws` is 'ok', 'refused' (by the server) or
// 'blocked' (by the browser, which throws for a ws:// address on an HTTPS page). `net.down` true: nothing gets through.
function loadPage(file, { url = 'http://reader.test/', card = {}, answer = () => undefined, ws = 'ok', net = {} } = {}) {
  const html = resolveIncludes(fs.readFileSync(path.join(HTML_DIR, file), 'utf8'));
  const sent = { requests: [], sockets: [], xhrs: [] };
  const beforeParse = (w) => {
    w.fetch = async (u, init = {}) => {
      sent.requests.push({ url: String(u), init });
      if (net.down) throw new w.TypeError('Failed to fetch');
      const listing = String(u).match(/^\/api\/files\?path=([^&]*)/);
      if (listing) {
        const held = card[decodeURIComponent(listing[1])] || [];
        return typeof held === 'function' ? held() : response(200, held);
      }
      return answer(String(u), init) || response(404, '');
    };
    w.WebSocket = class {
      static OPEN = 1;
      constructor() {
        if (ws === 'blocked') throw new w.DOMException('An insecure WebSocket connection may not be initiated', 'SecurityError');
        this.readyState = 1;
        this.bufferedAmount = 0;
        sent.sockets.push(this);
        w.setTimeout(() => (ws === 'refused' || net.down ? this.onerror({}) : this.onopen()), 0);
      }
      send(message) {
        if (typeof message === 'string') {
          this.start = message;
          if (net.cutAt && message.includes(net.cutAt)) {
            net.down = true;
            w.setTimeout(() => this.onclose({}), 0);
            return;
          }
          this.size = Number(message.split(':')[2]);
          this.received = 0;
          w.setTimeout(() => this.onmessage({ data: 'READY' }), 0);
        } else {
          this.received += message.byteLength;
          if (this.received >= this.size) w.setTimeout(() => this.onmessage({ data: 'DONE' }), 0);
        }
      }
      close() { this.readyState = 3; }
    };
    w.XMLHttpRequest = class {
      constructor() { this.upload = {}; }
      open(method, u) { this.method = method; this.url = u; }
      send(body) {
        this.body = body;
        this.status = 200;
        this.responseText = 'ok';
        sent.xhrs.push(this);
        w.setTimeout(() => (net.down ? this.onerror() : this.onload && this.onload()), 0);
      }
      abort() {}
    };
    w.alert = () => {};
    w.confirm = () => true;
    // Every browser has these; the jsdom CI pins (24.x) has not. Node's text codecs serve here, as
    // nothing under test hands their output to code that checks which window made it.
    if (!w.TextEncoder) w.TextEncoder = TextEncoder;
    if (!w.TextDecoder) w.TextDecoder = TextDecoder;
    if (!w.Blob.prototype.arrayBuffer) {
      w.Blob.prototype.arrayBuffer = function () {
        return new Promise((resolve, reject) => {
          const reader = new w.FileReader();
          reader.onload = () => resolve(reader.result);
          reader.onerror = () => reject(reader.error);
          reader.readAsArrayBuffer(this);
        });
      };
    }
  };
  const dom = new JSDOM(html, { url, runScripts: 'dangerously', virtualConsole: new VirtualConsole(), beforeParse });
  const run = (code) => new vm.Script(code).runInContext(dom.getInternalVMContext());
  return { dom, w: dom.window, run, sent };
}

const tick = () => new Promise((resolve) => setTimeout(resolve, 5));
async function until(condition, ms = 3000) {
  for (const end = Date.now() + ms; Date.now() < end; await tick()) if (condition()) return true;
  return condition();
}

function pick(w, id, files) {
  Object.defineProperty(w.document.getElementById(id), 'files', { value: files, configurable: true });
}

// The File Manager's upload of one picked file; resolves once the page reports the upload done.
async function uploadThroughFilesPage(name, options = {}) {
  const page = loadPage('FilesPage.html', { url: 'http://reader.test/files', ...options });
  const { w } = page;
  await tick();
  w.document.getElementById('convertBeforeUpload').checked = false;
  pick(w, 'fileInput', [new w.File(['book bytes'], name, { type: 'application/epub+zip' })]);
  w.uploadFile();
  if (options.clash) {
    await until(() => w.document.getElementById('clashModal').classList.contains('open'));
    w.answerUploadClash(options.clash);
  }
  page.done = await until(() => /All uploads complete|Failed|Skipped/.test(w.document.getElementById('progress-text').textContent));
  return page;
}

const decodedParam = (u, key) => new URL(u, 'http://reader.test').searchParams.get(key);

// ---------------------------------------------------------------------------------------------

console.log('- the helper');
{
  const { w, run, dom } = loadPage('FilesPage.html', { url: 'http://reader.test/files' });
  if (check(typeof w.nfcName === 'function', 'the page has nfcName')) {
    same(w.nfcName(NFD + '.epub'), NFC + '.epub', 'nfcName composes an NFD name');
    same(w.nfcName(NFC + '.epub'), NFC + '.epub', 'and leaves an NFC one as it is');
    same(w.nfcName(undefined), undefined, 'and hands back what is not a string');
    same(run(`(() => {
      const normalize = String.prototype.normalize;
      delete String.prototype.normalize;
      try { return nfcName('${NFD}'); } finally { String.prototype.normalize = normalize; }
    })()`), NFD, 'without String.prototype.normalize the name goes as it is');
  }
  dom.window.close();
}

console.log('- File Manager uploads');
{
  const page = await uploadThroughFilesPage(NFD + '.epub');
  check(page.done && page.sent.sockets.length === 1, 'the upload went over a WebSocket');
  same(page.sent.sockets[0] && page.sent.sockets[0].start, `START:${NFC}.epub:10:/`, 'the START line names the file in NFC');
  page.dom.window.close();
}
{
  const page = await uploadThroughFilesPage(NFD + '.epub', { ws: 'refused' });
  const xhr = page.sent.xhrs.find((x) => x.url.startsWith('/upload'));
  check(page.done && !!xhr, 'with the WebSocket refused, the upload went over HTTP');
  same(xhr && xhr.body.get('file').name, NFC + '.epub', 'the multipart filename is NFC');
  page.dom.window.close();
}
{
  const page = await uploadThroughFilesPage('book.epub', { url: 'https://reader.test/files', ws: 'blocked' });
  const xhrs = page.sent.xhrs.filter((x) => x.url.startsWith('/upload'));
  check(page.done && xhrs.length === 1, 'on an HTTPS page, where the browser blocks the WebSocket, it went over HTTP too');
  same(page.w.document.getElementById('progress-text').textContent, 'All uploads complete!', 'and was reported as done');
  page.dom.window.close();
}
{
  // Uploaded before this fix, the card already holds the NFD name: it looks the same, so it is a clash.
  const page = await uploadThroughFilesPage(NFC + '.epub', {
    card: { '/': [{ name: NFD + '.epub', isDirectory: false }] },
    clash: 'keep',
  });
  same(page.sent.sockets[0] && page.sent.sockets[0].start, `START:${NFC} (2).epub:10:/`,
    'an NFD name on the card counts as a clash; Keep both picks the next free NFC name');
  page.dom.window.close();
}

{
  // Replace: the NFD file is renamed to the upload's NFC name first, so the upload replaces it rather
  // than landing beside it under a name that looks the same.
  const page = await uploadThroughFilesPage(NFC + '.epub', {
    url: 'http://reader.test/files?path=%2Fbooks',
    card: { '/books': [{ name: NFD + '.epub', isDirectory: false }] },
    answer: (u) => (u === '/rename' ? response(200, 'ok') : undefined),
    clash: 'replace',
  });
  const rename = page.sent.requests.find((r) => r.url === '/rename');
  same(rename && rename.init.body.get('path'), '/books/' + NFD + '.epub', 'Replace renames the NFD file on the card');
  same(rename && rename.init.body.get('name'), NFC + '.epub', 'to the upload\'s NFC name');
  same(page.sent.sockets[0] && page.sent.sockets[0].start, `START:${NFC}.epub:10:/books`, 'and then uploads under that name');
  page.dom.window.close();
}
{
  const page = await uploadThroughFilesPage(NFC + '.epub', {
    card: { '/': [{ name: NFC.toUpperCase() + '.EPUB', isDirectory: false }] },
    clash: 'replace',
  });
  check(!page.sent.requests.some((r) => r.url === '/rename'), 'Replace renames nothing when the card has the name in NFC');
  page.dom.window.close();
}

{
  // The reader ends a listing it cannot complete as a broken transfer, or is out of memory. Which names are taken is
  // unknown then, and the reader overwrites what it holds.
  const broken = { ok: true, status: 200, statusText: 'OK', json: async () => { throw new TypeError('network error'); } };
  for (const [what, answer] of [['breaks off', broken], ['is refused', response(503, 'Low memory')]]) {
    const page = await uploadThroughFilesPage('book.epub', { card: { '/': () => answer } });
    check(page.sent.sockets.length === 0 && page.sent.xhrs.length === 0, `nothing goes up while the folder's list ${what}`);
    const banner = page.w.document.getElementById('failedFilesList').textContent;
    check(/book\.epub/.test(banner), 'the file is among the failed ones');
    check(/could not be listed/.test(banner), 'with the reason');
    page.dom.window.close();
  }
}
{
  // A list that comes at the second attempt: the upload goes on, and still asks about the name it found.
  let asked = 0;
  const page = await uploadThroughFilesPage('book.epub', {
    card: { '/': () => (++asked === 2 ? response(503, 'Low memory') : response(200, [{ name: 'book.epub', isDirectory: false }])) },
    clash: 'keep',
  });
  same(page.sent.sockets[0] && page.sent.sockets[0].start, 'START:book (2).epub:10:/', 'a list refused once is asked for again');
  page.dom.window.close();
}

console.log('- File Manager folders and names');
{
  const { w, sent, dom } = loadPage('FilesPage.html', {
    url: 'http://reader.test/files?path=%2Fbooks',
    answer: (u) => (u === '/mkdir' ? response(200, 'ok') : undefined),
  });
  await tick();
  // A dropped folder "Résumé" (NFD) holding one book.
  const book = { isFile: true, isDirectory: false, name: 'x.epub', file: (resolve) => resolve(new w.File(['x'], 'x.epub')) };
  let listed = false;
  const folder = {
    isFile: false, isDirectory: true, name: 'Résumé',
    createReader: () => ({ readEntries: (resolve) => { resolve(listed ? [] : [book]); listed = true; } }),
  };
  const collected = [];
  await w.walkDropEntry(folder, '', collected);
  same(collected[0] && collected[0].relDir, 'Résumé', 'a dropped folder is staged under its NFC name');
  await w.createDroppedFolders(collected);
  const mkdir = sent.requests.find((r) => r.url === '/mkdir');
  same(mkdir && mkdir.init.body.get('name'), 'Résumé', 'and created on the card in NFC');
  same(mkdir && mkdir.init.body.get('path'), '/books', 'inside the folder being browsed');

  w.document.getElementById('folderName').value = NFD;
  w.createFolder();
  const created = sent.xhrs.find((x) => x.url === '/mkdir');
  same(created && created.body.get('name'), NFC, 'New folder sends a typed name in NFC');

  w.document.getElementById('renameItemPath').value = '/books/' + NFD + '.epub';
  w.document.getElementById('renameNewName').value = NFD + ' 2.epub';
  w.confirmRename();
  const renamed = sent.xhrs.find((x) => x.url === '/rename');
  same(renamed && renamed.body.get('name'), NFC + ' 2.epub', 'Rename sends the new name in NFC');
  same(renamed && renamed.body.get('path'), '/books/' + NFD + '.epub', 'and the card\'s own path as it listed it');

  // Rename opens with the name up to its extension selected, so what the user types keeps ".epub"
  // (crosspoint-reader PR #4547). A dot-file, a name without a dot and a folder are selected whole.
  const input = w.document.getElementById('renameNewName');
  const selectionOf = async (name, isFolder) => {
    w.openRenameModal(name, '/books/' + name, isFolder);
    await new Promise((resolve) => setTimeout(resolve, 80));  // the page selects after 50 ms
    return [input.selectionStart, input.selectionEnd];
  };
  same(JSON.stringify(await selectionOf('My Book.epub', false)), '[0,7]', 'Rename selects a book\'s name without its extension');
  same(JSON.stringify(await selectionOf('archive.tar.gz', false)), '[0,11]', 'only the last extension');
  same(JSON.stringify(await selectionOf('.hidden', false)), '[0,7]', 'a dot-file whole');
  same(JSON.stringify(await selectionOf('README', false)), '[0,6]', 'a name without a dot whole');
  same(JSON.stringify(await selectionOf('Vol. 2', true)), '[0,6]', 'and a folder whole');
  dom.window.close();
}

console.log('- File Manager: a failed upload sent again');
{
  // A dropped folder, with a name that is there twice; the connection breaks off after two files.
  const net = { cutAt: 'START:same.epub:1:/books/Tree/A' };
  const { w, sent, dom } = loadPage('FilesPage.html', {
    url: 'http://reader.test/files?path=%2Fbooks', net,
    answer: (u) => (u === '/mkdir' ? response(200, 'ok') : undefined),
  });
  await tick();
  w.DataTransfer = class {
    constructor() { this.files = []; this.items = { add: (file) => this.files.push(file) }; }
  };
  const input = w.document.getElementById('fileInput');
  pick(w, 'fileInput', []);
  Object.defineProperty(input, 'files', { value: [], writable: true, configurable: true });
  w.document.getElementById('convertBeforeUpload').checked = false;
  const file = (name) => ({ isFile: true, isDirectory: false, name, file: (resolve) => resolve(new w.File(['x'], name)) });
  const folder = (name, children) => ({ isFile: false, isDirectory: true, name, createReader: () => {
    let batch = children;
    return { readEntries: (resolve) => { resolve(batch); batch = []; } };
  } });
  const text = (id) => w.document.getElementById(id).textContent;
  const open = () => w.document.getElementById('uploadModal').classList.contains('open');
  const failed = () => [...w.document.querySelectorAll('#failedFilesList .failed-file-name')].map((el) => el.textContent.replace(/^\W+/, '')).join();
  // Sends what the dialog holds and returns where each file went.
  const upload = async () => {
    const before = sent.sockets.length;
    w.uploadFile();
    await until(() => /All uploads complete/.test(text('progress-text')) || !open());
    return sent.sockets.slice(before).map((socket) => (socket.start || '').replace(/^START:|:1(?=:)/g, '')).join();
  };

  await w.prepareFolderDrop([folder('Tree', [file('one.epub'), folder('A', [file('two.epub'), file('same.epub')]),
    folder('B', [file('same.epub'), file('three.epub')])])]);
  same(await upload(), 'one.epub:/books/Tree,two.epub:/books/Tree/A,same.epub:/books/Tree/A', 'the connection breaks off in the third of five files');
  same(failed(), 'same.epub,same.epub,three.epub', 'the three that are not there are listed as failed');

  net.cutAt = null;
  net.down = false;
  w.retrySingleUpload(1);
  same(text('uploadPathDisplay'), '/books/Tree/B', 'Retry says where the file goes');
  same(await upload(), 'same.epub:/books/Tree/B', 'Retry sends a file to the folder it was meant for');
  await until(() => !open(), 1500);
  check(!open() && w.document.getElementById('failedUploadsBanner').classList.contains('show'), 'the others are still listed after it');
  same(failed(), 'same.epub,three.epub', 'both of them');

  // A file picked by hand goes into the folder on screen, also after a Retry that was not sent.
  w.retrySingleUpload(1);
  input.files = [new w.File(['x'], 'picked.epub')];
  input.dispatchEvent(new w.Event('change'));
  same(text('uploadPathDisplay'), '/books', 'a file picked by hand after a Retry: the dialog names the folder on screen again');
  same(await upload(), 'picked.epub:/books', 'a file picked by hand goes into the folder on screen');
  await until(() => !open(), 1500);

  net.down = true;
  w.retryAllFailedUploads();
  await upload();
  same(failed(), 'same.epub', 'what fails again is listed again');
  net.down = false;
  w.retryAllFailedUploads();
  same(await upload(), 'same.epub:/books/Tree/A', 'and still knows its folder at the second Retry');

  // A folder that cannot be made: none of its files was tried, and all of them are listed for a Retry.
  await until(() => !open(), 1500);
  net.down = true;
  await w.prepareFolderDrop([folder('New', [file('four.epub'), folder('C', [file('five.epub')])])]);
  same(await upload(), '', 'no connection as the folders are made: no file is sent');
  same(failed(), 'four.epub,five.epub', 'and all are listed as failed');
  net.down = false;
  w.retryAllFailedUploads();
  same(await upload(), 'four.epub:/books/New,five.epub:/books/New/C', 'Retry All makes the folders and sends them');
  same(sent.requests.slice(-20).filter((r) => r.url === '/mkdir').map((r) => r.init.body.get('path') + '/' + r.init.body.get('name')).slice(-2).join(),
    '/books/New,/books/New/C', 'the folders first');
  dom.window.close();
}
{
  // Files of the folder on screen, as before.
  const net = { cutAt: 'START:a.epub' };
  const page = await uploadThroughFilesPage('a.epub', { url: 'http://reader.test/files?path=%2Fbooks', net });
  const { w, sent, dom } = page;
  check(!w.document.getElementById('uploadModal').classList.contains('open'), 'a picked file failed');
  w.DataTransfer = class {
    constructor() { this.files = []; this.items = { add: (file) => this.files.push(file) }; }
  };
  Object.defineProperty(w.document.getElementById('fileInput'), 'files', { value: [], writable: true, configurable: true });
  net.cutAt = null;
  net.down = false;
  w.retryAllFailedUploads();
  w.uploadFile();
  await until(() => sent.sockets.length === 2 && sent.sockets[1].start);
  same(sent.sockets[1] && sent.sockets[1].start, 'START:a.epub:10:/books', 'Retry All sends it into the folder on screen');
  check(!sent.requests.some((r) => r.url === '/mkdir'), 'and makes no folder');
  dom.window.close();
}

console.log('- Font Manager');
{
  const { w, sent, dom } = loadPage('FontsPage.html', {
    url: 'http://reader.test/fonts',
    answer: (u) => (u === '/api/fonts/upload' ? response(200, { ok: true }) : u === '/api/fonts' ? response(200, { families: [] }) : undefined),
  });
  await tick();
  pick(w, 'fontFiles', [new w.File(['cpfont'], NFD + '-12.cpfont')]);
  w.document.getElementById('fontFiles').dispatchEvent(new w.Event('change'));
  await until(() => !w.document.getElementById('uploadBtn').disabled);
  w.document.getElementById('uploadBtn').click();
  await until(() => sent.requests.some((r) => r.url === '/api/fonts/upload'));
  const upload = sent.requests.find((r) => r.url === '/api/fonts/upload');
  same(upload && upload.init.body.get('file').name, NFC + '-12.cpfont', 'a .cpfont goes up under its NFC name');
  same(upload && upload.init.body.get('family'), 'Caf_', 'and its family is taken from that name');
  dom.window.close();
}

console.log('- Plugins');
{
  const { w, sent, dom } = loadPage('PluginsPage.html', {
    url: 'http://reader.test/plugins',
    answer: (u) => (u.startsWith('/api/plugins/') ? response(200, {}) : undefined),
  });
  await tick();
  await w.installFiles('demo', 'Demo', [{ name: 'données.json', data: new ArrayBuffer(2) }]);
  const put = sent.requests.find((r) => r.url.startsWith('/api/plugins/file'));
  same(put && decodedParam(put.url, 'file'), 'données.json', 'a plugin file goes onto the card under its NFC name');
  dom.window.close();
}

console.log(failures ? `${failures} check(s) FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
