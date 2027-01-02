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

// --- the Settings page, translated as a whole too ---------------------------------------------------------------------

const settingsPage = resolve(fs.readFileSync(path.join(HTML_DIR, 'SettingsPage.html'), 'utf8'), HTML_DIR);
const HELP = new Function(fs.readFileSync(path.join(HTML_DIR, 'shared', 'SettingsHelp.js.inc'), 'utf8') + '\nreturn SETTINGS_HELP;')();

// The page with `table` as its texts, and a reader that has every setting with an explanation, two networks and a
// server. What the reader sends is written in digits, so that every word on the page is one of its own.
async function openSettings(table, search = '') {
  const categories = Object.keys(HELP.categories), sections = Object.keys(HELP.sections).filter((name) => name !== 'Downloads');
  const rows = Object.keys(HELP.settings).map((key, i) => ({
    key, name: '1', type: 'toggle', value: 0,
    category: '2', categoryEn: categories[i % categories.length],
    subcategory: i < sections.length * categories.length && i % categories.length === 0 ? '3' : '',
    subcategoryEn: i % categories.length === 0 ? sections[i / categories.length] || '' : ''
  }));
  rows.push({ key: 'koPassword2', name: '1', type: 'string', obfuscated: true, isSet: true, category: '2', categoryEn: categories[0] });
  const answers = {
    '/api/settings': rows,
    '/api/wifi': [{ ssid: '4', hasPassword: true, isLastConnected: true }, { ssid: '5', hasPassword: false }],
    '/api/opds': [{ name: '6', url: 'https://6/', username: '', hasPassword: true }],
    '/api/plugins': [{ name: '7', requires: ['8'] }]
  };
  const script = typeof table === 'string' ? table : 'window.WEB_TEXTS=' + JSON.stringify(table);
  const { window } = new JSDOM(settingsPage.replaceAll('%%CROSSPOINT%%', '9').replace(TEXTS_JS, () => `<script>${script}</script>`), {
    url: 'http://reader/settings' + search, runScripts: 'dangerously', virtualConsole: new VirtualConsole(),
    beforeParse(w) {
      w.scrollTo = () => {};
      // It answers every question and refuses every change.
      w.fetch = (address, options) => Promise.resolve(address in answers && !options
        ? { ok: true, status: 200, json: () => Promise.resolve(answers[address]) }
        : { ok: false, status: 500, text: () => Promise.resolve('') });
    }
  });
  await settled();
  return window;
}

// The words under `root` that did not come from a translation: its texts, and the attributes a reader sees or hears.
function untranslated(root) {
  const words = [];
  const say = (text) => {
    let rest = text;
    for (let before = ''; before !== rest;) rest = (before = rest).replace(/\[[^[\]]*\]/g, '');
    if (/[A-Za-z]{2}/.test(rest.replace(/\b(KB|MB|GB|MHz|ms|px)\b/g, ''))) words.push(text.trim());
  };
  (function walk(node) {
    if (node.nodeType === 3) say(node.data);
    if (node.nodeType !== 1 || /^(SCRIPT|STYLE)$/.test(node.tagName) || node.getAttribute('translate') === 'no') return;
    for (const name of ['title', 'placeholder', 'aria-label', 'alt']) say(node.getAttribute(name) || '');
    // A sentence with a link is one text: its brackets stand around both.
    if (/^\[[\s\S]*\]$/.test(node.textContent.trim()) && !node.querySelector('[class]')) return;
    node.childNodes.forEach(walk);
  })(root);
  return words.filter((text) => text !== 'https://example.com/opds');
}

