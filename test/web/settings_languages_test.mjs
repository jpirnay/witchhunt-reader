#!/usr/bin/env node
// Tests the Settings page (src/network/html/SettingsPage.html) with the reader in another language.
// GET /api/settings sends the names of categories and sections translated, for the reader to see, and in
// English beside them (categoryEn, subcategoryEn). The page's explanations (shared/SettingsHelp.js.inc) and its
// links (/settings#controls) go by the English ones, so in every language:
//
//   * a category and a section show their explanation, under their translated name;
//   * /settings#controls opens Controls, and a panel has the same id as in English;
//   * a row without a category ("None", in the reader's language) makes no panel of its own.
//
// The answers are made from the reader's own translations (lib/I18n/translations). The page is loaded into
// jsdom and runs its own inline script (includes resolved); fetch is a fake.
//
//   node test/web/settings_languages_test.mjs <dir with node_modules/jsdom>
// Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/settings_languages_test.mjs <dir with node_modules/jsdom>');
  process.exit(2);
}
const { JSDOM, VirtualConsole } = createRequire(path.join(path.resolve(deps), 'noop.js'))('jsdom');

const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..');
const HTML_DIR = path.join(ROOT, 'src', 'network', 'html');

let failures = 0;
function check(ok, what) {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
  return ok;
}
function same(actual, expected, what) {
  const a = JSON.stringify(actual), e = JSON.stringify(expected);
  check(a === e, what + (a === e ? '' : ` (got ${a}, want ${e})`));
}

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

// A language's texts by key, as scripts/gen_i18n.py reads them: one `STR_KEY: "text"` a line.
function translations(language) {
  const texts = new Map();
  for (const line of fs.readFileSync(path.join(ROOT, 'lib', 'I18n', 'translations', language + '.yaml'), 'utf8').split('\n')) {
    const m = line.match(/^(STR_\w+):\s*(".*")\s*$/);
    if (m) texts.set(m[1], JSON.parse(m[2]));
  }
  return texts;
}

const ENGLISH = translations('english');
const HELP = new Function(fs.readFileSync(path.join(HTML_DIR, 'shared', 'SettingsHelp.js.inc'), 'utf8') + '\nreturn SETTINGS_HELP;')();

// [key, name, category, section, submenu] of rows of src/SettingsList.h, one category or more of each kind.
const ROWS = [
  ['sleepScreen', 'STR_SLEEP_SCREEN', 'STR_CAT_DISPLAY', 'STR_MENU_DISP_SLEEP', null],
  ['quickResumeSleepScreen', 'STR_QUICK_RESUME_TIMEOUT', 'STR_CAT_DISPLAY', null, null],
  ['fontFamily', 'STR_FONT_FAMILY', 'STR_CAT_READER', 'STR_MENU_READER_FONT', 'STR_MENU_READER_FONT'],
  ['btnShortBack', 'STR_BTN_SHORT_PRESS', 'STR_CAT_CONTROLS', 'STR_MENU_BTN_ACTIONS', null],
  ['showFileExtensions', 'STR_SHOW_FILE_EXTENSIONS', 'STR_CAT_SYSTEM', null, null],
  ['useClock', 'STR_USE_CLOCK', 'STR_CLOCK', null, null],
  ['koUsername', 'STR_KOREADER_USERNAME', 'STR_KOREADER_SYNC', null, null],
  ['statusBarClock', 'STR_CLOCK', 'STR_CUSTOMISE_STATUS_BAR', null, null],
  ['autoTurnSeconds', 'STR_AUTO_TURN_SECONDS', 'STR_NONE_OPT', null, null],
  ['opdsDownloadFolder', 'STR_OPDS_DOWNLOAD_FOLDER', 'STR_NONE_OPT', null, null],
];
const PANELS = ['STR_CAT_DISPLAY', 'STR_CAT_READER', 'STR_CAT_CONTROLS', 'STR_CAT_SYSTEM', 'STR_CLOCK', 'STR_KOREADER_SYNC',
  'STR_CUSTOMISE_STATUS_BAR'];
const PANEL_IDS = ['display', 'reader', 'controls', 'system', 'clock', 'koreader-sync', 'customise-status-bar'];

