#pragma once

#include <cstddef>
#include <cstdint>

// Callback signatures matching the existing XMLCALL static-function pattern.
// atts is a null-terminated flat array of alternating key/value pairs (expat convention).
using SaxStartCb = void (*)(void* userData, const char* name, const char** atts);
using SaxEndCb = void (*)(void* userData, const char* name);
using SaxCharCb = void (*)(void* userData, const char* s, int len);
using SaxDefaultCb = void (*)(void* userData, const char* s, int len);  // entities / default
// See SaxParser::reportSource() for these two.
using SaxReferenceCb = void (*)(void* userData, uint32_t more);
using SaxBreakCb = void (*)(void* userData, bool instruction);

// XML_Char compatibility alias: expat defined XML_Char as char; we keep the
// same typedef here so XPath mapper code that uses XML_Char compiles unchanged.
using XML_Char = char;

class SaxParser {
 public:
  SaxParser() = default;
  ~SaxParser();

  SaxParser(const SaxParser&) = delete;
  SaxParser& operator=(const SaxParser&) = delete;

  // What the parser keeps of a start tag. Full: the attributes but data-*, passed to the start callback.
  // Lean: none; the start callback always gets an empty list (one null pointer), and the ~5 KB
  // attribute table is never allocated. The parse itself is the same: yxml still reads and checks
  // every attribute, and depth, name stack, text buffer and void-tag repair are unchanged. For
  // callers that only follow the element tree and its text (the KOReader XPath mappers).
  enum class Profile : uint8_t { Full, Lean };

  // What an error of the markup does. ReadOn: the parse goes on where a browser would, so that a wrong end tag, an
  // attribute without its quotes, a bare "<" or a missing </head> costs no text (see readPast() and placeElement() in
  // feed()); the document is flagged kMarkupRepaired. In an HTML document (htmlVoidTagRepair) what comes behind the
  // root is read as well. Errors that no reading mends still end it. Stop: the first error ends the parse. For those to
  // whom a document with an error is none at all.
  enum class Errors : uint8_t { ReadOn, Stop };

  // Initialise the parser and register callbacks. Returns false if the underlying
  // engine fails to allocate (same as XML_ParserCreate returning nullptr).
  //
  // htmlVoidTagRepair: enable ONLY for HTML-flavored documents (chapter XHTML,
  // nav docs). It auto-closes bare HTML void tags (<br>, <hr>, <meta>, ...) so
  // strict-XML yxml accepts them — but that same repair breaks documents that
  // legitimately PAIR those names with a real end tag: EPUB3 OPF metadata uses
  // <meta property="...">value</meta>, which the repair turns into an empty
  // element with its value behind it. Strict-XML parsers
  // (OPF/NCX/container/page-map/OPDS) must leave this off.
  //
  // It also reads the markup in either case, as HTML has it: <P CLASS="a">..</p> is reported as p and class, and
  // <!doctype html> is a doctype. Values and text keep their case. The strict documents hold camelCase names
  // (navPoint), which stay as they are.
  bool init(void* userData, SaxStartCb startCb, SaxEndCb endCb, SaxCharCb charCb = nullptr,
            SaxDefaultCb defaultCb = nullptr, bool htmlVoidTagRepair = false, Profile profile = Profile::Full,
            Errors errors = Errors::ReadOn);

  // For a caller that has to know how the text stands in the source (the KOReader XPath mappers: crengine cuts a text
  // by its source characters, and where a comment stands in it). Call after init(); without it the text comes as ever,
  // which does not show these:
  //  - A number reference, and the five names every parser knows, come as their character. `referenceCb` says so before
  //    the text that begins with that character: the source has `more` characters more for it ("&#233;": 5). One that
  //    goes to the default callback is there as it is written.
  //  - The two characters of a "\r\n" are one line end in a text. Here the second follows, as '\r'.
  //  - A comment, a CDATA section or a processing instruction (`instruction`) between two texts. `breakCb` comes where
  //    one begins, and again where one ends that is no instruction, after the text before that place.
  void reportSource(SaxReferenceCb referenceCb, SaxBreakCb breakCb);

