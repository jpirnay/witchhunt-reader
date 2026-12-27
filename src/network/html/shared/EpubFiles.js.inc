// --- files inside an EPUB (shared by the pages that open one, and js/epub-fonts.js and js/metadata-editor.js there) ---

// Opens a book with JSZip. Its files get the names that the reader finds them by (ZipFile::lookUp): a slash where the zip
// has a backslash, as some Windows programs write it, and none at the start. A name that is there already stays the other
// file's.
async function openEpub(data) {
  const zip = await JSZip.loadAsync(data);
  const files = Object.create(null);  // in the order they had
  for (const [name, file] of Object.entries(zip.files)) {
    const plain = name.replace(/\\/g, '/').replace(/^\/+/, '');
    if (plain && !(plain in zip.files) && !(plain in files)) file.name = plain;
    files[file.name] = file;
  }
  zip.files = files;
  return zip;
}

// An address in a book as the name of a file in its zip: "my%20image.jpg" is "my image.jpg". Decoded once; a % that
// starts no escape stays as it is, as in the reader (FsHelpers::decodeUriEscapes).
function decodeHref(href) {
  return href.replace(/(?:%[0-9a-f]{2})+/gi, (escapes) => {
    try { return decodeURIComponent(escapes); }
    catch (e) { return escapes; }
  });
}

// Where `path`, an address without its escapes, leads from the file `from`: a name in the zip. A backslash is a slash
// there, as in the zip's names (openEpub()).
function zipPathFrom(from, path) {
  const parts = /^[/\\]/.test(path) ? [] : from.split('/').slice(0, -1);
  for (const part of path.split(/[/\\]/)) {
    if (part === '..') parts.pop();
    else if (part && part !== '.') parts.push(part);
  }
  return parts.join('/');
}

// The file that the address `href` in the book's file `from` means: its name in `zip` (a JSZip), null when it is not
// there. Every comparison of a name in a book with one in its zip goes through here. The name in the zip should be the
// address without its escapes; some books have it escaped there too, so the address as it is written comes first. What
// follows a # or a ? belongs to the name only where the zip has such a name. With a slash at the start it counts from the
// top of the zip; the reader takes it from the file's folder (FsHelpers::bookPathOf), so that is looked at too. Last, the
// name in another case, as the reader finds it (ZipFile::matchEntryName).
function epubFileAt(zip, from, href) {
  if (/^data:/i.test(href)) return null;
  const paths = [href, href.split('#')[0], href.split(/[?#]/)[0]].flatMap((address) => [address, decodeHref(address)]);
  const names = [...paths, ...paths.map((path) => path.replace(/^[/\\]+/, ''))].map((path) => zipPathFrom(from, path));
  const found = names.find((name) => zip.file(name));
  if (found || /^[a-z][a-z0-9+.-]*:/i.test(href)) return found || null;
  const anyCase = names.map((name) => name.toLowerCase());
  return Object.keys(zip.files).find((name) => !zip.files[name].dir && anyCase.includes(name.toLowerCase())) || null;
}

// The name in `zip` (a JSZip) of the book's package document, its .opf; null when container.xml names none that is
// there. It gives the path as an address, in which a space is "%20" (EPUB 3.3). Some books give the name in the zip as
// it is, so that one is looked for first, as the reader does (Epub::findContentOpfFile), and last the one in another case.
async function epubPackagePath(zip) {
  const container = zip.file(/^META-INF\/container\.xml$/i)[0];
  if (!container) return null;
  const doc = new DOMParser().parseFromString((await container.async('string')).trimStart(), 'application/xml');
  // The first one that is called a package document, and the first of all where none is: any other is a further rendition
  // of the book, a PDF for example (EPUB Reading Systems 3.3, 4.1.3; OCF 2.0.1, 3.5.1).
  const rootfiles = Array.from(doc.getElementsByTagNameNS('*', 'rootfile')).filter((r) => r.getAttribute('full-path'));
  const rootfile = rootfiles.find((r) => r.getAttribute('media-type') === 'application/oebps-package+xml') || rootfiles[0];
  return rootfile ? epubFileAt(zip, '', rootfile.getAttribute('full-path')) : null;
}
