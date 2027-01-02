# The web interface in the reader's language: design

Issue #1546 (notoriouslab). Read from the code on master 8f60f6466. Nothing here is built. The page script below was
tried on the start page in Firefox (Traditional Chinese and English) and in Node (Polish plurals). No reader has run
any of it.

## Intent

With the reader set to Chinese, the web pages show the setting names in Chinese, because those come from the reader,
and everything else in English. The pages should follow the reader's language throughout.

- **Goals**
  - The pages appear in the language set on the reader, with nothing to choose or install.
  - A text without a translation shows in English. A new feature never waits for a translator.
  - Writing a new web text stays nearly as easy as today.
  - No text is held in the reader's memory, and none counts against the 32,767 bytes of `lib/I18n/translations`.
- **Non-goals**
  - The setup page. It sits in the app image and is what installs the other pages.
  - Error messages the reader sends, the saved diagnostics report and the optimizer's saved log. Reports should stay
    comparable.
  - Plugins' own texts. A plugin can read the language from `document.documentElement.lang`.
  - A right-to-left page layout (see "Left for later").

## The two questions in the issue

**Do we want this? Yes.** `SCOPE.md` names languages "both in the reader and in the interfaces". All the work happens
in the browser, and the firmware only sends one more file.

**Bundle or language packs? The bundle.**

- **The objection to the bundle hardly applies.** A corrected translation does change the bundle, and every reader
  installs it again. But the pages already changed in eight of the nine steps from 2.50 to 2.60, so readers install
  a new bundle with almost every release anyway.
- **The language packs have a trap.** Every release checked (2.41RC and 2.50 to 2.60) drops a whole manifest family
  when one of its files is not of the family's format (`src/util/FontManifestReader.cpp:261`). A second file in
  `Language-ChineseTraditional` would make that language vanish from the Font Manager of those readers. The texts would
  need a new format and 31 new families.
- **Packs drift from the pages.** One pack on master serves every firmware, so an older reader's pages would slowly
  lose their translations. In the bundle, pages and texts are always from the same build.
- **Packs would need an extra step.** A reader that already has its language pack would not get the web texts until
  someone updates it. The bundle arrives by itself on the first visit.

**The cost is size.** The bundle has 528,678 bytes today. Filled with sample text from the reader's own translations,
a fully translated language comes to 28 to 39 KB compressed. The two Chinese ones add about 11 %. All 31 would add
about 1 MB and triple the download for everyone. Hence two rules:

1. **A language goes in when someone who reads it has written or checked it.** No machine translation to fill the list:
   the common browsers can translate an English page themselves.
2. **At about 200 KB of texts (six languages), they move to a release file of their own**, from which the reader takes
   only its language. Pages and translations stay as they are, because the pages ask for `/js/texts.js` and do not know
   where it comes from.

## The English text is the key

The issue expects each text to need a key. This design uses the English text itself, as gettext does:

```html
<button data-tl>Save changes</button>
```
```js
toast(tl('Could not save: {error}', { error: e.message }), true);
```

- The pages stay readable, and there are no 900 key names to invent.
- English needs no file. A text that is missing from a translation is simply shown as written.
- When the English wording changes, the old translation no longer matches and the text goes back to English. With named
  keys, the outdated translation would stay without anyone noticing.

The price is that a corrected typo in an English text drops its translations. The tool below helps to carry them over.

If one English word needs two translations ("Open" as a verb and as a state), reword one of them in English.

## How it works

**1. The translation files.** One JSON file per language, named like the reader's own translation:
`src/network/html/texts/chinese_traditional.json`.

```json
{
  "_tag": "zh-Hant",
  "Save changes": "儲存變更",
  "Could not save: {error}": "無法儲存：{error}",
  "{n} unsaved changes": { "other": "{n} 項未儲存的變更" }
}
```

`_tag` is the language tag for the browser, which picks the right Han letter forms by it. The reader's own code (`ZT`)
comes from the `_language_code` of the YAML file with the same name. Plurals use the browser's categories
(`Intl.PluralRules`): Chinese has only `other`, Polish has `one`, `few`, `many` and `other`.

**2. The build.** `scripts/build_html.py` turns each file into `texts-<code>.js.gz`, which sets `window.WEB_TEXTS`, and
adds it to the bundle and to `PAGES_ID`. It leaves out empty entries and texts that no page uses any more.

**3. The server.** `GET /js/texts.js` answers with the file of the language set on the reader
(`I18N.getLanguageCode(I18N.getLanguage())`). For English, or a language without a file, the answer is an empty script.

The ETag needs the language in it. Today one ETag, the pages' identity, stands for every file
(`src/network/WebAssets.cpp:185`). Left like that, a browser would be told "not changed" after the reader's language was
switched, and keep the old one.

**4. The pages.** Each page except setup includes `shared/Texts.html.inc` in its head, before any other script:

```html
<script src="/js/texts.js"></script>
<script>
  const TEXTS = window.WEB_TEXTS || { lang: '', texts: {} };
  function fillText(text, values) {
    return text.replace(/\{(\w+)\}/g, (hole, name) => (values && name in values ? values[name] : hole));
  }
  // The text in the reader's language, or the English one it was asked for.
  function tl(english, values) { return fillText(TEXTS.texts[english] || english, values); }
  // The same for a number: tln(3, '{n} file', '{n} files'). Filed under the second text.
  function tln(n, one, other, values) {
    const forms = TEXTS.texts[other];
    const text = forms ? forms[new Intl.PluralRules(TEXTS.lang).select(n)] || forms.other : n === 1 ? one : other;
    return fillText(text, { n, ...values });
  }
  if (TEXTS.lang) {
    document.documentElement.lang = TEXTS.lang;
    document.addEventListener('DOMContentLoaded', () => {
      for (const node of document.querySelectorAll('[data-tl]')) {
        const as = node.children.length ? 'innerHTML' : 'textContent';
        const text = TEXTS.texts[node[as].replace(/\s+/g, ' ').trim()];
        if (text) node[as] = text;
        for (const name of ['title', 'placeholder', 'aria-label', 'alt']) {
          if (node.hasAttribute(name)) node.setAttribute(name, tl(node.getAttribute(name)));
        }
      }
    });
  }
</script>
```

The texts load before the page's own scripts run, so `tl()` works everywhere, also in a constant at the top of a
script. If the file does not arrive, the page is in English. The name is `tl` because the pages already use `t` for
local variables in about 175 places, and `tr` for table rows.

`/api/status` does not have to report the language: the server picks the file.

## Rules for the texts

- **Whole sentences with places to fill**, never pieces joined with `+`. Other languages order words differently.
  `'Could not save: ' + e.message` becomes `tl('Could not save: {error}', { error: e.message })`.
- **A sentence with a link or bold text** gets `data-tl` on the element around it. The translation keeps the same tags
  and may move them.
- **Values put into HTML are escaped as today**: `tl('Delete {name}?', { name: escapeHtml(name) })`.
- **Only literal texts** in `tl()` and `tln()`, so that the tool finds them. `SettingsHelp.js.inc` is the one table it
  reads as a whole.
- **Dates and numbers** use `TEXTS.lang || undefined` as their locale: the page's language, or the browser's as today.

## The tool and the checks

`scripts/web_texts.py` collects every text from the pages and scripts.

- `--update chinese_traditional` adds new texts to the file with an empty translation and moves unused ones to its end.
  Where a new text closely resembles an unused one, it prints the pair, so that a translation can be carried over.
- `--check` runs in CI. It **fails** on real faults: a missing or unknown `{place}`, changed tags, `<`, `>`, `&` or `"`
  in a translation whose English has none, a missing plural form. It only **reports** how many texts each language lacks.

A test in `test/web` loads every converted page with a made-up language that puts each text in brackets, and fails when
a marked text stays without them. `scripts/web_preview.py --language pseudo` shows the same in a browser: whatever has
no brackets was forgotten. With `--language chinese_traditional`, a translator sees their work without a firmware build.

Tests that run a page's functions on their own also need the script above once those functions call `tl()`.

## Steps

Each step is a PR of its own and leaves the pages working.

0. **A fault that is there today.** In any language but English, the Settings page shows no explanations for its
   categories and sections, and links like `/settings#controls` do not work. The page looks them up by their English
   name, but the reader sends the translated one (`SettingsPage.html:385`, `:410`, `:598`;
   `CrossPointWebServer.cpp:2237`). `/api/settings` should also send the English names. Step 2 needs this.
1. **The mechanism**: build, server, page script, tool and checks, with the navigation bar, the page header and the
   start page, in Traditional and Simplified Chinese. `docs/i18n.md` and `.skills/SKILL.md` get the rules for new texts.
2. **Settings**: the 181 explanations and the page's own texts.
3. **The smaller pages**, one PR each: Reading Stats, System Info, Diagnostics, Plugins, Font Manager, Home Screen,
   Dictionaries.
4. **The File Manager** with its dialogs, the metadata editor and the converters. It writes much of its HTML from
   scripts, so it is the most work and comes last.

Besides the explanations there are between 700 texts (the count in the issue) and 930 (a script's count, which errs on
the high side).

## To check on a reader in step 1

On an X3, the tightest board:

- How much longer the start page takes, in English and in Chinese, near the router and with a weak signal. Every page
  load makes one more request, which the page waits for. After the first visit the answer is only "not changed",
  so it should be little, but nobody has measured it.
- The File Manager, which then loads two scripts at once at its start. The reader serves one connection at a time.
- Switching the reader's language and opening the same page again: the new language must show.
- The size of the image against master.

## Left for later

- **Arabic, Hebrew and Persian.** The texts would work, but the pages' layout is left-to-right. Someone who reads one
  of these languages should look at it before it goes in.
- **A language switch in the browser**, like the one for the colours. All languages are on the card, so it would be
  easy to add if someone needs another language than the reader's.
- **Shorter keys.** Numbers computed from the English texts instead of the texts themselves would save roughly 9 KB a
  language. The build and the page script could change to that without touching a page or a translation.