{
  const window = await openSettings(pseudo.stdout);
  const { document } = window;
  const $ = (id) => document.getElementById(id);
  const shown = new Set([...document.querySelectorAll('.setting-help, .section-help, .panel-head p')].map((node) => node.textContent));
  const help = [...Object.values(HELP.categories), ...Object.values(HELP.sections), ...Object.values(HELP.settings)];
  const missing = help.filter((text) => text !== HELP.sections.Downloads && !shown.has(`[${text}]`));
  check(help.length > 180 && !missing.length, `settings: ${help.length} explanations ask for their translation` + missing.map((text) => '\n     ' + text).join(''));
  same(document.title, '[Settings] - 9', 'settings: the title names the page in the language');
  same(document.documentElement.lang, 'en-XA', 'settings: it says which language it is in');

  // Everything the page can show without an answer going wrong: forms opened, a change, a search without a result.
  for (const button of document.querySelectorAll('#wifiList > button, #opdsList button')) if (button.textContent.includes('+')) button.click();
  check($('wifi-new') && $('opds-new'), 'settings: the forms for a new network and server open');
  $('set-' + Object.keys(HELP.settings)[0]).click();
  same($('saveSummary').textContent, '[1 unsaved change]', 'settings: one change');
  $('set-' + Object.keys(HELP.settings)[1]).click();
  same($('saveSummary').textContent, '[2 unsaved changes]', 'settings: two changes');
  $('search').value = '0000';
  $('search').dispatchEvent(new window.Event('input'));
  same(untranslated(document.body).join('|'), '', 'settings: every word on the page asks for its translation');
  $('saveBtn').click();
  await settled();
  same($('toast').textContent, '[Could not save: [the reader refused the change]]', 'settings: a failed save is told in the language');
}
{
  // A link made for the English page finds its settings in every language.
  const german = { lang: 'de', texts: { [HELP.settings.gestLongTapText]: 'Schlägt das Wort nach.' } };
  const found = async (search) => [...(await openSettings(german, search)).document.querySelectorAll('.setting[data-key]:not(.hidden)')].map((row) => row.dataset.key);
  check((await found('?q=dictionary')).includes('gestLongTapText'), 'settings: /settings?q=dictionary finds its settings in German');
  same((await found('?q=nach.')).join(), 'gestLongTapText', 'settings: and a search in German finds a German explanation');
}

// --- Reading Stats and System Info, translated as a whole too ---------------------------------------------------------

// `name` with `table` as its texts. `answers` maps an address to what the reader says, or to an HTTP status.
async function openPage(name, url, table, answers) {
  const html = resolve(fs.readFileSync(path.join(HTML_DIR, name), 'utf8'), HTML_DIR).replaceAll('%%CROSSPOINT%%', '9');
  const script = table ? 'window.WEB_TEXTS=' + JSON.stringify(table) : '';
  const said = [];
  const { window } = new JSDOM(html.replace(TEXTS_JS, () => `<script>${script}</script>`), {
    url, runScripts: 'dangerously', virtualConsole: new VirtualConsole(),
    beforeParse(w) {
      w.fetch = (address) => {
        const answer = answers[address];
        return Promise.resolve(typeof answer === 'number'
          ? { ok: false, status: answer, statusText: '', json: () => Promise.resolve({}) }
          : { ok: true, status: 200, json: () => Promise.resolve(answer) });
      };
      w.confirm = (text) => { said.push(text); return true; };
      w.alert = (text) => said.push(text);
      // The chart finds the bar under the pointer by the chart's place on the page.
      w.Element.prototype.getBoundingClientRect = () => ({ left: 0, width: 300 });
    }
  });
  await settled();
  return { window, document: window.document, said };
}
// Every text in brackets, with Japanese dates: those have no Latin letters, so that any left is a forgotten text.
const bracketed = { lang: 'ja', texts: collected };

const MINUTE = 60, HOUR = 3600, DAY = 86400, TODAY = 20820;
const ago = (seconds) => Math.floor(Date.now() / 1000) - seconds - 5;
const book = (docId, more) => ({ docId, title: docId, author: '7', totalSeconds: 5000, pagesTurned: 90, sessions: 2, progress: 42, etaSeconds: 5000,
  firstReadEpoch: ago(40 * DAY), lastReadEpoch: ago(0), finishedCount: 0, lastFinishedEpoch: 0, days: [[TODAY, 60]], ...more });
