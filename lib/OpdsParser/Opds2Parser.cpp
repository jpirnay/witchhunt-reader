#include "Opds2Parser.h"

#include <Logging.h>
#include <Utf8.h>

#include <cstring>
#include <utility>

#include "OpdsAcquisition.h"

namespace {
// Top-level navigation links remembered for the group-row check; a root feed with more is no
// catalog a reader browses, and a duplicate row is all a miss costs.
constexpr size_t MAX_TOP_NAVIGATION_HASHES = 128;

uint32_t fnv1a(const std::string& s) {
  uint32_t h = 2166136261u;
  for (const unsigned char c : s) {
    h ^= c;
    h *= 16777619u;
  }
  return h;
}

bool isJpegType(const std::string& type) { return type.empty() || type == "image/jpeg" || type == "image/jpg"; }
}  // namespace

Opds2Parser::Opds2Parser()
    : parser(JsonCallbacks{this, &sOnKey, &sOnString, nullptr, &sOnBool, nullptr, &sOnObjectStart, &sOnObjectEnd,
                           &sOnArrayStart, &sOnArrayEnd, &sOnStringOverflow}) {}

size_t Opds2Parser::write(const uint8_t c) { return write(&c, 1); }

size_t Opds2Parser::write(const uint8_t* data, const size_t length) {
  if (errorOccured) return length;
  parser.feed(reinterpret_cast<const char*>(data), length);
  if (parser.hasError()) {
    errorOccured = true;
    LOG_DBG("OPDS", "OPDS 2.0 feed is not well-formed JSON");
  }
  return length;
}

void Opds2Parser::flush() {
  if (errorOccured) return;
  if (!sawRoot || depth != 0) {
    LOG_DBG("OPDS", "OPDS 2.0 feed ends before its root object closes");
    errorOccured = true;
  }
}

bool Opds2Parser::error() const { return errorOccured; }

void Opds2Parser::resetLink() {
  link.href.clear();
  link.title.clear();
  link.type.clear();
  link.relSearch = link.relNext = link.relPrev = link.relSelf = link.templated = false;
  link.acquisition = Acquisition::NONE;
}

void Opds2Parser::applyRel(const char* rel) {
  if (strcmp(rel, "search") == 0) link.relSearch = true;
  if (strcmp(rel, "next") == 0) link.relNext = true;
  // The IANA registry lists "prev" beside "previous", and the Atom parser takes both too.
  if (strcmp(rel, "previous") == 0 || strcmp(rel, "prev") == 0) link.relPrev = true;
  if (strcmp(rel, "self") == 0) link.relSelf = true;

  Acquisition kind = Acquisition::NONE;
  if (strstr(rel, "opds-spec.org/acquisition") != nullptr) {
    kind = OpdsAcquisition::isDirectRel(rel) ? Acquisition::DIRECT : Acquisition::OTHER;
  } else if (strcmp(rel, "open-access") == 0 || strcmp(rel, "acquisition") == 0 || strcmp(rel, "download") == 0) {
    // Short forms some OPDS 2.0 servers write; the SDK's parser takes them as well.
    kind = Acquisition::DIRECT;
  }
  if (kind > link.acquisition) link.acquisition = kind;
}

