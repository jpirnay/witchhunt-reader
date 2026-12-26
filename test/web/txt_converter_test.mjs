#!/usr/bin/env node
// Tests the File Manager's conversion of text files to UTF-8 (src/network/html/js/txt-converter.js):
//
//   * the converter alone: which encoding it suggests for each file of test/web/fixtures/txt, damaged files, one
//     with a long preface in English, UTF-16, an empty one; and the text it writes;
//   * the File Manager's upload: what is asked, and the bytes that go to the card for each answer;
//   * its Optimize action on text files already on the card.
//
// The page is loaded into jsdom and runs its own scripts (includes resolved, no copy of the code); fetch and
// WebSocket are fakes that record what the page sends. TextDecoder is Node's: a browser's own is not tested here.
//
//   node test/web/txt_converter_test.mjs <dir with node_modules/jsdom>
// (the folder CI installs jsdom into, see .github/workflows/ci.yml). Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/txt_converter_test.mjs <dir with node_modules/jsdom>');
  process.exit(2);
}
const { JSDOM, VirtualConsole } = createRequire(path.join(path.resolve(deps), 'noop.js'))('jsdom');

const HERE = path.dirname(fileURLToPath(import.meta.url));
const HTML_DIR = path.resolve(HERE, '..', '..', 'src', 'network', 'html');
const CONVERTER = fs.readFileSync(path.join(HTML_DIR, 'js', 'txt-converter.js'), 'utf8');

let failures = 0;
function check(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
  return ok;
}
function same(actual, expected, what) {
  check(actual === expected, what + (actual === expected ? '' : ` (got ${JSON.stringify(actual)}, want ${JSON.stringify(expected)})`));
}

// Unhandled rejections from the page's start-up (requests the fake refuses) are not under test.
process.on('unhandledRejection', () => {});

const fixture = (name) => fs.readFileSync(path.join(HERE, 'fixtures', 'txt', name + '.txt'));
const utf8Of = (text) => fixture(text + '.utf-8');
const TEXTS = [
  ['laocan-simp', 'gb18030'], ['laocan-trad', 'big5'], ['neko', 'shift_jis'], ['neko', 'euc-jp'],
  ['neko', 'iso-2022-jp'], ['unsu', 'euc-kr'], ['candide', 'windows-1252']
];
const CYRILLIC = [['anna', 'windows-1251'], ['anna', 'koi8-r']];

// Encodings of one byte a character, and a text in each: openings of works in the public domain.
const PAN_TADEUSZ = 'Litwo! Ojczyzno moja! ty jesteś jak zdrowie.\nIle cię trzeba cenić, ten tylko się dowie,\nKto cię stracił. Dziś piękność twą w całej ozdobie\nWidzę i opisuję, bo tęsknię po tobie.\n';
const LUCEAFARUL = 'A fost odată ca-n poveşti,\nA fost ca niciodată,\nDin rude mari împărăteşti,\nO prea frumoasă fată.\n';
const ONE_BYTE = [
  ['windows-1250', PAN_TADEUSZ], ['iso-8859-2', PAN_TADEUSZ], ['windows-1250', LUCEAFARUL],
  ['windows-1254', 'Korkma, sönmez bu şafaklarda yüzen al sancak;\nSönmeden yurdumun üstünde tüten en son ocak.\nO benim milletimin yıldızıdır, parlayacak;\n'],
  ['windows-1257', 'Lietuva, Tėvyne mūsų, tu didvyrių žeme,\nIš praeities Tavo sūnūs te stiprybę semia.\n'],
  ['windows-1253', 'Σα βγεις στον πηγαιμό για την Ιθάκη,\nνα εύχεσαι νάναι μακρύς ο δρόμος.\n'],
  ['windows-1255', 'בראשית ברא אלהים את השמים ואת הארץ\n'],
  ['windows-1256', 'بلغني أيها الملك السعيد أنه كان في قديم الزمان\n']
];
// Node writes none of them: the bytes come from its table for reading.
function inOneByte(text, label) {
  const table = new Map(Array.from({ length: 256 }, (_, b) => [new TextDecoder(label).decode(Uint8Array.of(b)), b]));
  return Buffer.from([...text].map((ch) => {
    if (!table.has(ch)) throw new Error(`${label} has no ${ch}`);
    return table.get(ch);
  }));
}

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

