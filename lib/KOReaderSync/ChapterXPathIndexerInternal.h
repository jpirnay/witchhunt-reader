#pragma once

#include <BuildArena.h>
#include <Epub.h>
#include <SaxParser/SaxParser.h>

#include <memory>
#include <optional>
#include <string>

namespace ChapterXPathIndexerInternal {

std::string toLowerStr(std::string value);

bool isSkippableTag(const std::string& tag);
// Block-level tags, as crengine renders them (CSS display above inline). One list for all three
// uses: R1's parent, R3's siblings, and which text gets a text point.
bool isBlockTag(const std::string& tag);
// False for the elements crengine keeps no text in (table, thead, tbody, tfoot, tr: allow_text=false
// in fb2def.h; lvtinydom.cpp moves stray text out before the table). A text point under one of
// them is a null XPointer (R4), so the push names the element instead.
bool allowsTextChildren(const std::string& tag);

size_t countVisibleBytes(const char* text, int len);

std::string normalizeXPath(const std::string& input);
std::string removeIndices(const std::string& xpath);
// Out-parameter forms reuse the caller's string capacity instead of returning
// a new allocation per call. Use these in hot per-element loops where the same
// scratch string is repopulated thousands of times.
void normalizeXPath(const std::string& input, std::string& out);
void removeIndices(const std::string& xpath, std::string& out);
int pathDepth(const std::string& xpath);
bool isAncestorPath(const std::string& prefix, const std::string& path);

// Inflate the spine item straight into `saxParser`. True when the parse completed or the parser
// stopped itself; false on a missing item or a parse error. `scratch`: see PassScratch.
bool streamSpine(const std::shared_ptr<Epub>& epub, int spineIndex, SaxParser& saxParser,
                 BuildArena* scratch = nullptr);

// One pass's working memory in a lent region (the secondary framebuffer, for a caller that must keep the heap free):
// the parser's state, placed as BookSearch places it, and the read buffer and inflate ring that
// Epub::readItemContentsToStream takes from the region when it has room. All of it is given back when the pass ends,
// so a second pass finds the region as the first did. Without a region, or with too little room, the heap as before.
// Declare it before the parser, so the parser is gone before its state is given back.
class PassScratch {
 public:
  explicit PassScratch(BuildArena* scratch) : arena_(scratch != nullptr && scratch->valid() ? scratch : nullptr) {
    if (arena_) block_ = arena_->reserveBlock();
  }
  ~PassScratch() {
    if (arena_) arena_->release(block_);
  }
  PassScratch(const PassScratch&) = delete;
  PassScratch& operator=(const PassScratch&) = delete;

  // Call before parser.init().
  void placeState(SaxParser& parser) const {
    if (!arena_) return;
    const size_t bytes = SaxParser::stateBytes(SaxParser::Profile::Lean);
    if (void* const storage = arena_->alloc(bytes)) parser.setExternalState(storage, bytes);
  }
  BuildArena* arena() const { return arena_; }

 private:
  BuildArena* arena_;
  BuildArena::Block block_;
};
bool isEntityRef(const char* text, int len);
// Visible text bytes in the spine item; nullopt when it could not be read or parsed (distinct from
// a chapter with no text, which is 0), so callers can avoid caching a transient failure.
std::optional<size_t> countTotalTextBytes(const std::shared_ptr<Epub>& epub, int spineIndex);

}  // namespace ChapterXPathIndexerInternal
