#!/usr/bin/env node
// Tests the pages' texts in the reader's language: shared/Texts.html.inc, scripts/web_texts.py, which collects the
// texts from the pages, and the language files in src/network/html/texts.
//
//   * every page loads /js/texts.js and the functions around it before its other scripts, the setup page does not;
//   * the key the tool takes from a marked element is the one the browser looks up, on every page;
//   * marked elements, sentences with a link, attributes and scripts show the translation, and what has none stays;
//   * numbers take the form of their plural category, and each language file has a form for each of its categories;
//   * without texts.js the pages stay as they are;
//   * the tool refuses what would show wrong, and carries translations over an update.
//
//   node test/web/web_texts_test.mjs <dir with node_modules/jsdom>
// Exit status 0: every check passed.

import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/web_texts_test.mjs <dir with node_modules/jsdom>');
  process.exit(2);
}
const { JSDOM, VirtualConsole } = createRequire(path.join(path.resolve(deps), 'noop.js'))('jsdom');

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const HTML_DIR = path.join(ROOT, 'src', 'network', 'html');
const TOOL = path.join(ROOT, 'scripts', 'web_texts.py');

let failures = 0;
function check(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
  return ok;
}
function same(actual, expected, what) {
  check(actual === expected, what + (actual === expected ? '' : ` (got ${JSON.stringify(actual)}, want ${JSON.stringify(expected)})`));
}

function tool(...args) {
  const r = spawnSync('python3', [TOOL, ...args], { encoding: 'utf8' });
  if (r.error) throw r.error;
  return r;
}

function resolve(html, dir) {
  const include = /<!--\s*#include\s+file="([^"]+)"\s*-->/g;
  for (let i = 0; i < 8 && include.test(html); i++) {
    html = html.replace(include, (_, name) => fs.readFileSync(path.join(dir, name), 'utf8'));
  }
  return html;
}

const TEXTS_JS = '<script src="/js/texts.js"></script>';
const shared = fs.readFileSync(path.join(HTML_DIR, 'shared', 'Texts.html.inc'), 'utf8');

// `html` run with `table` as what the reader sent for /js/texts.js; null: nothing arrived.
function load(html, table, url = 'http://reader/') {
  const script = table === null ? '' : typeof table === 'string' ? table : 'window.WEB_TEXTS=' + JSON.stringify(table);
  return new JSDOM(html.replace(TEXTS_JS, () => `<script>${script}</script>`), {
    url, runScripts: 'dangerously', virtualConsole: new VirtualConsole(),
    beforeParse(window) {
      window.fetch = (address) => address === '/api/status/fast'
        ? Promise.resolve({ json: () => Promise.resolve({ version: '2.61' }) })
        : new Promise(() => {});
    }
  }).window;
}
const settled = () => new Promise((done) => setTimeout(done, 20));

// --- every page ------------------------------------------------------------------------------------------------------

const pseudo = tool('--pseudo');
same(pseudo.status, 0, 'the pages and language files have no faults' + (pseudo.stderr ? ': ' + pseudo.stderr : ''));
const collected = JSON.parse(pseudo.stdout.replace(/^window\.WEB_TEXTS=/, '').replace(/;\s*$/, '')).texts;

const pages = fs.readdirSync(HTML_DIR).filter((name) => name.endsWith('.html'));
for (const name of pages) {
  const source = fs.readFileSync(path.join(HTML_DIR, name), 'utf8');
  if (name === 'WebSetupPage.html') {
    check(!source.includes('Texts.html.inc'), `${name} is in the app image and asks for no texts`);
    continue;
  }
  const head = resolve(source, HTML_DIR).split('</head>')[0];
  const scripts = head.match(/<script[^>]*>/g) || [];
  same(scripts.indexOf('<script src="/js/texts.js">'), 1, `${name} loads its texts right after the colour mode`);

  // Parsed without running anything: what the browser makes of the marked elements, against what the tool read.
  const { document } = new JSDOM(resolve(source, HTML_DIR)).window;
  const marked = [...document.querySelectorAll('[data-tl]')];
  const lost = marked.filter((node) => {
    const key = (node.children.length ? node.innerHTML : node.textContent).replace(/\s+/g, ' ').trim();
    return key && !collected[key];
  });
  check(marked.length >= 9 && !lost.length, `${name}: the tool knows each of its ${marked.length} marked texts` +
    lost.map((node) => '\n     ' + node.outerHTML).join(''));
}

// --- the start page, which is translated as a whole ------------------------------------------------------------------

const welcome = resolve(fs.readFileSync(path.join(HTML_DIR, 'WelcomePage.html'), 'utf8'), HTML_DIR);
{
  const { document } = load(welcome, pseudo.stdout);
  await settled();
  const shown = [...document.querySelectorAll('.nav-links a, .subtitle, .footer, .version')].map((n) => n.textContent);
  check(shown.length === 12 && shown.every((text) => /^\[.*\]$/.test(text)), 'start page: every text asks for its translation (' + shown.join(' ') + ')');
  same(document.getElementById('version').textContent, '[Version 2.61]', 'start page: the version is filled in');
  same(document.documentElement.lang, 'en-XA', 'start page: it says which language it is in');
}
{
  const { document } = load(welcome, null);
  await settled();
  same(document.querySelector('.nav-links a').textContent, 'File Manager', 'start page: English when no texts arrive');
  same(document.getElementById('version').textContent, 'Version 2.61', 'start page: the version in English');
  same(document.documentElement.lang, 'en', 'start page: and it says so');
}