const STATS = {
  totalSeconds: 5025, totalSessions: 41, totalPagesTurned: 90, bookCount: 4, finishedBookCount: 3, todayDayIndex: TODAY, currentStreak: 4,
  longestStreak: 9, globalDays: [[TODAY, 754], [TODAY - 1, 12], [TODAY - 40, 5025]],
  books: [
    book('1', { totalSeconds: 9000, finishedCount: 2, lastFinishedEpoch: ago(3 * DAY) }),
    book('2', { totalSeconds: 8000, finishedCount: 1, progress: 100, lastReadEpoch: ago(5 * MINUTE) }),
    book('3', { totalSeconds: 7000, etaSeconds: 20, lastReadEpoch: ago(2 * HOUR) }),
    book('4', { totalSeconds: 6000, etaSeconds: 600, lastReadEpoch: ago(DAY) })
  ]
};
{
  const { window, document, said } = await openPage('StatsPage.html', 'http://reader/stats', bracketed, { '/api/stats': STATS, '/api/stats/remove': 500 });
  const rows = () => [...document.querySelectorAll('.book-row')];
  same(rows().length, 4, 'stats: the books are listed');
  rows()[0].click();
  check(document.querySelector('.book-detail .remove-book'), 'stats: a book opens');
  for (const chart of document.querySelectorAll('.sparkline')) chart.dispatchEvent(new window.MouseEvent('click', { clientX: 5 }));
  same([...document.querySelectorAll('.picked-day')].map((node) => node.textContent.split(' · ')[1]).join(), '[no reading],[no reading]', 'stats: a tapped day without reading');
  same(untranslated(document.body).join('|'), '', 'stats: every word on the page asks for its translation');
  same(document.title, '[Reading Stats] - 9', 'stats: the title names the page in the language');
  same(document.documentElement.lang, 'ja', 'stats: it says which language it is in');
  document.querySelector('.remove-book').click();
  await settled();
  same(said.join('|'), '[Remove "1" from reading stats?]\n\n[Its reading time is taken out of the totals. The book itself stays on the device.]|' +
    '[Could not remove the book: HTTP 500]', 'stats: removing a book asks, and fails, in the language');
}
for (const [what, answer] of [['nothing read yet', { totalSeconds: 0, books: [] }], ['totals without books', { ...STATS, books: [], globalDays: [] }]]) {
  const { document } = await openPage('StatsPage.html', 'http://reader/stats', bracketed, { '/api/stats': answer });
  check(document.querySelector('#content .empty'), `stats: ${what} says so`);
  same(untranslated(document.body).join('|'), '', `stats: ${what}, in the language`);
}
{
  const { document } = await openPage('StatsPage.html', 'http://reader/stats', bracketed, { '/api/stats': 500 });
  same(document.querySelector('#content').textContent, '[Failed to load stats: HTTP 500]', 'stats: a failed load is told in the language');
}
{
  // In English the durations and times are written as on the reader. Dates follow the page's language, not the browser's.
  const cells = async (table) => {
    const { document } = await openPage('StatsPage.html', 'http://reader/stats', table, { '/api/stats': STATS });
    return { days: [...document.querySelectorAll('.days-table td')].map((node) => node.textContent),
      books: [...document.querySelectorAll('.book-row')].map((row) => [...row.cells].slice(3).map((node) => node.textContent).join()) };
  };
  const english = await cells(null);
  same(english.books.join('|'), '1h 23m,just now|done,5m ago|<1m,2h ago|10m,1d ago', 'stats: times in English');
  same(english.days.filter((_, i) => i % 2).join(), '12m 46s,12m 34s,12s,1h 23m,1h 23m', 'stats: durations in English');
  const german = await cells({ lang: 'de', texts: JSON.parse(fs.readFileSync(path.join(HTML_DIR, 'texts', 'german.json'), 'utf8')) });
  const date = (options) => new Date(TODAY * DAY * 1000).toLocaleDateString('de', { timeZone: 'UTC', ...options });
  same(german.days.slice(0, 3).join('|'), [date({ month: 'long', year: 'numeric' }), '12 min 46 s', date({ weekday: 'short', month: 'short', day: 'numeric' })].join('|'), 'stats: months, days and durations in German');
  same(german.books.join('|'), '1 h 23 min,gerade eben|fertig,vor 5 min|<1 min,vor 2 h|10 min,vor 1 Tag', 'stats: times in German');
}

