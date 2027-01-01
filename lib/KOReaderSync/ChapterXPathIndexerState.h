#pragma once

#include <Epub/VisibleText.h>
#include <SaxParser/HtmlEntities.h>

#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

#include "ChapterXPathIndexerInternal.h"

namespace ChapterXPathIndexerInternal {

// Shared parser state used by both forward and reverse mappers.
// It centralizes DOM-stack bookkeeping and XPath reconstruction so each mapper
// only implements its own match/emit logic.

struct StackNode {
  std::string tag;
  int index = 1;
  // Text-node bookkeeping that mirrors crengine's DOM (rules R1-R8 in ChapterXPathForwardMapper.cpp).
  int textNodeCount = 0;            // text nodes materialised so far under this element
  bool hasText = false;             // reverse mapper: the element has had visible text
  bool childSeen = false;           // crengine childCount != 0: an element or a materialised node
  bool blockChildSeen = false;      // a block child has started: R3 applies from here on
  bool prevSiblingIsBlock = false;  // the last child is a block element
};

// The text being read: what stands between two children of an element, or the piece of it that crengine makes one text
// node of (R8). One for the whole stack, for an element that starts ends the text before it.
struct OpenText {
  enum class Kind : uint8_t {
    None,
    Blank,  // whitespace so far: whether crengine keeps it is known at the next child (closeTextRun)
    Node,
  };
  Kind kind = Kind::None;
  bool endsInSpace = false;  // R2 carry across chunks
  uint32_t stored = 0;       // its codepoints, as crengine stores them
  uint32_t source = 0;       // its characters in the source
  // Both up to its last blank, that one included: where crengine cuts a text that grows too long. 0 before the first.
  uint32_t storedToBlank = 0;
  uint32_t sourceToBlank = 0;
  // Whitespace-only texts right before it, which a break (R6) or a cut ended: R3 judges them all together.
  int blanksBefore = 0;
};

// What an element's start or end, or a break, ended: a text, or whitespace-only ones that crengine keeps.
struct EndedText {
  int node = 0;         // the last one's number among the text nodes of its element; 0: nothing ended
  uint32_t length = 0;  // of a text, in stored codepoints
  int blanks = 0;       // how many whitespace-only ones, `node` the last of them; 0: it is a text
};

struct StackState {
  int skipDepth = -1;
  // Open <pre> elements around the cursor: inside one, text is stored raw (R5).
  int preDepth = 0;
  size_t totalTextBytes = 0;
  OpenText text;
  std::vector<StackNode> stack;
  // Sibling-name → count map per parent depth. Index `d` holds the counts for
  // children that live at depth `d` in the DOM (i.e. queried just before
  // pushing a new node). Entries are cleared lazily on push rather than popped
  // and reallocated, so the per-element heap churn stays bounded.
  std::vector<std::unordered_map<std::string, int>> siblingCounters;

  StackState() {
    // Pre-size for typical EPUB chapter nesting (well below 32 levels). Avoids
    // per-element vector growth that would otherwise interleave with map node
    // allocations.
    stack.reserve(32);
    siblingCounters.resize(32);
  }

