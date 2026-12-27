// --- files inside an EPUB (shared by the pages that open one, and js/epub-fonts.js and js/metadata-editor.js there) ---

// An address in a book as the name of a file in its zip: "my%20image.jpg" is "my image.jpg". Decoded once; a % that
// starts no escape stays as it is, as in the reader (FsHelpers::decodeUriEscapes).
function decodeHref(href) {
  return href.replace(/(?:%[0-9a-f]{2})+/gi, (escapes) => {
    try { return decodeURIComponent(escapes); }
    catch (e) { return escapes; }
  });
}

// The name in `zip` (a JSZip) of the book's package document, its .opf; null when container.xml names none that is
// there. It gives the path as an address, in which a space is "%20" (EPUB 3.3). Some books give the name in the zip as
// it is, so that one is looked for first, as the reader does (Epub::findContentOpfFile).
async function epubPackagePath(zip) {
  const container = zip.file(/^META-INF\/container\.xml$/i)[0];
  if (!container) return null;
  const doc = new DOMParser().parseFromString((await container.async('string')).trimStart(), 'application/xml');
  // The first one that is called a package document, and the first of all where none is: any other is a further rendition
  // of the book, a PDF for example (EPUB Reading Systems 3.3, 4.1.3; OCF 2.0.1, 3.5.1).
  const rootfiles = Array.from(doc.getElementsByTagNameNS('*', 'rootfile')).filter((r) => r.getAttribute('full-path'));
  const rootfile = rootfiles.find((r) => r.getAttribute('media-type') === 'application/oebps-package+xml') || rootfiles[0];
  const path = rootfile ? rootfile.getAttribute('full-path') : '';
  return [path, decodeHref(path)].find((name) => zip.file(name)) || null;
}
