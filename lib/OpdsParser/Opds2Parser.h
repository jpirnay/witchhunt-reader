#pragma once
#include <Print.h>
#include <StreamingJsonParser.h>

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "OpdsEntry.h"

/**
 * Streaming parser for OPDS 2.0 catalog feeds (application/opds+json, https://specs.opds.io/opds-2.0),
 * the JSON counterpart of OpdsParser. It hands each entry to onEntryParsed as soon as it is read,
 * holding none of them, so a feed of any length costs the parser the same RAM.
 *
 * What it reads:
 *  - `navigation` links, top-level and inside `groups`, as NAVIGATION entries;
 *  - `publications`, top-level and inside `groups`, as BOOK entries, with every direct acquisition
 *    link (acquisition, open-access) in a format the reader opens, or else the first one in a format
 *    it cannot, which the browser shows as "Format not supported". Buy, borrow and subscribe links
 *    are left out even when typed as an EPUB: they lead to a shop or a loan, and what came back
 *    would be saved as the book;
 *  - a group with a title and a `self` link as one NAVIGATION entry that opens it: the list has no
 *    section headings, so a group's preview publications are reached through that link. A group
 *    without one has its publications listed in place. A group row a top-level navigation link
 *    already names (same title or same href) is left out;
 *  - the feed's `search` link (a URI template, or an OpenSearch description) and its next/previous
 *    page links.
 *
 * Left out: facets, feed metadata, prices, indirect acquisition (a publication document to fetch for
 * the real link), authentication documents.
 *
 * Ported from the Free-Ink SDK (libs/network/Opds/src/Opds2Parser.cpp, Justin Mitchell, CrossPoint PR
 * #3629). Reworked here to stream entries to the browser's SD cache instead of holding the feed in
 * RAM, and to keep the format choice of the Atom parser.
 */
class Opds2Parser final : public Print {
 public:
  Opds2Parser();

  Opds2Parser(const Opds2Parser&) = delete;
  Opds2Parser& operator=(const Opds2Parser&) = delete;

  size_t write(uint8_t c) override;
  size_t write(const uint8_t* data, size_t length) override;
  // End of the body: a document whose root object never closed is a cut-off feed, an error.
  void flush() override;

  bool error() const;

  // Set before the first write.
  std::function<void(OpdsEntry)> onEntryParsed;
  // Set before the first write. Whether a loan's LCP license is a download (format "lcp"). Off (the
  // default), it is a type the reader does not open: a build without the LCP release key, whose
  // loans the service refuses, leaves it off (src/network/LcpClient.h).
  bool offerLoans = false;

  // The feed's search link as a URI template ("/search{?query}"), "" when it has none.
  const std::string& getSearchTemplate() const { return searchTemplate; }
  // An OpenSearch description the feed's search link names instead of a template.
  const std::string& getOsdUrl() const { return osdUrl; }
  const std::string& getNextPageUrl() const { return nextPageUrl; }
  const std::string& getPrevPageUrl() const { return prevPageUrl; }
  // Values longer than the JSON token buffer, dropped unread (a long description is kept, cut).
  uint32_t droppedValues() const { return dropped; }

 private:
  // The role of each open JSON container, from its parent's and the key that opened it. SKIP
  // swallows a whole subtree.
  enum class Scope : uint8_t {
    FEED,         // root object
    FEED_LINKS,   // feed "links" array
    FEED_LINK,    // one feed link object
    LINK_REL,     // "rel" array inside any link object
    NAV,          // "navigation" array (feed or group)
    NAV_LINK,     // one navigation link object
    PUBS,         // "publications" array (feed or group)
    PUB,          // one publication object
    PUB_META,     // publication "metadata" object
    PUB_TITLE,    // localized title object ({"en": "..."})
    AUTHOR,       // contributor object ({"name": ...})
    AUTHOR_ARR,   // contributor array (strings and/or objects)
    PUB_LINKS,    // publication "links" array
    PUB_LINK,     // one publication link object
    PUB_IMAGES,   // publication "images" array
    PUB_IMAGE,    // one image object
    GROUPS,       // "groups" array
    GROUP,        // one group object
    GROUP_META,   // group "metadata" object
    GROUP_LINKS,  // group "links" array
    GROUP_LINK,   // one group link object
    SKIP,
  };

  // What a link's rels say about it as an acquisition, the stronger rel winning.
  enum class Acquisition : uint8_t {
    NONE,    // not an acquisition rel
    OTHER,   // buy, borrow, subscribe, sample: a shop, a loan or a part, never taken
    DIRECT,  // the book itself
  };

  static void sOnKey(void* ctx, const char* key, size_t len);
  static void sOnString(void* ctx, const char* value, size_t len);
  static void sOnStringOverflow(void* ctx, const char* prefix, size_t len);
  static void sOnBool(void* ctx, bool value);
  static void sOnObjectStart(void* ctx);
  static void sOnObjectEnd(void* ctx);
  static void sOnArrayStart(void* ctx);
  static void sOnArrayEnd(void* ctx);

  void onContainerStart(bool isObject);
  void onContainerEnd();
  void onStringValue(const char* value, size_t len);
  void onStringOverflow(const char* prefix, size_t len);

  Scope scopeForChild(Scope parent, bool isObject) const;
  Scope current() const { return depth > 0 ? stack[depth - 1] : Scope::FEED; }
  // The scope `levels` below the current one, FEED when there is none.
  Scope enclosing(uint8_t levels) const { return depth > levels ? stack[depth - 1 - levels] : Scope::FEED; }

  void resetLink();
  void applyRel(const char* rel);
  void commitFeedLink();
  void commitNavLink();
  void commitPubLink();
  void commitImage();
  void commitGroupLink();
  void commitPublication();
  void endGroup();
  void emit(OpdsEntry&& entry);
  void emitGroupRow();
  bool namedByTopNavigation(const std::string& title, const std::string& href) const;

  StreamingJsonParser parser;

  static constexpr uint8_t MAX_DEPTH = StreamingJsonParser::MAX_NESTING + 1;
  Scope stack[MAX_DEPTH] = {};
  uint8_t depth = 0;
  bool sawRoot = false;
  bool errorOccured = false;
  uint32_t dropped = 0;

  char pendingKey[24] = {0};

  OpdsEntry currentEntry;
  // currentEntry.href is a direct download in a format the reader cannot open, kept only until the
  // publication shows one it can.
  bool hrefIsUnsupportedDownload = false;
  // currentEntry.imageHref is a JPEG, or names no type: the cover pipeline decodes JPEG only.
  bool imageIsJpeg = false;
  // The current localized title object has given its first translation.
  bool localizedTitleTaken = false;

  // The link object being read (feed, navigation, group, publication or image link).
  struct {
    std::string href;
    std::string title;
    std::string type;
    bool relSearch = false;
    bool relNext = false;
    bool relPrev = false;
    bool relSelf = false;
    bool templated = false;
    Acquisition acquisition = Acquisition::NONE;
  } link;

  // The group being read (groups do not nest). Its fields may come in any order, so its row is
  // emitted at the first publication after both title and self link, or at its end.
  std::string groupTitle;
  std::string groupSelfHref;
  bool groupRowEmitted = false;
  // The group lists publications: only such a group gets a row (one of navigation links has them
  // listed in place).
  bool groupHasPublications = false;
  // Hashes of the top-level navigation links' titles and hrefs, for a group row they duplicate.
  std::vector<uint32_t> topNavigation;

  std::string searchTemplate;
  std::string osdUrl;
  std::string nextPageUrl;
  std::string prevPageUrl;
};