const bytesOf = (w, blob) => new Promise((resolve, reject) => {
  const reader = new w.FileReader();
  reader.onload = () => resolve(Buffer.from(new Uint8Array(reader.result)));
  reader.onerror = () => reject(reader.error);
  reader.readAsArrayBuffer(blob);
});

// The File Manager with a card in place of the reader. `books` maps the path of a file on the card to its bytes.
// `sent` records the uploads (name, bytes) and the books replaced (path, keep, bytes). `script` is 'ok', or
// 'missing' for a converter that cannot be loaded.
async function openPage({ books = {}, script = 'ok', ws = 'ok' } = {}) {
  const sent = { uploads: [], replaced: [], scripts: 0 };
  const page = { scriptState: script };
  const dom = new JSDOM(PAGE, {
    url: 'http://reader.test/files',
    runScripts: 'dangerously',
    virtualConsole: new VirtualConsole(),
    beforeParse(w) {
      w.fetch = async (u, init = {}) => {
        const url = new URL(u, 'http://reader.test');
        if (url.pathname === '/api/files') return { ok: true, status: 200, json: async () => [] };
        const book = url.searchParams.get('path');
        if (url.pathname === '/download' && books[book]) {
          return { ok: true, status: 200, blob: async () => new w.Blob([new w.Uint8Array(books[book])]) };
        }
        if (url.pathname === '/api/book/replace') {
          sent.replaced.push({ path: book, keep: url.searchParams.get('keep'), bytes: await bytesOf(w, init.body.get('file')) });
          return { ok: true, status: 200, json: async () => ({ ok: true }) };
        }
        return { ok: false, status: 404, json: async () => ({}), text: async () => '' };
      };
      w.WebSocket = class {
        static OPEN = 1;
        constructor() {
          this.readyState = 1;
          this.bufferedAmount = 0;
          w.setTimeout(() => (ws === 'refused' ? this.onerror({}) : this.onopen()), 0);
        }
        send(message) {
          if (typeof message === 'string') {
            const [, name, size] = message.split(':');
            this.upload = { name, size: Number(size), bytes: Buffer.alloc(0) };
            w.setTimeout(() => this.onmessage({ data: 'READY' }), 0);
          } else {
            this.upload.bytes = Buffer.concat([this.upload.bytes, Buffer.from(new Uint8Array(message))]);
            if (this.upload.bytes.length < this.upload.size) return;
            sent.uploads.push(this.upload);
            w.setTimeout(() => this.onmessage({ data: 'DONE' }), 0);
          }
        }
        close() { this.readyState = 3; }
      };
      w.XMLHttpRequest = class {
        constructor() { this.upload = {}; }
        open(method, u) { this.url = u; }
        async send(body) {
          const file = body.get('file');
          sent.uploads.push({ name: file.name, http: true, bytes: await bytesOf(w, file) });
          this.status = 200;
          this.responseText = 'ok';
          this.onload();
        }
        abort() {}
      };
      w.alert = () => {};
      if (!w.TextEncoder) w.TextEncoder = TextEncoder;
      if (!w.TextDecoder) w.TextDecoder = TextDecoder;
      if (!w.Blob.prototype.arrayBuffer) {
        w.Blob.prototype.arrayBuffer = async function () { return new w.Uint8Array(await bytesOf(w, this)).buffer; };
      }
    }
  });
  const w = dom.window;
  // jsdom fetches no scripts here: the page's loader gets the converter, or an error, from this.
  const append = w.document.head.appendChild.bind(w.document.head);
  w.document.head.appendChild = (node) => {
    if (!/\/js\/txt-converter\.js$/.test(node.src || '')) return append(node);
    sent.scripts++;
    w.setTimeout(() => {
      if (page.scriptState !== 'ok') return node.onerror();
      new vm.Script(CONVERTER).runInContext(dom.getInternalVMContext());
      node.onload();
    }, 0);
    return node;
  };
  await tick();
  return Object.assign(page, {
    w, sent, close: () => w.close(),
    el: (id) => w.document.getElementById(id),
    file: (bytes, name) => new w.File([new w.Uint8Array(bytes)], name)
  });
}