Opds2Parser::Scope Opds2Parser::scopeForChild(const Scope parent, const bool isObject) const {
  switch (parent) {
    case Scope::FEED:
      if (!isObject) {
        if (strcmp(pendingKey, "links") == 0) return Scope::FEED_LINKS;
        if (strcmp(pendingKey, "navigation") == 0) return Scope::NAV;
        if (strcmp(pendingKey, "publications") == 0) return Scope::PUBS;
        if (strcmp(pendingKey, "groups") == 0) return Scope::GROUPS;
      }
      return Scope::SKIP;  // metadata, facets
    case Scope::GROUP:
      if (isObject && strcmp(pendingKey, "metadata") == 0) return Scope::GROUP_META;
      if (!isObject) {
        if (strcmp(pendingKey, "links") == 0) return Scope::GROUP_LINKS;
        if (strcmp(pendingKey, "navigation") == 0) return Scope::NAV;
        if (strcmp(pendingKey, "publications") == 0) return Scope::PUBS;
      }
      return Scope::SKIP;
    case Scope::FEED_LINKS:
      return isObject ? Scope::FEED_LINK : Scope::SKIP;
    case Scope::GROUP_LINKS:
      return isObject ? Scope::GROUP_LINK : Scope::SKIP;
    case Scope::FEED_LINK:
    case Scope::GROUP_LINK:
    case Scope::NAV_LINK:
    case Scope::PUB_LINK:
      if (!isObject && strcmp(pendingKey, "rel") == 0) return Scope::LINK_REL;
      return Scope::SKIP;  // properties, alternate, children
    case Scope::NAV:
      return isObject ? Scope::NAV_LINK : Scope::SKIP;
    case Scope::PUBS:
      return isObject ? Scope::PUB : Scope::SKIP;
    case Scope::PUB:
      if (isObject && strcmp(pendingKey, "metadata") == 0) return Scope::PUB_META;
      if (!isObject && strcmp(pendingKey, "links") == 0) return Scope::PUB_LINKS;
      if (!isObject && strcmp(pendingKey, "images") == 0) return Scope::PUB_IMAGES;
      return Scope::SKIP;  // readingOrder, resources
    case Scope::PUB_META:
      if (strcmp(pendingKey, "author") == 0) return isObject ? Scope::AUTHOR : Scope::AUTHOR_ARR;
      if (isObject && strcmp(pendingKey, "title") == 0) return Scope::PUB_TITLE;
      return Scope::SKIP;  // belongsTo, subject, other contributors
    case Scope::AUTHOR_ARR:
      return isObject ? Scope::AUTHOR : Scope::SKIP;
    case Scope::PUB_LINKS:
      return isObject ? Scope::PUB_LINK : Scope::SKIP;
    case Scope::PUB_IMAGES:
      return isObject ? Scope::PUB_IMAGE : Scope::SKIP;
    case Scope::GROUPS:
      return isObject ? Scope::GROUP : Scope::SKIP;
    case Scope::LINK_REL:
    case Scope::PUB_TITLE:
    case Scope::AUTHOR:
    case Scope::PUB_IMAGE:
    case Scope::GROUP_META:
    case Scope::SKIP:
      return Scope::SKIP;
  }
  return Scope::SKIP;
}

void Opds2Parser::onContainerStart(const bool isObject) {
  if (depth >= MAX_DEPTH) {
    errorOccured = true;
    return;
  }
  Scope next;
  if (!sawRoot) {
    sawRoot = true;
    if (!isObject) {
      LOG_DBG("OPDS", "OPDS 2.0 feed: the root is not an object");
      errorOccured = true;
    }
    next = isObject ? Scope::FEED : Scope::SKIP;
  } else {
    next = scopeForChild(current(), isObject);
  }
  switch (next) {
    case Scope::FEED_LINK:
    case Scope::NAV_LINK:
    case Scope::PUB_LINK:
    case Scope::PUB_IMAGE:
    case Scope::GROUP_LINK:
      resetLink();
      break;
    case Scope::PUB:
      currentEntry = OpdsEntry{};
      hrefIsUnsupportedDownload = false;
      imageIsJpeg = false;
      break;
    case Scope::PUB_TITLE:
      localizedTitleTaken = false;
      break;
    case Scope::GROUP:
      groupTitle.clear();
      groupSelfHref.clear();
      groupRowEmitted = false;
      groupHasPublications = false;
      break;
    default:
      break;
  }
  stack[depth++] = next;
  pendingKey[0] = '\0';
}

void Opds2Parser::onContainerEnd() {
  if (depth == 0) return;
  const Scope closed = stack[--depth];
  pendingKey[0] = '\0';
  switch (closed) {
    case Scope::FEED_LINK:
      commitFeedLink();
      break;
    case Scope::NAV_LINK:
      commitNavLink();
      break;
    case Scope::PUB_LINK:
      commitPubLink();
      break;
    case Scope::PUB_IMAGE:
      commitImage();
      break;
    case Scope::GROUP_LINK:
      commitGroupLink();
      break;
    case Scope::PUB:
      commitPublication();
      break;
    case Scope::GROUP:
      endGroup();
      break;
    default:
      break;
  }
}

