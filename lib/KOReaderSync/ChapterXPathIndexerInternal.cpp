#include "ChapterXPathIndexerInternal.h"

#include <Epub/VisibleText.h>
#include <Logging.h>
#include <SaxParser/HtmlEntities.h>
#include <SaxParser/SaxFeedSink.h>
#include <SaxParser/SaxParser.h>

#include <algorithm>
#include <cctype>
#include <cstring>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace ChapterXPathIndexerInternal {

std::string toLowerStr(std::string value) {
  std::transform(value.begin(), value.end(), value.begin(),
                 [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
  return value;
}

bool isSkippableTag(const std::string& tag) { return VisibleText::isNonVisibleTag(tag.c_str()); }

static size_t countVisibleBytesInUtf8String(const char* str) {
  return VisibleText::visibleBytes(str, static_cast<int>(strlen(str)));
}

size_t countVisibleBytes(const char* text, const int len) {
  if (isEntityRef(text, len)) {
    const char* resolved = lookupHtmlEntity(text, static_cast<size_t>(len));
    if (resolved) {
      return countVisibleBytesInUtf8String(resolved);
    }
  }
  return VisibleText::visibleBytes(text, len);
}

bool isBlockTag(const std::string& tag) {
  static constexpr std::string_view kBlocks[] = {
      "p",          "li",    "h1",      "h2",         "h3",   "h4",      "h5",      "h6",     "div", "td",    "th",
      "blockquote", "dd",    "dt",      "figcaption", "pre",  "section", "article", "body",   "ul",  "ol",    "dl",
      "table",      "thead", "tbody",   "tfoot",      "tr",   "caption", "hr",      "figure", "nav", "aside", "header",
      "footer",     "main",  "address", "fieldset",   "form", "details", "summary", "center"};
  for (const std::string_view b : kBlocks) {
    if (tag == b) return true;
  }
  return false;
}

bool allowsTextChildren(const std::string& tag) {
  // fb2def.h: allow_text=false. Still block tags for R1/R3, never a text point's parent.
  static constexpr std::string_view kNoText[] = {"table", "thead", "tbody", "tfoot", "tr"};
  for (const std::string_view t : kNoText) {
    if (tag == t) return false;
  }
  return true;
}

// Thread-local-free scratch reused across normalizeXPath() invocations so the
// two-phase rewrite (lowercase/strip pass → bare-element-predicate pass) costs
// at most one growing std::string per process lifetime instead of two per call.
// Single-threaded on ESP32, so a function-local static is safe.
void normalizeXPath(const std::string& input, std::string& out) {
  out.clear();
  if (input.empty()) {
    return;
  }

  static std::string firstPass;
  firstPass.clear();
  firstPass.reserve(input.size());
  for (const char c : input) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (std::isspace(uc)) {
      continue;
    }
    firstPass.push_back(static_cast<char>(std::tolower(uc)));
  }

  const std::string textTag = "/text()";
  const size_t textPos = firstPass.rfind(textTag);
  if (textPos != std::string::npos) {
    const size_t afterText = textPos + textTag.size();
    if (afterText == firstPass.size() || firstPass[afterText] == '.' || firstPass[afterText] == '[') {
      firstPass.erase(textPos);
    }
  }

  const size_t lastSlash = firstPass.rfind('/');
  if (lastSlash != std::string::npos) {
    const size_t dotPos = firstPass.find('.', lastSlash + 1);
    if (dotPos != std::string::npos && dotPos + 1 < firstPass.size()) {
      bool allDigits = true;
      for (size_t i = dotPos + 1; i < firstPass.size(); i++) {
        if (!std::isdigit(static_cast<unsigned char>(firstPass[i]))) {
          allDigits = false;
          break;
        }
      }
      if (allDigits) {
        firstPass.erase(dotPos);
      }
    }
  }

  while (!firstPass.empty() && firstPass.back() == '/') {
    firstPass.pop_back();
  }

  // KOReader sometimes omits the [1] predicate for elements that are the sole
  // child of their type (e.g. /body/div/p[55] instead of /body/div[1]/p[55]).
  // In XPath, an unqualified name is equivalent to name[1] when there is only
  // one sibling of that type, but our parser always generates explicit indices.
  // Insert [1] for any bare element path segment so comparisons match.
  out.reserve(firstPass.size() + 16);
  size_t i = 0;
  while (i < firstPass.size()) {
    if (firstPass[i] == '/') {
      out.push_back('/');
      i++;
      // Copy element name (letters, digits, hyphens, underscores, dots)
      const size_t nameStart = i;
      while (i < firstPass.size() && firstPass[i] != '/' && firstPass[i] != '[') {
        i++;
      }
      out.append(firstPass, nameStart, i - nameStart);
      if (i < firstPass.size() && firstPass[i] == '[') {
        // Already has a predicate – copy it verbatim
        while (i < firstPass.size() && firstPass[i] != ']') {
          out.push_back(firstPass[i++]);
        }
        if (i < firstPass.size()) {
          out.push_back(firstPass[i++]);  // ']'
        }
      } else if (i - nameStart > 0) {
        // Bare element name – insert implicit [1]
        out.append("[1]");
      }
    } else {
      out.push_back(firstPass[i++]);
    }
  }
}

std::string normalizeXPath(const std::string& input) {
  std::string out;
  normalizeXPath(input, out);
  return out;
}

void removeIndices(const std::string& xpath, std::string& out) {
  out.clear();
  out.reserve(xpath.size());
  bool inBracket = false;
  for (const char c : xpath) {
    if (c == '[') {
      inBracket = true;
      continue;
    }
    if (c == ']') {
      inBracket = false;
      continue;
    }
    if (!inBracket) {
      out.push_back(c);
    }
  }
}

std::string removeIndices(const std::string& xpath) {
  std::string out;
  removeIndices(xpath, out);
  return out;
}

int pathDepth(const std::string& xpath) {
  int depth = 0;
  for (const char c : xpath) {
    if (c == '/') {
      depth++;
    }
  }
  return depth;
}

bool isAncestorPath(const std::string& prefix, const std::string& path) {
  return path.size() > prefix.size() && path.compare(0, prefix.size(), prefix) == 0 && path[prefix.size()] == '/';
}

bool streamSpine(const std::shared_ptr<Epub>& epub, const int spineIndex, SaxParser& saxParser,
                 BuildArena* const scratch) {
  if (!epub || spineIndex < 0 || spineIndex >= epub->getSpineItemsCount()) {
    return false;
  }
  const auto href = epub->getSpineItem(spineIndex).href;
  if (href.empty()) {
    return false;
  }
  SaxFeedSink sink(saxParser);
  if (!epub->readItemContentsToStream(href, sink, 1024, sink.stopFlag(), scratch)) {
    LOG_ERR("KOX", "Failed to stream spine=%d", spineIndex);
    return false;
  }
  if (sink.failed()) {
    return false;
  }
  return saxParser.isStopped() || saxParser.finalize();
}

bool isEntityRef(const char* text, const int len) {
  if (len < 3 || text[0] != '&' || text[len - 1] != ';') {
    return false;
  }
  for (int i = 1; i < len - 1; ++i) {
    if (text[i] == '<' || text[i] == '>') {
      return false;
    }
  }
  return true;
}

namespace {

struct ByteCounter {
  int skipDepth = -1;
  int bodyStartDepth = -1;
  int depth = 0;
  size_t totalTextBytes = 0;
};

void bcStart(void* ud, const char* name, const char**) {
  auto* s = static_cast<ByteCounter*>(ud);
  const std::string tag = toLowerStr(name ? name : "");
  if (tag == "body" && s->bodyStartDepth < 0) {
    s->bodyStartDepth = s->depth;
  }
  if (s->skipDepth < 0 && isSkippableTag(tag)) {
    s->skipDepth = s->depth;
  }
  s->depth++;
}

void bcEnd(void* ud, const char*) {
  auto* s = static_cast<ByteCounter*>(ud);
  s->depth--;
  if (s->depth == s->skipDepth) {
    s->skipDepth = -1;
  }
  if (s->depth == s->bodyStartDepth) {
    s->bodyStartDepth = -1;
  }
}

void bcChar(void* ud, const char* text, const int len) {
  auto* s = static_cast<ByteCounter*>(ud);
  if (s->skipDepth >= 0 || s->bodyStartDepth < 0 || len <= 0) {
    return;
  }
  s->totalTextBytes += countVisibleBytes(text, len);
}

void bcDefault(void* ud, const char* text, const int len) {
  if (isEntityRef(text, len)) {
    bcChar(ud, text, len);
  }
}

}  // namespace

std::optional<size_t> countTotalTextBytes(const std::shared_ptr<Epub>& epub, const int spineIndex) {
  ByteCounter state;
  SaxParser saxParser;
  if (!saxParser.init(&state, bcStart, bcEnd, bcChar, bcDefault, /*htmlVoidTagRepair=*/true,
                      SaxParser::Profile::Lean)) {
    return std::nullopt;
  }
  if (!streamSpine(epub, spineIndex, saxParser)) {
    return std::nullopt;
  }
  return state.totalTextBytes;
}

}  // namespace ChapterXPathIndexerInternal