const tick = () => new Promise((resolve) => setTimeout(resolve, 5));
async function until(condition, ms = 3000) {
  for (const end = Date.now() + ms; Date.now() < end; await tick()) if (condition()) return true;
  return !!condition();
}

function startUpload(page, files) {
  Object.defineProperty(page.el('fileInput'), 'files', { value: files.map(([b, n]) => page.file(b, n)), configurable: true });
  page.w.uploadFile();
}
const uploadsDone = (page) => until(() => /^All uploads complete|Failed|cancelled/.test(page.el('progress-text').textContent));

// The dialog, once it is open and its conversion is through (or there is none to wait for).
async function dialog(page) {
  await until(() => page.el('txtModal') && (!page.el('txtConvertBtn').disabled || !page.el('txtEncoding').value));
  return page.el('txtModal');
}
async function choose(page, label) {
  page.el('txtEncoding').value = label;
  page.el('txtEncoding').onchange();
  await until(() => !page.el('txtConvertBtn').disabled);
}

function selectOnCard(page, paths) {
  page.el('file-table').innerHTML = paths.map((p) =>
    `<input type="checkbox" class="select-item" checked data-path="${encodeURIComponent(p)}" data-name="${p.split('/').pop()}" data-type="file">`).join('');
  page.w.openOptimizeSelectedModal();
}
const cardStates = (page) => [...page.w.document.querySelectorAll('.optimize-state')].map((s) => s.textContent);

// ---------------------------------------------------------------------------------------------