void Opds2Parser::onStringValue(const char* value, const size_t len) {
  switch (current()) {
    case Scope::FEED_LINK:
    case Scope::NAV_LINK:
    case Scope::PUB_LINK:
    case Scope::PUB_IMAGE:
    case Scope::GROUP_LINK:
      if (strcmp(pendingKey, "href") == 0) {
        link.href.assign(value, len);
      } else if (strcmp(pendingKey, "title") == 0) {
        link.title.assign(value, len);
      } else if (strcmp(pendingKey, "type") == 0) {
        link.type.assign(value, len);
      } else if (strcmp(pendingKey, "rel") == 0) {
        applyRel(value);
      }
      break;
    case Scope::LINK_REL:
      applyRel(value);
      break;
    case Scope::PUB_META:
      if (strcmp(pendingKey, "title") == 0) {
        currentEntry.title.assign(value, len);
      } else if (strcmp(pendingKey, "author") == 0) {
        if (currentEntry.author.empty()) currentEntry.author.assign(value, len);
      } else if (strcmp(pendingKey, "identifier") == 0) {
        currentEntry.id.assign(value, len);
      } else if (strcmp(pendingKey, "description") == 0) {
        currentEntry.summary.assign(value, len);
      }
      break;
    case Scope::PUB_TITLE:
      // A localized title ({"en": "...", "fr": "..."}): the first translation.
      if (!localizedTitleTaken) {
        currentEntry.title.assign(value, len);
        localizedTitleTaken = true;
      }
      break;
    case Scope::AUTHOR:
      if (strcmp(pendingKey, "name") == 0 && currentEntry.author.empty()) currentEntry.author.assign(value, len);
      break;
    case Scope::AUTHOR_ARR:
      // The first contributor is the author; catalogs list a translator or illustrator after it.
      if (currentEntry.author.empty()) currentEntry.author.assign(value, len);
      break;
    case Scope::GROUP_META:
      if (strcmp(pendingKey, "title") == 0) groupTitle.assign(value, len);
      break;
    default:
      break;
  }
}

void Opds2Parser::onStringOverflow(const char* prefix, const size_t len) {
  // A description is for reading, and its start is what the detail screen has room for. Anything
  // else (an href, a title) is no use cut.
  if (current() == Scope::PUB_META && strcmp(pendingKey, "description") == 0 && currentEntry.summary.empty()) {
    currentEntry.summary.assign(prefix, utf8SafeTruncateBuffer(prefix, static_cast<int>(len)));
    return;
  }
  ++dropped;
}

void Opds2Parser::commitFeedLink() {
  if (link.href.empty()) return;
  if (link.relSearch) {
    if (link.templated || link.href.find('{') != std::string::npos) {
      if (searchTemplate.empty()) searchTemplate = std::move(link.href);
    } else if (link.type == "application/opensearchdescription+xml" && osdUrl.empty()) {
      osdUrl = std::move(link.href);
    }
    return;
  }
  if (link.relNext && nextPageUrl.empty()) nextPageUrl = link.href;
  if (link.relPrev && prevPageUrl.empty()) prevPageUrl = link.href;
}

void Opds2Parser::commitNavLink() {
  if (link.href.empty() || link.title.empty()) return;
  // NAV_LINK is popped: the stack ends ... FEED/GROUP > NAV.
  if (enclosing(1) == Scope::FEED && topNavigation.size() + 2 <= MAX_TOP_NAVIGATION_HASHES) {
    topNavigation.push_back(fnv1a(link.title));
    topNavigation.push_back(fnv1a(link.href));
  }
  OpdsEntry entry;
  entry.type = OpdsEntryType::NAVIGATION;
  entry.title = std::move(link.title);
  entry.href = std::move(link.href);
  emit(std::move(entry));
}

void Opds2Parser::commitPubLink() {
  if (link.href.empty() || link.acquisition == Acquisition::NONE) return;
  // A buy, borrow or sample link mostly leads to a shop or a loan page, not the book. A loan's
  // license is the exception, under whichever rel: the license is the loan.
  if (link.acquisition != Acquisition::DIRECT && !OpdsAcquisition::isOfferedLoan(link.type.c_str(), offerLoans)) {
    return;
  }
  auto acquisition = OpdsAcquisition::supportedLink(link.type.c_str(), link.href.c_str(), true, offerLoans);
  if (!acquisition.formatKey.empty()) {
    if (OpdsAcquisition::addLink(currentEntry, std::move(acquisition))) hrefIsUnsupportedDownload = false;
  } else if (currentEntry.href.empty()) {
    // A download in a format the reader cannot open (PDF, CBZ, ...). It holds the publication's
    // place until a link the reader can follow turns up, as in OpdsParser.
    currentEntry.href = std::move(link.href);
    hrefIsUnsupportedDownload = true;
  }
}

