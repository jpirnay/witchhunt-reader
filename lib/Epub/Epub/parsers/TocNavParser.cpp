#include "TocNavParser.h"

#include <FsHelpers.h>
#include <Logging.h>

#include <algorithm>

#include "../BookMetadataCache.h"
#include "../FootnoteShape.h"
#include "PageListSink.h"

bool TocNavParser::setup() {
  // The EPUB3 nav doc is XHTML: enable bare-void-tag repair (its <head> may
  // carry HTML-style unclosed <meta>/<link> from sloppy converters).
  if (!saxParser_.init(this, startElement, endElement, characterData, nullptr, /*htmlVoidTagRepair=*/true)) {
    LOG_DBG("NAV", "Couldn't allocate memory for parser");
    return false;
  }
  return true;
}

TocNavParser::~TocNavParser() = default;

size_t TocNavParser::write(const uint8_t data) { return write(&data, 1); }

size_t TocNavParser::write(const uint8_t* buffer, const size_t size) {
  if (!saxParser_.isActive()) return 0;

  remainingSize -= std::min(size, remainingSize);
  if (!saxParser_.feed(buffer, size)) {
    LOG_DBG("NAV", "Parse error at line %d: %s", saxParser_.errorLine(), saxParser_.errorString());
    return 0;
  }
  if (remainingSize == 0) {
    if (!saxParser_.finalize()) {
      LOG_DBG("NAV", "Parse error (finalize): %s", saxParser_.errorString());
      return 0;
    }
  }
  return size;
}

void TocNavParser::startElement(void* userData, const char* name, const char** atts) {
  auto* self = static_cast<TocNavParser*>(userData);

  // Track HTML structure loosely - we mainly care about finding <nav epub:type="toc">
  if (strcmp(name, "html") == 0) {
    self->state = IN_HTML;
    return;
  }

  if (self->state == IN_HTML && strcmp(name, "body") == 0) {
    self->state = IN_BODY;
    return;
  }

  // Look for <nav epub:type="toc"> or <nav epub:type="page-list"> anywhere in body.
  // Both navs are siblings under <body>; we don't expect them to nest.
  if (self->state >= IN_BODY && self->state != IN_NAV_TOC && self->state != IN_NAV_PAGE_LIST &&
      strcmp(name, "nav") == 0) {
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], "epub:type") == 0 || strcmp(atts[i], "type") == 0) {
        if (FootnoteShape::hasAttributeToken(atts[i + 1], "toc")) {
          self->state = IN_NAV_TOC;
          LOG_DBG("NAV", "Found nav toc element");
          return;
        }
        if (FootnoteShape::hasAttributeToken(atts[i + 1], "page-list")) {
          self->state = IN_NAV_PAGE_LIST;
          LOG_DBG("NAV", "Found nav page-list element");
          return;
        }
      }
    }
    return;
  }

  // Page-list nav: parallel state machine (independent ol/li/a tracking).
  if (self->state >= IN_NAV_PAGE_LIST && self->state <= IN_PL_ANCHOR) {
    if (strcmp(name, "ol") == 0) {
      self->plOlDepth++;
      self->state = IN_PL_OL;
      return;
    }
    if (self->state == IN_PL_OL && strcmp(name, "li") == 0) {
      self->state = IN_PL_LI;
      self->currentPageLabel.clear();
      self->currentPageHref.clear();
      return;
    }
    if (self->state == IN_PL_LI && strcmp(name, "a") == 0) {
      self->state = IN_PL_ANCHOR;
      for (int i = 0; atts[i]; i += 2) {
        if (strcmp(atts[i], "href") == 0) {
          self->currentPageHref = atts[i + 1];
          break;
        }
      }
      return;
    }
    return;
  }

  // Only process ol/li/a if we're inside the toc nav
  if (self->state < IN_NAV_TOC) {
    return;
  }

  if (strcmp(name, "ol") == 0) {
    if (self->state == IN_LI && self->currentHeading.find_first_not_of(" \t\r\n") != std::string::npos) {
      self->waitingHeadings.push_back({self->currentHeading, self->olDepth});
    }
    self->currentHeading.clear();
    self->olDepth++;
    self->state = IN_OL;
    return;
  }

  if (self->state == IN_OL && strcmp(name, "li") == 0) {
    self->state = IN_LI;
    self->currentLabel.clear();
    self->currentHref.clear();
    self->currentHeading.clear();
    self->itemNamed = false;
    return;
  }

  if (self->state == IN_LI && !self->itemNamed && strcmp(name, "span") == 0) {
    self->state = IN_HEADING;
    return;
  }

  // A link inside the <span> is the item's link all the same.
  if ((self->state == IN_LI || self->state == IN_HEADING) && strcmp(name, "a") == 0) {
    self->state = IN_ANCHOR;
    self->itemNamed = true;
    self->currentHeading.clear();  // a <span> beside a link is a part of its name at most, such as its number
    // Get href attribute
    for (int i = 0; atts[i]; i += 2) {
      if (strcmp(atts[i], "href") == 0) {
        self->currentHref = atts[i + 1];
        break;
      }
    }
    return;
  }
}