  EndedText pushElement(const char* rawName) {
    const size_t depth = stack.size();
    if (siblingCounters.size() <= depth) {
      siblingCounters.resize(depth + 1);
    }
    // Lowercase the tag in place into the StackNode's own storage — the prior
    // implementation called toLowerStr() which returned a fresh std::string
    // per element, a major fragmentation source. Lookup into the parent's
    // sibling counter map then uses the stable in-place string with no extra
    // allocation.
    StackNode& node = stack.emplace_back();
    node.tag.assign(rawName ? rawName : "");
    for (char& c : node.tag) {
      c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    // By the name as it is written, for so the layout counts the text (VisibleText).
    if (skipDepth < 0 && isSkippableTag(node.tag)) skipDepth = static_cast<int>(depth);
    // crengine names an element, and counts it among its siblings, by what is behind the prefix: <m:math> is math[1].
    // The layout finds no text in a <h:body>, so that is none here either.
    const size_t colon = node.tag.rfind(':');
    if (colon != std::string::npos && node.tag.compare(colon + 1, std::string::npos, "body") != 0) {
      node.tag.erase(0, colon + 1);
    }
    const bool block = isBlockTag(node.tag);
    EndedText ended;
    if (depth > 0) {
      StackNode& parent = stack[depth - 1];  // after emplace_back: the vector may have moved
      ended = closeTextRun(parent, block, false);
      if (block) parent.blockChildSeen = true;
    }
    if (node.tag == "pre") preDepth++;
    const int sibIdx = ++siblingCounters[depth][node.tag];
    node.index = sibIdx;
    return ended;
  }

  EndedText popElement() {
    if (stack.empty()) {
      return {};
    }
    if (skipDepth == static_cast<int>(stack.size()) - 1) {
      skipDepth = -1;
    }
    // Clear the just-departed element's child-counter slot in place rather
    // than freeing the map: the next sibling at this depth needs an empty map
    // either way, and reusing the existing buckets avoids per-pop allocator
    // churn. We don't shrink siblingCounters for the same reason.
    const size_t childDepth = stack.size();
    if (childDepth < siblingCounters.size()) {
      siblingCounters[childDepth].clear();
    }
    const EndedText ended = closeTextRun(stack.back(), false, true);
    const bool block = isBlockTag(stack.back().tag);
    if (stack.back().tag == "pre") preDepth--;
    stack.pop_back();
    if (!stack.empty()) {
      StackNode& parent = stack.back();
      parent.childSeen = true;
      parent.prevSiblingIsBlock = block;
    }
    return ended;
  }

  // R6: a comment, a CDATA section or a processing instruction (`instruction`) begins or ends at this place.
  EndedText breakText(const bool instruction) {
    if (stack.empty()) return {};
    StackNode& parent = stack.back();
    if (!instruction && text.kind != OpenText::Kind::Node) {
      endBlank(parent);
      return {};
    }
    const EndedText ended = closeTextRun(parent, false, false);
    if (instruction) {  // an empty element to crengine, and an inline one
      parent.childSeen = true;
      parent.prevSiblingIsBlock = false;
    }
    return ended;
  }

  // crengine hands a text on when it has read this many characters of it (R8).
  static constexpr uint32_t kTextNodeSource = 8192;

  // The character that the next chunk begins with is a reference in the source, `more` characters longer.
  void onReference(const uint32_t more) { referenceMore = more; }

  // Accounts for one chunk of character data under stack.back(), codepoint by codepoint as crengine stores it (R2), and
  // in one walk. Called for EVERY chunk, whitespace-only ones included. What it finds it tells `mapper`:
  //   onTextNode(blanks)    a text node began: stack.back().textNodeCount is its number, text.stored the codepoints it
  //                         has already (whitespace, or what a cut left it). The `blanks` nodes before it are of
  //                         whitespace only, known to be nodes only now.
  //   onCodepoint(visible)  the next codepoint of that node, number text.stored in it, with `visible` bytes that
  //                         VisibleText counts. totalTextBytes stands before it. Not told of one that only continues a
  //                         run of spaces.
  //   onTextCut()           the node ends at text.storedToBlank. What `text` has after that begins the next one.
  //
  // Codepoints are stepped by their lead byte within [s, s + len), not with utf8NextCodepoint: the SAX buffer flushes
  // every 256 bytes, so a codepoint can straddle two chunks, and utf8NextCodepoint would read past the chunk's end
  // looking for its continuation bytes. A straddling codepoint counts once, in the chunk that holds its lead byte;
  // continuation bytes opening a chunk finish the previous chunk's last codepoint and add only their visible bytes.
  template <typename MapperT>
  void readText(MapperT& mapper, const char* s, const int len) {
    uint32_t source = 1 + std::exchange(referenceMore, 0);
    if (shouldSkipText(len)) return;
    const auto* p = reinterpret_cast<const unsigned char*>(s);
    const unsigned char* end = p + len;
    if (isEntityRef(s, len)) {
      if (const char* const resolved = lookupHtmlEntity(s, static_cast<size_t>(len))) {
        p = reinterpret_cast<const unsigned char*>(resolved);
        end = p + strlen(resolved);
        source = static_cast<uint32_t>(len);
      }
    }
    const bool collapse = preDepth == 0;
    while (p < end) {
      const unsigned char lead = *p++;
      uint32_t visible = VisibleText::isSpace(lead) ? 0 : 1;
      if (lead >= 0x80) {
        for (; p < end && isContinuation(*p); ++p) visible += VisibleText::isSpace(*p) ? 0 : 1;
        if (isContinuation(lead)) {
          totalTextBytes += visible;
          continue;
        }
      }
      if (visible > 0 && text.kind != OpenText::Kind::Node) {
        // Visible text: the run is a node, and a provisional whitespace prefix is part of it.
        mapper.onTextNode(beginTextNode());
      } else if (text.kind == OpenText::Kind::None) {
        text.kind = OpenText::Kind::Blank;
      }
      const bool blank = visible == 0 && (lead == ' ' || lead == '\r' || lead == '\n' || lead == '\t');
      // A '\r' is the other half of the '\n' before it (SaxParser::reportSource): <pre> has one line end there as well.
      const bool stored = collapse ? !blank || !text.endsInSpace : lead != '\r';
      if (stored) {
        if (text.kind == OpenText::Kind::Node) mapper.onCodepoint(visible);
        text.stored++;
      }
      text.endsInSpace = blank;
      totalTextBytes += visible;
      text.source += source;
      if (blank && lead != '\t' && source == 1) {
        text.storedToBlank = text.stored;
        text.sourceToBlank = text.source;
      }
      source = 1;
      if (text.source >= kTextNodeSource) cutText(mapper);
    }
  }

  // A child boundary under `parent`: a child element starts (`nextIsBlock` says which kind), the
  // parent itself ends, or a break (R6). Settles the whitespace-only texts before it the way crengine's DOM does.
  EndedText closeTextRun(StackNode& parent, const bool nextIsBlock, const bool parentEnds) {
    if (text.kind != OpenText::Kind::Node) endBlank(parent);
    const OpenText ended = std::exchange(text, OpenText{});
    if (ended.kind == OpenText::Kind::Node) return {parent.textNodeCount, ended.stored, 0};
    if (ended.blanksBefore == 0 || !keepsBlanks(parent, nextIsBlock, parentEnds)) return {};
    countTextNodes(parent, ended.blanksBefore);
    return {parent.textNodeCount, 0, ended.blanksBefore};
  }

  int bodyIdx() const {
    for (int i = static_cast<int>(stack.size()) - 1; i >= 0; i--) {
      if (stack[i].tag == "body") {
        return i;
      }
    }
    return -1;
  }

  bool insideBody() const { return bodyIdx() >= 0; }

  // Out-parameter form: appends the path into `out` without freeing it first
  // so the caller controls when to reuse vs reset capacity. Use this in hot
  // paths to amortise the underlying allocation.
  void buildCurrentXPath(const int spineIndex, std::string& out, const size_t depth) const {
    out.clear();
    out.append("/body/DocFragment[");
    appendInt(out, spineIndex + 1);
    out.append("]/body");
    const int bi = bodyIdx();
    if (bi < 0) {
      return;
    }
    for (size_t i = static_cast<size_t>(bi + 1); i < depth; i++) {
      out.push_back('/');
      out.append(stack[i].tag);
      out.push_back('[');
      appendInt(out, stack[i].index);
      out.push_back(']');
    }
  }

  std::string currentXPath(const int spineIndex) const { return xpathOfDepth(spineIndex, stack.size()); }

  // The path of the open element that has `depth` elements from the root, itself included.
  std::string xpathOfDepth(const int spineIndex, const size_t depth) const {
    std::string out;
    buildCurrentXPath(spineIndex, out, depth);
    return out;
  }

  // The depth of the formula the cursor is in, 0 outside one.
  size_t formulaDepth() const {
    for (size_t depth = stack.size(); depth > 0; depth--) {
      if (stack[depth - 1].tag == "math") return depth;
    }
    return 0;
  }

  bool shouldSkipText(const int len) const { return skipDepth >= 0 || len <= 0 || !insideBody(); }

 private:
  uint32_t referenceMore = 0;  // see onReference()

  static bool isContinuation(const unsigned char c) { return (c & 0xC0) == 0x80; }

  static void countTextNodes(StackNode& parent, const int nodes) {
    parent.textNodeCount += nodes;
    parent.childSeen = true;
    parent.prevSiblingIsBlock = false;
  }

  // The number of whitespace-only nodes between the last child and this one.
  int beginTextNode() {
    StackNode& parent = stack.back();
    int blanks = std::exchange(text.blanksBefore, 0);
    if (!keepsBlanks(parent, /*nextIsBlock=*/false, /*parentEnds=*/false)) blanks = 0;
    countTextNodes(parent, blanks + 1);
    text.kind = OpenText::Kind::Node;
    return blanks;
  }

  // A break, a cut or a child boundary ends a text that is whitespace so far.
  void endBlank(const StackNode& parent) {
    int blanks = text.blanksBefore;
    // R1 (ldomElementWriter::onText): the first whitespace-only text of a non-pre block is dropped.
    const bool firstOfBlock = !parent.childSeen && isBlockTag(parent.tag) && preDepth == 0;
    if (text.kind == OpenText::Kind::Blank && !firstOfBlock) blanks++;
    text = OpenText{};
    text.blanksBefore = blanks;
  }

  // R3 (removeStandaloneWhitespaceTextChildrenInMixedContent): in mixed content whitespace-only nodes
  // survive only between two inline-ish siblings.
  static bool keepsBlanks(const StackNode& parent, const bool nextIsBlock, const bool parentEnds) {
    const bool mixed = parent.blockChildSeen || nextIsBlock;
    return !mixed || (parent.childSeen && !parent.prevSiblingIsBlock && !nextIsBlock && !parentEnds);
  }

  // R8: the text has as many characters as crengine reads before it hands a text on.
  template <typename MapperT>
  void cutText(MapperT& mapper) {
    if (text.kind == OpenText::Kind::Blank) {
      endBlank(stack.back());
      return;
    }
    OpenText rest;
    if (text.sourceToBlank > 0) {
      rest.source = text.source - text.sourceToBlank;
      rest.stored = text.stored - text.storedToBlank;
    } else {
      // A reference it cuts through is a reference no longer: what is left of it is text as it is written.
      text.storedToBlank = text.stored;
      rest.source = rest.stored = text.source - kTextNodeSource;
    }
    mapper.onTextCut();
    rest.endsInSpace = rest.source > 0 && text.endsInSpace;
    text = rest;
    if (rest.source > 0) mapper.onTextNode(beginTextNode());
  }

  // Appends a non-negative int as decimal digits without allocating a temp
  // std::string (std::to_string would allocate per call).
  static void appendInt(std::string& out, int value) {
    if (value < 0) {
      out.push_back('-');
      value = -value;
    }
    char buf[12];
    int len = 0;
    if (value == 0) {
      buf[len++] = '0';
    } else {
      while (value > 0) {
        buf[len++] = static_cast<char>('0' + (value % 10));
        value /= 10;
      }
    }
    while (len-- > 0) {
      out.push_back(buf[len]);
    }
  }
};

template <typename StateT>
void parserStartCb(void* ud, const char* name, const char**) {
  static_cast<StateT*>(ud)->onStartElement(name);
}

template <typename StateT>
void parserEndCb(void* ud, const char*) {
  static_cast<StateT*>(ud)->onEndElement();
}

template <typename StateT>
void parserCharCb(void* ud, const char* text, const int len) {
  static_cast<StateT*>(ud)->onCharData(text, len);
}

template <typename StateT>
void parserReferenceCb(void* ud, const uint32_t more) {
  static_cast<StateT*>(ud)->onReference(more);
}

template <typename StateT>
void parserBreakCb(void* ud, const bool instruction) {
  static_cast<StateT*>(ud)->onBreak(instruction);
}

template <typename StateT>
void parserDefaultCb(void* ud, const char* text, const int len) {
  if (isEntityRef(text, len)) {
    static_cast<StateT*>(ud)->onCharData(text, len);
  }
}

}  // namespace ChapterXPathIndexerInternal