console.log('- the converter');
{
  const context = vm.createContext({ window: {}, TextDecoder, TextEncoder, File, Blob, Uint8Array });
  new vm.Script(CONVERTER).runInContext(context);
  const T = context.window.TxtConverter;
  const detect = (bytes) => T.detect(new File([bytes], 'x.txt'));
  const suggestion = async (bytes) => (await detect(bytes)).suggestion;
  const isUtf8 = async (bytes) => (await detect(bytes)).utf8;
  // One byte in the middle that is valid in none of these encodings, in place of one outside ASCII.
  const damaged = (bytes) => {
    const high = [...bytes.keys()].filter((i) => bytes[i] > 0x7F);
    const copy = Buffer.from(bytes);
    copy[high[high.length >> 1]] = 0xFF;
    return copy;
  };

  for (const [text, label] of TEXTS) {
    const bytes = fixture(`${text}.${label}`);
    same(await suggestion(bytes), label, `${text} in ${label} is recognised`);
    const { file, bad } = await T.convert(new File([bytes], 'x.txt'), label);
    check(utf8Of(text).equals(Buffer.from(await file.arrayBuffer())) && bad === 0, 'and converted to the text it was made from');
    if (label !== 'iso-2022-jp' && label !== 'windows-1252') {
      same(await suggestion(damaged(bytes)), label, 'and recognised with a damaged byte');
    }
  }
  for (const [text, label] of CYRILLIC) {
    const bytes = fixture(`${text}.${label}`);
    const found = await detect(bytes);
    check(!found.utf8 && found.suggestion === null, `${text} in ${label} is not UTF-8 and gets no suggestion`);
    const { file } = await T.convert(new File([bytes], 'x.txt'), label);
    check(utf8Of(text).equals(Buffer.from(await file.arrayBuffer())), 'and is converted when its encoding is chosen');
  }
  for (const [label, text] of ONE_BYTE) {
    const what = `${JSON.stringify(text.slice(0, 12))} in ${label}`;
    if (!check(T.ENCODINGS.some(([listed]) => listed === label), `${what} can be chosen`)) continue;
    const bytes = inOneByte(text, label);
    check(!await isUtf8(bytes), 'is not UTF-8');
    const { file, bad } = await T.convert(new File([bytes], 'x.txt'), label);
    check(Buffer.from(text).equals(Buffer.from(await file.arrayBuffer())) && bad === 0, 'and is converted to its text');
  }
  for (const text of ['laocan-simp', 'neko', 'unsu', 'candide', 'anna']) {
    check(await isUtf8(utf8Of(text)), `${text} in UTF-8 needs nothing`);
    check(await isUtf8(damaged(utf8Of(text))), 'nor with a damaged byte');
  }
  check(await isUtf8(Buffer.from([0xEF, 0xBB, 0xBF])), 'a file of only a UTF-8 BOM needs nothing');
  check(await isUtf8(Buffer.alloc(0)), 'nor does an empty file');
  check(await isUtf8(Buffer.from('Plain ASCII.\n')), 'nor plain ASCII');

  const preface = Buffer.from('This eBook is for the use of anyone anywhere.\n'.repeat(1600));
  check(preface.length > 65536, 'a preface longer than the sample');
  const behindPreface = Buffer.concat([preface, fixture('laocan-trad.big5')]);
  same(await suggestion(behindPreface), 'big5', 'Big5 behind it is recognised');
  const found = await detect(behindPreface);
  check(T.preview(found.sample, 'big5').startsWith('話說山東登州府'), 'and the preview starts with it');
  check(await isUtf8(Buffer.concat([preface, utf8Of('laocan-trad')])), 'UTF-8 behind it needs nothing');

  // The same preface in a text with the line ends of an old Mac, and in one with none: the sample began at the last
  // line feed, held the preface alone, and the text passed for UTF-8.
  for (const [what, end] of [['CR line ends', '\r'], ['no line ends', ' ']]) {
    const ascii = Buffer.from(preface.toString().replaceAll('\n', end));
    const big5 = Buffer.concat([ascii, fixture('laocan-trad.big5')]);
    same(await suggestion(big5), 'big5', `Big5 behind a long preface with ${what} is recognised`);
    check(T.preview((await detect(big5)).sample, 'big5').includes('話說山東登州府'), 'and the preview shows it');
    const western = Buffer.concat([ascii, Buffer.from('Un caf\xE9 na\xEFf. '.repeat(40), 'latin1')]);
    check(!await isUtf8(western), `nor is Windows-1252 behind one with ${what} UTF-8`);
    check(T.preview((await detect(western)).sample, 'windows-1252').includes('café naïf'), 'and the preview shows the accents');
    check(await isUtf8(Buffer.concat([ascii, utf8Of('laocan-trad')])), `UTF-8 behind one with ${what} needs nothing`);
  }

  // One damaged byte near the start, and the first accent far behind the sample.
  const stray = Buffer.concat([Buffer.from('Don'), Buffer.from([0x92]), Buffer.from('t panic.\n'), preface]);
  check(await isUtf8(Buffer.concat([stray, utf8Of('candide')])), 'UTF-8 with a stray byte long before its first accent needs nothing');
  const strayBook = Buffer.concat([stray, ...Array(16).fill(preface), Buffer.from('x'), utf8Of('laocan-trad')]);
  check(strayBook.length > 1024 * 1024, 'nor where the accents come');
  check(await isUtf8(strayBook), 'more than a chunk later');
  same(await suggestion(Buffer.concat([stray, fixture('candide.windows-1252')])), 'windows-1252', 'nor does the look at the whole file hide Windows-1252');
  same(await suggestion(stray), 'windows-1252', 'nor one byte alone');

  // The sample ends inside a character, and so do the chunks the conversion reads.
  const long = Buffer.concat([Buffer.from('x'), ...Array(700).fill(fixture('laocan-simp.gb18030'))]);
  check(long.length > 1024 * 1024, 'a book longer than one chunk');
  same(await suggestion(long), 'gb18030', 'is recognised');
  const longOut = await T.convert(new File([long], 'x.txt'), 'gb18030');
  check(longOut.bad === 0 && Buffer.concat([Buffer.from('x'), ...Array(700).fill(utf8Of('laocan-simp'))])
    .equals(Buffer.from(await longOut.file.arrayBuffer())), 'and converted without a break between chunks');

  const le = Buffer.from(utf8Of('laocan-trad').toString().replace(/^/, 'Chapter 1\n'), 'utf16le');
  const be = Buffer.from(le).swap16();
  same(await suggestion(le), 'utf-16le', 'UTF-16 LE with no BOM is recognised');
  same(await suggestion(be), 'utf-16be', 'and UTF-16 BE');
  const bom = Buffer.concat([Buffer.from([0xFF, 0xFE]), Buffer.from('話\r\n', 'utf16le')]);
  same(await suggestion(bom), 'utf-16le', 'and by its BOM');
  const padding = Buffer.alloc(5000);  // a download that broke off can end in it
  check(await isUtf8(Buffer.concat([utf8Of('laocan-simp'), padding])), 'UTF-8 with NULs behind it needs nothing');
  same(await suggestion(Buffer.concat([fixture('laocan-simp.gb18030'), padding])), 'gb18030', 'nor do they hide GB18030');
  check(await isUtf8(Buffer.concat([Buffer.from('Rain.\n'), padding, Buffer.from('\n \t\r\n'), padding])),
    'nor NULs with blanks between them');
  check(!await isUtf8(padding), 'a file of NULs only is no text, as in the reader');
  const noBom = await T.convert(new File([bom], 'x.txt'), 'utf-16le');
  same(Buffer.from(await noBom.file.arrayBuffer()).toString('hex'), Buffer.from('話\r\n').toString('hex'),
    'which is not written; line ends stay');
  const gbBom = await T.convert(new File([Buffer.from([0x84, 0x31, 0x95, 0x33, 0x41])], 'x.txt'), 'gb18030');
  same(Buffer.from(await gbBom.file.arrayBuffer()).toString(), 'A', 'nor is that of GB18030');
  check((await T.convert(new File([damaged(fixture('laocan-simp.gb18030'))], 'x.txt'), 'gb18030')).bad > 0,
    'what cannot be read is counted');
}