void TocNavParser::writeWaitingHeadings(const std::string& href, const std::string& anchor) {
  for (const Heading& heading : waitingHeadings) cache->createTocEntry(heading.title, href, anchor, heading.level);
  waitingHeadings.clear();
}

void TocNavParser::characterData(void* userData, const char* s, const int len) {
  auto* self = static_cast<TocNavParser*>(userData);

  // Collect text inside the anchor of either nav (TOC or page-list).
  if (self->state == IN_ANCHOR) {
    self->currentLabel.append(s, len);
  } else if (self->state == IN_HEADING) {
    self->currentHeading.append(s, len);
  } else if (self->state == IN_PL_ANCHOR) {
    self->currentPageLabel.append(s, len);
  }
}

void TocNavParser::endElement(void* userData, const char* name) {
  auto* self = static_cast<TocNavParser*>(userData);

  // ---- Page-list nav close handlers (checked before TOC handlers because IN_PL_* states
  // sort after IN_NAV_TOC, but we want exact-state matching either way).
  if (strcmp(name, "a") == 0 && self->state == IN_PL_ANCHOR) {
    if (self->pageListSink && !self->currentPageLabel.empty() && !self->currentPageHref.empty()) {
      std::string href, anchor, scratch;
      FsHelpers::bookPlaceOf(self->baseContentPath, self->currentPageHref, href, anchor, scratch);
      self->pageListSink->addEntry(href, anchor, self->currentPageLabel);
    }
    self->currentPageLabel.clear();
    self->currentPageHref.clear();
    self->state = IN_PL_LI;
    return;
  }

  if (strcmp(name, "li") == 0 && (self->state == IN_PL_LI || self->state == IN_PL_OL)) {
    self->state = IN_PL_OL;
    return;
  }

  if (strcmp(name, "ol") == 0 &&
      (self->state == IN_PL_OL || self->state == IN_PL_LI || self->state == IN_NAV_PAGE_LIST)) {
    if (self->plOlDepth > 0) {
      self->plOlDepth--;
    }
    self->state = (self->plOlDepth == 0) ? IN_NAV_PAGE_LIST : IN_PL_LI;
    return;
  }

  if (strcmp(name, "nav") == 0 &&
      (self->state == IN_NAV_PAGE_LIST || self->state == IN_PL_OL || self->state == IN_PL_LI)) {
    self->state = IN_BODY;
    self->plOlDepth = 0;
    LOG_DBG("NAV", "Finished parsing nav page-list");
    return;
  }

  // ---- TOC nav close handlers
  if (strcmp(name, "a") == 0 && self->state == IN_ANCHOR) {
    // Create TOC entry when closing anchor tag (we have all data now)
    if (!self->currentLabel.empty() && !self->currentHref.empty()) {
      std::string href, anchor, scratch;
      FsHelpers::bookPlaceOf(self->baseContentPath, self->currentHref, href, anchor, scratch);

      if (self->cache) {
        self->writeWaitingHeadings(href, anchor);
        // olDepth gives us the nesting level (1-based from the outer ol)
        self->cache->createTocEntry(self->currentLabel, href, anchor, self->olDepth);
      }

      self->currentLabel.clear();
      self->currentHref.clear();
    }
    self->state = IN_LI;
    return;
  }

  if (strcmp(name, "span") == 0 && self->state == IN_HEADING) {
    self->state = IN_LI;
    return;
  }

  if (strcmp(name, "li") == 0 && (self->state == IN_LI || self->state == IN_OL)) {
    self->state = IN_OL;
    return;
  }

  if (strcmp(name, "ol") == 0 && (self->state == IN_OL || self->state == IN_LI || self->state == IN_NAV_TOC)) {
    if (self->olDepth > 0) {
      self->olDepth--;
    }
    // A branch that ends without a link leads nowhere, and neither does its heading.
    while (!self->waitingHeadings.empty() && self->waitingHeadings.back().level >= self->olDepth) {
      self->waitingHeadings.pop_back();
    }
    self->itemNamed = true;  // of the <li> the list stands in
    self->state = (self->olDepth == 0) ? IN_NAV_TOC : IN_LI;
    return;
  }

  if (strcmp(name, "nav") == 0 && (self->state == IN_NAV_TOC || self->state == IN_OL || self->state == IN_LI)) {
    self->state = IN_BODY;
    self->olDepth = 0;
    LOG_DBG("NAV", "Finished parsing nav toc");
    return;
  }
}
