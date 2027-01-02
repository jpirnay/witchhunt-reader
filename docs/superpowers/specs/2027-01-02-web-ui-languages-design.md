# The web interface in the reader's language: design

Issue #1546 (notoriouslab). Written against master 8f60f6466. Steps 1 and 2 and the first pages of step 3 are built;
the rest is open. How to write and translate web texts is in `docs/i18n.md`, "The web interface".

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

1. **Start with languages whose readers can correct them** (decided 2027-01-02): Simplified and Traditional Chinese,
   Japanese, Russian and German. Their first versions are machine translations with the words of the reader's own menus.
   Once every page is translated, these five come to about 170 KB, a third more than today's bundle. For other
   languages, the common browsers can translate an English page themselves.
2. **At about 200 KB of texts, they move to a release file of their own**, from which the reader takes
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

If one English word needs two translations ("Light", the colour mode and the lamp), reword one of them in English.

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

The ETag names the language as well. For every other file it is the pages' identity alone. With only that, a browser
would be told "not changed" after the reader's language was switched, and keep the old one.

**4. The pages.** Each page except setup includes `shared/Texts.html.inc` in its head, before the scripts that show
texts. It loads `/js/texts.js` and defines `tl()` for a text, `tln()` for one with a number, and `translateMarked()`,
which puts the translations into the elements marked with `data-tl` once the page is there. The navigation bar calls it
itself, before the bar is first drawn.

The texts load before the page's own scripts run, so `tl()` works everywhere, also in a constant at the top of a
script. If the file does not arrive, the page is in English. The name is `tl` because the pages already use `t` for
local variables in about 175 places, and `tr` for table rows.

A page says it is in the reader's language (`lang` on the `html` element) only when all of its texts are marked, which
it declares with `data-tl-page`. Until then only the translated elements say so. Otherwise a browser would take a mostly
English page for a Chinese one and not offer to translate it.

`/api/status` does not have to report the language: the server picks the file.

## The tool and the checks

`scripts/web_texts.py` collects every text from the pages and scripts, brings a language file up to date (`--update`)
and checks them all (`--check`, in CI and in every build). The check fails on what would show wrong, never on a missing
translation. `web_preview.py --language pseudo` puts every text that can be translated in brackets; whatever shows
without them was forgotten. `test/web/web_texts_test.mjs` compares the texts the tool finds with those a browser would
look up, on every page.

`SettingsHelp.js.inc` is a table of texts, which the tool reads as a whole. It stays plain data, so a new explanation
needs no mark that could be forgotten, and the page still has the English one: a link such as `/settings?q=dictionary`
finds its settings in every language.

Dates and numbers use `LOCALE` (`Texts.html.inc`): the page's language, or the browser's where the page is in English.

## Steps

Each step is a PR of its own and leaves the pages working.

0. **A fault that is there today.** In any language but English, the Settings page shows no explanations for its
   categories and sections, and links like `/settings#controls` do not work. The page looks them up by their English
   name, but the reader sends the translated one (`SettingsPage.html:385`, `:410`, `:598`;
   `CrossPointWebServer.cpp:2237`). `/api/settings` should also send the English names. Step 2 needs this. It is a fix
   of its own: PR #1550.
1. **The mechanism. Built**: build, server, page script, tool and checks, with the navigation bar, the colour mode
   switch and the start page, in the five languages. The bar now goes on in a second row where its links do not fit: in
   German and Russian the last ones were cut off.
2. **Settings. Built**: the 181 explanations and the page's own texts, 240 in all, in German, Japanese and Russian. The
   Chinese ones are by notoriouslab (#1559), who proposed the whole.
3. **The smaller pages**. Reading Stats and System Info are **built**, in German, Japanese and Russian. Open: Diagnostics,
   Plugins, Font Manager, Home Screen, Dictionaries.
4. **The File Manager** with its dialogs, the metadata editor and the converters. It writes much of its HTML from
   scripts, so it is the most work and comes last.

Besides the explanations there are between 700 texts (the count in the issue) and 930 (a script's count, which errs on
the high side).

## What step 1 costs

Checked on an X3, the tightest board, on 2027-01-02, over a home network with a good signal:

- **Each language shows**, and after a switch of the reader's language the browser gets the new texts, not the ones it
  has kept. English, and a language without texts, show the pages in English.
- **Time.** The script comes in 25 to 35 ms. Median of ten loads, fetched by a script the way a browser would: start
  page 41 ms without it and 69 ms with it; File Manager, which loads two scripts at once, 205 ms and 267 ms. Every
  request succeeded.
- **Memory.** 120 requests for the texts left the reader's free memory where it was.
- **Size**, against master 8f60f6466: about 0.5 KB more firmware (548 bytes on the X3 and X4), no RAM, and 6 KB more in
  the web bundle (535,076 bytes).

Not checked: a weak signal, and the pages in Safari or on a phone.

## Left for later

- **Arabic, Hebrew and Persian.** The texts would work, but the pages' layout is left-to-right. Someone who reads one
  of these languages should look at it before it goes in.
- **A language switch in the browser**, like the one for the colours. All languages are on the card, so it would be
  easy to add if someone needs another language than the reader's.
- **Shorter keys.** Numbers computed from the English texts instead of the texts themselves would save roughly 9 KB a
  language. The build and the page script could change to that without touching a page or a translation.