const STATUS = { version: '1', deviceType: '2', displayWidth: 792, displayHeight: 528, chipVersion: '3', chipLock: '4', cpuMHz: 160, mode: '5', ip: '6', macAddress: '7',
  freeHeap: 123456, minFreeHeap: 98304, maxAllocHeap: 61440, appPartitionSize: 6553600, flashTotal: 16777216, batteryPercent: 87, charging: true, uptime: 3723,
  sdTotal: 32e9, sdUsed: 15e8 };
for (const [what, fast, full] of [['with its answers', STATUS, STATUS], ['with nothing known', {}, {}], ['when the reader refuses', 500, 500]]) {
  const { document } = await openPage('HomePage.html', 'http://reader/systeminfo', bracketed, { '/api/status/fast': fast, '/api/status?phase=full': full });
  same(untranslated(document.body).join('|'), '', `system info ${what}: every word asks for its translation`);
  document.getElementById('load-sd-button').click();
  await settled();
  same(untranslated(document.body).join('|'), '', `system info ${what}: and after the card was asked`);
  same(document.title, '[System Info] - 9', `system info ${what}: the title too`);
}
{
  const values = async (table) => {
    const { document } = await openPage('HomePage.html', 'http://reader/systeminfo', table, { '/api/status/fast': STATUS });
    return ['uptime', 'battery', 'heap-combined', 'sd-space'].map((id) => document.getElementById(id).textContent).join('|');
  };
  same(await values(null), '1h 02m 03s|87% (Charging)|120.56 / 96 / 60 KB|Not loaded', 'system info: values in English');
  same(await values({ lang: 'de', texts: {} }), '1h 02m 03s|87% (Charging)|120,56 / 96 / 60 KB|Not loaded', 'system info: numbers in the page\'s language');
}

// --- a page whose own texts are still English ------------------------------------------------------------------------

{
  const page = resolve(fs.readFileSync(path.join(HTML_DIR, 'DiagnosticsPage.html'), 'utf8'), HTML_DIR);
  const { document } = load(page, pseudo.stdout, 'http://reader/diagnostics');
  const active = document.querySelector('.nav-links a.active');
  same(active && active.textContent, '[Diagnostics]', 'bar: the page being shown is highlighted, in the language');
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

  page('<title>Known - %%CROSSPOINT%%</title><p data-tl>Known</p>', ' data-tl-page');
  accepts('a title that names the page as its texts do');
  page('<title>Other - %%CROSSPOINT%%</title><p data-tl>Known</p>', ' data-tl-page');
  refuses('"Other - %%CROSSPOINT%%" has no data-tl', 'a title with a name that no text has');

  // The table of explanations is plain data, and a page passes its entries to tl().
  const help = path.join(html, 'shared', 'SettingsHelp.js.inc');
  fs.writeFileSync(help, '// Explanations.\nconst SETTINGS_HELP = {\n  "a": { "x": "First" },\n  "b": { "y": "Second" }\n};\n');
  page('<script>tl(SETTINGS_HELP.a[key]); tl(lookup(SETTINGS_HELP.b, key));</script>');
  accepts('texts from the table');
  same(run('--list').stdout.trim().split(/\n\s*/).join('|'), 'SettingsHelp.js.inc:x|First|SettingsHelp.js.inc:y|Second', 'every value of the table is a text');
  fs.writeFileSync(help, "const SETTINGS_HELP = { a: 'First' };\n");
  refuses('has to be JSON', 'a table the tool cannot read');
  fs.rmSync(help);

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