console.log('- File Manager uploads');
{
  const page = await openPage();
  startUpload(page, [[utf8Of('neko'), 'neko.txt'], [Buffer.from('PK'), 'book.xtc']]);
  check(await uploadsDone(page) && !page.el('txtModal'), 'a UTF-8 text goes up with no question');
  check(page.sent.uploads.length === 2 && page.sent.uploads[0].bytes.equals(utf8Of('neko')), 'byte for byte');
  page.close();
}
{
  const page = await openPage();
  startUpload(page, [[Buffer.from('PK'), 'book.xtc']]);
  await uploadsDone(page);
  same(page.sent.scripts, 0, 'other files do not load the converter');
  page.close();
}
{
  const page = await openPage();
  startUpload(page, [[fixture('laocan-trad.big5'), 'laocan.txt']]);
  const box = await dialog(page);
  check(!!box, 'a Big5 text is asked about');
  same(page.el('txtName').textContent, 'laocan.txt', 'by name');
  same(page.el('txtEncoding').value, 'big5', 'with the encoding suggested');
  check(page.el('txtPreview').textContent.startsWith('話說山東登州府'), 'and its first lines shown');
  await choose(page, 'gb18030');
  check(!page.el('txtPreview').textContent.startsWith('話說'), 'the preview follows another choice');
  page.el('txtEncoding').value = 'big5';
  page.el('txtEncoding').onchange();
  check(page.el('txtConvertBtn').disabled && /Converting/.test(page.el('txtBad').textContent), 'the dialog says that it is converting');
  await until(() => !page.el('txtConvertBtn').disabled);
  same(page.el('txtBad').textContent, '', 'and no longer once it is done');
  const click = (type) => box.dispatchEvent(new page.w.MouseEvent(type, { bubbles: true }));
  ['mousedown', 'mouseup', 'click'].forEach(click);
  check(!!page.el('txtModal') && page.sent.uploads.length === 0, 'a click beside the dialog leaves it open');
  page.el('txtConvertBtn').click();
  check(await uploadsDone(page), 'Convert goes on with the upload');
  same(page.sent.uploads[0].name, 'laocan.txt', 'under the same name');
  check(page.sent.uploads[0].bytes.equals(utf8Of('laocan-trad')), 'in UTF-8');
  page.close();
}
{
  const page = await openPage({ ws: 'refused' });
  startUpload(page, [[fixture('laocan-simp.gb18030'), 'laocan.md']]);
  await dialog(page);
  page.el('txtConvertBtn').click();
  await uploadsDone(page);
  check(page.sent.uploads.length === 1 && page.sent.uploads[0].http && page.sent.uploads[0].bytes.equals(utf8Of('laocan-simp')),
    'a .md in GBK goes up in UTF-8 over HTTP too');
  page.close();
}
{
  const page = await openPage();
  startUpload(page, [[fixture('anna.koi8-r'), 'a.txt'], [fixture('unsu.euc-kr'), 'b.txt'], [utf8Of('neko'), 'c.txt']]);
  await dialog(page);
  check(page.el('txtConvertBtn').disabled, 'with no suggestion there is nothing to convert until one is chosen');
  page.el('txtKeepBtn').click();
  await until(() => page.el('txtModal') && page.el('txtName').textContent === 'b.txt');
  page.el('txtSkipBtn').click();
  await uploadsDone(page);
  same(page.sent.uploads.map((u) => u.name).join(), 'a.txt,c.txt', 'Skip leaves a file out');
  check(page.sent.uploads[0].bytes.equals(fixture('anna.koi8-r')), 'Upload as it is sends the bytes as they were');
  page.close();
}
{
  const page = await openPage();
  startUpload(page, [[fixture('laocan-trad.big5'), 'a.txt'], [fixture('neko.shift_jis'), 'b.txt'], [fixture('anna.koi8-r'), 'c.txt']]);
  await dialog(page);
  page.el('txtApplyAll').checked = true;
  page.el('txtConvertBtn').click();
  await until(() => page.el('txtModal'));
  same(page.el('txtName').textContent, 'c.txt', 'Do the same converts each from its own encoding, and asks where none is suggested');
  await choose(page, 'koi8-r');
  page.el('txtConvertBtn').click();
  await uploadsDone(page);
  check(['laocan-trad', 'neko', 'anna'].every((t, i) => page.sent.uploads[i].bytes.equals(utf8Of(t))), 'all three arrive in UTF-8');
  page.close();
}
{
  // Polish looks like Western European to the converter. What the user chose instead counts for the others like it.
  const page = await openPage();
  const polish = inOneByte(PAN_TADEUSZ, 'windows-1250');
  startUpload(page, [[polish, 'a.txt'], [fixture('laocan-trad.big5'), 'b.txt'], [polish, 'c.txt'], [fixture('anna.koi8-r'), 'd.txt']]);
  await dialog(page);
  same(page.el('txtEncoding').value, 'windows-1252', 'a Polish text is taken for Western European');
  await choose(page, 'windows-1250');
  page.el('txtApplyAll').checked = true;
  page.el('txtConvertBtn').click();
  await until(() => page.el('txtModal'));
  same(page.el('txtName').textContent, 'd.txt', 'Do the same asks no more about the others');
  page.el('txtKeepBtn').click();
  await uploadsDone(page);
  const up = page.sent.uploads.map((u) => u.bytes);
  check(up[0].equals(Buffer.from(PAN_TADEUSZ)), 'the first is converted from the encoding chosen');
  check(up[1].equals(utf8Of('laocan-trad')), 'a text that looks different from its own');
  check(up[2].equals(Buffer.from(PAN_TADEUSZ)), 'and one that looks like the first from the one chosen for that');
  page.close();
}
{
  // Without Do the same a choice is for its own file.
  const page = await openPage();
  startUpload(page, [[inOneByte(PAN_TADEUSZ, 'windows-1250'), 'a.txt'], [fixture('candide.windows-1252'), 'b.txt']]);
  await dialog(page);
  await choose(page, 'windows-1250');
  page.el('txtConvertBtn').click();
  await until(() => page.el('txtModal') && page.el('txtName').textContent === 'b.txt');
  await dialog(page);
  same(page.el('txtEncoding').value, 'windows-1252', 'a choice for one file changes no suggestion for the next');
  page.el('txtConvertBtn').click();
  await uploadsDone(page);
  check(page.sent.uploads[1].bytes.equals(utf8Of('candide')), 'which is converted as suggested');
  page.close();
}
{
  const page = await openPage();
  // In GBK: Node's Big5 decoder takes a lone 0xFF for a character, which browsers do not.
  const holes = Buffer.concat([fixture('laocan-simp.gb18030'), Buffer.from([0xFF, 0x0A, 0xFF, 0x0A, 0xFF, 0x0A, 0xFF, 0x0A, 0xFF, 0x0A])]);
  startUpload(page, [[fixture('laocan-trad.big5'), 'a.txt'], [holes, 'b.txt']]);
  await dialog(page);
  page.el('txtApplyAll').checked = true;
  page.el('txtConvertBtn').click();
  await until(() => page.el('txtModal'));
  await dialog(page);
  same(page.el('txtName').textContent, 'b.txt', 'Do the same still asks about a file with much that cannot be read');
  check(/cannot be read/.test(page.el('txtBad').textContent), 'and the dialog says so');
  page.close();
}
{
  const page = await openPage();
  startUpload(page, [[fixture('laocan-trad.big5'), 'a.txt'], [utf8Of('neko'), 'b.txt']]);
  await dialog(page);
  page.w.handleCancelUploadModal();
  check(await uploadsDone(page), 'cancelling the upload ends the question');
  check(!page.el('txtModal') && page.sent.uploads.length === 0, 'closes it and sends nothing');
  check(!page.el('uploadBtn').disabled, 'and the upload can be started again');
  page.close();
}
{
  const page = await openPage({ script: 'missing' });
  startUpload(page, [[fixture('laocan-trad.big5'), 'a.txt']]);
  await uploadsDone(page);
  check(page.sent.uploads.length === 1 && page.sent.uploads[0].bytes.equals(fixture('laocan-trad.big5')),
    'with no converter to load, the file goes up as it is');
  check(/not checked/.test(page.el('progress-text').textContent), 'and the page says it was not checked');
  page.scriptState = 'ok';
  check(!!(await page.w.loadTxtConverter()), 'the next file tries to load it again');
  page.close();
}

