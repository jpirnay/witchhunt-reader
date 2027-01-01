#pragma once

// Derived from the XHTML normalizer in crosspoint-reader PR #2836 by Uri
// Tauber; split out here so it can be covered on the host, and extended to
// lowercase attribute names and quote unquoted values.

#include <Print.h>

#include <string>

// Rewrite a StarDict HTML definition into the well-formed XHTML document the
// chapter parser will accept, streaming the result into `out`.
//
// StarDict definitions are HTML fragments -- tag soup, in the worst case --
// while the layout path is driven by a strict XML parser. This bridges the two:
//
//   - wraps the fragment in <html><body>, because a fragment routinely has more
//     than one top-level element and the parser stops at the first root's end
//     tag (SaxParser::kTrailingDataIgnored);
//   - lowercases element and attribute names, because both the XML parser's
//     start/end matching and ChapterHtmlSlimParser's strcmp dispatch are
//     case-sensitive, so <B>bold</b> is both a parse error and an unstyled word;
//   - quotes unquoted and valueless attribute values (class=foo, <td nowrap>),
//     legal in HTML and fatal in XML;
//   - escapes bare '&' and stray '<' in text, while passing well-formed entity
//     references through untouched -- the parser resolves HTML named entities
//     like &nbsp; through its default handler, so they must survive intact;
//   - drops comments, doctypes and processing instructions.
//
// Deliberately NOT done here: self-closing void elements (<br> -> <br/>) and
// dropping the </br> that may follow one. SaxParser's htmlVoidTagRepair already
// rewrites the byte stream for both, and ChapterHtmlSlimParser enables it. The
// residue, an unpaired </br> with no <br> before it, it reads as a line break.
// Nor are mismatched or crossed tags put right here: the parser reads past them
// as a browser does (SaxParser::Errors::ReadOn).
//
// Returns false when `out` refused a write -- which for the parser sink means
// the fragment failed to parse, so the caller falls back to plain text.
bool normalizeDictionaryHtml(const std::string& html, Print& out);

// Write a plain-text definition as the XHTML document an HTML definition of the same text would be, streaming it into
// `out`: the text in <html><body>, '&', '<' and '>' escaped, each newline a <br/>, and the control characters XML
// forbids (a carriage return among them) dropped.
//
// For plain text the line-by-line layout cannot draw: an Indic, Myanmar or Arabic definition, which only the chapter
// parser's layout shapes (#1080). False when `out` refused a write, as above.
bool writePlainTextAsXhtml(const std::string& text, Print& out);