  // Bytes of parser state init() allocates for `profile` (Full ~10 KB: attribute table, name
  // stack, buffers; Lean the same without the attribute table).
  static size_t stateBytes(Profile profile = Profile::Full);
  // Storage for the NEXT init() to place its state in instead of the heap -- a bump allocation
  // from a build arena, for a section build that must keep the heap free. Ignored when smaller
  // than stateBytes() of the profile init() is given. Not owned: reset() forgets it and frees
  // nothing; the memory must simply outlive every feed()/finalize() call. Cleared by init(), so it has to be set before
  // each.
  void setExternalState(void* storage, size_t bytes);

  // After init(), for a parser that begins in the middle of a document: another one has read past errors before that
  // place (kMarkupRepaired). Where end tags were left out the two then agree.
  void expectErrors();

  // Feed a chunk of bytes. Returns false on parse error; errorLine()/errorString()
  // are valid after a false return.
  bool feed(const uint8_t* buf, size_t len);

  // Signal end-of-input. Returns false on truncated document or parse error.
  // Returns true when parsing was stopped early via stop().
  bool finalize();

  // Abort parsing early (no further callbacks will fire after the current callback returns).
  void stop();

  // Running byte offset of the parse cursor — replacement for XML_GetCurrentByteIndex.
  // Valid inside any callback fired from feed(). Not exact to the byte: a repaired <br> adds one, a <meta>'s end tag
  // that is left out takes its own, and a start tag is reported up to four too far on where its text begins with a bare
  // "&", for which "&amp;" is read.
  uint32_t byteOffset() const;

  // Inside the start callback: where the reported element's '<' stands in the bytes given to feed(), counted from the
  // first one. Unlike byteOffset() it does not drift from the source (a repaired void tag adds a byte to what yxml
  // counts), so the tag can be read again from there (PagePreviewFinder).
  uint32_t elementStart() const;

  // Delivers the text gathered so far now, rather than at the next tag or a full buffer: what the bytes fed hold is
  // then known. Not from inside a callback. An entity cut off by the end of the last feed() is still to come.
  void flushText();

  // Diagnostic: bitmask of fixed-capacity limits that were hit (and therefore
  // silently truncated) during parsing, plus other silent repairs the parser
  // made to keep going. The yxml backend uses fixed buffers sized from
  // measured real-world maxima; if a document exceeds them the parser
  // degrades gracefully (drops the excess) rather than overflowing, but the
  // result is lossy. Callers with logging should surface a non-zero value so
  // field cases that exceed the bounds are diagnosable. Always 0 for expat.
  enum TruncationFlag : uint32_t {
    kTruncElemName = 1u << 0,        // element name longer than kElemNameLen
    kTruncAttrName = 1u << 1,        // attribute name longer than kElemNameLen
    kTruncAttrValue = 1u << 2,       // attribute value longer than kAttrValueShare (an address: kAttrValueMax), or than
                                     // its tag's pool had room for
    kTruncMaxAttrs = 1u << 3,        // more than kMaxAttrs attributes on one element, data-* not counted
    kTruncMaxDepth = 1u << 4,        // nesting deeper than kMaxDepth: the excess elements are not
                                     // reported (start or end); their text flows to the deepest
                                     // reported ancestor -- the tree is flattened, never shifted
    kVoidTagRepaired = 1u << 5,      // HTML-style unclosed void tag (<br>, <hr>, ...) auto-closed
    kTrailingDataIgnored = 1u << 6,  // bytes after the root element's end tag that are no elements. An XML document's
                                     // parse stopped there
    kMarkupRepaired = 1u << 7,       // the markup has an error, which was read past
    kTextLost = 1u << 8,             // some of the text was in such an error and is in no callback: behind a missing
                                     // quote more than could be kept, in a tag without its '>', or before the root
    kRepairNeedsStart = 1u << 9,     // and who reads the source from its middle cannot do the same: an element is where
                                     // the source has none, text comes late, or a start tag has the error
  };
  uint32_t truncationFlags() const;

  // Error details — populated on feed()/finalize() returning false.
  int errorLine() const { return errorLine_; }
  const char* errorString() const { return errorString_ ? errorString_ : ""; }

  bool isActive() const { return impl_ != nullptr; }
  // True after stop() has been called — distinguishes intentional early exit from errors.
  bool isStopped() const { return stopped_; }

 private:
  void reset();  // releases impl_ and zeros all state; safe to call any number of times

  void* impl_ = nullptr;
  bool implExternal_ = false;  // impl_ lives in caller storage: never delete it
  void* externalState_ = nullptr;
  size_t externalBytes_ = 0;
  bool stopped_ = false;
  int errorLine_ = 0;
  const char* errorString_ = nullptr;
};
