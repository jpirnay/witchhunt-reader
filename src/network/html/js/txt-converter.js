// The File Manager's text converter: turns a .txt or .md file in an older encoding (GBK, Big5, Shift_JIS,
// Windows-1252, ...) into UTF-8, the only one the reader opens. It runs here because the browser's TextDecoder
// holds every table, which would take tens of KB each in the firmware. Loaded on first use.
//
// The encoding can only be guessed: text in one encoding often decodes without an error in another. So the user
// decides, in a dialog with the guess, a list to change it and a preview that follows the choice.
(() => {
  const ENCODINGS = [
    ['gb18030', 'Chinese, simplified (GBK, GB18030)'],
    ['big5', 'Chinese, traditional (Big5)'],
    ['shift_jis', 'Japanese (Shift_JIS)'],
    ['euc-jp', 'Japanese (EUC-JP)'],
    ['iso-2022-jp', 'Japanese (ISO-2022-JP)'],
    ['euc-kr', 'Korean (EUC-KR, CP949)'],
    ['windows-1252', 'Western European (Windows-1252)'],
    ['windows-1250', 'Central European (Windows-1250)'],
    ['iso-8859-2', 'Central European (ISO-8859-2)'],
    ['windows-1257', 'Baltic (Windows-1257)'],
    ['windows-1254', 'Turkish (Windows-1254)'],
    ['windows-1251', 'Cyrillic (Windows-1251)'],
    ['koi8-r', 'Cyrillic (KOI8-R)'],
    ['windows-1253', 'Greek (Windows-1253)'],
    ['windows-1255', 'Hebrew (Windows-1255)'],
    ['windows-1256', 'Arabic (Windows-1256)'],
    ['utf-16le', 'Unicode (UTF-16 LE)'],
    ['utf-16be', 'Unicode (UTF-16 BE)']
  ].filter(([label]) => {
    try { return !!new TextDecoder(label); } catch (e) { return false; }
  });

  // Frequent characters of Chinese and Japanese, and of Korean. A wrong decoding gives valid but rare ones.
  const COMMON = new Set('的一是不了在人有我他这个们中来上大为和国地到以说时要就出会可也你对生能而子那得于着下自之年过发后作里用道行所然家种事成方多经么去法学如都同现当没动面起看定天分还进好小部其些主样理心她本前开但因只从想实日月水火山手口長時國來為個們這說過樣對學開關見書車馬門問間無與發經當後從會還進東西南北今思言語食読話聞');
  const HANGUL = new Set('이다는의에을를가고은한하지로서게도과나기그있어아리것으사라대자시들해인만수내면니더말보던');
  const CANDIDATES = ['gb18030', 'big5', 'shift_jis', 'euc-jp', 'euc-kr'];

  const SAMPLE_BYTES = 64 * 1024;
  const SAMPLE_LEAD = 1024;  // of it, at most this much before the first byte outside ASCII
  const CHUNK_BYTES = 1024 * 1024;
  // Measured on 305 files, five Asian encodings and others: the right encoding scored 0.219 or more, the best of
  // the five on a file in none of them 0.091 or less.
  const MIN_SCORE = 0.15;
  // The share of non-ASCII characters that must be errors before a file is not UTF-8: none in the UTF-8 files
  // measured, 0.715 or more in the others. Not zero, so one damaged byte does not make a UTF-8 book foreign.
  const NOT_UTF8 = 0.5;
  // UTF-16 with no BOM: the reader refuses a file with more NULs than this (TextBook.cpp, isNotUtf8()).
  const MAX_NUL_SHARE = 0.01;
  // Bytes outside ASCII were up to 3% of the Western European files measured, 12% or more of the Cyrillic ones.
  const WESTERN_MAX_HIGH = 0.1;
  // A file "Do the same" converts without asking may have this many unreadable characters.
  const FEW_BAD = 3;

  const PREVIEW_LINES = 8;
  const PREVIEW_WIDTH = 60;
  const PREVIEW_LEAD = 20;  // characters before the first one outside ASCII, in a line that has none for long

  const isHigh = (b) => b > 0x7F;
  const read = async (blob) => new Uint8Array(await blob.arrayBuffer());
  // stream: a character cut at the end of the sample is not an error.
  const decodeSample = (label, bytes) => new TextDecoder(label).decode(bytes, { stream: true });

  // Of the characters outside ASCII, the share `test` holds for; 0 with none.
  function shareOf(text, test, count = { all: 0, hits: 0 }) {
    for (const ch of text) {
      const c = ch.codePointAt(0);
      if (c < 0x80) continue;
      count.all++;
      if (test(ch, c)) count.hits++;
    }
    return count.all ? count.hits / count.all : 0;
  }

  const isError = (ch, c) => c === 0xFFFD;

  const score = (text) => shareOf(text, (ch, c) =>
    COMMON.has(ch) || HANGUL.has(ch) || (c >= 0x3040 && c <= 0x30FF) || (c >= 0x3000 && c <= 0x303F) ||
    (c >= 0xFF01 && c <= 0xFF5E) || (c >= 0x2018 && c <= 0x201D) || c === 0x2014 || c === 0x2026);

  // UTF-16 by its BOM, or by its NULs: an ASCII character has one, in its second byte in little endian.
  function utf16Of(head) {
    if (head[0] === 0xFF && head[1] === 0xFE) return 'utf-16le';
    if (head[0] === 0xFE && head[1] === 0xFF) return 'utf-16be';
    // Those after the last text only pad a broken download, and the reader does not count them either: up to 0x20 all
    // is blank to it. With no text at all they count.
    let end = head.length;
    while (end > 0 && head[end - 1] <= 0x20) end--;
    const text = end > 0 ? head.subarray(0, end) : head;
    const nuls = [0, 0];
    text.forEach((b, i) => { if (b === 0) nuls[i & 1]++; });
    if (nuls[0] + nuls[1] <= text.length * MAX_NUL_SHARE) return null;
    return nuls[1] >= nuls[0] ? 'utf-16le' : 'utf-16be';
  }

  // The bytes to judge by: from the line with the first byte outside ASCII, which may be far in, behind a licence
  // in English. ISO-2022-JP has no such byte, but its escape sequence. Null when the whole file is ASCII.
  // Not from a line that begins long before it: a text with the line ends of an old Mac (CR), or with none, is one
  // line, and its first 64 KB can be all ASCII. What stands before that byte is ASCII, so no character is cut.
  async function findSample(file) {
    for (let at = 0; at < file.size; at += CHUNK_BYTES) {
      const chunk = await read(file.slice(at, at + CHUNK_BYTES));
      const first = chunk.findIndex((b, i) => isHigh(b) || (b === 0x1B && chunk[i + 1] === 0x24));
      if (first < 0) continue;
      const line = first ? chunk.lastIndexOf(0x0A, first - 1) + 1 : 0;
      const from = at + Math.max(line, first - SAMPLE_LEAD);
      const bytes = await read(file.slice(from, from + SAMPLE_BYTES));
      return { bytes, escape: !isHigh(chunk[first]) };
    }
    return null;
  }

  // Whether the reader can open the file as UTF-8. The sample answers for nearly all that are; a book with few accents
  // can have none in it, only a damaged byte, so the whole file is asked before it is called foreign.
  async function isUtf8(file, sample) {
    if (shareOf(decodeSample('utf-8', sample), isError) < NOT_UTF8) return true;
    const decoder = new TextDecoder('utf-8');
    const count = { all: 0, hits: 0 };
    for (let at = 0; at < file.size; at += CHUNK_BYTES) {
      shareOf(decoder.decode(await read(file.slice(at, at + CHUNK_BYTES)), { stream: true }), isError, count);
    }
    return shareOf(decoder.decode(), isError, count) < NOT_UTF8;
  }

  // { utf8, suggestion, sample }: whether the reader can open the file as it is; if not, the likely encoding (null
  // when nothing stands out) and the bytes it was judged by.
  async function detect(file) {
    const head = await read(file.slice(0, SAMPLE_BYTES));
    const utf16 = utf16Of(head);
    if (utf16) return { utf8: false, suggestion: utf16, sample: head };

    const found = await findSample(file);
    if (!found) return { utf8: true };
    const sample = found.bytes;
    if (found.escape) return { utf8: false, suggestion: 'iso-2022-jp', sample };
    if (await isUtf8(file, sample)) return { utf8: true };

    let suggestion = null, best = MIN_SCORE;
    for (const label of CANDIDATES) {
      const s = score(decodeSample(label, sample));
      if (s > best) { suggestion = label; best = s; }
    }
    if (!suggestion && sample.filter(isHigh).length < sample.length * WESTERN_MAX_HIGH) suggestion = 'windows-1252';
    return { utf8: false, suggestion, sample };
  }

  // `file` in UTF-8, no BOM, line ends as they were, under the same name; `bad` counts what could not be read.
  // In chunks, so a long book is never held as one string.
  async function convert(file, label) {
    const decoder = new TextDecoder(label);
    const encoder = new TextEncoder();
    const parts = [];
    let bad = 0;
    const add = (text) => {
      // TextDecoder drops the BOM of UTF-16, not the one GB18030 can have.
      if (!parts.length && text.charCodeAt(0) === 0xFEFF) text = text.slice(1);
      for (let i = text.indexOf('\uFFFD'); i >= 0; i = text.indexOf('\uFFFD', i + 1)) bad++;
      if (text) parts.push(encoder.encode(text));
    };
    for (let at = 0; at < file.size; at += CHUNK_BYTES) {
      add(decoder.decode(await read(file.slice(at, at + CHUNK_BYTES)), { stream: true }));
    }
    add(decoder.decode());
    return { file: new File(parts, file.name, { type: file.type, lastModified: file.lastModified }), bad };
  }

  // The first lines that show the encoding, those with a character outside ASCII, each from its start or, where that
  // character comes late, from shortly before it.
  function preview(sample, label) {
    return decodeSample(label, sample).split(/\r\n|\r|\n/).map((line) => line.trim())
      .filter((line) => /[^\x00-\x7F]/.test(line)).slice(0, PREVIEW_LINES)
      .map((line) => {
        const chars = [...line];
        const first = chars.findIndex((ch) => ch > '\x7F');
        const from = first + PREVIEW_LEAD < PREVIEW_WIDTH ? 0 : first - PREVIEW_LEAD;
        return (from ? '…' : '') + chars.slice(from, from + PREVIEW_WIDTH).join('');
      }).join('\n');
  }

  // The dialog waiting for an answer: { overlay, resolve }.
  let asking = null;

  function answer(result) {
    if (!asking) return;
    const { overlay, resolve } = asking;
    asking = null;
    overlay.remove();
    resolve(result);
  }

  // Asks what to do with `file`, judged as `found` by detect(). Resolves to { action: 'convert' | 'keep' | 'skip' |
  // 'cancel', all, file, label }, `file` being the converted one and `label` the encoding it was in. A click beside the
  // dialog is no answer: the caller waits.
  function ask(file, found, { keepLabel, canSkip }) {
    const overlay = document.createElement('div');
    overlay.className = 'modal-overlay open';
    overlay.id = 'txtModal';
    overlay.innerHTML =
      '<div class="modal"><h3>Text Encoding</h3><div class="folder-form">' +
      '<p class="file-info"><strong id="txtName"></strong> is not UTF-8, the only text encoding the reader opens. ' +
      'Choose the encoding that makes the text below readable.</p>' +
      '<select id="txtEncoding" class="folder-input" aria-label="Encoding"></select>' +
      '<pre id="txtPreview" class="txt-preview"></pre>' +
      '<p id="txtBad" class="file-info" role="status"></p>' +
      '<label style="display:block; margin:8px 0;"><input type="checkbox" id="txtApplyAll"> Do the same for the other ' +
      (found.suggestion ? 'files: those that look like this one from the encoding chosen here, the rest from the one ' +
        'they seem to be in' : 'files, each from the encoding it seems to be in') + '</label>' +
      '<button class="move-btn-confirm" id="txtConvertBtn">Convert to UTF-8</button>' +
      '<button class="delete-btn-cancel" id="txtKeepBtn"></button>' +
      (canSkip ? '<button class="delete-btn-cancel" id="txtSkipBtn">Skip</button>' : '') +
      '</div></div>';
    const el = (id) => overlay.querySelector('#' + id);
    el('txtName').textContent = file.name;
    el('txtKeepBtn').textContent = keepLabel;
    const select = el('txtEncoding');
    if (!found.suggestion) select.add(new Option('Choose an encoding', ''));
    ENCODINGS.forEach(([label, name]) =>
      select.add(new Option(name + (label === found.suggestion ? ' - suggested' : ''), label)));
    select.value = found.suggestion || '';

    let converted = null;
    async function show() {
      const label = select.value;
      converted = null;
      el('txtConvertBtn').disabled = true;
      el('txtBad').textContent = '';
      el('txtBad').classList.remove('txt-bad');
      el('txtPreview').textContent = label ? preview(found.sample, label) : '';
      if (!label) return;
      el('txtBad').textContent = 'Converting…';  // a long book takes a phone a while
      try {
        const result = await convert(file, label);
        if (select.value !== label) return;  // another was chosen meanwhile
        converted = result.file;
        el('txtConvertBtn').disabled = false;
        el('txtBad').textContent = '';
        if (!result.bad) return;
        el('txtBad').textContent = result.bad === 1 ? '1 character cannot be read in this encoding.'
          : `${result.bad} characters cannot be read in this encoding.`;
      } catch (e) {
        if (select.value !== label) return;
        el('txtBad').textContent = 'The file could not be converted: ' + e.message;
      }
      el('txtBad').classList.add('txt-bad');
    }
    const reply = (action) => answer({ action, all: el('txtApplyAll').checked, file: converted, label: select.value });
    select.onchange = show;
    el('txtConvertBtn').onclick = () => reply('convert');
    el('txtKeepBtn').onclick = () => reply('keep');
    if (canSkip) el('txtSkipBtn').onclick = () => reply('skip');

    document.body.appendChild(overlay);
    show();
    return new Promise((resolve) => { asking = { overlay, resolve }; });
  }

  // Makes one text file of a run ready, asking where it must. `run` is an object of the caller's, one per run: it
  // remembers an answer given for the rest, and in `chosen` the encoding taken instead of a suggestion. Resolves to
  // { status, file }: 'utf8' and 'kept' with the file as it was, 'converted' with the new one, 'skipped' and
  // 'cancelled' with none. `options`: keepLabel, the button that takes the file as it is; canSkip, whether leaving it
  // out is something else than that; isCancelled().
  async function prepare(file, run, options) {
    const found = await detect(file);
    if (found.utf8) return { status: 'utf8', file };
    if (run.all === 'keep') return { status: 'kept', file };
    if (run.all === 'skip') return { status: 'skipped', file: null };
    if (run.all === 'convert' && found.suggestion) {
      const result = await convert(file, run.chosen?.[found.suggestion] || found.suggestion);
      if (result.bad <= FEW_BAD) return { status: 'converted', file: result.file };
    }
    if (options.isCancelled()) return { status: 'cancelled', file: null };
    const { action, all, file: converted, label } = await ask(file, found, options);
    if (all) run.all = action;
    if (all && action === 'convert' && found.suggestion) run.chosen = { ...run.chosen, [found.suggestion]: label };
    switch (action) {
      case 'convert': return { status: 'converted', file: converted };
      case 'keep': return { status: 'kept', file };
      case 'skip': return { status: 'skipped', file: null };
      default: return { status: 'cancelled', file: null };
    }
  }

  // Ends a wait for an answer when the caller's run is stopped.
  const cancel = () => answer({ action: 'cancel', all: false, file: null });

  window.TxtConverter = { ENCODINGS, detect, convert, preview, prepare, cancel };
})();