// --- a page whose own texts are still English ------------------------------------------------------------------------

{
  const stats = resolve(fs.readFileSync(path.join(HTML_DIR, 'StatsPage.html'), 'utf8'), HTML_DIR);
  const { document } = load(stats, pseudo.stdout, 'http://reader/stats');
  const active = document.querySelector('.nav-links a.active');
  same(active && active.textContent, '[Reading Stats]', 'bar: the page being shown is highlighted, in the language');
  same(active && active.lang, 'en-XA', 'bar: each translated text names its language');
  same(document.querySelector('.theme-toggle').title, '[Colour mode: Automatic (as the system)]', 'header: the colour mode');
  same(document.documentElement.lang, 'en', 'a page with English texts of its own stays an English one');
}

// --- the functions ---------------------------------------------------------------------------------------------------

{
  const body = `<p id="rich" data-tl>The packs are under
      <a href="#packs">Language  packs</a> &amp; more.</p>
    <p id="amp" data-tl>Black &amp; White</p>
    <input id="field" data-tl placeholder="Search" title="Not there">
    <p id="chain" data-tl>One</p>
    <p id="plain">Search</p>`;
  const html = `<!DOCTYPE html><html lang="en"><head>${shared}</head><body>${body}</body></html>`;
  const window = load(html, {
    lang: 'pl',
    texts: {
      'The packs are under <a href="#packs">Language packs</a> &amp; more.': '<a href="#packs">Pakiety</a> &amp; więcej.',
      'Black & White': 'Czerń & biel',
      'Search': 'Szukaj',
      'One': 'Two',
      'Two': 'Three',
      'Could not save: {error}': 'Nie zapisano: {error}',
      '{n} files': { one: '{n} plik', few: '{n} pliki', many: '{n} plików', other: '{n} pliku' }
    }
  });
  const { document } = window;
  await settled();
  const $ = (id) => document.getElementById(id);
  same($('rich').innerHTML, '<a href="#packs">Pakiety</a> &amp; więcej.', 'a sentence with a link is one text');
  same($('amp').textContent, 'Czerń & biel', 'an & in a text without tags is an &');
  same($('field').placeholder, 'Szukaj', 'a marked field: its placeholder');
  same($('field').title, 'Not there', 'an attribute without a translation stays');
  same($('plain').textContent, 'Search', 'a text without a mark stays, translation or not');
  window.eval('translateMarked(document)');
  same($('chain').textContent, 'Two', 'a translated text is not translated again');
  const run = (code) => window.eval(code);
  same(run(`tl('Could not save: {error}', { error: '{n} bytes' })`), 'Nie zapisano: {n} bytes', 'a value is filled in as it is');
  same(run(`tl('Could not save: {error}')`), 'Nie zapisano: {error}', 'a value that was not given leaves its place');
  same([1, 3, 5, 22].map((n) => run(`tln(${n}, '{n} file', '{n} files')`)).join(), '1 plik,3 pliki,5 plików,22 pliki', 'plural forms');
  same(run(`tln(2, '{n} book of {all}', '{n} books of {all}', { all: 9 })`), '2 books of 9', 'a number without a translation');
  same(run(`tln(1, '{n} book of {all}', '{n} books of {all}', { all: 9 })`), '1 book of 9', 'and its singular');
}

// --- the language files ----------------------------------------------------------------------------------------------

const languages = fs.readdirSync(path.join(HTML_DIR, 'texts')).filter((name) => name.endsWith('.json'));
check(languages.length >= 5, `${languages.length} languages`);
for (const name of languages) {
  const file = JSON.parse(fs.readFileSync(path.join(HTML_DIR, 'texts', name), 'utf8'));
  same(Intl.getCanonicalLocales(file._tag)[0], file._tag, `${name}: a tag the browser knows`);
  const categories = new Intl.PluralRules(file._tag).resolvedOptions().pluralCategories;
  const lacking = Object.entries(file).filter(([, forms]) => typeof forms === 'object' && forms.other &&
    categories.some((category) => !forms[category]));
  check(!lacking.length, `${name}: a form for ${categories.join(', ')}` + lacking.map(([text]) => '\n     ' + text).join(''));
}

// --- the tool, on a small project of its own -------------------------------------------------------------------------

