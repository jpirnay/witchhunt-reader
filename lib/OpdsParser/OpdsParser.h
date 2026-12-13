#pragma once
#include <Print.h>
#include <SaxParser/SaxParser.h>

#include <functional>
#include <string>
#include <vector>

#include "OpdsEntry.h"
#include "OpenSearchDescription.h"

/**
 * Parser for OPDS (Open Publication Distribution System) Atom feeds.
 * Uses the SaxParser (yxml backend) to parse OPDS catalog entries.
 *
 * Usage:
 *   OpdsParser parser;
 *   parser.onEntryParsed = [](OpdsEntry entry) {
 *     if (entry.type == OpdsEntryType::BOOK) {
 *       // Process downloadable book
 *     } else {
 *       // Process navigation link
 *     }
 *   };
 *
 *   // Entries are emitted immediately as they are parsed from the stream.
 *   if (parser.parse(xmlData, xmlLength)) {
 *     // Parsing completed successfully
 *   }
 */
class OpdsParser final : public Print {
 public:
  OpdsParser();
  ~OpdsParser();

  // Disable copy
  // The feed's own search template, picked by OpenSearch::TemplatePicker's rule; "" if it has none
  // the browser can read (then getOsdUrl() may name a description that has one).
  const std::string& getSearchTemplate() const { return searchTemplates.best(); }
  const std::string& getOsdUrl() const { return osdUrl; }
  const std::string& getNextPageUrl() const { return nextPageUrl; }
  const std::string& getPrevPageUrl() const { return prevPageUrl; }
  OpdsParser(const OpdsParser&) = delete;
  OpdsParser& operator=(const OpdsParser&) = delete;

  size_t write(uint8_t) override;
  size_t write(const uint8_t*, size_t) override;

  void flush() override;

  bool error() const;

  operator bool() { return !error(); }

  // Bitmask of SaxParser::TruncationFlag values hit while parsing — non-zero
  // means a field (e.g. a long acquisition href) exceeded the parser's fixed
  // buffers and was silently truncated. Callers should log a non-zero result.
  uint32_t truncationFlags() const { return saxParser_.truncationFlags(); }

  /**
   * Clear all parsed entries.
   */
  void clear();

  std::function<void(OpdsEntry)> onEntryParsed;
  // Set before the first write. Whether a loan's LCP license is a download (format "lcp"). Off (the
  // default), it is a type the reader does not open: a build without the LCP release key, whose
  // loans the service refuses, leaves it off (src/network/LcpClient.h).
  bool offerLoans = false;

 private:
  static void startElement(void* userData, const char* name, const char** atts);
  static void endElement(void* userData, const char* name);
  static void characterData(void* userData, const char* s, int len);

  OpenSearch::TemplatePicker searchTemplates;
  std::string osdUrl;
  std::string nextPageUrl;
  std::string prevPageUrl;
  static const char* findAttribute(const char** atts, const char* name);

  SaxParser saxParser_;
  OpdsEntry currentEntry;
  std::string currentText;

  // Parser state
  bool inEntry = false;
  bool inTitle = false;
  bool inAuthor = false;
  bool inAuthorName = false;
  bool inId = false;
  bool inSummary = false;
  bool inContent = false;
  // currentEntry.href is a download in a format the reader cannot open, kept only until the entry
  // shows a link it can use.
  bool hrefIsUnsupportedDownload = false;

  bool errorOccured = false;
};
