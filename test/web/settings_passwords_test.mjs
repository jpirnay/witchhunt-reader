#!/usr/bin/env node
// Tests the Settings page's stored-password fields (src/network/html/SettingsPage.html). The reader
// keeps a stored password only for the server or network it was stored for: an edit that points the
// sync server or an OPDS catalog at another server, or renames a Wi-Fi network, drops it unless a new
// one is typed (KOReaderServerUrl::keepsLogin(), OpdsLoginScope::reaches(), WifiNetworkEdit::password()).
// The field says so while the edit is typed, not only after the save, by the reader's own rule:
//
//   * Wi-Fi: another SSID, compared as saved (trimmed, case kept);
//   * OPDS: another origin, a URL without a scheme read as https as a save stores it;
//   * KOReader sync: another origin, an empty URL being the public server;
//   * a settings save that moves the sync server reads the settings again, so the field shows the
//     password the reader dropped as not set.
//
// The page is loaded into jsdom and runs its own inline script (includes resolved); fetch is a fake.
//
//   node test/web/settings_passwords_test.mjs <dir with node_modules/jsdom>
// Exit status 0: every check passed.

import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const deps = process.argv[2];
if (!deps) {
  console.error('usage: node test/web/settings_passwords_test.mjs <dir with node_modules/jsdom>');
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
function same(actual, expected, what) {
  check(actual === expected, what + (actual === expected ? '' : ` (got ${JSON.stringify(actual)}, want ${JSON.stringify(expected)})`));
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

function response(status, body) {
  return {
    ok: status >= 200 && status < 300,
    status,
    statusText: String(status),
    json: async () => (typeof body === 'string' ? JSON.parse(body) : body),
    text: async () => (typeof body === 'string' ? body : JSON.stringify(body)),
  };
}

const KEPT = 'Unchanged - type to replace';
const UNSET = 'Not set';
const dropped = (placeholder) => /not kept/i.test(placeholder || '');

function syncRows(url, passwordSet) {
  const row = (key, name, extra) => Object.assign(
    { key, name, category: 'KOReader Sync', subcategory: '', submenu: '', type: 'string' }, extra);
  return [
    row('koServerUrl', 'Sync Server URL', { value: url }),
    row('koUsername', 'Username', { value: 'reader' }),
    row('koPassword', 'Password', { value: '', obfuscated: true, isSet: passwordSet }),
  ];
}

// The page as the reader serves it: sync settings with a stored password, a Wi-Fi network with one
// and an open one, an OPDS catalog with one. After a settings save the reader answers what it holds.
function loadPage() {
  const html = resolveIncludes(fs.readFileSync(path.join(HTML_DIR, 'SettingsPage.html'), 'utf8'));
  const state = { settings: syncRows('https://sync.example', true), gets: 0, posts: [] };
  const beforeParse = (w) => {
    w.fetch = async (u, init = {}) => {
      const url = String(u);
      const method = (init.method || 'GET').toUpperCase();
      if (url === '/api/settings' && method === 'GET') {
        state.gets++;
        return response(200, state.settings);
      }
      if (url === '/api/settings' && method === 'POST') {
        const body = JSON.parse(init.body);
        state.posts.push(body);
        // The reader's rule, for what this test posts: another server drops the password.
        if ('koServerUrl' in body && !('koPassword' in body)) state.settings = syncRows(body.koServerUrl, false);
        return response(200, 'Applied');
      }
      if (url === '/api/wifi') {
        return response(200, [
          { ssid: 'Home', hasPassword: true, isLastConnected: true },
          { ssid: 'Open', hasPassword: false, isLastConnected: false },
        ]);
      }
      if (url === '/api/opds') {
        return response(200, [{ name: 'Library', url: 'https://opds.example/opds', username: 'u', hasPassword: true }]);
      }
      return response(404, '');
    };
    w.alert = () => {};
    w.confirm = () => true;
    if (!w.TextEncoder) w.TextEncoder = TextEncoder;
    if (!w.TextDecoder) w.TextDecoder = TextDecoder;
  };
  const dom = new JSDOM(html, { url: 'http://reader.test/settings', runScripts: 'dangerously', virtualConsole: new VirtualConsole(), beforeParse });
  return { w: dom.window, state };
}

async function until(w, cond, what) {
  for (let i = 0; i < 200; i++) {
    if (cond()) return true;
    await new Promise((r) => w.setTimeout(r, 5));
  }
  return check(false, 'timed out waiting for ' + what);
}

function type(w, id, value) {
  const input = w.document.getElementById(id);
  input.value = value;
  input.dispatchEvent(new w.Event('input', { bubbles: true }));
}
const hint = (w, id) => w.document.getElementById(id).placeholder;

const { w, state } = loadPage();
if (await until(w, () => w.document.getElementById('opds-pass-0') && w.document.getElementById('set-koPassword'), 'the page to load')) {
  console.log('# Wi-Fi');
  same(hint(w, 'wifi-pass-0'), KEPT, 'a stored password reads as unchanged');
  type(w, 'wifi-ssid-0', 'Free Wi-Fi');
  check(dropped(hint(w, 'wifi-pass-0')), 'renaming the network says its password is not kept');
  type(w, 'wifi-ssid-0', 'home');
  check(dropped(hint(w, 'wifi-pass-0')), 'another case is another network');
  type(w, 'wifi-ssid-0', ' Home ');
  same(hint(w, 'wifi-pass-0'), KEPT, 'the name typed back (as saved, trimmed) keeps it');
  type(w, 'wifi-ssid-1', 'Elsewhere');
  same(hint(w, 'wifi-pass-1'), UNSET, 'a network with no password has none to lose');

  console.log('# OPDS');
  same(hint(w, 'opds-pass-0'), KEPT, 'a stored password reads as unchanged');
  type(w, 'opds-url-0', 'https://OPDS.example:443/catalog');
  same(hint(w, 'opds-pass-0'), KEPT, 'another path on the same server keeps it');
  type(w, 'opds-url-0', 'opds.example/opds');
  same(hint(w, 'opds-pass-0'), KEPT, 'a URL without a scheme is saved as https: the same server');
  type(w, 'opds-url-0', 'https://attacker.example/opds');
  check(dropped(hint(w, 'opds-pass-0')), 'another host says the password is not kept');
  type(w, 'opds-url-0', 'http://opds.example/opds');
  check(dropped(hint(w, 'opds-pass-0')), 'https to http says the password is not kept');
  type(w, 'opds-url-0', 'https://opds.example:8443/opds');
  check(dropped(hint(w, 'opds-pass-0')), 'another port says the password is not kept');

  console.log('# KOReader sync');
  same(hint(w, 'set-koPassword'), KEPT, 'a stored password reads as unchanged');
  type(w, 'set-koServerUrl', 'https://sync.example/');
  same(hint(w, 'set-koPassword'), KEPT, 'the same server keeps it');
  type(w, 'set-koServerUrl', '');
  check(dropped(hint(w, 'set-koPassword')), 'the public server instead says the password is not kept');
  type(w, 'set-koServerUrl', 'https://elsewhere.example');
  check(dropped(hint(w, 'set-koPassword')), 'another host says the password is not kept');

  const getsBefore = state.gets;
  w.document.getElementById('saveBtn').click();
  await until(w, () => state.gets > getsBefore && w.document.getElementById('set-koPassword'), 'the settings read after the save');
  same(state.posts.length, 1, 'the save posts once');
  check(state.posts[0] && !('koPassword' in state.posts[0]), 'no password is posted');
  check(state.gets > getsBefore, 'a save that moves the sync server reads the settings again');
  same(hint(w, 'set-koPassword'), UNSET, 'the dropped password then shows as not set');
}

console.log(failures ? `\n${failures} check(s) failed` : '\nall checks passed');
process.exit(failures ? 1 : 0);