{
  const root = fs.mkdtempSync(path.join(os.tmpdir(), 'web-texts-'));
  const html = path.join(root, 'src', 'network', 'html');
  const texts = path.join(html, 'texts');
  const reader = path.join(root, 'lib', 'I18n', 'translations');
  for (const dir of [texts, path.join(html, 'shared'), path.join(html, 'js'), reader]) fs.mkdirSync(dir, { recursive: true });
  fs.writeFileSync(path.join(reader, 'german.yaml'), '_language_name: "Deutsch"\n_language_code: "DE"\n');
  const page = (body, attributes = '') => fs.writeFileSync(path.join(html, 'Page.html'), `<html${attributes}><body>${body}</body></html>`);
  const german = (entries) => fs.writeFileSync(path.join(texts, 'german.json'), typeof entries === 'string' ? entries : JSON.stringify({ _tag: 'de', ...entries }));
  const run = (...args) => tool('--root', root, ...args);
  const refuses = (part, what) => {
    const r = run('--check');
    check(r.status === 1 && r.stderr.includes(part), `refused: ${what}` + (r.stderr.includes(part) ? '' : ` (said ${JSON.stringify(r.stderr)})`));
  };
  const accepts = (what) => {
    const r = run('--check');
    check(r.status === 0, `accepted: ${what}` + (r.stderr ? ' (said ' + r.stderr + ')' : ''));
  };

  page(`<p data-tl>Save {name}</p><p data-tl>See <b>this</b> one</p><script>
    // tl() in a comment is no call, and neither is html(x) or a.tl(x)
    const accept = '*/*'; html(x); a.tl(x); tln(count(a, 'b'), '{n} file', '{n} files');
    say(tl('A long ' + "text", { a: 1 }), \`\${tl('It\\'s \\u00e9')}\`);
  </script>`);
  german({});
  accepts('a language with nothing translated yet');
  same(run('--list').stdout.split('\n').filter((line) => line.startsWith('    ')).map((line) => line.trim()).join('|'),
    "Save {name}|See <b>this</b> one|{n} files|A long text|It's é", 'the texts of elements and scripts, in order');

  german({ 'Save {name}': '{name} speichern', 'See <b>this</b> one': '<b>Dies</b> ansehen', 'Gone': 'Weg',
    '{n} files': { one: 'eine Datei', other: '{n} Dateien' } });
  accepts('moved places and tags, a singular in words, a text no longer used');
  german({ 'Save {name}': 'Speichern' });
  refuses('{name} is missing', 'a place left out');
  german({ 'Save {name}': '{name} {size} speichern' });
  refuses('{size} is not in the English text', 'a place that is never filled');
  german({ 'See <b>this</b> one': 'Siehe <i>dies</i>' });
  refuses('tags differ', 'other tags');
  german({ 'A long text': 'Ein "langer" Text' });
  refuses('" is not allowed', 'a quote that would end an attribute');
  german({ 'A long text': 'a < b' });
  refuses('< is not allowed', 'a < that would begin a tag');
  german({ '{n} files': 'Dateien' });
  refuses('a form for each plural category', 'one form for all numbers');
  german({ '{n} files': { one: '{n} Datei', other: 'Dateien' } });
  refuses('{n} is missing', 'a plural without its number');
  german('{"_tag": "de", "Gone": "Weg", "Gone": "Fort"}');
  refuses('twice', 'a text given twice');
  german('{"_tag": "de",}');
  refuses('not valid JSON', 'a broken file');
  german('{}');
  refuses('"_tag"', 'a file without its tag');
  german({});

  page('<script>tl(name)</script>');
  refuses('as a literal', 'a text the tool cannot find');
  page('<p data-tl>a<b data-tl>b</b></p>');
  refuses('inside a marked one', 'a mark inside another');
  page('<p data-tl><b>a</b> <b>b</b></p>');
  refuses('between two tags', 'a space the page build takes out');
  page('<p>Forgotten</p>', ' data-tl-page');
  refuses('"Forgotten" has no data-tl', 'a text without a mark on a page that is done');
  page('<p translate="no">Forgotten</p><p data-tl>Known</p><p>📚 %%CROSSPOINT%% 12</p>', ' data-tl-page');
  accepts('names, marks, symbols and the product name on a page that is done');

  // An update keeps what is there, adds what is new and names the text it may have come from.
  german({ 'The file was uploaded': 'Die Datei wurde hochgeladen', 'Known': 'Bekannt' });
  page("<p data-tl>Known</p><script>tl('The file was uploaded.'); tln(n, 'a book', '{n} books')</script>");
  const r = run('--update', 'german');
  const updated = JSON.parse(fs.readFileSync(path.join(texts, 'german.json'), 'utf8'));
  same(Object.keys(updated).join('|'), '_tag|Known|The file was uploaded.|{n} books|The file was uploaded', 'update: the order of the pages, then what is unused');
  check(updated.Known === 'Bekannt' && updated['The file was uploaded.'] === '' && updated['The file was uploaded'] !== '', 'update: nothing is lost');
  check(r.stdout.includes('was perhaps "The file was uploaded"'), 'update: it names the text a new one came from');
  accepts('the updated file');
  check(run('--update', 'klingon', '--tag', 'tlh').status === 1, 'update: refused for a language the reader does not have');
  fs.rmSync(root, { recursive: true });
}

process.exit(failures ? 1 : 0);
