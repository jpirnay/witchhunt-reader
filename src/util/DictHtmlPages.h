#pragma once

// Ported from crosspoint-reader (PR #2836 by Uri Tauber). Rewritten around our
// streaming Print-sink parser, so the temp file it staged through is gone.

#include <Epub/Page.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

class GfxRenderer;
class LanguageHyphenator;

// What a definition's text is: StarDict HTML, or plain text the line-by-line
// layout cannot draw (an Indic, Myanmar or Arabic definition, which only this
// layout shapes: #1080).
enum class DefinitionMarkup : uint8_t { Html, PlainText };

// Lay out a StarDict HTML definition through the EPUB chapter parser, yielding
// the same styled, paginated Pages the reader renders.
//
// HTML is normalized into well-formed XHTML (normalizeDictionaryHtml) and plain
// text written as the XHTML an HTML entry of the same text would be
// (writePlainTextAsXhtml), streamed straight into the parser -- it is a Print
// sink, so nothing is staged on the SD card on the way.
//
// Returns false when the fragment cannot be parsed, when the page budget below
// would be exceeded, or on low heap; the caller then falls back to the
// plain-text viewer. pagesOut is left empty on every false return.
// `fontId` is the caller's choice, not read from the settings: Noto Sans for a
// Latin lookup, the reader's font for one that started on CJK text or a
// definition in a script only that font has (see DictionaryDefinitionActivity.h).
// `hyphenator` is installed for the layout and the one before it put back (ScopedLanguageHyphenator): the open book's
// language's patterns, or null for none. Only a section build installs patterns otherwise, so the definition would
// hyphenate by the last book built.
bool buildDictionaryHtmlPages(GfxRenderer& renderer, const std::string& definition, DefinitionMarkup markup, int fontId,
                              uint16_t viewportWidth, uint16_t viewportHeight, const LanguageHyphenator* hyphenator,
                              std::vector<std::unique_ptr<Page>>& pagesOut);
