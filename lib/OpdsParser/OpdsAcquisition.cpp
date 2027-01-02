#include "OpdsAcquisition.h"

#include <FsHelpers.h>

#include <cstring>
#include <string_view>
#include <utility>

namespace {
// Returns href with any query/fragment and trailing slashes stripped so suffix checks match
// URLs like `/books/123.kepub.epub?raw=1`, `/opds/book/123/kepub/?token=abc`, or `/book.xtc?raw`.
std::string_view trimmedHrefView(const char* href) {
  std::string_view view{href};
  view = view.substr(0, view.find_first_of("?#"));
  while (!view.empty() && view.back() == '/') {
    view.remove_suffix(1);
  }
  return view;
}

// What a file name says about a download whose link names no format. Longer suffixes first.
struct NamedFormat {
  const char* suffix;
  const char* mimeType;
  const char* formatKey;
  const char* fileExtension;
};
constexpr NamedFormat kNamedFormats[] = {
    {".kepub.epub", "application/epub+zip", "kepub", ".kepub.epub"},
    {".kepub", "application/epub+zip", "kepub", ".kepub.epub"},
    {".epub", "application/epub+zip", "epub", ".epub"},
    {".txt", "text/plain", "txt", ".txt"},
    {".md", "text/markdown", "md", ".md"},
    {".xtc", "application/vnd.xteink.xtc", "xtc", ".xtc"},
    {".xtch", "application/vnd.xteink.xtch", "xtch", ".xtch"},
    {".xth", "application/vnd.xteink.xtch", "xtch", ".xtch"},
};

// The format of a download whose link names none (no type, an empty one, or the generic
// application/octet-stream), read from the file name its href ends in.
OpdsAcquisitionLink acquisitionLinkFromFileName(const char* href) {
  std::string_view name{href};
  name = name.substr(0, name.find_first_of("?#"));
  while (!name.empty() && name.back() == '/') name.remove_suffix(1);
  for (const auto& format : kNamedFormats) {
    if (FsHelpers::checkFileExtension(name, format.suffix)) {
      return {href, format.mimeType, format.formatKey, format.fileExtension};
    }
  }
  return {};
}

}  // namespace

namespace OpdsAcquisition {

bool isDirectRel(const char* rel) {
  static constexpr char kAcquisition[] = "opds-spec.org/acquisition";
  const char* at = strstr(rel, kAcquisition);
  if (at == nullptr) return false;
  const char* tail = at + sizeof(kAcquisition) - 1;
  return tail[0] == '\0' || strcmp(tail, "/open-access") == 0;
}

bool isOfferedLoan(const char* type, const bool offerLoans) {
  return offerLoans && type && strcmp(type, LCP_LICENSE_TYPE) == 0;
}

OpdsAcquisitionLink supportedLink(const char* type, const char* href, const bool directDownload,
                                  const bool offerLoans) {
  if (!href || href[0] == '\0') {
    return {};
  }
  const bool typed = type && type[0] != '\0';
  if (directDownload && (!typed || strcmp(type, "application/octet-stream") == 0)) {
    OpdsAcquisitionLink fromName = acquisitionLinkFromFileName(href);
    if (!fromName.formatKey.empty()) return fromName;
  }
  if (!typed) {
    return {};
  }

  // Some OPDS feeds append a trailing slash to format URLs like
  // `/opds/book/123/kepub/`. Trim it so suffix checks work on the final segment.
  const std::string_view trimmedHref = trimmedHrefView(href);

  if (isOfferedLoan(type, offerLoans)) {
    return {href, type, "lcp", ".epub"};
  }

  if (strcmp(type, "application/epub+zip") == 0) {
    if (FsHelpers::checkFileExtension(trimmedHref, ".kepub.epub")) {
      return {href, type, "kepub", ".kepub.epub"};
    }

    // Calibre-Web-Automated uses trailing path segments like `/kepub/` instead of
    // filename extensions, so match `/kepub` after trimming trailing slashes.
    if (FsHelpers::checkFileExtension(trimmedHref, ".kepub") || FsHelpers::checkFileExtension(trimmedHref, "/kepub")) {
      // Save bare KePub downloads with an `.epub` suffix so the existing ePub
      // reader can open them.
      return {href, type, "kepub", ".kepub.epub"};
    }
    return {href, type, "epub", ".epub"};
  }

  if (strcmp(type, "text/plain") == 0) {
    return {href, type, "txt", ".txt"};
  }

  if (strcmp(type, "text/markdown") == 0 || strcmp(type, "text/x-markdown") == 0) {
    return {href, type, "md", ".md"};
  }

  if (FsHelpers::checkFileExtension(trimmedHref, ".xtc")) {
    return {href, "application/vnd.xteink.xtc", "xtc", ".xtc"};
  }

  if (FsHelpers::checkFileExtension(trimmedHref, ".xth") || FsHelpers::checkFileExtension(trimmedHref, ".xtch")) {
    return {href, "application/vnd.xteink.xtch", "xtch", ".xtch"};
  }

  return {};
}

bool hasEquivalentLink(const OpdsEntry& entry, const OpdsAcquisitionLink& candidate) {
  const std::string_view normalizedCandidateHref = trimmedHrefView(candidate.href.c_str());
  for (const auto& link : entry.acquisitionLinks) {
    if (trimmedHrefView(link.href.c_str()) == normalizedCandidateHref) {
      return true;
    }
  }

  return false;
}

bool addLink(OpdsEntry& entry, OpdsAcquisitionLink link) {
  if (hasEquivalentLink(entry, link) || entry.acquisitionLinks.size() >= MAX_LINKS) return false;
  entry.type = OpdsEntryType::BOOK;
  if (entry.acquisitionLinks.empty()) {
    entry.href = link.href;
  } else if (entry.acquisitionLinks.size() == 1 && entry.acquisitionLinks.capacity() < 3) {
    entry.acquisitionLinks.reserve(3);
  }
  entry.acquisitionLinks.push_back(std::move(link));
  return true;
}

}  // namespace OpdsAcquisition