console.log('- text files on the card');
{
  const books = { '/a.txt': fixture('laocan-trad.big5'), '/b.md': utf8Of('neko'), '/c.txt': fixture('unsu.euc-kr') };
  const page = await openPage({ books });
  selectOnCard(page, ['/a.txt', '/b.md', '/c.txt', '/d.xtc']);
  same(page.w.document.querySelectorAll('.optimize-row').length, 3, 'Optimize takes .txt and .md, not other files');
  const run = page.w.optimizeSelected();
  await dialog(page);
  check(!page.el('txtSkipBtn'), 'there is no Skip, which would be the same as keeping the file');
  page.el('txtConvertBtn').click();
  await until(() => page.el('txtModal') && page.el('txtName').textContent === 'c.txt');
  page.el('txtKeepBtn').click();
  await run;
  same(page.sent.replaced.length, 1, 'only the converted file is put back');
  const [put] = page.sent.replaced;
  check(put.path === '/a.txt' && put.bytes.equals(utf8Of('laocan-trad')), 'in UTF-8');
  same(put.keep, '0', 'and its reading position starts over');
  const states = cardStates(page);
  check(/reading position reset/.test(states[0]) && states[1] === 'Already UTF-8' && states[2] === 'Left as it was',
    'each row says what was done: ' + states.join(' | '));
  page.close();
}
{
  const books = { '/a.txt': fixture('laocan-trad.big5'), '/b.txt': fixture('unsu.euc-kr') };
  const page = await openPage({ books });
  selectOnCard(page, ['/a.txt', '/b.txt']);
  const run = page.w.optimizeSelected();
  await dialog(page);
  page.w.closeOptimizeModal();  // Stop
  await run;
  same(cardStates(page).join(), 'Stopped,Not started', 'Stop ends the question and the run');
  same(page.sent.replaced.length, 0, 'and nothing is put back');
  page.close();
}
{
  const page = await openPage({ books: { '/a.txt': utf8Of('neko') }, script: 'missing' });
  selectOnCard(page, ['/a.txt']);
  await page.w.optimizeSelected();
  check(/^Failed: the text converter could not be loaded/.test(cardStates(page)[0]), 'with no converter to load, the row says so');
  page.close();
}

console.log(failures ? `${failures} check(s) FAILED` : 'all passed');
process.exit(failures ? 1 : 0);
