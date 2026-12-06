// The browser converter takes a font's 'kern' lookups by script, as the Python converters
// (lib/EpdFont/scripts/kern_extract.py) do: those of each script's default language system, the primary
// script's (latn, else DFLT) alone for a left glyph they cover, the other scripts' for the rest, less the
// lookups only DFLT or dflt lists. Taking every 'kern' lookup over-kerned Latin in fonts that split their kerning by
// script.
//
//   node test/web/kern_scripts_test.mjs [deps dir, unused]
//
// The fonts are built here, byte by byte: a cmap, a head, a GPOS of PairPos format 1 lookups and, when
// asked, a GDEF of glyph classes; nothing else prepareKerning() reads. test_kern_extract.py checks the
// same cases on fonts feaLib builds, and the browser converter against the Python one.
import { join, dirname } from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const repo = join(dirname(fileURLToPath(import.meta.url)), '..', '..');
const js = (name) => pathToFileURL(join(repo, 'tools/ftwasm/js', name)).href;
const { SfntFont } = await import(js('otf-tables.mjs'));
const { prepareKerning } = await import(js('cpfont-writer.mjs'));

let failures = 0;
const check = (ok, what) => {
  console.log((ok ? 'ok   ' : 'FAIL ') + what);
  if (!ok) failures++;
};

// Glyph ids by name and their code points: A T V o are Latin, De ucyr Cyrillic, acute a mark (GDEF class 3).
const GLYPHS = ['.notdef', 'A', 'T', 'V', 'o', 'acute', 'De', 'ucyr'];
const CODEPOINTS = { A: 0x41, T: 0x54, V: 0x56, o: 0x6F, acute: 0x301, De: 0x414, ucyr: 0x443 };
const gid = (name) => GLYPHS.indexOf(name);

const u16 = (...values) => values.flatMap((v) => [(v >> 8) & 0xFF, v & 0xFF]);
const u32 = (v) => u16(v >>> 16, v & 0xFFFF);
const tag = (t) => [...t.padEnd(4)].map((c) => c.charCodeAt(0));

/** Tables after a header of `size` bytes: their offsets from the header's start, and their bytes. */
function place(size, tables) {
  const offsets = [];
  let at = size;
  for (const t of tables) {
    offsets.push(at);
    at += t.length;
  }
  return { offsets, bytes: tables.flat() };
}

/** A pair adjustment subtable, format 1: one PairSet per left glyph, an XAdvance each. pairs: [[left, right, x]]. */
function pairPos(pairs) {
  const byLeft = new Map();
  for (const [l, r, x] of pairs.map(([l, r, x]) => [gid(l), gid(r), x]).sort((a, b) => a[0] - b[0] || a[1] - b[1])) {
    if (!byLeft.has(l)) byLeft.set(l, []);
    byLeft.get(l).push(r, x);
  }
  const lefts = [...byLeft.keys()];
  const sets = lefts.map((l) => u16(byLeft.get(l).length / 2, ...byLeft.get(l)));
  const coverage = u16(1, lefts.length, ...lefts);
  const { offsets, bytes } = place(10 + 2 * lefts.length, [...sets, coverage]);
  return [...u16(1, offsets.at(-1), 0x0004, 0, lefts.length, ...offsets.slice(0, -1)), ...bytes];
}

/** A LangSys of feature indices; `required` is its required feature's, if any. */
const langSys = ({ features = [], required = 0xFFFF }) => u16(0, required, features.length, ...features);

/**
 * GPOS of { scripts: [[tag, defaultLangSys or null, {langTag: langSys}]], features: [[tag, [lookup...]]],
 * lookups: [{ flags, pairs }] }.
 */
function gposTable({ scripts, features, lookups }) {
  const scriptTables = scripts.map(([, dflt, langs = {}]) => {
    const named = Object.entries(langs);
    const { offsets, bytes } = place(4 + 6 * named.length, [...(dflt ? [langSys(dflt)] : []), ...named.map(([, l]) => langSys(l))]);
    const dfltOffset = dflt ? offsets.shift() : 0;
    return [...u16(dfltOffset, named.length), ...named.flatMap(([t], i) => [...tag(t), ...u16(offsets[i])]), ...bytes];
  });
  const scriptList = place(2 + 6 * scripts.length, scriptTables);
  const featureTables = features.map(([, lookupIndices]) => u16(0, lookupIndices.length, ...lookupIndices));
  const featureList = place(2 + 6 * features.length, featureTables);
  const lookupTables = lookups.map(({ flags = 0, pairs }) => [...u16(2, flags, 1, 8), ...pairPos(pairs)]);
  const lookupList = place(2 + 2 * lookups.length, lookupTables);
  const lists = place(10, [
    [...u16(scripts.length), ...scripts.flatMap(([t], i) => [...tag(t), ...u16(scriptList.offsets[i])]), ...scriptList.bytes],
    [...u16(features.length), ...features.flatMap(([t], i) => [...tag(t), ...u16(featureList.offsets[i])]), ...featureList.bytes],
    [...u16(lookups.length, ...lookupList.offsets), ...lookupList.bytes],
  ]);
  return [...u32(0x00010000), ...u16(...lists.offsets), ...lists.bytes];
}

/** GDEF 1.0 holding a GlyphClassDef (format 2, a range per glyph) of { name: class }. */
function gdefTable(classes) {
  const ranges = Object.entries(classes).map(([n, c]) => [gid(n), gid(n), c]).sort((a, b) => a[0] - b[0]);
  return [...u16(1, 0, 12, 0, 0, 0), ...u16(2, ranges.length, ...ranges.flat())];
}