// What CrossPointWebServer::handleGetSettings() answers in `texts`' language. A key a language lacks reads as English.
function answer(texts) {
  const tr = (key) => (key ? texts.get(key) ?? ENGLISH.get(key) : '');
  const en = (key) => (key ? ENGLISH.get(key) : '');
  return ROWS.map(([key, name, category, section, submenu]) => ({
    key, name: tr(name), category: tr(category), categoryEn: en(category), subcategory: tr(section),
    subcategoryEn: en(section), submenu: tr(submenu), type: 'toggle', value: 0,
  }));
}

async function loadPage(settings, hash) {
  const html = resolveIncludes(fs.readFileSync(path.join(HTML_DIR, 'SettingsPage.html'), 'utf8'));
  const beforeParse = (w) => {
    w.fetch = async (u) => {
      const body = { '/api/settings': settings, '/api/wifi': [], '/api/opds': [] }[String(u)];
      return { ok: !!body, status: body ? 200 : 404, json: async () => body, text: async () => '' };
    };
    w.scrollTo = () => {};
    if (!w.TextEncoder) w.TextEncoder = TextEncoder;
    if (!w.TextDecoder) w.TextDecoder = TextDecoder;
  };
  const dom = new JSDOM(html, { url: 'http://reader.test/settings' + hash, runScripts: 'dangerously', virtualConsole: new VirtualConsole(), beforeParse });
  const w = dom.window;
  for (let i = 0; i < 200 && !w.document.querySelector('#settingsPanels .panel'); i++) await new Promise((r) => w.setTimeout(r, 5));
  return w;
}

const textOf = (node, selector) => node?.querySelector(selector)?.textContent ?? null;

console.log('# The explanations');
{
  // "Downloads" is the page's own card for the OPDS download settings, not a section the reader sends.
  const english = new Set([...ENGLISH.values()].map((t) => t.toLowerCase()));
  const unknown = [...Object.keys(HELP.categories), ...Object.keys(HELP.sections)]
    .filter((name) => name !== 'Downloads' && !english.has(name.toLowerCase()));
  same(unknown, [], 'every category and section explained is an English name of the reader');
}

for (const language of ['english', 'german', 'chinese_simplified', 'chinese_traditional']) {
  console.log('# ' + language);
  const texts = translations(language);
  const w = await loadPage(answer(texts), '#controls');
  const doc = w.document;
  const panels = [...doc.querySelectorAll('#settingsPanels .panel')];

  same(panels.map((p) => textOf(p, 'h2')), PANELS.map((key) => texts.get(key)),
    "the categories under the reader's names, and none for a row without one");
  same(panels.map((p) => p.id), PANEL_IDS.map((id) => 'panel-' + id), 'the panel ids are the English ones');
  same(panels.map((p) => textOf(p, '.panel-head p')), PANELS.map((key) => HELP.categories[ENGLISH.get(key)]),
    'each category shows its explanation');

  for (const key of ['STR_MENU_DISP_SLEEP', 'STR_MENU_READER_FONT', 'STR_MENU_BTN_ACTIONS']) {
    const card = [...doc.querySelectorAll('.settings-section')].find((c) => textOf(c, 'h3') === texts.get(key));
    same(textOf(card, '.section-help'), HELP.sections[ENGLISH.get(key)], `the section ${texts.get(key)} shows its explanation`);
  }
  check(!doc.querySelector('#settingsPanels .group-title'), 'a submenu named as its section is not titled again');
  check(!!textOf(doc.getElementById('opdsDownloads'), '.section-help'), 'the OPDS downloads card shows its explanation');

  const shown = () => [...doc.querySelectorAll('.panel:not(.hidden)')].map((p) => p.id);
  same(shown(), ['panel-controls'], '/settings#controls opens Controls');
  same(textOf(doc, '.cat-link.active span'), texts.get('STR_CAT_CONTROLS'), 'and marks it in the list');
  w.location.hash = '#koreader-sync';
  await new Promise((r) => w.setTimeout(r, 20));
  same(shown(), ['panel-koreader-sync'], 'a link followed on the page opens its panel');
  w.close();
}

console.log('# An answer without the English names');
{
  const w = await loadPage(answer(ENGLISH).map(({ categoryEn, subcategoryEn, ...row }) => row), '#controls');
  same([...w.document.querySelectorAll('#settingsPanels .panel')].map((p) => p.id), PANEL_IDS.map((id) => 'panel-' + id),
    'the page goes by the names there are');
  w.close();
}

console.log(failures ? `\n${failures} check(s) failed` : '\nall checks passed');
process.exit(failures ? 1 : 0);