void Opds2Parser::commitImage() {
  if (link.href.empty()) return;
  const bool jpeg = isJpegType(link.type);
  if (currentEntry.imageHref.empty() || (jpeg && !imageIsJpeg)) {
    currentEntry.imageHref = std::move(link.href);
    imageIsJpeg = jpeg;
  }
}

void Opds2Parser::commitGroupLink() {
  if (link.relSelf && groupSelfHref.empty()) groupSelfHref = std::move(link.href);
}

void Opds2Parser::commitPublication() {
  if (hrefIsUnsupportedDownload) {
    // Offered only in formats the reader cannot open: listed as such rather than left out.
    currentEntry.type = OpdsEntryType::BOOK;
    hrefIsUnsupportedDownload = false;
  }
  if (currentEntry.title.empty() || currentEntry.href.empty()) return;  // nothing the reader can fetch
  // PUB is popped: the stack ends ... FEED/GROUP > PUBS.
  if (enclosing(1) == Scope::GROUP) {
    groupHasPublications = true;
    if (!groupTitle.empty() && !groupSelfHref.empty()) {
      emitGroupRow();  // the group's own feed lists this publication, and the rest of them
      return;
    }
  }
  emit(std::move(currentEntry));
  currentEntry = OpdsEntry{};
}

void Opds2Parser::endGroup() {
  // A group whose title or self link came after its publications: the row goes below those listed.
  if (groupHasPublications && !groupTitle.empty() && !groupSelfHref.empty()) emitGroupRow();
  groupTitle.clear();
  groupSelfHref.clear();
}

void Opds2Parser::emitGroupRow() {
  if (groupRowEmitted) return;
  groupRowEmitted = true;
  if (namedByTopNavigation(groupTitle, groupSelfHref)) return;
  OpdsEntry row;
  row.type = OpdsEntryType::NAVIGATION;
  row.title = groupTitle;
  row.href = groupSelfHref;
  emit(std::move(row));
}

bool Opds2Parser::namedByTopNavigation(const std::string& title, const std::string& href) const {
  const uint32_t titleHash = fnv1a(title);
  const uint32_t hrefHash = fnv1a(href);
  for (const uint32_t h : topNavigation) {
    if (h == titleHash || h == hrefHash) return true;
  }
  return false;
}

void Opds2Parser::emit(OpdsEntry&& entry) {
  if (onEntryParsed) onEntryParsed(std::move(entry));
}

void Opds2Parser::sOnKey(void* ctx, const char* key, size_t len) {
  auto* self = static_cast<Opds2Parser*>(ctx);
  const size_t max = sizeof(self->pendingKey) - 1;
  if (len > max) len = max;
  memcpy(self->pendingKey, key, len);
  self->pendingKey[len] = '\0';
}

void Opds2Parser::sOnString(void* ctx, const char* value, const size_t len) {
  static_cast<Opds2Parser*>(ctx)->onStringValue(value, len);
}

void Opds2Parser::sOnStringOverflow(void* ctx, const char* prefix, const size_t len) {
  static_cast<Opds2Parser*>(ctx)->onStringOverflow(prefix, len);
}

void Opds2Parser::sOnBool(void* ctx, const bool value) {
  auto* self = static_cast<Opds2Parser*>(ctx);
  if (self->current() == Scope::FEED_LINK && strcmp(self->pendingKey, "templated") == 0) {
    self->link.templated = value;
  }
}

void Opds2Parser::sOnObjectStart(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerStart(true); }
void Opds2Parser::sOnObjectEnd(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerEnd(); }
void Opds2Parser::sOnArrayStart(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerStart(false); }
void Opds2Parser::sOnArrayEnd(void* ctx) { static_cast<Opds2Parser*>(ctx)->onContainerEnd(); }