/** A font of GLYPHS whose GPOS is `gpos` (see gposTable()), and a GDEF when `classes` is given. */
function buildFont(gpos, classes) {
  const groups = Object.entries(CODEPOINTS).map(([n, cp]) => [cp, cp, gid(n)]).sort((a, b) => a[0] - b[0]);
  const cmap = [...u16(0, 1, 3, 10), ...u32(12), ...u16(12, 0), ...u32(16 + 12 * groups.length), ...u32(0),
    ...u32(groups.length), ...groups.flat().flatMap(u32)];
  const head = new Array(54).fill(0);
  head.splice(18, 2, ...u16(1000));
  const tables = [['GPOS', gposTable(gpos)], ['cmap', cmap], ['head', head]];
  if (classes) tables.unshift(['GDEF', gdefTable(classes)]);
  const padded = tables.map(([t, bytes]) => [t, bytes, [...bytes, ...new Array((4 - (bytes.length % 4)) % 4).fill(0)]]);
  const { offsets, bytes } = place(12 + 16 * tables.length, padded.map(([, , p]) => p));
  const records = padded.flatMap(([t, b], i) => [...tag(t), ...u32(0), ...u32(offsets[i]), ...u32(b.length)]);
  return new Uint8Array([...u32(0x00010000), ...u16(tables.length, 0, 0, 0), ...records, ...bytes]);
}

/** The pairs the font kerns among its cmap's glyphs: { 'left right': units }. */
function kerning(gpos, classes) {
  const font = new SfntFont(buildFont(gpos, classes), 'font');
  const { raw } = prepareKerning(font, [...font.bestCmap().keys()]);
  return Object.fromEntries([...raw].map(([k, v]) => [`${GLYPHS[Math.floor(k / 65536)]} ${GLYPHS[k % 65536]}`, v]));
}

const same = (got, want) => JSON.stringify(Object.entries(got).sort()) === JSON.stringify(Object.entries(want).sort());
const show = (got) => JSON.stringify(got);

const LATIN = { pairs: [['A', 'V', -80], ['T', 'o', -40]] };
const CYRILLIC = { pairs: [['A', 'V', -30], ['A', 'o', -25], ['De', 'ucyr', -50]] };

// Latin and Cyrillic kern apart, and CYRILLIC also kerns A, which LATIN covers.
const split = kerning({
  scripts: [['cyrl', { features: [0] }], ['latn', { features: [1] }]],
  features: [['kern', [1]], ['kern', [0]]],
  lookups: [LATIN, CYRILLIC],
});
check(split['A V'] === -80, `a Latin pair takes the primary's lookups alone: A V ${split['A V']} (want -80)`);
check(!('A o' in split), `a left glyph the primary covers takes no other value: A o ${split['A o'] ?? 0} (want 0)`);
check(same(split, { 'A V': -80, 'T o': -40, 'De ucyr': -50 }),
  `a Cyrillic left glyph the primary does not cover takes the other scripts': ${show(split)}`);

const required = kerning({
  scripts: [['cyrl', { features: [0] }], ['latn', { required: 1 }]],
  features: [['kern', [1]], ['kern', [0]]],
  lookups: [LATIN, CYRILLIC],
});
check(same(required, split) && required['A V'] === -80, `a required 'kern' feature counts: ${show(required)}`);

// DEFAULT is listed by DFLT alone: beside latn it reaches no script the font names; without latn it is the primary.
const DEFAULT = { pairs: [['A', 'V', -20], ['T', 'o', -40]] };
const dfltOnly = kerning({
  scripts: [['DFLT', { features: [0] }], ['latn', { features: [1] }]],
  features: [['kern', [1]], ['kern', [0]]],
  lookups: [{ pairs: [['A', 'V', -80]] }, DEFAULT],
});
check(same(dfltOnly, { 'A V': -80 }), `a lookup only DFLT lists is dropped beside latn: ${show(dfltOnly)}`);
const dfltPrimary = kerning({
  scripts: [['DFLT', { features: [0] }], ['cyrl', { features: [1] }]],
  features: [['kern', [0]], ['kern', [1]]],
  lookups: [DEFAULT, { pairs: [['A', 'V', -30], ['De', 'ucyr', -50]] }],
});
check(same(dfltPrimary, { 'A V': -20, 'T o': -40, 'De ucyr': -50 }), `without latn, DFLT is the primary: ${show(dfltPrimary)}`);

// TURKISH is in a 'kern' feature only latn's named language system TRK lists.
const named = kerning({
  scripts: [['latn', { features: [1] }, { TRK: { features: [0] } }]],
  features: [['kern', [1]], ['kern', [0]]],
  lookups: [{ pairs: [['A', 'V', -80]] }, { pairs: [['A', 'V', -15], ['T', 'o', -40]] }],
});
check(same(named, { 'A V': -80 }), `a 'kern' feature only a named language system lists is ignored: ${show(named)}`);

// LATIN ignores marks: it kerns neither A acute nor acute V, and covers A but not acute.
const flags = kerning({
  scripts: [['cyrl', { features: [0] }], ['latn', { features: [1] }]],
  features: [['kern', [1]], ['kern', [0]]],
  lookups: [
    { flags: 0x0008, pairs: [['A', 'V', -80], ['A', 'acute', -40], ['acute', 'V', -60]] },
    { pairs: [['A', 'V', -30], ['A', 'acute', -9], ['acute', 'V', -12]] },
  ],
}, { A: 1, T: 1, V: 1, o: 1, De: 1, ucyr: 1, acute: 3 });
check(same(flags, { 'A V': -80, 'acute V': -12 }),
  `a primary lookup whose flags skip the left glyph does not cover it: ${show(flags)}`);

if (failures) {
  console.log(`${failures} failure(s)`);
  process.exit(1);
}
