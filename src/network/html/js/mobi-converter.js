// The File Manager's Kindle converter: makes an EPUB of a MOBI or AZW3 (KF8) book, which the reader cannot open.
// It runs here because a reader for these formats would take most of the flash the X3/X4 app has left. Loaded on first
// use. foliate-mobi.js reads the file; what is here turns its contents into the files of an EPUB.
(() => {
  const XHTML = 'http://www.w3.org/1999/xhtml';
  const NOT_XML = /[\u0000-\u0008\u000b\u000c\u000e-\u001f\ufffe\uffff]/g;  // characters XML does not allow
  const esc = (s) => String(s ?? '').replace(NOT_XML, '').replace(/&/g, '&amp;').replace(/</g, '&lt;')
    .replace(/>/g, '&gt;').replace(/"/g, '&quot;');

  // What a resource record holds, by its first bytes: its extension and media type, null for anything else.
  function kindOf(bytes) {
    const starts = (...magic) => magic.every((b, i) => bytes[i] === b);
    if (starts(0xff, 0xd8)) return ['jpg', 'image/jpeg'];
    if (starts(0x89, 0x50, 0x4e, 0x47)) return ['png', 'image/png'];
    if (starts(0x47, 0x49, 0x46)) return ['gif', 'image/gif'];
    if (starts(0x42, 0x4d)) return ['bmp', 'image/bmp'];
    if (starts(0, 1, 0, 0) || starts(0x74, 0x72, 0x75, 0x65)) return ['ttf', 'font/ttf'];
    if (starts(0x4f, 0x54, 0x54, 0x4f)) return ['otf', 'font/otf'];
    return null;
  }

  async function unzlib(bytes) {  // for embedded fonts
    const stream = new Blob([bytes]).stream().pipeThrough(new DecompressionStream('deflate'));
    return new Uint8Array(await new Response(stream).arrayBuffer());
  }

  // The EPUB being made: its files by path, below OEBPS/.
  class Package {
    constructor(mobi) {
      this.mobi = mobi;
      this.files = new Map();
      this.resources = new Map();
    }
    add(path, data, type, properties) {
      this.files.set(path, { data, type, properties });
      return path;
    }
    // The path of the picture or font in resource record `index` (from 0), null when there is none.
    async resource(index) {
      if (!this.resources.has(index)) {
        let path = null;
        try {
          const bytes = new Uint8Array(await this.mobi.loadResource(index));
          const kind = kindOf(bytes);
          if (kind) path = this.add(`res/r${String(index).padStart(5, '0')}.${kind[0]}`, bytes, kind[1]);
        } catch (e) {
          console.warn(`[Kindle] No resource ${index}:`, e);
        }
        this.resources.set(index, path);
      }
      return this.resources.get(index);
    }
  }

  const chapterName = (i) => `s${String(i).padStart(4, '0')}.xhtml`;
  const chapterPath = (i) => 'text/' + chapterName(i);
  // A link from chapter `from` to { chapter, id }.
  function hrefTo(target, from) {
    const fragment = target.id ? '#' + target.id : '';
    return target.chapter === from && fragment ? fragment : chapterName(target.chapter) + fragment;
  }
  const countEntries = (toc) => toc.reduce((n, entry) => n + 1 + countEntries(entry.children), 0);

  // Takes out what is no XHTML. The HTML parser lets through names that XML does not.
  function cleanTree(doc) {
    doc.querySelectorAll('script, guide, meta, title').forEach((el) => el.remove());
    const comments = doc.createTreeWalker(doc, NodeFilter.SHOW_COMMENT);
    const found = [];
    while (comments.nextNode()) found.push(comments.currentNode);
    found.forEach((node) => node.remove());
    for (const el of doc.querySelectorAll('*')) {
      if (!/^[A-Za-z_][\w.-]*$/.test(el.localName)) {  // <mbp:section> and the like: what is inside stays
        el.replaceWith(...el.childNodes);
        continue;
      }
      for (const a of [...el.attributes]) {
        const plain = /^[A-Za-z_][\w.-]*$/.test(a.name) && a.name !== 'xmlns';
        if (a.name === 'aid' || !(plain || a.namespaceURI || a.name === 'xml:lang')) el.removeAttributeNode(a);
      }
    }
  }

  const FONT_SIZES = [null, '0.65em', '0.8em', null, '1.15em', '1.5em', '2em', '2.5em'];  // <font size="1"> to 7

  // The old MOBI markup says in attributes what CSS says: on a paragraph, `height` is the space above it and `width` the
  // indent of its first line.
  function attributesToStyles(doc) {
    const length = (v) => (/^-?[\d.]+(em|ex|px|pt|%|in|cm|mm)$/i.test(v) ? v : /^-?[\d.]+$/.test(v) ? v + 'px' : null);
    for (const el of doc.querySelectorAll('p, div, blockquote, li, h1, h2, h3, h4, h5, h6')) {
      const css = [];
      const top = length(el.getAttribute('height') ?? '');
      const indent = length(el.getAttribute('width') ?? '');
      const align = el.getAttribute('align') ?? '';
      if (top) css.push(`margin-top:${top}`);
      if (indent) css.push(`text-indent:${indent}`);
      if (indent && indent.startsWith('-')) css.push(`margin-left:${indent.slice(1)}`);  // else it starts off the page
      if (/^(left|right|center|justify)$/i.test(align)) css.push(`text-align:${align.toLowerCase()}`);
      ['height', 'width', 'align'].forEach((name) => el.removeAttribute(name));
      if (css.length) el.setAttribute('style', [el.getAttribute('style'), ...css].filter(Boolean).join(';'));
    }
    for (const el of doc.querySelectorAll('font')) {
      const size = el.getAttribute('size') ?? '';
      const css = FONT_SIZES[Math.max(1, Math.min(7, (/^[+-]/.test(size) ? 3 : 0) + Number(size)))];
      const span = doc.createElementNS(XHTML, 'span');
      if (size && css) span.setAttribute('style', `font-size:${css}`);
      if (el.id) span.id = el.id;
      span.append(...el.childNodes);
      el.replaceWith(span);
    }
  }

  // The older format, MOBI 6: one long HTML text, cut at its page breaks. A link names the byte it leads to.
  async function readMobi6(mobi, pkg, step) {
    const records = [];
    const count = mobi.headers.palmdoc.numTextRecords;
    for (let i = 0; i < count; i++) {
      step(i / count);
      records.push(new Uint8Array(await mobi.loadText(i)));
    }
    const raw = new Uint8Array(records.reduce((n, r) => n + r.length, 0));
    records.reduce((at, r) => { raw.set(r, at); return at + r.length; }, 0);
    const text = new TextDecoder('windows-1252').decode(raw);  // one character a byte, so an index is a position

    const cuts = [[0, 0], ...Array.from(text.matchAll(/<\s*(?:mbp:)?pagebreak[^>]*>/gi), (m) => [m.index, m.index + m[0].length])];
    const isBlank = (html) => !/<(img|hr|svg|table)\b/i.test(html) &&
      !/\S/.test(html.replace(/<(head|guide)\b[\s\S]*?<\/\1\s*>/gi, '').replace(/<[^>]*>|&nbsp;/gi, ''));
    const chapters = cuts.map(([, start], i) => ({ start, end: cuts[i + 1] ? cuts[i + 1][0] : raw.length, marks: new Map() }))
      .filter((c) => !isBlank(text.slice(c.start, c.end)));
    if (!chapters.length) throw new Error('there is no text in it');

    // Every byte that something leads to gets an element with an id. A position in a tag means the tag, and one in a
    // character that character.
    const targets = new Map();
    const mark = (position) => {
      if (!(position >= 0 && position <= raw.length)) return null;
      if (!targets.has(position)) {
        const found = chapters.findIndex((c) => position < c.end);
        const chapter = found < 0 ? chapters.length - 1 : found;
        const { start, end, marks } = chapters[chapter];
        let at = position;
        const tag = at > 0 ? text.lastIndexOf('<', at - 1) : -1;
        if (tag > (at > 0 ? text.lastIndexOf('>', at - 1) : -1) && at - tag < 2000) at = tag;
        while (at > 0 && (raw[at] & 0xc0) === 0x80) at--;
        at = Math.min(Math.max(at, start), end);
        marks.set(at, 'mobi-pos-' + at);
        targets.set(position, { chapter, id: 'mobi-pos-' + at });
      }
      return targets.get(position);
    };
    for (const m of text.matchAll(/\sfilepos\s*=\s*['"]?\s*(\d+)/gi)) mark(Number(m[1]));
    let toc = [];
    try {
      const entries = (items) => (items ?? []).map((it) => ({ label: it.label, target: mark(it.offset), children: entries(it.children) }));
      toc = entries(await mobi.getNCX());
    } catch (e) {
      console.warn('[Kindle] The table of contents cannot be read:', e);
    }

    const parser = new DOMParser();
    const docs = chapters.map((c) => {
      let html = '';
      let from = c.start;
      for (const [at, id] of [...c.marks].sort((a, b) => a[0] - b[0])) {
        html += mobi.decode(raw.subarray(from, at)) + `<a id="${id}"></a>`;
        from = at;
      }
      html += mobi.decode(raw.subarray(from, c.end));
      // Breaks are written <br></br>, and HTML takes the </br> for one more.
      return parser.parseFromString(html.replace(/<\/br\s*>/gi, ''), 'text/html');
    });

    // The index can be short or missing where the book's own contents page has every chapter.
    const reference = Array.from(text.matchAll(/<reference\b[^>]*>/gi), (m) => m[0]).find((tag) => /\stype\s*=\s*["']?[^"'>]*\btoc\b/i.test(tag));
    const page = reference && targets.get(Number((reference.match(/filepos\s*=\s*['"]?\s*(\d+)/i) ?? [])[1]));
    if (page) {
      const start = docs[page.chapter].getElementById(page.id);
      const links = [...docs[page.chapter].querySelectorAll('a[filepos]')].filter((a) => a.textContent.trim() &&
        (!start || start.compareDocumentPosition(a) & Node.DOCUMENT_POSITION_FOLLOWING));
      if (links.length > countEntries(toc) * 1.25) {
        toc = links.map((a) => ({ label: a.textContent.trim().replace(/\s+/g, ' '), target: mark(Number(a.getAttribute('filepos'))), children: [] }));
      }
    }

    for (const [i, doc] of docs.entries()) {
      for (const a of doc.querySelectorAll('[filepos]')) {
        const target = targets.get(Number(a.getAttribute('filepos')));
        a.removeAttribute('filepos');
        if (target) a.setAttribute('href', hrefTo(target, i));
      }
      for (const img of doc.querySelectorAll('img')) {
        const record = Number(img.getAttribute('recindex') || img.getAttribute('hirecindex') || img.getAttribute('lorecindex'));
        const path = record ? await pkg.resource(record - 1) : null;
        ['recindex', 'hirecindex', 'lorecindex', 'src'].forEach((name) => img.removeAttribute(name));
        if (path) img.setAttribute('src', '../' + path);
      }
      cleanTree(doc);
      attributesToStyles(doc);
      for (const a of doc.querySelectorAll('a[id^="mobi-pos-"]')) {  // on the element behind it, where it takes no room
        const next = a.nextSibling;
        if (next && next.nodeType === Node.ELEMENT_NODE && !next.id && !a.firstChild) {
          next.id = a.id;
          a.remove();
        }
      }
      const link = doc.createElementNS(XHTML, 'link');
      link.setAttribute('rel', 'stylesheet');
      link.setAttribute('type', 'text/css');
      link.setAttribute('href', '../css/mobi.css');
      doc.head.append(link);
    }
    // A Kindle puts no space between paragraphs unless the book asks for it.
    pkg.add('css/mobi.css', 'p,div,h1,h2,h3,h4,h5,h6{margin:0}blockquote{margin:0 0 0 2em}', 'text/css');
    return { docs, toc };
  }

  // The parts of an AZW3 (KF8) are XHTML, but not always well formed. Such a one is read as HTML, which knows no <a/>.
  const lenientParser = {
    parseFromString(text) {
      const doc = new DOMParser().parseFromString(text, 'application/xhtml+xml');
      if (!doc.querySelector('parsererror') && doc.documentElement.namespaceURI === XHTML) return doc;
      const html = text.replace(/<\?xml[^>]*\?>/i, '')
        .replace(/<(?!(?:area|base|br|col|embed|hr|img|input|link|meta|source|track|wbr)\b)([a-z][\w:-]*)((?:\s[^<>]*?)?)\/>/gi, '<$1$2></$1>');
      return new DOMParser().parseFromString(html, 'text/html');
    }
  };

  async function readKf8(book, pkg, step) {
    const { mobi } = book;
    const parts = book.sections.map((section, index) => ({ section, index })).filter(({ section }) => section.createDocument);
    if (!parts.length) throw new Error('there is no text in it');
    const chapterOf = new Map(parts.map(({ index }, chapter) => [index, chapter]));
    book.parser = lenientParser;
    const docs = [];
    for (const { section } of parts) {
      step(docs.length / parts.length / 2);
      docs.push(await section.createDocument());
    }

    const flows = new Map();  // style sheets and drawings
    const flow = async (id) => {
      if (!flows.has(id)) flows.set(id, mobi.decode(await book.loadFlow(id)));
      return flows.get(id);
    };
    const styles = async (css) => {  // with the paths of its pictures and fonts, from a folder below OEBPS/
      const uri = /kindle:(flow|embed):(\w+)(?:\?mime=[\w./+-]+)?/g;
      const paths = [];
      for (const [, kind, id] of css.matchAll(uri)) paths.push(kind === 'embed' ? await pkg.resource(parseInt(id, 32) - 1) : null);
      return css.replace(uri, () => {
        const path = paths.shift();
        return path ? '../' + path : '';
      });
    };
    let ids = 0;
    const resolve = async (uri) => {
      const found = await Promise.resolve().then(() => book.resolveHref(uri)).catch(() => null);
      if (!found || !chapterOf.has(found.index)) return null;
      const chapter = chapterOf.get(found.index);
      let el = null;
      try { el = found.anchor(docs[chapter]); } catch (e) { /* it names no element: the chapter then */ }
      if (el && !el.id) el.id = 'mobi-ref-' + ids++;
      return { chapter, id: el ? el.id : null };
    };

    for (const [i, doc] of docs.entries()) {
      step(0.5 + i / docs.length / 2);
      for (const link of doc.querySelectorAll('link[href^="kindle:flow"]')) {
        const id = parseInt(link.getAttribute('href').match(/flow:(\w+)/)[1], 32);
        const path = `css/f${id}.css`;
        if (!pkg.files.has(path)) pkg.add(path, await styles(await flow(id)), 'text/css');
        link.setAttribute('href', '../' + path);
      }
      for (const style of doc.querySelectorAll('style')) style.textContent = await styles(style.textContent);
      for (const img of doc.querySelectorAll('img[src^="kindle:flow"]')) {
        const text = await flow(parseInt(img.getAttribute('src').match(/flow:(\w+)/)[1], 32));
        const svg = new DOMParser().parseFromString(text, 'image/svg+xml');
        if (svg.querySelector('parsererror')) img.remove();
        else img.replaceWith(doc.importNode(svg.documentElement, true));
      }
      for (const el of doc.querySelectorAll('*')) {
        for (const a of [...el.attributes]) {
          if (!a.value.includes('kindle:')) continue;
          let value = null;
          if (a.name === 'style') {
            value = await styles(a.value);
          } else if (a.value.startsWith('kindle:embed:')) {
            const path = await pkg.resource(parseInt(a.value.slice('kindle:embed:'.length), 32) - 1);
            value = path && '../' + path;
          } else if (a.value.startsWith('kindle:pos:')) {
            const target = await resolve(a.value);
            value = target && hrefTo(target, i);
          }
          if (value === null) el.removeAttributeNode(a);
          else a.value = value;
        }
      }
    }
    const entries = async (items) => {
      const out = [];
      for (const it of items ?? []) out.push({ label: it.label, target: await resolve(it.href), children: await entries(it.subitems) });
      return out;
    };
    const toc = await entries(book.toc);
    docs.forEach(cleanTree);
    return { docs, toc };
  }

  // Pictures and links that lead nowhere, which some books have.
  function dropDeadEnds(docs, pkg) {
    const paths = new Set([...pkg.files.keys(), ...docs.map((_, i) => chapterPath(i))]);
    const leadsOn = (href) => {
      try { return paths.has(new URL(href, 'http://book/text/x').pathname.slice(1)); } catch (e) { return false; }
    };
    for (const doc of docs) {
      for (const img of doc.querySelectorAll('img')) {
        if (!leadsOn(img.getAttribute('src') ?? 'none')) img.remove();
        else if (!img.hasAttribute('alt')) img.setAttribute('alt', '');
      }
      for (const a of doc.querySelectorAll('a[href]')) {
        const href = a.getAttribute('href');
        if (!/^(#|[a-z][a-z0-9+.-]*:)/i.test(href) && !leadsOn(href)) a.removeAttribute('href');
      }
    }
  }

  // Some books hold the characters 80 to 9F, which are control codes, for what they are in Windows-1252: "…" or "•".
  const windows1252 = new TextDecoder('windows-1252');
  const cleanText = (xml) => xml.replace(NOT_XML, '').replace(/[\u0080-\u009f]/g, (c) => {
    const meant = windows1252.decode(Uint8Array.of(c.charCodeAt(0)));
    return meant === c ? '' : meant;
  });

  const xmlFile = (body) => '<?xml version="1.0" encoding="utf-8"?>\n' + body;
  const smallPage = (title, body) => xmlFile(`<html xmlns="${XHTML}" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>${title}</title></head><body>${body}</body></html>`);

  function writePackage(pkg, { docs, toc }, meta, { cover, rightToLeft }) {
    const title = esc(meta.title);
    const serializer = new XMLSerializer();
    const spine = [];
    // A Kindle shows the cover by itself, so the text often has no page for it.
    if (cover && !docs.some((doc) => [...doc.querySelectorAll('img, image')].some((el) => [...el.attributes].some((a) => a.value === '../' + cover)))) {
      spine.push(pkg.add('text/cover.xhtml', smallPage(title, `<div style="text-align:center"><img src="../${cover}" alt=""/></div>`), 'application/xhtml+xml'));
    }
    docs.forEach((doc, i) => {
      const root = doc.documentElement;
      let head = doc.querySelector('head');
      if (!head) {
        head = doc.createElementNS(XHTML, 'head');
        root.prepend(head);
      }
      const titleElement = doc.createElementNS(XHTML, 'title');
      titleElement.textContent = meta.title;
      head.prepend(titleElement);
      spine.push(pkg.add(chapterPath(i), xmlFile(cleanText(serializer.serializeToString(root))), 'application/xhtml+xml',
        doc.querySelector('svg') ? 'svg' : null));
    });

    const entry = ({ label, target, children }) => {
      const text = esc(label) || '-';
      const link = target ? `<a href="${esc(chapterPath(target.chapter) + (target.id ? '#' + target.id : ''))}">${text}</a>` : `<span>${text}</span>`;
      return `<li>${link}${children.length ? `<ol>${children.map(entry).join('')}</ol>` : ''}</li>`;
    };
    const contents = toc.length ? toc : [{ label: meta.title, target: { chapter: 0, id: null }, children: [] }];
    pkg.add('nav.xhtml', smallPage(title, `<nav epub:type="toc"><ol>${contents.map(entry).join('')}</ol></nav>`), 'application/xhtml+xml', 'nav');

    const many = (tag, values) => [].concat(values ?? []).filter(Boolean).map((v) => `<dc:${tag}>${esc(v)}</dc:${tag}>`).join('');
    const ids = new Map([...pkg.files.keys()].map((path, i) => [path, 'f' + i]));
    const items = [...pkg.files].map(([path, f]) =>
      `<item id="${ids.get(path)}" href="${path}" media-type="${f.type}"${f.properties ? ` properties="${f.properties}"` : ''}/>`);
    return xmlFile('<package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="uid">' +
      '<metadata xmlns:dc="http://purl.org/dc/elements/1.1/">' +
      `<dc:identifier id="uid">mobi:${esc(meta.identifier)}</dc:identifier><dc:title>${title}</dc:title>` +
      many('creator', meta.author) + (many('language', [].concat(meta.language)[0]) || '<dc:language>und</dc:language>') +
      many('publisher', meta.publisher) + many('date', meta.published) + many('subject', meta.subject) + many('description', meta.description) +
      `<meta property="dcterms:modified">${new Date().toISOString().slice(0, 19)}Z</meta></metadata>` +
      `<manifest>${items.join('')}</manifest>` +
      `<spine${rightToLeft ? ' page-progression-direction="rtl"' : ''}>${spine.map((path) => `<itemref idref="${ids.get(path)}"/>`).join('')}</spine></package>`);
  }

  const isProtected = async (file) => {
    const first = new DataView(await file.slice(78, 82).arrayBuffer()).getUint32(0);
    return new DataView(await file.slice(first + 12, first + 14).arrayBuffer()).getUint16(0) !== 0;
  };

  // The EPUB of `file` as a File of the same name with .epub. Throws what to tell the user where that cannot be done, and
  // 'Cancelled by user' once isCancelled() says so. onProgress gets 0 to 100.
  async function convert(file, { isCancelled = () => false, onProgress = () => {} } = {}) {
    const step = (done) => {
      if (isCancelled()) throw new Error('Cancelled by user');
      onProgress(Math.round(done * 100));
    };
    const { MOBI, isMOBI } = await window.MobiConverter.loadParser();
    // Files of the same endings can be of other Kindle formats (KFX, Topaz).
    if (!await isMOBI(file)) throw new Error('it is not a MOBI or AZW3 book');
    if (await isProtected(file)) throw new Error('it is copy-protected (DRM) and cannot be converted');
    try {
      step(0);
      const book = await new MOBI({ unzlib }).open(file);
      const { mobi } = book;
      const pkg = new Package(mobi);
      const isKf8 = mobi.headers.mobi.version >= 8;
      const read = isKf8 ? await readKf8(book, pkg, step) : await readMobi6(mobi, pkg, step);
      dropDeadEnds(read.docs, pkg);

      const stem = file.name.replace(/\.[^.]*$/, '');
      const meta = { ...book.metadata, title: (book.metadata.title || '').trim() || stem };
      const coverRecord = mobi.headers.exth?.coverOffset;
      let cover = coverRecord < 0xffffffff ? await pkg.resource(coverRecord) : null;
      if (cover && !pkg.files.get(cover).type.startsWith('image/')) cover = null;
      if (cover) pkg.files.get(cover).properties = 'cover-image';
      const opf = writePackage(pkg, read, meta, { cover, rightToLeft: book.dir === 'rtl' });

      const zip = new JSZip();
      zip.file('mimetype', 'application/epub+zip', { compression: 'STORE' });
      zip.file('META-INF/container.xml', xmlFile('<container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container">' +
        '<rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>'));
      zip.file('OEBPS/content.opf', opf);
      for (const [path, f] of pkg.files) {
        zip.file('OEBPS/' + path, f.data, { compression: /^image\/(jpeg|png|gif)$/.test(f.type) ? 'STORE' : 'DEFLATE' });
      }
      const blob = await zip.generateAsync({ type: 'blob', mimeType: 'application/epub+zip', compression: 'DEFLATE' });
      step(1);
      return new File([blob], stem + '.epub', { type: 'application/epub+zip' });
    } catch (e) {
      if (isCancelled()) throw new Error('Cancelled by user');
      console.error('[Kindle] ' + file.name + ':', e);
      throw new Error('it could not be converted: ' + e.message);
    }
  }

  window.MobiConverter = {
    convert,
    loadParser: () => import('/js/foliate-mobi.js')
  };
})();
