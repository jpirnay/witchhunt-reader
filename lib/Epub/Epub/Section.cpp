#include "Section.h"

#include <BufferedFileIO.h>
#include <FileReplace.h>
#include <FsHelpers.h>
#include <HalStorage.h>
#include <HeapFit.h>
#include <Logging.h>
#include <Memory.h>
#include <Serialization.h>
#include <ZipFile.h>
#include <esp_heap_caps.h>
#include <esp_system.h>
#ifdef BENCH_EXTRACT_PROFILE
#include <esp_timer.h>
#endif

// The build's scratch buffers are carved from a preallocated BuildArena
// (docs/memory-allocation-strategy.md §4, class C), device-validated 2026-07-18
// (X3: highWater=9216/10240, failedAlloc=0, build time neutral). The former
// per-site new/realloc path has been removed.
#include <BuildArena.h>
#include <GfxRenderer.h>
#include <GlyphProvider.h>
#include <InflateReader.h>
#include <TextShaping.h>

#include <algorithm>
#include <cstring>
#include <span>
#include <utility>

#include "AnchorRecords.h"
#include "BidiLine.h"
#include "Epub/css/CssParser.h"
#include "FootnotePreviews.h"
#include "HashUtils.h"
#include "HeadingCarry.h"
#include "Page.h"
#include "PagePreview.h"
#include "ShapingHeapCheck.h"
#include "TextBook.h"
#include "TypographyProfile.h"
#include "blocks/ImageBlock.h"  // image_scratch: pass-wide decode arena
#include "hyphenation/Hyphenator.h"
#include "parsers/ChapterHtmlSlimParser.h"

namespace {
constexpr uint8_t SECTION_FILE_VERSION = 170;  // v170: a line of scaled words is broken for the gaps it is drawn with;
                                               // every word space of a justified line stretches; no line ends between a
                                               // dash and the quotation mark that closes its word; table
                                               // text set as paragraphs is hyphenated and keeps its lines together;
                                               // beside a float a word is cut for its own row, and no line
                                               // is set where it does not fit;
                                               // a build in an arena gives a line of small words the room it takes;
                                               // a paragraph that ends where it is split leaves no widow;
                                               // a word with soft hyphens divides at one of them;
                                               // a break at an apostrophe shows a hyphen in Ukrainian and
                                               // Belarusian, and French has none;
                                               // Catalan words with a geminate l (l·l) are hyphenated;
                                               // a CJK line with Hebrew or Arabic in it, longer than its measure,
                                               // keeps its word spaces;
                                               // v169: a vertical page's last column needs no gap after it, and what
                                               // the columns leave is half on each side (Page::verticalBlockExtent);
                                               // v168: a first line's indent gives way before its first word is cut;
                                               // a heading cell is bold, a table's columns are measured in the styles
                                               // of its rows and cells; a line that goes over to the next page is not
                                               // beside the picture; a box the book floats has its frame;
                                               // v167: white space between a table's tags is no line of the page, and
                                               // text between two rows stands between them;
                                               // v166: an id is on the page of the text or the picture behind it, and
                                               // a linked picture has its link on its own page; the word before a
                                               // picture's name keeps its own line;
                                               // v165: each page of a table lists the links of its rows;
                                               // a cell has the lines the book gives it (<br>, blocks, a <pre>);
                                               // v164: text after a closed block, without a tag of its
                                               // own, is a paragraph of the element around it;
                                               // v163: a printed page's number and id are on the page of what follows
                                               // its mark;
                                               // v162: a tag keeps its attributes when a value holds an entity, and a
                                               // chapter does not end at an '&' or a number it could not read;
                                               // v161: a table cell keeps up to MAX_CELL_IMAGES pictures (a count
                                               // where the bool was) and a paragraph all its floats, each
                                               // below the one before; a table and a rule start below a
                                               // float; <q> has its marks; a table's cells take Bionic
                                               // Reading; a block is split by its bytes too; a chapter
                                               // keeps 32,767 ids; a table's cell in a Chinese or Japanese
                                               // book has all of its column's width; a chapter's place behind an
                                               // ornament, before text outside any paragraph, or inside a word starts
                                               // its page where it stands; a page says whether the book
                                               // ended the one before it (Page::startsAtBreak);
                                               // a space that leaves no room for what stands below it gives way;
                                               // text after a picture keeps the paragraph's indent and alignment;
                                               // the space above and below a table, a rule and a picture is the
                                               // book's, and collapses with the one beside it;
                                               // a picture's own margins count; Extra Paragraph Spacing is
                                               // below a table and a picture too; a table's column has room
                                               // for the gap between a Chinese character and a digit;
                                               // v160: a stylesheet's `float: none` and `line-height: normal` take a
                                               // lower rule's value off;
                                               // v159: a book tagged "zho" is laid out as one tagged "zh" (every
                                               // three-letter code), and by the first dc:language
                                               // that names one; <a name> is in the anchor map; a
                                               // chapter whose place is inside its heading starts
                                               // its page with the heading; an id before a picture
                                               // names the picture's page;
                                               // v158: a chapter that ends at an error of its markup keeps its last
                                               // page up to the error, a table's rows included, and a heading file
                                               // with such an error is not laid out with the next file;
                                               // v156: a table's rows have room for larger words and, under a tight
                                               // spacing, for the letters of their last line;
                                               // v154: a table's column has room for a word the book's CSS sets bold;
                                               // v153: a table's lines stand as far apart as its rows were made for;
                                               // v152: a table row inside a cell ends the cell and its row;
                                               // v151: a table's column has room for a bold word;
                                               // v150: a table cell stands where the book aligns it;
                                               // v149: a chapter's tags and attributes are read in either case;
                                               // v148: text-align is inherited, and a paragraph below a rule or a
                                               // table takes no alignment, size or indent from the block before;
                                               // a table's caption is centered;
                                               // v147: a table's columns are as wide as their text needs, and
                                               // its fragment carries their widths; a heading has the weight and
                                               // the alignment the book gives it, and a weight above 500 is bold;
                                               // v146: the book's styles for inline tags apply (<em>, <b>, ...);
                                               // words joined by no-break spaces break at the line's edge when
                                               // wider than it; loose accents are composed, variation selectors
                                               // dropped; an ordered list counts in letters or roman numerals
                                               // where the book says so. 145 was never on master;
                                               // v144: the header records codeStyle; Frame annotations
                                               // v143: a grid cell's first line takes no indent, and a word
                                               // that no regular break fits is cut at the line's edge;
                                               // one wider than its line stays split at a page's foot
                                               // v142: a vertical Chinese line keeps its ColumnMarks (Mainland in
                                               // the word count's bit 14), its ：；！？ a full em; a bare zh
                                               // book's columns are set as Traditional Chinese
                                               // v141: Book's Style indents a Chinese paragraph by two ems where the
                                               // book sets no indent, and none that opens with U+3000; an indent
                                               // on the CJK grid is as many characters as it has ems
                                               // v140: in a vertical section the ornaments at a paragraph's head and
                                               // foot give way when that keeps it to one column (#1158)
                                               // v139: in a vertical section a wide, flat image stands in its column
                                               // at its own size (a heading's ornaments, #1158), and a small one alone
                                               // in its paragraph is not shrunk to the em
                                               // v138: the line after a <br> takes no extra paragraph spacing;
                                               // a <blockquote> with no margin of its own is inset; text-transform
                                               // v137: Bionic Reading splits Greek words, and a Greek
                                               // word breaks at its soft hyphens; the ano teleia, the Greek
                                               // question mark and the koronis end a word for hyphenation
                                               // v136: an <hr> that draws nothing keeps the room its height,
                                               // padding and margins give it: a blank scene break (#1081)
                                               // v135: vw, vh, vmin and vmax are shares of the viewport, not
                                               // pixels: a `height: 100vh` cover fills the page
                                               // v134: a word hyphenation or Bionic Reading splits counts once:
                                               // a footnote link or an inline id after one was put on a page
                                               // before its own (#1006)
                                               // v133: an inline id between blocks names the next block's first
                                               // line; a nested or degraded table's cell is laid out in parts and a
                                               // paragraph per block in it; a list marker in a cell is the cell's
                                               // v132: in a table, a TOC anchor breaks the page only before the
                                               // first packed row, and an <hr> draws no rule: both acted on the
                                               // page under the packed rows (an arena build corrupted or cut them)
                                               // v131: the header's line compression is TextScale (2^-20ths in a
                                               // u32), not float; CSS lengths resolve in fixed point
                                               // v130: a line's font-size multiplier and its word fonts' scales
                                               // are TextScale (2^-20ths in a u32), not float
                                               // v129: an id on an inline element names the page of its own line
                                               // (not its block's first, nor the next block's)
                                               // v128: a chapter's CSS lookups use only the stylesheets it
                                               // links and what those import (matcha-reader #453)
                                               // v127: a <br> adds a blank line only on an empty line: none after
                                               // a word or a picture (a contents entry's trailing <br>), one each
                                               // in a run of them, none from a table cell's
                                               // v126: the text of a table inside a table is laid out, a paragraph
                                               // per inner cell; it was dropped
                                               // v125: with extra paragraph spacing on, an empty box right after a
                                               // laid-out block (a rule drawn as a border) keeps its frame: it took
                                               // the spacing above it off its height, and was drawn short or not
                                               // at all
                                               // v124: headings (h1-h6 and the blocks inside them) are not
                                               // hyphenated
                                               // v123: CSS white-space: pre, pre-wrap and break-spaces keep runs of
                                               // spaces (a token each) and line feeds, pre-line keeps line feeds;
                                               // a kept line feed starts the next line, not a block: the block's top
                                               // spacing and first-line indent are not repeated per line
                                               // v123 also: CSS initial-letter drop caps (span or ::first-letter)
                                               // v123 also: CSS borders and background shades draw boxes (PageBox)
                                               // v123 also: small images set in a text line (PageImage inline, link)
                                               // v122: a <pre>'s lines take no first-line indent but the book's
                                               // own; Book's Style gave each one em with extra spacing off
                                               // v121: the font-size keywords take the CSS Fonts 4 scale (small 8/9,
                                               // x-large 3/2, xx-large 2, xxx-large 3, smaller 1/1.2)
                                               // v120: a character the parser's 256-byte text chunks cut is read
                                               // whole: a joiner after a word's first Arabic or Myanmar letter is
                                               // kept, such a letter takes no drop cap, a cut no-break space is one,
                                               // and a cut CJK character counts toward its run's flush; a chillu's
                                               // joiner ending a word at the word buffer's limit is kept
                                               // v119: an Arabic number sign (the end of ayah) is shaped with the
                                               // digits after it, drawn around them
                                               // v118: class and id selectors match case-sensitively; a chapter laid
                                               // out with folded matching kept the wrong rule
                                               // v117 (Myanmar PR 3): a line with Myanmar text may end between
                                               // syllables inside a phrase, unhyphenated, at any hyphenation setting
                                               // v116 (Myanmar PR 2): Myanmar is shaped, and a Myanmar phrase
                                               // wider than the line is cut between syllables, unhyphenated
                                               // v115 (PR 4b): Arabic is shaped, and Indic words in bidi
                                               // paragraphs: glyph forms on bidi lines, run-cut pieces in the
                                               // line pass
                                               // v114: an <hr> the book's CSS leaves nothing to draw of is not drawn
                                               // v113: a book's centre and end-side text-align beat the setting
                                               // v112: Indic lines are shaped: a word's glyph form (the bidi
                                               // region's bit 2) and run-cut pieces; status bit 6 marks a run laid
                                               // out unshaped
                                               // v111: a book tagged cn takes the Chinese profile, zh-CHT its
                                               // traditional punctuation: pages laid out by the old rules go
                                               // v110: HTML's other block elements; a line may end after a dash
                                               // v109: a no-break space with no word glued to it takes no share of a
                                               // justified line, and a TTF without U+FFFD gives a missing character
                                               // its .notdef's advance: word positions change
                                               // v108: right-to-left lines: a word's display form and the line's
                                               // logical order (the TextBlock bidi region, flagged by the word
                                               // count's top bit)
                                               // v107: a vertical line's Combine annotation record (tate-chu-yoko),
                                               // which reserves no band
                                               // v106: a vertical line's flags bit 3 says its marks are
                                               // centred (Traditional Chinese); placed marks shift ink
                                               // v105: a vertical section keeps no widows or orphans, and an
                                               // image-only vertical page is centred across its block extent
                                               // v104: a section may be set vertical-rl: the header keeps the
                                               // vertical-text request and a status bit the outcome; a page
                                               // keeps its block extent (after its element count), a line
                                               // its column bit; an image a flags byte (bit 0 turned)
                                               // v103: a quarter em between Han or kana and Latin in zh/ja
                                               // books; lines push CJK punctuation in before breaking
                                               // earlier
                                               // v102: CSS text-emphasis marks (傍点) are drawn above each
                                               // character of their span
                                               // v101: margins, paddings and image sizes along the
                                               // CSS writing mode, text-align start/end along the
                                               // direction
                                               // v100: the optimal line breaker indents only a
                                               // paragraph's first line
                                               // v99: ruby (furigana) is laid out above its base: a line with
                                               // ruby keeps its groups (TextBlock annotations) and is taller
                                               // by half an ascender; <rp> is not laid out.
                                               // v98: synthetic italic slants an outline family
                                               // without an italic file; an italic drop cap's
                                               // width and a narrowed CJK mark's place come from
                                               // the ink box, an accent font's too
                                               // v97: bold in an outline family without a bold
                                               // file is synthetic, wider than the regular
                                               // v96: CJK punctuation is narrowed by the book's
                                               // table, a mark is a token of its own, CJK lines
                                               // justify flush, zh/ja text sits on a whole-em grid
                                               // v95: a paragraph whose size undoes the book's
                                               // root size is body text (Calibre: body 1.125em,
                                               // p 0.88889em); v94 laid it out at 0.889
                                               // v94: a word in another of the book's families
                                               // than its block's is laid out in that family's
                                               // face (a line's word fonts, TextBlock::WordFont);
                                               // v93 lines hold it in the block's font
                                               // v93: 20 pt is the 18 pt faces scaled, so the
                                               // 20-26 pt font IDs changed; a v92 heading still
                                               // names the old ones and would draw nothing
                                               // v92: CJK text breaks between characters, with kinsoku
                                               // v91: rem/px/pt font sizes are relative to the
                                               // body (v90 compounded nested ones), and CSS
                                               // specificity, compound, descendant/child
                                               // selectors and `inherit` apply
                                               // v90: small caps shrink ł ń ž ÿ, Greek and
                                               // Cyrillic, and no longer Ł Ń Ž, and set fi/fl
                                               // as two letters; v89 pages measured such words
                                               // the old way
                                               // v89: widow/orphan control, and a heading
                                               // keeps room for two lines below it, so pages
                                               // end earlier than in v88
                                               // v88: page-break-after breaks, and a
                                               // page-break-before keeps the paragraph before
                                               // it on the old page
                                               // v87: a block's bold/italic reaches the blocks
                                               // nested inside it; v86 pages set them upright
                                               // v86: a <span id> is in the anchor map
                                               // v85: an <img> whose href has no extension is
                                               // laid out as the image its bytes are; v84 pages
                                               // hold its alt text
                                               // v84: text declared at font-size 2px or less (a
                                               // watermark span) is dropped; v83 pages show it
                                               // v83: a TTF family kerns and draws fi/fl ligatures
                                               // v82: a TTF family draws every size with a face of its own
                                               // v81: a paragraph over 96 words gets its top margin and padding
                                               // v79: a <span> styled display:block is a block,
                                               // and every block in a heading keeps its centring
                                               // and size (#388); v78 pages run them together
                                               // v78: a span indent (poem line shape) gives way
                                               // before its line wraps; v77 pages of such poems
                                               // carry the wrapped lines
                                               // v77: the status byte records a heap-degraded
                                               // image build (kStatusImageHeaderDegraded); a v76
                                               // cache may be image-less without saying so
                                               // v76: a percentage wrapper (<div
                                               // style="width:60%">) no longer shrinks a block
                                               // image below min(native, column), so image
                                               // sizes baked into v75 pages are stale
                                               // v75: the reader ladder gained rungs above
                                               // 18 pt (20/22/24/26), so a heading snaps to a
                                               // different face and residual than it did under
                                               // v74 and breaks across lines differently. The
                                               // ladder is derived from the body fontId and so is
                                               // deliberately absent from the property hash; the
                                               // hash therefore still MATCHES, and this version
                                               // is the only thing that rejects a v74 cache
                                               // v74: the HTML `hidden` attribute now
                                               // suppresses an element, so a v73 cache still
                                               // holds the laid-out text it should have hidden
                                               // v73: an internal link honours CSS
                                               // vertical-align, so footnote references marked
                                               // `a { vertical-align: super }` are raised and
                                               // shrunk. Word size/position are baked into layout
                                               // v72: `!important` is now stripped from every
                                               // CSS declaration value, so margins, text-align and
                                               // text-indent that carry the marker take effect. Those
                                               // feed layout, so a v71 cache holds the old geometry
                                               // v71: the packed word style byte now carries a
                                               // per-word "continues the previous word" bit, so the
                                               // dictionary overlay can select a bionic-split or
                                               // hyphenated word as one word. A v70 cache reads the
                                               // bit as clear everywhere, i.e. keeps the old split
                                               // selection, so it has to be rebuilt
                                               // v70: a wrapper's horizontal inset reaches every
                                               // child block, and insets/hanging indents are clamped to
                                               // the panel. Layout bakes insets into word xpos (see v61),
                                               // so a v69 cache keeps the off-panel lines this fixes
                                               // v69: table cells carry a colSpan
                                               // v68: near-body font-size snapping now also covers block-level
                                               // CSS (p.body { font-size: 1.1em }), not just inline wrappers
                                               // v67: img boxes honour `auto` and keep the source aspect ratio
                                               // v64: main-text font-size normalization
                                               // v63: drop-cap float zones + ink-metric cap placement
                                               // (62 was consumed by an earlier iteration of this feature)
                                               // v61: TextBlock no longer serializes the block-spacing
                                               // fields (margins/padding/indent + their defined flags);
                                               // layout bakes them into word xpos/line y and nothing read
                                               // them back — 19 bytes/line saved
                                               // v60: TextBlock word data serialized as one flat arena
                                               // (offset table + NUL-terminated text blob) instead of
                                               // length-prefixed strings and per-field arrays
                                               // v59: FontSizeLadder residual dead zone (±3% renders native) changes
                                               // near-rung block metrics from v58
                                               // (v58: block sizes snap to the FontSizeLadder, uniform spans fold;
                                               //  v57: sup/sub scaling moved into the per-word size channel)

namespace header {
constexpr uint32_t kVersion = 0;
constexpr uint32_t kFontId = kVersion + sizeof(uint8_t);
constexpr uint32_t kLineCompression = kFontId + sizeof(int);
constexpr uint32_t kExtraParagraphSpacing = kLineCompression + sizeof(uint32_t);
constexpr uint32_t kParagraphAlignment = kExtraParagraphSpacing + sizeof(bool);
constexpr uint32_t kViewportWidth = kParagraphAlignment + sizeof(uint8_t);
constexpr uint32_t kViewportHeight = kViewportWidth + sizeof(uint16_t);
constexpr uint32_t kHyphenationEnabled = kViewportHeight + sizeof(uint16_t);
constexpr uint32_t kEmbeddedStyle = kHyphenationEnabled + sizeof(bool);
constexpr uint32_t kBionicReadingEnabled = kEmbeddedStyle + sizeof(bool);
constexpr uint32_t kImageRendering = kBionicReadingEnabled + sizeof(bool);
constexpr uint32_t kVerticalText = kImageRendering + sizeof(uint8_t);
constexpr uint32_t kCodeStyle = kVerticalText + sizeof(uint8_t);
constexpr uint32_t kParseComplete = kCodeStyle + sizeof(bool);
constexpr uint32_t kPageCount = kParseComplete + sizeof(bool);
constexpr uint32_t kPageLut = kPageCount + sizeof(uint16_t);
constexpr uint32_t kAnchorMap = kPageLut + sizeof(uint32_t);
constexpr uint32_t kPageBreakMap = kAnchorMap + sizeof(uint32_t);
constexpr uint32_t kParagraphLut = kPageBreakMap + sizeof(uint32_t);
constexpr uint32_t kSize = kParagraphLut + sizeof(uint32_t);
}  // namespace header

// The byte at header::kParseComplete. It was a bool, so files written before the flags existed
// read as "complete / not degraded" or "truncated" exactly as before -- no version bump.
//   kStatusImageHeaderDegraded: an image was laid out as alt text because the heap could not
//   size it right then, or dropped because the heap could not hold its page element (see
//   Section::isImageHeaderDegraded). Persisted so a later open -- with the fresh heap the build
//   lacked -- can rebuild the chapter instead of caching it image-less for good.
//   kStatusTableRowDegraded / kStatusCssDegraded: a table row was written as paragraphs, or
//   the CSS resolver skipped lookups, because of the heap at build time (memory audit 2026-09,
//   F3: "four refusals bake a degraded result into a cache with nothing to trigger a rebuild").
//   Same policy as the image bit: the reader rebuilds once per spine per session on entry.
//   In a file laid out without the book's style, kStatusCssDegraded says that a build with it was tried, and got no
//   memory (BuildState::styleLeftOut) or did not come to its end (Section::noteStyleTry). Without the bit it is the
//   file of a reader who had the style switched off.
constexpr uint8_t kStatusParseComplete = 1 << 0;
constexpr uint8_t kStatusImageHeaderDegraded = 1 << 1;
constexpr uint8_t kStatusTableRowDegraded = 1 << 2;
constexpr uint8_t kStatusCssDegraded = 1 << 3;
//   kStatusSimplified: a fixed-capacity limit changed the output (footnotes per page, anchors per
//   chapter, page elements, nesting depth, ...; see ChapterHtmlSlimParser::CapOverflow). Not a
//   heap condition: deterministic, so nothing rebuilds on it (audit R4).
constexpr uint8_t kStatusSimplified = 1 << 4;
//   kStatusVertical: the build set the section vertical-rl (ChapterHtmlSlimParser decides at <body>, from the request
//   in the header, the book's CSS and its page progression). The request alone does not say: under Automatic it
//   depends on the chapter.
constexpr uint8_t kStatusVertical = 1 << 5;
//   kStatusShapingDegraded: a shaped-script run was laid out as code points (no memory for it, or the font could not
//   shape it), or as IndicReorder's form because its font's face was refused its memory, or, for want of
//   memory, a word of any script was not split at a line's end (ParsedText::hyphenateWordAtIndex) or words were left
//   without Bionic Reading's bold starts (applyBionicReadingTransform), or note texts were left out that memory or the
//   card did not give (footnotePreviewsUnresolved_; all eight bits are taken, and the answer is the same); the reader
//   rebuilds once per spine per session, as for the table-row bit. Also set for a file one of whose pages did not load
//   (Section::noteUnreadablePage).
constexpr uint8_t kStatusShapingDegraded = 1 << 6;
//   kStatusCutForHeap: not complete, because the heap ran out during the parse, the chapter's text could not be read
//   to its end, or the build stopped for another reason that the next one need not meet (Section::isCutForHeap). The
//   reader builds the chapter once more, beside this file, and sets kStatusParseComplete here as well before it does:
//   both bits are a cut chapter that has been tried again (noteCutTry). A file cut for another reason has
//   neither.
constexpr uint8_t kStatusCutForHeap = 1 << 7;

// What a build is called while there is a file under its name, until it takes its place (Section::keepBuild). Not a
// variant's name; one that a power cut left goes at the chapter's next build (evictOldVariants).
constexpr char kRebuildSuffix[] = ".new";

bool endsWith(const char* text, const size_t len, const char* suffix) {
  const size_t n = strlen(suffix);
  return len >= n && strcmp(text + len - n, suffix) == 0;
}

// On-disk paragraph LUT entry: u32 visibleTextOffset + u16 paragraphIndex + u16 listItemIndex.
// visibleTextOffset is the number of visible bytes (VisibleText.h) of the chapter's source text
// before the page's first element: KOReader sync pushes it and resolves pulled positions to a
// page with it. paragraphIndex and listItemIndex let <p>- and <li>-anchored XPaths snap to a
// page when a resolver had no offset.
constexpr uint32_t PARAGRAPH_LUT_ENTRY_SIZE = sizeof(uint32_t) + sizeof(uint16_t) + sizeof(uint16_t);
inline uint32_t paragraphLutEntryOffset(uint32_t lutStart, uint16_t page) {
  return lutStart + page * PARAGRAPH_LUT_ENTRY_SIZE;
}

// The number at a place of a section file. False where the card refuses it or the file ends before: whoever asks for a
// place in the chapter then has none, not one made of what stood before it.
template <typename T>
bool readAt(FsFile& f, const uint32_t place, T& value) {
  return f.seek(place) && f.read(&value, sizeof(value)) == static_cast<int>(sizeof(value));
}

// A layout on the card, by what its file says: how much of the chapter it is.
struct KeptLayout {
  uint16_t pages = 0;
  uint8_t status = 0;
  uint32_t reach = 0;   // the visible text before its last page; of a whole one it is not asked for
  bool unread = false;  // there is a file, and the card does not give what it says
  // Note texts were left out. Known of a layout just built only: a file has one bit for this and for words left
  // unshaped (kStatusShapingDegraded).
  bool withoutNotes = false;

  // Both bits are a chapter cut short that has been tried again (noteCutTry).
  bool whole() const { return (status & (kStatusParseComplete | kStatusCutForHeap)) == kStatusParseComplete; }
  // What memory was short for, as bits. In a layout without the book's style kStatusCssDegraded is no loss: it only
  // says whether the style was tried.
  uint8_t losses(const bool withStyle) const {
    constexpr uint8_t kLosses = kStatusImageHeaderDegraded | kStatusTableRowDegraded | kStatusShapingDegraded;
    return status & (withStyle ? kLosses | kStatusCssDegraded : kLosses);
  }
  // Whether this one, just built, is no worse a chapter than `there`. Only one that nothing is better than takes the
  // place of an unread one. Of two that are cut short, the text tells which got further: with the book's style and
  // without it a page holds more or less of it. One the heap cut at the same place is worse: it would ask for the build
  // again that `there` may have had (kStatusCutForHeap). One without its notes replaces no whole one: that may have
  // them, whatever its bits say.
  bool mayReplace(const KeptLayout& there, const bool withStyle) const {
    if (there.unread) return whole() && losses(withStyle) == 0;
    if (there.whole()) return whole() && !withoutNotes && (losses(withStyle) & ~there.losses(withStyle)) == 0;
    if (whole()) return true;
    if (reach != there.reach) return reach > there.reach;
    return pages > there.pages || (pages == there.pages && (status & kStatusCutForHeap) == 0);
  }
};

enum class PageTable : uint8_t { Right, Wrong, Refused };

// The table behind the pages, `pages` offsets from `table` on, handed to `take` one by one. Wrong: it is not one, as
// where a file ends too early. Refused: the card did not give it. The load and the builds both judge a file by it, as
// where a chain of clusters is broken the header can still be read, and a file only one of them takes for good leaves
// the reader without pages.
template <typename Take>
PageTable readPageTable(FsFile& in, const uint32_t table, const uint16_t pages, const Take& take) {
  if (!in.seek(table)) return table < in.size() ? PageTable::Refused : PageTable::Wrong;
  uint32_t offsets[32];
  for (uint16_t done = 0; done < pages;) {
    const uint16_t count = std::min<uint16_t>(pages - done, std::size(offsets));
    const int bytes = static_cast<int>(count * sizeof(offsets[0]));
    const int got = in.read(offsets, bytes);
    if (got < 0) return PageTable::Refused;
    if (got < bytes) return PageTable::Wrong;
    for (uint16_t i = 0; i < count; ++i) {
      if (offsets[i] < header::kSize || offsets[i] >= table) return PageTable::Wrong;
      take(offsets[i]);
    }
    done += count;
  }
  return PageTable::Right;
}

// The layout at `path`; none where there is no file, one of another format or cut off itself, or one without a page.
std::optional<KeptLayout> keptLayoutAt(const std::string& path) {
  KeptLayout unread;
  unread.unread = true;
  FsFile in;
  if (!Storage.openFileForRead("SCT", path, in)) {
    if (Storage.lookUp(path.c_str()) == HalStorage::Found::No) return std::nullopt;
    return unread;
  }
  const uint32_t size = in.size();
  if (size < header::kSize) return std::nullopt;
  const auto get = [&in](const uint32_t at, auto& value) {
    return in.seek(at) && in.read(&value, sizeof(value)) == static_cast<int>(sizeof(value));
  };
  uint8_t version = 0;
  if (!get(header::kVersion, version)) return unread;
  if (version != SECTION_FILE_VERSION) return std::nullopt;
  KeptLayout kept;
  if (!get(header::kParseComplete, kept.status) || !get(header::kPageCount, kept.pages)) return unread;
  if (kept.pages == 0) return std::nullopt;
  uint32_t table = 0;
  if (!get(header::kPageLut, table)) return unread;
  switch (readPageTable(in, table, kept.pages, [](uint32_t) {})) {
    case PageTable::Refused:
      return unread;
    case PageTable::Wrong:
      return std::nullopt;
    case PageTable::Right:
      break;
  }
  if (kept.whole()) return kept;
  if (!get(header::kParagraphLut, table)) return unread;
  const uint32_t last = paragraphLutEntryOffset(table + sizeof(uint16_t), kept.pages - 1);
  if (table != 0 && last < size && size - last >= PARAGRAPH_LUT_ENTRY_SIZE && !get(last, kept.reach)) return unread;
  return kept;
}
}  // namespace

#include <HalSystem.h>  // feedWatchdog()

#include <algorithm>

namespace {
constexpr uint32_t FNV_PRIME = 0x01000193;         // 16777619
constexpr uint32_t FNV_OFFSET_BASIS = 0x811C9DC5;  // 2166136261

// Free-heap pre-filter for a HEAP-BACKED build with embedded CSS (an arena-backed build takes
// its ruleset from the lent region and is exempt -- see heapAllowsEmbeddedStyle). It is not the
// safety mechanism: that is the contig check below (a failed std::vector reserve aborts under
// -fno-exceptions, so contig must be real), the resolver's own lean floor, and the css-degraded
// status bit, which now persists and earns the chapter one rebuild (audit R3 step 4).
//
// Re-derived 2026-09-26 (memory audit R3) from measured terms, replacing the 2026-06-11 figure
// (56 KB: index + hot/negative caches + margin against a 40 KB resolver floor) and its 2026-08-11
// trim to 44 KB (the hot LRU never allocates in lean mode). What a heap-backed CSS parse holds
// on the heap at its peak, on top of the owned 10 KB arena that is already allocated when this
// gate runs:
//   resolver lean floor (CSS_LEAN_MIN_FREE_HEAP_FOR_CSS, below which lookups are skipped)  24 KB
//   SAX parser state on the heap (9,704 B, device log; in the arena only on lent builds)  ~10 KB
//   selector index, 8 B/rule (~2.3 KB at 290 rules; the dynamic contig term covers it)     ~4 KB
//   per-page/per-paragraph heap objects (host census, heap-only mode, CSS fixture)          ~6 KB
//                                                                                        = 44 KB
// The number did not move; its derivation now does not rest on the 40 KB floor or the hot cache.
// Watch lowHeapSkips (Section::isCssLowHeapDegraded): if heap-backed builds start degrading,
// this is the term that moved.
#ifndef SCT_EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES
#define SCT_EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES (44 * 1024)
#endif

// Contiguous floor: the only sizable contiguous CSS allocation is the selector index
// (CssParser::CSS_INDEX_BYTES_PER_RULE = 8 B/rule, i.e. ~2.3 KB at 290 rules and
// 12 KB at the 1500-rule cap), which heapAllowsEmbeddedStyle() adds dynamically from
// the actual rule count. This define is just the baseline below the dynamic term. The
// old static 36 KB predated the sparse disk-backed cache and refused builds the heap
// could easily serve (measured X3: contig 26.6 KB post-indexing, small actual need).
#ifndef SCT_EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES
#define SCT_EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES (12 * 1024)
#endif

constexpr uint32_t EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES = SCT_EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES;
constexpr uint32_t EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES = SCT_EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES;
// The allocator reports its largest free block a few bytes under the round number (the block
// header), so a floor sitting exactly on a power of two is refused by a heap that has the
// memory. Same constant and reason as ChapterHtmlSlimParser's LARGEST_FREE_BLOCK_SLACK.
constexpr uint32_t LARGEST_FREE_BLOCK_SLACK = 16;

// --- Heap-analysis instrumentation (temporary; heap-analysis branch) ------------------------
// The fragmented-heap restart fires because a 52 KB framebuffer realloc cannot find one
// contiguous block, and the build is what leaves it that way — measured end-of-build state was
// "50380 free, 11764 max alloc". What is NOT known is WHERE inside the build the largest block
// collapses, which decides what to fix. Existing phase logs print free heap only; this adds the
// contiguous number at the same points plus a per-page trace.
//
// SCT_HEAP_TRACE=0 compiles all of it out. Remove this block once the question is answered.
// Default OFF (2026-08-11). This trace answered what it was added for: section 8.4 of
// docs/memory-allocation-strategy.md asked whether small-object churn or retention collapses the
// contiguous block during a parse, and the per-page block counts showed BOTH — freeBlk 16 -> 35
// from churn, plus a one-page cliff from the mid-build render's font page slots (fixed in
// 040b2c1b). Kept rather than deleted because the cliff is only partly closed and the next
// attempt needs exactly these numbers again: build with -DSCT_HEAP_TRACE=1.
//
// Run 2026-08-18 (X4, 241 KB Cyrillic chapter, 262 pages, cold build): the parse ends ~9 KB and
// ~65 blocks above where it started while contig steps down in exact 1024-byte units — doubling
// reallocs of containers held for the whole parse, not a single cliff (the low-water probe found
// no transient below 27 KB across the entire feed). The `retained:` line added below names only
// ~2.9 KB of it (anchors 784 B, paraLut 2096 B, pageBreakLabels 0); the other ~6 KB is still
// unattributed, with the two CssStyle unordered_map caches the prime suspect.
//
// Left unfixed on purpose: the dominant term was never the parse. It was the heap the build
// STARTED from — the reading-stats store cost ~15 KB and dropped largest8 65524 -> 26612 before
// the reader opened anything. With that made lazy the same chapter builds from contig 49140,
// finishes all 262 pages in 15.9 s, and logs ZERO "degraded mode" lines where it previously
// logged hundreds and then aborted. Revisit only if a chapter starts failing from a healthy heap.
#ifndef SCT_HEAP_TRACE
#define SCT_HEAP_TRACE 0
#endif

#if SCT_HEAP_TRACE
#define SCT_TRACE_HEAP(spine, label)                                      \
  LOG_INF("HEAP", "spine=%d %-18s free=%lu contig=%lu", (spine), (label), \
          static_cast<unsigned long>(esp_get_free_heap_size()),           \
          static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)))

// Per-chunk low-water probe for the parse feed loop.
//
// The per-page trace showed something the page granularity cannot explain: on X4 spine 1,
// free went 51088 -> 6996 between page 13 and page 14 (contig 42996 -> 4084) and recovered to
// 43948 by page 18, with an 86 ms gap where the normal page interval is ~30 ms. That is a large
// transient block held across several pages, not gradual churn — and nothing on the parse path
// is supposed to take ~44 KB.
//
// The parser is fed in PARSE_CHUNK_BYTES (1 KB) slices, so sampling around each write() brackets
// the drop to a single chunk instead of a whole page. Only the WORST dip is kept and it is
// reported once per page, so this costs one log line per page rather than one per KB.
struct ParseHeapLowWater {
  uint32_t minFree = UINT32_MAX;
  uint32_t minContig = UINT32_MAX;
  uint32_t atByteOffset = 0;  // bytes fed into the parser when the low point was seen
  uint32_t arenaAtLow = 0;    // build-arena cursor at that moment: the arena's room when the heap was lowest

  void sample(const size_t bytesFedSoFar, const size_t arenaUsed) {
    const uint32_t f = static_cast<uint32_t>(esp_get_free_heap_size());
    if (f < minFree) {
      minFree = f;
      minContig = static_cast<uint32_t>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT));
      atByteOffset = static_cast<uint32_t>(bytesFedSoFar);
      arenaAtLow = static_cast<uint32_t>(arenaUsed);
    }
  }
  void reset() { *this = ParseHeapLowWater{}; }
  bool seen() const { return minFree != UINT32_MAX; }
};

// One instance: only one section build parses at a time (Background-B and C are mutually
// exclusive over the arena), so a file-scope probe cannot interleave.
ParseHeapLowWater g_parseLowWater;
#endif
#if !SCT_HEAP_TRACE
#define SCT_TRACE_HEAP(spine, label) ((void)0)
#endif

// Visitor-feed chunk for phase (b): the granularity at which runBuildParse checks its time budget
// between visitor writes. Kept small so a build slice yields promptly and input stays responsive.
constexpr size_t PARSE_CHUNK_BYTES = 1024;

// Output chunk for phase (a) extraction (inflate -> temp SD file). Extraction is SD-write bound with
// no layout between writes, so a larger buffer means far fewer, larger (multi-sector) SD writes for a
// big single-file spine. Applied ONLY after the inflate ring is allocated (see runBuildParse), so it
// never competes with the ~32 KB ring for a contiguous block, and it is shrunk back to
// PARSE_CHUNK_BYTES before phase (b). The grow is best-effort: on failure the 1 KB buffer is kept.
constexpr size_t EXTRACT_CHUNK_BYTES = 8192;

// Parse-scratch arena budget for a build with nothing lent (docs/memory-allocation-strategy.md §4).
// One up-front allocation backing the build's scratch buffers: chunk feed buffer
// (PARSE_CHUNK_BYTES base + EXTRACT_CHUNK_BYTES extraction scope) + alignment.
constexpr size_t SCT_PARSE_ARENA_BYTES = 10 * 1024;

// Section::setOwnedBuildRegionBytes(): 0 builds on SCT_PARSE_ARENA_BYTES.
static size_t g_ownedBuildRegionBytes = 0;

// Size of the heap-backed arena that hosts the EntryReader's readBuf + inflate ring for an entry
// of `inflatedSize` bytes, when the main arena cannot (see runBuildParse).
static size_t zipArenaBytesFor(const size_t inflatedSize) {
  return PARSE_CHUNK_BYTES + InflateReader::ringSizeFor(inflatedSize) + 2 * alignof(std::max_align_t);
}

// Bump when preview expansion semantics change. This is hashed only for preview-enabled
// variants, leaving the much more common preview-off section caches untouched.
// 3: a "note" of Unicode spaces alone is no longer expanded into " ( )" (#388).
constexpr uint8_t INLINE_FOOTNOTE_PREVIEW_LAYOUT_VERSION = 3;

uint32_t fnv1a(const uint8_t* data, size_t length) {
  uint32_t hash = FNV_OFFSET_BASIS;
  for (size_t i = 0; i < length; ++i) {
    hash ^= data[i];
    hash *= FNV_PRIME;
  }
  return hash;
}

// The line compression as the variant key hashes it: the bytes the key hashed while it was a float (its IEEE-754
// single), for the line-spacing steps, which are whole percents. A book's section files keep their names so, and the
// format bump rebuilds each in place instead of beside a new one the card would keep until variant eviction. A CJK
// pitch (a ratio of the font's metrics) has no float to recall: it hashes its TextScale.
struct LegacyCompressionKey {
  uint8_t percent;
  uint32_t floatBits;
};
constexpr LegacyCompressionKey kLegacyCompressionKeys[] = {
    {85, 0x3F59999A},  {90, 0x3F666666},  {95, 0x3F733333},  {100, 0x3F800000}, {110, 0x3F8CCCCD},
    {120, 0x3F99999A}, {130, 0x3FA66666}, {135, 0x3FACCCCD}, {145, 0x3FB9999A}, {150, 0x3FC00000},
    {160, 0x3FCCCCCD}, {165, 0x3FD33333}, {175, 0x3FE00000}};

uint32_t compressionKey(const TextScale compression) {
  for (const LegacyCompressionKey& key : kLegacyCompressionKeys) {
    if (compression == TextScale::percent(key.percent)) return key.floatBits;
  }
  return compression.raw();
}

// A cache variant's property hash under this section format: what a page number is counted in. Never 0, which says
// "not known".
uint32_t layoutFingerprintOf(const uint32_t propertyHash) {
  uint8_t bytes[sizeof(propertyHash) + sizeof(SECTION_FILE_VERSION)];
  memcpy(bytes, &propertyHash, sizeof(propertyHash));
  memcpy(bytes + sizeof(propertyHash), &SECTION_FILE_VERSION, sizeof(SECTION_FILE_VERSION));
  const uint32_t fingerprint = fnv1a(bytes, sizeof(bytes));
  return fingerprint != 0 ? fingerprint : 1;
}

// Bump when what a carried heading file adds to a layout changes (HeadingCarry, ChapterHtmlSlimParser::beginCarried):
// the layouts that carry one get new file names, and no other layout's changes.
constexpr uint8_t HEADING_CARRY_LAYOUT_VERSION = 1;

// The file key of a layout that carries the heading file before it: never the key of the same settings without it,
// which older firmware wrote, reads, and must not find laid out with a heading it shows on a page of its own.
uint32_t carryingHash(const uint32_t propertyHash) {
  uint8_t bytes[sizeof(propertyHash) + 2];
  memcpy(bytes, &propertyHash, sizeof(propertyHash));
  bytes[sizeof(propertyHash)] = 'C';
  bytes[sizeof(propertyHash) + 1] = HEADING_CARRY_LAYOUT_VERSION;
  return fnv1a(bytes, sizeof(bytes));
}
}  // namespace

uint32_t Section::layoutFingerprintFor(const BuildParams& p) { return layoutFingerprintOf(calculatePropertyHash(p)); }

uint8_t Section::formatVersion() { return SECTION_FILE_VERSION; }

bool Section::isOfTxt() const { return isTextFile(epub->format()); }

bool Section::carriedAwayOf(const Epub& epub, const int spineIndex, const VerticalText request, BuildArena* scratch) {
  return request == VerticalText::Off && epub.carriedSpineForLayout(spineIndex, scratch);
}

bool Section::carriesPreviousOf(const Epub& epub, const int spineIndex, const VerticalText request,
                                BuildArena* scratch) {
  return spineIndex > 0 && carriedAwayOf(epub, spineIndex - 1, request, scratch);
}

bool Section::carriesPrevious(const BuildParams& p) const {
  return carriesPreviousOf(*epub, spineIndex, p.verticalText);
}

bool Section::carriedAway(const BuildParams& p) const { return carriedAwayOf(*epub, spineIndex, p.verticalText); }

uint32_t Section::layoutFingerprintFor(const Epub& epub, const int spineIndex, const BuildParams& p) {
  const uint32_t hash = calculatePropertyHash(p);
  return layoutFingerprintOf(carriesPreviousOf(epub, spineIndex, p.verticalText) ? carryingHash(hash) : hash);
}

void Section::becomeCarried(const BuildParams& p) {
  if (file) file.close();
  forgetPagesWithoutPictures();
  lut.clear();
  lutFileOffset_ = 0;
  tocBoundaries.clear();
  forgetPageLabels();
  filePath.clear();
  pageCount = 0;
  currentPage = 0;
  request_ = p.verticalText;
  vertical_ = false;
  carriesHeading_ = false;
  const uint32_t propertyHash = calculatePropertyHash(p);
  layoutFingerprint_ = layoutFingerprintOf(propertyHash);
  SpinePageIndex::recordCarried(epub->getCachePath(), {propertyHash, SECTION_FILE_VERSION}, epub->getSpineItemsCount(),
                                spineIndex);
  LOG_DBG("SCT", "spine=%d carried by %d", spineIndex, spineIndex + 1);
}

uint32_t Section::calculatePropertyHash(const BuildParams& p) {
  uint8_t buffer[112];
  static_assert(sizeof(buffer) >= 23 + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint16_t) +
                                      BlockFontFamilies::kMaxFamilies * 3 * sizeof(int32_t) + sizeof(uint8_t) +
                                      sizeof(uint32_t) + sizeof(uint8_t) + sizeof(uint8_t) +
                                      BackupFontSet::kMaxFonts * sizeof(int32_t) + sizeof(bool),
                "the settings (23 B), Book's style line spacing, every family, the vertical request, the "
                "hyphenation patterns, the body size, the paragraph indent, the backup fonts and the code style fit");
  size_t offset = 0;

  auto append = [&](const void* ptr, size_t size) {
    memcpy(buffer + offset, ptr, size);
    offset += size;
  };

  append(&p.fontId, sizeof(p.fontId));
  const uint32_t lineCompression = compressionKey(p.lineCompression);
  append(&lineCompression, sizeof(lineCompression));
  append(&p.extraParagraphSpacing, sizeof(p.extraParagraphSpacing));
  append(&p.paragraphAlignment, sizeof(p.paragraphAlignment));
  append(&p.viewportWidth, sizeof(p.viewportWidth));
  append(&p.viewportHeight, sizeof(p.viewportHeight));
  append(&p.hyphenationEnabled, sizeof(p.hyphenationEnabled));
  // Only when off: the default, on, keeps the key every chapter laid out since widow control has.
  if (!p.widowOrphanControl) {
    append(&p.widowOrphanControl, sizeof(p.widowOrphanControl));
  }
  append(&p.fontSizeNormalization, sizeof(p.fontSizeNormalization));
  append(&p.embeddedStyle, sizeof(p.embeddedStyle));
  append(&p.bionicReadingEnabled, sizeof(p.bionicReadingEnabled));
  append(&p.inlineFootnotePreviews, sizeof(p.inlineFootnotePreviews));
  if (p.inlineFootnotePreviews) {
    append(&INLINE_FOOTNOTE_PREVIEW_LAYOUT_VERSION, sizeof(INLINE_FOOTNOTE_PREVIEW_LAYOUT_VERSION));
  }
  append(&p.imageRendering, sizeof(p.imageRendering));
  if (p.bookLineHeightFloor.raw() > 0) {
    const uint32_t floor = compressionKey(p.bookLineHeightFloor);
    append(&floor, sizeof(floor));
    append(&p.lineHeightEmPx, sizeof(p.lineHeightEmPx));
  }
  // Only what the book's CSS can reach, and only when there is any: a variant without families keeps its old key.
  if (p.embeddedStyle && p.fontFamilies && p.fontFamilies->count != 0) {
    append(&p.fontFamilies->body, sizeof(p.fontFamilies->body));
    for (int i = 0; i < p.fontFamilies->count; ++i) {
      const BlockFontFamilies::Family& family = p.fontFamilies->families[i];
      append(&family.key, sizeof(family.key));
      append(&family.bodyFontId, sizeof(family.bodyFontId));
      append(&family.ladder.nativeBase, sizeof(family.ladder.nativeBase));
    }
  }
  // Only when the reader may set the book vertically: Off, every Latin book's request, keeps the key it had.
  if (p.verticalText != VerticalText::Off) {
    const auto request = static_cast<uint8_t>(p.verticalText);
    append(&request, sizeof(request));
  }
  // Only when the patterns are not the image's own of before packs: those layouts keep their key.
  if (p.hyphenationLayoutKey != 0) {
    append(&p.hyphenationLayoutKey, sizeof(p.hyphenationLayoutKey));
  }
  // Only when the book's sizes are taken relative to it: a book whose running text is at the reader's size keeps its
  // key, and so does every book with normalization or its style off.
  if (p.fontSizeNormalization && p.embeddedStyle && p.bodySizePct != 100) {
    append(&p.bodySizePct, sizeof(p.bodySizePct));
  }
  // Only when the reader chose one: Book's Style, the default, keeps the key every chapter had before the setting.
  if (p.paragraphIndent != static_cast<uint8_t>(ParagraphIndent::FromBook)) {
    append(&p.paragraphIndent, sizeof(p.paragraphIndent));
  }
  // Only those there are: a book in a built-in font without a chosen backup keeps its key, and one in a font from the
  // card with the built-in backup alone the key it has had since there was one.
  for (uint8_t n = 0; p.backupFonts && n < p.backupFonts->count; ++n) {
    append(&p.backupFonts->fonts[n].fontId, sizeof(p.backupFonts->fonts[n].fontId));
  }
  // Only when on: a layout without it keeps its key.
  if (p.codeStyle) {
    append(&p.codeStyle, sizeof(p.codeStyle));
  }

  return fnv1a(buffer, offset);
}

namespace {
std::string sectionFilePath(const Epub& epub, const int spineIndex, const uint32_t key) {
  char buf[32];
  snprintf(buf, sizeof(buf), "/%d_%08x.bin", spineIndex, static_cast<unsigned>(key));
  return Epub::spineCacheDir(epub.getCachePath(), spineIndex) + buf;
}
}  // namespace

std::string Section::getSectionFilePath(uint32_t propertyHash) const {
  return sectionFilePath(*epub, spineIndex, propertyHash);
}

// Not named as a variant (evictOldVariants): no layout is ever looked up in it.
std::string Section::getPreviewFilePath() const {
  char buf[32];
  snprintf(buf, sizeof(buf), "/preview_%d.tmp", spineIndex);
  return Epub::spineCacheDir(epub->getCachePath(), spineIndex) + buf;
}

void Section::recordPageCount(const uint32_t requestedHash) const {
  if (truncatedCache || pageCount == 0 || preview_ != nullptr) return;
  // Inflated size, from the same cumulative table the reader sums a chapter's bytes from.
  const size_t end = epub->getCumulativeSpineItemSize(spineIndex);
  const size_t start = spineIndex > 0 ? epub->getCumulativeSpineItemSize(spineIndex - 1) : 0;
  SpinePageIndex::record(epub->getCachePath(), {requestedHash, SECTION_FILE_VERSION}, epub->getSpineItemsCount(),
                         spineIndex, pageCount, static_cast<uint32_t>(end - start));
}

SpinePageIndex::Totals Section::indexedPageTotals(const std::string& bookCachePath, const BuildParams& p,
                                                  const int spineCount, const int first, const int last,
                                                  const int current) {
  return SpinePageIndex::sumRange(bookCachePath, {calculatePropertyHash(p), SECTION_FILE_VERSION}, spineCount, first,
                                  last, current);
}

std::string Section::sectionHtmlCachePath(const std::string& bookCachePath, const int spineIndex) {
  char buf[32];
  snprintf(buf, sizeof(buf), "/html_%d.bin", spineIndex);
  return Epub::spineCacheDir(bookCachePath, spineIndex) + buf;
}

std::string Section::getSectionHtmlCachePath() const { return sectionHtmlCachePath(epub->getCachePath(), spineIndex); }

// Scratch, not a cache: written during the parse and consumed by the finalizer a moment later.
// Keyed on the spine alone because only one build runs at a time, and removed on both the
// success and the abort path. What a power cut leaves is harmless: a build reads the file only
// after it has made it anew.
std::string Section::getMarkSpillPath() const {
  return Epub::spineCacheDir(epub->getCachePath(), spineIndex) + "/marks_" + std::to_string(spineIndex) + ".tmp";
}

bool Section::copyMarks(serialization::BufferedFileWriter& out, const ChapterHtmlSlimParser& visitor,
                        const MarkText what) const {
  uint16_t count = what == MarkText::Id ? visitor.getAnchorCount() : visitor.pageLabelCount();
  out.writePod(count);
  if (count == 0) return true;
  FsFile in;
  if (!Storage.openFileForRead("SCT", getMarkSpillPath(), in)) return false;
  uint8_t window[256];
  serialization::BufferedFileReader reader(in, window, sizeof(window));
  const auto& starts = visitor.getParagraphLutPerPage();
  PlaceMark mark;
  size_t textPage = 0;
  uint16_t labelPage = 0;
  bool ok = true;
  while (count > 0 && ok) {
    if (!mark.read(reader)) {
      ok = false;
      break;
    }
    // The last page that starts at the mark's place or before it, looked for from the mark before: they come in the
    // text's order, but for one whose text was held up behind another's.
    if (mark.page == PlaceMark::kPageOfOffset) {
      while (textPage > 0 && starts[textPage].visibleTextOffset > mark.offset) --textPage;
      while (textPage + 1 < starts.size() && starts[textPage + 1].visibleTextOffset <= mark.offset) ++textPage;
    }
    const std::string& text = what == MarkText::Id ? mark.id : mark.label;
    if (text.empty()) continue;
    uint16_t page = mark.page;
    if (page == PlaceMark::kPageOfOffset) {
      // Read, but its text is not in the file: the page after the last (pageOfId). No page there shows its number.
      page = static_cast<uint16_t>(mark.offset < visitor.textMissingFrom() ? textPage : starts.size());
    }
    if (what == MarkText::Label) {
      // The numbers are looked up by their pages, which go up. In a table's cell laid out as paragraphs a picture goes
      // under the text that follows it.
      labelPage = page = std::max(page, labelPage);
    }
    // The entries of the two maps: an id and its page, a page and its number.
    ok = what == MarkText::Id ? out.writeString(text) && out.writePod(page)
                              : out.writePod(page) && out.writeString(text);
    --count;
  }
  in.close();
  return ok;
}

// Deliberately carries NEITHER the spine index nor the layout property hash. What gets written
// here is the archive entry's own bytes, which do not depend on either -- only the .pxc pixel
// caches do, because those are dithered at display dimensions.
//
// It used to be keyed by both, so changing font size, margins or orientation re-extracted every
// image from scratch: 3.3 s and 857 KB of SD writes for one cover, per layout, with up to five
// byte-identical copies alive at once (evictOldVariants keeps 5 section variants). Now one
// extraction serves every variant, and two spines referencing the same image share it too.
std::string Section::getImageBasePath() const { return epub->getCachePath() + "/img_"; }

struct SectionVariant {
  std::string filename;
  uint16_t date;
  uint16_t time;
};

void Section::evictOldVariants(const BuildParams& p) {
  // We keep up to 5 most recently accessed/modified variants to prevent SD card bloat
  constexpr size_t MAX_VARIANTS = 5;

  // The names this chapter can have in the layout asked for: with the book's style or without, and with the heading
  // file before it or without (which of the two is asked for only later, in the build's memory: runBuildSetup).
  BuildParams noCss = p;
  noCss.embeddedStyle = false;
  const uint32_t asked = calculatePropertyHash(p);
  const uint32_t plain = calculatePropertyHash(noCss);
  const std::array<uint32_t, 4> own = {asked, plain, carryingHash(asked), carryingHash(plain)};
  bool ownThere = false;

  const std::string bucketDir = Epub::spineCacheDir(epub->getCachePath(), spineIndex);
  std::vector<SectionVariant> variants;
  // What is left of a build beside a file, by a power cut or because the card did not move it, and of a move into that
  // one's place. No build is running here.
  std::vector<std::string> leftovers;

  // Find all cache variants belonging to this spineIndex. Walked handle by handle: the entry's own
  // handle has the dates, where a name list would cap the scan and reopen every match by path.
  char prefix[16];
  snprintf(prefix, sizeof(prefix), "%d_", spineIndex);
  const size_t prefixLen = strlen(prefix);
  FsFile dir = Storage.open(bucketDir.c_str());
  if (!dir || !dir.isDirectory()) return;
  char name[40];
  for (FsFile f = dir.openNextFile(); f; f = dir.openNextFile()) {
    f.getName(name, sizeof(name));
    const size_t len = strlen(name);
    if (len > prefixLen + 4 && strncmp(name, prefix, prefixLen) == 0) {
      if (endsWith(name, len, ".bin")) {
        uint16_t md = 0, mt = 0;
        f.getModifyDateTime(&md, &mt);
        variants.push_back({name, md, mt});
        const auto hash = static_cast<uint32_t>(strtoul(name + prefixLen, nullptr, 16));
        ownThere = ownThere || std::find(own.begin(), own.end(), hash) != own.end();
      } else if (endsWith(name, len, kRebuildSuffix) || endsWith(name, len, FileReplace::kAsideSuffix)) {
        leftovers.emplace_back(name);
      }
    }
    f.close();
  }
  nothingThere_ = !ownThere && !dir.listingCut();
  dir.close();
  if (!leftovers.empty()) nothingThere_ = false;  // one of them may take the name asked for
  static_assert(sizeof(FileReplace::kAsideSuffix) == sizeof(kRebuildSuffix));
  const auto baseOf = [&bucketDir](const std::string& name) {
    return bucketDir + "/" + name.substr(0, name.size() - (sizeof(kRebuildSuffix) - 1));
  };
  const auto isAside = [](const std::string& name) {
    return endsWith(name.c_str(), name.size(), FileReplace::kAsideSuffix);
  };
  // The new files first. A finished one takes the place of a file that is missing: its move was cut short, after it had
  // been found no worse than what is set aside. And of one the card does not give: it was read from here for that
  // (keepBuild()), and now that file is given up. Else the chapter would be built at every entry, and a build that
  // fails would leave none of the pages there were.
  for (const std::string& name : leftovers) {
    if (isAside(name)) continue;
    const std::string path = bucketDir + "/" + name;
    const std::string base = baseOf(name);
    const auto there = keptLayoutAt(base);
    const auto beside = !there || there->unread ? keptLayoutAt(path) : std::nullopt;
    if (beside && !beside->unread && FileReplace::replaceOwn(path.c_str(), base.c_str())) {
      LOG_INF("SCT", "%s takes the place of a file that is missing or that the card does not give", name.c_str());
    } else {
      Storage.remove(path.c_str());
    }
  }
  for (const std::string& name : leftovers) {
    if (isAside(name)) FileReplace::recover(baseOf(name).c_str());
  }

  // A build in the place of a file adds no variant, and the file it may have to fall back on can be the oldest.
  if (ownThere || variants.size() <= MAX_VARIANTS) return;

  // Sort descending by modified date and time
  std::sort(variants.begin(), variants.end(), [](const SectionVariant& a, const SectionVariant& b) {
    if (a.date != b.date) return a.date > b.date;
    return a.time > b.time;
  });

  // Delete everything after MAX_VARIANTS limit
  for (size_t i = MAX_VARIANTS; i < variants.size(); ++i) {
    std::string targetPath = bucketDir + "/" + variants[i].filename;
    Storage.remove(targetPath.c_str());
    LOG_DBG("SCT", "Evicted old section cache: %s", targetPath.c_str());

    // Extract the hash to also clean up associated images
    // Filename format: spineIndex_hash.bin
    size_t underscore = variants[i].filename.find('_');
    size_t dot = variants[i].filename.find('.');
    if (underscore != std::string::npos && dot != std::string::npos && dot > underscore) {
      std::string hashStr = variants[i].filename.substr(underscore + 1, dot - underscore - 1);
      uint32_t parsedHash = strtoul(hashStr.c_str(), nullptr, 16);
      if (parsedHash != 0 || hashStr == "00000000") {
        // Legacy layout-keyed image caches (img_<spine>_<hash>_<n>) only. Current names are
        // content-keyed and shared across variants, so they must NOT die with a section variant;
        // they are reclaimed by Epub::clearCache like any other parsing artifact. This branch
        // stays to sweep up what older firmware left behind.
        char legacyPrefix[32];
        snprintf(legacyPrefix, sizeof(legacyPrefix), "img_%d_%08x_", spineIndex, parsedHash);
        std::string imgBasePath = epub->getCachePath() + "/" + legacyPrefix;
        // Find and delete matching images
        auto rootFiles = Storage.listFiles(epub->getCachePath().c_str(), 100);
        size_t lastSlash = imgBasePath.find_last_of('/');
        std::string imgPrefix = (lastSlash != std::string::npos) ? imgBasePath.substr(lastSlash + 1) : imgBasePath;

        for (const auto& rf : rootFiles) {
          if (rf.startsWith(imgPrefix.c_str())) {
            Storage.remove((epub->getCachePath() + "/" + rf.c_str()).c_str());
            LOG_DBG("SCT", "Evicted old image cache: %s", rf.c_str());
          }
        }
      }
    }
  }
}

uint32_t Section::onPageComplete(std::unique_ptr<Page> page, serialization::BufferedFileWriter& out) {
  if (!file) {
    LOG_ERR("SCT", "File not open for writing page %d", pageCount);
    return 0;
  }

  const uint32_t position = out.position();
  if (page->elements.size() > Page::MAX_ELEMENTS) {
    // serialize() writes the first MAX_ELEMENTS; the rest of this page is lost, and said so.
    LOG_ERR("SCT", "Page %d has %u elements, more than a page can load (%u); tail dropped", pageCount,
            static_cast<unsigned>(page->elements.size()), static_cast<unsigned>(Page::MAX_ELEMENTS));
    simplified_ = true;
  }
  if (!page->serialize(out)) {
    LOG_ERR("SCT", "Failed to serialize page %d", pageCount);
    return 0;
  }
  if (pageCount % 10 == 0) {
    LOG_DBG("SCT", "Page %d processed", pageCount);
  }

#if SCT_HEAP_TRACE
  // Per-page contiguous trace: the page is serialized and destroyed here, so this samples the
  // heap at the one point in the parse where a page's worth of transient objects has just been
  // released. A monotonic decline across pages means the parse is the fragmenter; a flat line
  // with a single step means something else is, and the step says where to look.
  // Page-boundary state, plus the WORST heap state seen while this page was being parsed. The
  // boundary numbers alone hid a ~44 KB transient (X4 spine 1, pages 13->14): whatever takes it
  // is allocated and released between two page emissions, so only a low-water mark inside the
  // feed loop can see it. lowAt is the parser byte offset where the dip occurred — feed that
  // offset back into the chapter XHTML to identify the construct responsible.
  //
  // Block counts are what separate the two remaining explanations, and free/contig alone cannot:
  //   allocBlk rising, allocBytes rising -> the parse RETAINS something per page
  //   allocBlk flat, freeBlk rising      -> pure fragmentation; the bytes come back split
  // Measured X3 2026-08-11: contig fell 40948 -> 15348 across one 17-page parse while free
  // oscillated 20-40 KB, with the arena covering the ring, the chunk feed AND the CSS ruleset
  // (failedAlloc=0). So whatever does this is on the heap. These three counters named it: churn
  // and placement, not retention (docs/memory-allocation-strategy.md §8.4).
  multi_heap_info_t pageHeapInfo{};
  heap_caps_get_info(&pageHeapInfo, MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  // The build arena beside the heap (memory audit 2026-09, allocation inventory): its cursor now,
  // its peak so far and its capacity, so one trace shows how much room each allocator had.
  const BuildArena* traceArena = activeBuildArena();
  const unsigned long arenaUsedNow = traceArena ? static_cast<unsigned long>(traceArena->used()) : 0;
  const unsigned long arenaHwNow = traceArena ? static_cast<unsigned long>(traceArena->highWater()) : 0;
  const unsigned long arenaCap = traceArena ? static_cast<unsigned long>(traceArena->capacity()) : 0;
  if (g_parseLowWater.seen()) {
    LOG_INF("HEAP",
            "spine_page=%d free=%lu contig=%lu allocBlk=%lu freeBlk=%lu allocBytes=%lu | page-low free=%lu "
            "contig=%lu lowAt=%lu arenaAtLow=%lu | arena=%lu hw=%lu cap=%lu",
            pageCount, static_cast<unsigned long>(esp_get_free_heap_size()),
            static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)),
            static_cast<unsigned long>(pageHeapInfo.allocated_blocks),
            static_cast<unsigned long>(pageHeapInfo.free_blocks),
            static_cast<unsigned long>(pageHeapInfo.total_allocated_bytes),
            static_cast<unsigned long>(g_parseLowWater.minFree), static_cast<unsigned long>(g_parseLowWater.minContig),
            static_cast<unsigned long>(g_parseLowWater.atByteOffset),
            static_cast<unsigned long>(g_parseLowWater.arenaAtLow), arenaUsedNow, arenaHwNow, arenaCap);
    g_parseLowWater.reset();  // per-page window
  } else {
    LOG_INF(
        "HEAP", "spine_page=%d free=%lu contig=%lu allocBlk=%lu freeBlk=%lu allocBytes=%lu | arena=%lu hw=%lu cap=%lu",
        pageCount, static_cast<unsigned long>(esp_get_free_heap_size()),
        static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)),
        static_cast<unsigned long>(pageHeapInfo.allocated_blocks), static_cast<unsigned long>(pageHeapInfo.free_blocks),
        static_cast<unsigned long>(pageHeapInfo.total_allocated_bytes), arenaUsedNow, arenaHwNow, arenaCap);
  }
#endif

  pageCount++;
  return position;
}

void Section::writeSectionFileHeader(const int fontId, const TextScale lineCompression,
                                     const bool extraParagraphSpacing, const uint8_t paragraphAlignment,
                                     const uint16_t viewportWidth, const uint16_t viewportHeight,
                                     const bool hyphenationEnabled, const bool embeddedStyle,
                                     const bool bionicReadingEnabled, const uint8_t imageRendering,
                                     const VerticalText verticalText, const bool codeStyle) {
  if (!file) {
    LOG_DBG("SCT", "File not open for writing header");
    return;
  }
  const auto verticalTextByte = static_cast<uint8_t>(verticalText);
  static_assert(header::kSize == sizeof(SECTION_FILE_VERSION) + sizeof(fontId) + sizeof(lineCompression) +
                                     sizeof(extraParagraphSpacing) + sizeof(paragraphAlignment) +
                                     sizeof(viewportWidth) + sizeof(viewportHeight) + sizeof(hyphenationEnabled) +
                                     sizeof(embeddedStyle) + sizeof(bionicReadingEnabled) + sizeof(imageRendering) +
                                     sizeof(verticalTextByte) + sizeof(codeStyle) + sizeof(bool) + sizeof(pageCount) +
                                     sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint32_t) + sizeof(uint32_t),
                "Header size mismatch");
  serialization::writePod(file, SECTION_FILE_VERSION);
  serialization::writePod(file, fontId);
  serialization::writePod(file, lineCompression.raw());
  serialization::writePod(file, extraParagraphSpacing);
  serialization::writePod(file, paragraphAlignment);
  serialization::writePod(file, viewportWidth);
  serialization::writePod(file, viewportHeight);
  serialization::writePod(file, hyphenationEnabled);
  serialization::writePod(file, embeddedStyle);
  serialization::writePod(file, bionicReadingEnabled);
  serialization::writePod(file, imageRendering);
  serialization::writePod(file, verticalTextByte);
  serialization::writePod(file, codeStyle);
  serialization::writePod(file, false);      // Placeholder for the status byte (patched later)
  serialization::writePod(file, pageCount);  // Placeholder for page count (will be initially 0, patched later)
  serialization::writePod(file, static_cast<uint32_t>(0));  // Placeholder for LUT offset (patched later)
  serialization::writePod(file, static_cast<uint32_t>(0));  // Placeholder for anchor map offset (patched later)
  serialization::writePod(file,
                          static_cast<uint32_t>(0));  // Placeholder for page break label map offset (patched later)
  serialization::writePod(file, static_cast<uint32_t>(0));  // Placeholder for paragraph LUT offset (patched later)
}

bool Section::loadSectionFile(const BuildParams& p) {
  bool refused = false;
  if (loadLayout(p, /*plainOnly=*/false, refused)) return true;
  // The card did not give the file with the book's style: the chapter may be there without it.
  return refused && p.embeddedStyle && loadLayout(p, /*plainOnly=*/true, refused);
}

bool Section::loadLayout(const BuildParams& p, const bool plainOnly, bool& refused) {
  madeFile_ = false;
  forgetPagesWithoutPictures();
  truncatedCache = false;
  cutForHeap_ = false;
  triedAgain_ = false;
  imageHeaderDegraded_ = false;
  tableRowDegraded_ = false;
  shapingDegraded_ = false;
  cssLowHeapDegraded_ = false;
  simplified_ = false;
  // Loaded or not, the section is now held to this request: horizontal under it until a cache or a build says
  // otherwise, so flowContext() never pairs another request with this outcome.
  request_ = p.verticalText;
  vertical_ = false;
  embeddedStyleFallback = false;
  forgetPageLabels();
  if (carriedAway(p)) {
    becomeCarried(p);
    return true;
  }
  // The variant's key, which the SpinePageIndex is kept under, and the key of its file: another one when this layout
  // carries the heading file before it.
  const uint32_t propertyHash = calculatePropertyHash(p);
  const bool carries = carriesPrevious(p);
  carriesHeading_ = carries;  // a load that fails clears it (clearCache)
  const auto fileKey = [carries](const uint32_t hash) { return carries ? carryingHash(hash) : hash; };
  filePath = getSectionFilePath(fileKey(propertyHash));
  // The variant actually opened: the requested one, or the no-CSS one it falls back to.
  uint32_t openedHash = fileKey(propertyHash);
  layoutFingerprint_ = 0;
  // A file that is not this layout's is removed; clearCache() leaves a fresh section's request, so this one's is put
  // back.
  const auto refuse = [this, &p] {
    clearCache();  // closes file before removal
    request_ = p.verticalText;
    return false;
  };
  // One the card does not give is not a wrong one. It stays, for the next load or for a whole build to replace.
  const auto leave = [this, &p, &refused] {
    refused = true;
    LOG_ERR("SCT", "spine=%d: the card does not give the section file; it stays", spineIndex);
    dropLayout();
    request_ = p.verticalText;
    return false;
  };
  bool given = true;  // no read so far was refused; what a file that ends too early is short of reads as 0
  const auto get = [this, &given](auto& value) {
    value = {};
    given = given && file.read(&value, sizeof(value)) >= 0;
  };

  bool usingEmbeddedStyleFallback = false;
  if (plainOnly || !Storage.openFileForRead("SCT", filePath, file)) {
    // Fallback: allow loading a no-CSS cache variant when embedded CSS is enabled.
    if (p.embeddedStyle) {
      BuildParams noCss = p;
      noCss.embeddedStyle = false;
      const uint32_t fallbackHash = fileKey(calculatePropertyHash(noCss));
      const std::string fallbackPath = getSectionFilePath(fallbackHash);
      if (Storage.openFileForRead("SCT", fallbackPath, file)) {
        filePath = fallbackPath;
        openedHash = fallbackHash;
        usingEmbeddedStyleFallback = true;
        embeddedStyleFallback = true;
        LOG_INF("SCT", "Using no-CSS section cache fallback: %s", filePath.c_str());
      } else {
        return false;
      }
    } else {
      return false;
    }
  }
  layoutFingerprint_ = layoutFingerprintOf(openedHash);

  // Match parameters
  {
    uint8_t version;
    get(version);
    if (!given) return leave();
    if (version != SECTION_FILE_VERSION) {
      LOG_ERR("SCT", "Deserialization failed: Unknown version %u", version);
      return refuse();
    }

    int fileFontId;
    uint16_t fileViewportWidth, fileViewportHeight;
    uint32_t fileLineCompression;
    bool fileExtraParagraphSpacing;
    uint8_t fileParagraphAlignment;
    bool fileHyphenationEnabled;
    bool fileEmbeddedStyle;
    bool fileBionicReadingEnabled;
    uint8_t fileImageRendering;
    uint8_t fileVerticalText;
    bool fileCodeStyle;
    uint8_t fileStatus;
    get(fileFontId);
    get(fileLineCompression);
    get(fileExtraParagraphSpacing);
    get(fileParagraphAlignment);
    get(fileViewportWidth);
    get(fileViewportHeight);
    get(fileHyphenationEnabled);
    get(fileEmbeddedStyle);
    get(fileBionicReadingEnabled);
    get(fileImageRendering);
    get(fileVerticalText);
    get(fileCodeStyle);
    get(fileStatus);
    if (!given) return leave();

    const bool embeddedStyleMatches =
        (p.embeddedStyle == fileEmbeddedStyle) || (usingEmbeddedStyleFallback && !fileEmbeddedStyle);
    if (p.fontId != fileFontId || p.lineCompression.raw() != fileLineCompression ||
        p.extraParagraphSpacing != fileExtraParagraphSpacing || p.paragraphAlignment != fileParagraphAlignment ||
        p.viewportWidth != fileViewportWidth || p.viewportHeight != fileViewportHeight ||
        p.hyphenationEnabled != fileHyphenationEnabled || !embeddedStyleMatches ||
        p.bionicReadingEnabled != fileBionicReadingEnabled || p.imageRendering != fileImageRendering ||
        static_cast<uint8_t>(p.verticalText) != fileVerticalText || p.codeStyle != fileCodeStyle) {
      LOG_ERR("SCT", "Deserialization failed: Parameters do not match");
      return refuse();
    }

    const bool ranOut = (fileStatus & kStatusCutForHeap) != 0;
    triedAgain_ = ranOut && (fileStatus & kStatusParseComplete) != 0;
    cutForHeap_ = ranOut && !triedAgain_;
    truncatedCache = ranOut || (fileStatus & kStatusParseComplete) == 0;
    imageHeaderDegraded_ = (fileStatus & kStatusImageHeaderDegraded) != 0;
    tableRowDegraded_ = (fileStatus & kStatusTableRowDegraded) != 0;
    shapingDegraded_ = (fileStatus & kStatusShapingDegraded) != 0;
    // Left out for want of memory is no loss to a reader who wants the chapter without the style.
    cssLowHeapDegraded_ = (fileStatus & kStatusCssDegraded) != 0 && p.embeddedStyle;
    simplified_ = (fileStatus & kStatusSimplified) != 0;
    vertical_ = (fileStatus & kStatusVertical) != 0;
  }

  get(pageCount);
  if (!given) return leave();

  // Sanity check: same upper bound used by TextBlock::deserialize for word count
  if (pageCount > 10000) {
    LOG_ERR("SCT", "Deserialization failed: page count %u exceeds maximum", pageCount);
    return refuse();
  }

  // Load LUT into memory (file is now positioned at the lutOffset field)
  uint32_t lutOffset;
  get(lutOffset);
  if (!given) return leave();
  // 4 bytes a page: a chapter is a few hundred bytes, a book that is one XHTML file several KB in
  // one block, taken as the table's first chunk. Without that block the pages read their offsets
  // from the file instead (one more 4-byte read per page load) -- failing the load would delete a
  // good cache. The reserve is nothrow, so an answer that went stale falls back the same way.
  lut.clear();
  bool lutHeld = heapHasBlockFor(pageCount * sizeof(uint32_t)) && lut.reserve(pageCount);
  if (!lutHeld) {
    LOG_ERR("SCT", "No %u-byte block for the %u-page LUT; reading page offsets from the file",
            static_cast<unsigned>(pageCount * sizeof(uint32_t)), pageCount);
  }
  // Inside the reserved chunk push_back() cannot be refused; if it ever is, read from the file
  // (which range-checks every entry as it loads) rather than hold a table with a hole.
  switch (readPageTable(file, lutOffset, pageCount,
                        [this, &lutHeld](const uint32_t pos) { lutHeld = lutHeld && lut.push_back(pos); })) {
    case PageTable::Refused:
      return leave();
    case PageTable::Wrong:
      LOG_ERR("SCT", "Deserialization failed: no table of %u pages at %u", pageCount, lutOffset);
      return refuse();
    case PageTable::Right:
      break;
  }
  if (!lutHeld) lut.clear();
  lutFileOffset_ = lutHeld ? 0 : lutOffset;
  // Build TOC boundaries by scanning anchor data from the still-open file,
  // matching only the TOC anchors we need (avoids loading all anchors into memory).
  if (!buildTocBoundariesFromFile(file, !truncatedCache)) return leave();
  findPageLabelMap(file);

  // Under the hash the reader asked for, even when the no-CSS fallback answered: these are the
  // pages it will show for this spine.
  recordPageCount(propertyHash);
  if (carries) {
    SpinePageIndex::recordCarried(epub->getCachePath(), {propertyHash, SECTION_FILE_VERSION},
                                  epub->getSpineItemsCount(), spineIndex - 1);
  }

  // File is intentionally left open; subsequent loadPageFromSectionFile() calls
  // seek within this handle instead of re-opening the file each time.
  LOG_DBG("SCT", "Deserialization succeeded: %d pages, LUT cached", pageCount);
  return true;
}

void Section::notePageWithoutPictures(const int page) {
  if (page < 0 || page >= UINT16_MAX || pageKnownWithoutPictures(page)) return;
  pagesWithoutPictures_[pagesWithoutPicturesNext_] = static_cast<uint16_t>(page + 1);
  pagesWithoutPicturesNext_ = static_cast<uint8_t>((pagesWithoutPicturesNext_ + 1) % kPagesWithoutPicturesKept);
}

bool Section::pageKnownWithoutPictures(const int page) const {
  if (page < 0 || page >= UINT16_MAX) return false;
  return std::find(pagesWithoutPictures_.begin(), pagesWithoutPictures_.end(), static_cast<uint16_t>(page + 1)) !=
         pagesWithoutPictures_.end();
}

void Section::forgetPagesWithoutPictures() {
  pagesWithoutPictures_.fill(0);
  pagesWithoutPicturesNext_ = 0;
}

Section::Cut Section::cut() const {
  if (!truncatedCache) return Cut::None;
  if (cutForHeap_ || triedAgain_) return Cut::Memory;
  return pageCount >= Page::MAX_PAGES_PER_SECTION ? Cut::PageLimit : Cut::Markup;
}

bool Section::endsBeforeItsText() const {
  switch (cut()) {
    case Cut::Memory:
    case Cut::PageLimit:
      return true;
    case Cut::None:
    case Cut::Markup:
      break;
  }
  return false;
}

void Section::dropLayout() {
  forgetPagesWithoutPictures();
  // Only close a handle we actually opened: a Section whose cache is cleared before it ever
  // loaded or built (settings change on a freshly constructed Section) still holds the default
  // handle, and HalFile::close() asserts on those. Same reason as the guards in runBuildSetup
  // and abortBuild.
  if (file) file.close();  // Must be closed before removal on FAT32
  lut.clear();
  lutFileOffset_ = 0;
  tocBoundaries.clear();
  forgetPageLabels();
  pageCount = 0;
  currentPage = 0;
  layoutFingerprint_ = 0;
  truncatedCache = false;
  embeddedStyleFallback = false;
  cutForHeap_ = false;
  triedAgain_ = false;
  imageHeaderDegraded_ = false;
  tableRowDegraded_ = false;
  shapingDegraded_ = false;
  cssLowHeapDegraded_ = false;
  simplified_ = false;
  request_ = VerticalText::Off;  // a fresh section's, until a load or a build names one
  vertical_ = false;
  carriesHeading_ = false;
}

bool Section::clearCache() {
  dropLayout();

  if (!Storage.exists(filePath.c_str())) {
    LOG_DBG("SCT", "Cache does not exist, no action needed");
    return true;
  }

  if (!Storage.remove(filePath.c_str())) {
    LOG_ERR("SCT", "Failed to clear cache");
    return false;
  }

  LOG_DBG("SCT", "Cache cleared successfully");
  return true;
}

bool Section::markFile(const uint8_t set, const uint8_t clear) {
  if (file) file.close();  // the next page load opens it again
  FsFile marked;
  if (!Storage.openFileForUpdate("SCT", filePath, marked)) return false;
  uint8_t status = 0;
  bool ok = marked.seek(header::kParseComplete) && marked.read(&status, sizeof(status)) == sizeof(status);
  status = static_cast<uint8_t>((status & ~clear) | set);
  ok = ok && marked.seek(header::kParseComplete) && marked.write(&status, sizeof(status)) == sizeof(status);
  return marked.close() && ok;
}

void Section::noteStyleTry() {
  if (!embeddedStyleFallback || cssLowHeapDegraded_) return;
  if (markFile(kStatusCssDegraded, 0)) {
    cssLowHeapDegraded_ = true;
  } else {
    LOG_ERR("SCT", "spine=%d: cannot mark the file without the book's style as tried", spineIndex);
  }
}

bool Section::noteCutTry() {
  if (!cutForHeap_ || embeddedStyleFallback) return false;
  if (!markFile(kStatusCutForHeap | kStatusParseComplete, 0)) {
    LOG_ERR("SCT", "spine=%d: cannot mark the cut file as tried; not building the chapter again", spineIndex);
    return false;
  }
  cutForHeap_ = false;
  triedAgain_ = true;
  return true;
}

void Section::noteUnreadablePage() {
  if (markFile(kStatusShapingDegraded, 0)) {
    shapingDegraded_ = true;
  } else {
    LOG_ERR("SCT", "spine=%d: cannot mark the file as one with a page that does not load", spineIndex);
  }
}

bool Section::takePlace(const Epub& epub, const Held& held) {
  if (held.spine < 0) return true;
  if (held.stays) {
    LOG_ERR("SCT", "spine=%d: the file there is could not be read; the new one does not take its place", held.spine);
    return false;
  }
  if (held.moves) {
    const std::string path = sectionFilePath(epub, held.spine, held.file);
    if (!FileReplace::replaceOwn((path + kRebuildSuffix).c_str(), path.c_str())) {
      LOG_ERR("SCT", "spine=%d: the new file does not take the place of the one there is", held.spine);
      FileReplace::recover(path.c_str());
      return false;
    }
  }
  if (held.drops) Storage.remove(sectionFilePath(epub, held.spine, held.other).c_str());
  return true;
}

bool Section::beginTry() {
  if (!cutForHeap_ || embeddedStyleFallback) return true;  // no mark, or one it has already
  tryMarked_ = noteCutTry();
  return tryMarked_;
}

void Section::takeBackTry() {
  if (!std::exchange(tryMarked_, false)) return;
  cutForHeap_ = markFile(kStatusCutForHeap, kStatusParseComplete);  // noteCutTry() set the two together
  triedAgain_ = !cutForHeap_;
  if (!cutForHeap_) LOG_ERR("SCT", "spine=%d: the cut file stays marked as tried", spineIndex);
}

void Section::discardBuild() {
  if (madeFile_) {
    clearCache();
  } else {
    dropLayout();
  }
}

// The page writer's buffer (BuildState::pageWriter), from the heap and held for the build. Measured 2026-11-13, a page
// took to write: X3 5.8 ms field by field, 1.2 ms gathered in 2 KB, 1.0 ms in 4 KB; T5S3 13.4 / 2.5 / 1.5 ms; X4 Pro
// 6.3 / 3.1 / 1.7 ms (its SDMMC moves up to 4 KB a command). The PSRAM boards take 4 KB, the C3s 2 KB. The macro is
// the one HalCapabilities::keepsSecondaryBuffer() reads: HalCapabilities needs the device's BoardConfig, which the
// host tests that build this file do not have.
#if defined(BOARD_HAS_PSRAM) && BOARD_HAS_PSRAM
constexpr size_t PAGE_WRITE_BUFFER_BYTES = 4096;
// The TOC anchor pool may live in the build region: the S3's is 256 KB of PSRAM, with room beside every peak.
constexpr bool kPoolInRegion = true;
#else
constexpr size_t PAGE_WRITE_BUFFER_BYTES = 2048;
// The C3s' lent region has no room for a build-long block beside the extraction ring and the image walk: the heap.
constexpr bool kPoolInRegion = false;
#endif

namespace {
// What a build's parser was fed, on the card: runBuildParse notes each piece before it hands it over.
class FedFile final : public SourceAhead {
 public:
  // The next `size` bytes fed are those from `at` on in `file`.
  void feeding(FsFile& file, const uint32_t at, const size_t size) {
    if (run_.file != &file || at != run_.shift + fed_) {
      before_ = run_;
      run_ = {&file, fed_, at - fed_};
    }
    fed_ += static_cast<uint32_t>(size);
  }
  // From the run of pieces being fed, or from the one before it: a start tag is reported with the first bytes after it,
  // which in a page preview come from elsewhere (readPreviewSource). Reads on in the file, not in what was fed.
  int read(const uint32_t at, uint8_t* out, const size_t size) override {
    if (!moved_) {
      from_ = at >= run_.begin ? run_ : before_;
      if (from_.file == nullptr || at < from_.begin) return -1;
      resumeAt_ = from_.file->position();
      moved_ = true;
    }
    return from_.file->seek(from_.shift + at) ? from_.file->read(out, size) : -1;
  }
  bool resume() override {
    if (!moved_) return true;
    moved_ = false;
    return from_.file->seek(resumeAt_);
  }

 private:
  // Bytes fed one after the other that stand so in the file.
  struct Run {
    FsFile* file = nullptr;
    uint32_t begin = 0;  // its first byte's place among those fed
    uint32_t shift = 0;  // from there to its place in the file, modulo 2^32
  };
  Run run_;
  Run before_;
  Run from_;  // the one read() was first asked for since the last resume()
  uint32_t fed_ = 0;
  size_t resumeAt_ = 0;
  bool moved_ = false;
};
}  // namespace

// Live state of an in-progress section build. Holds exactly the locals that span build
// phases. Held by Section as a
// unique_ptr so its address (and thus visitor's completePageFn lut capture) is stable
// across phase calls and, later, across loop ticks.
struct Section::BuildState {
  // The shaping plans the build makes leave the shaped floor free. First, so it is taken away last: after the
  // destructor has released the faces and their plans.
  ShapingHeapCheck shapingHeapCheck;
  BuildParams params;
  std::function<void(int)> progressFn;
  uint32_t propertyHash = 0;
  std::string localPath;
  // The heading file this build lays out first (carriesPrevious): its spine item (-1: none), its XHTML size,
  // where its body's content lies in its banked copy (prepareCarry), and the feed's place in the splice: this file up
  // to its <body ...> start tag, the heading file's body content, the rest of this file (runBuildParse).
  struct Carry {
    enum class Stage : uint8_t { Prefix, Carried, Rest };
    int spine = -1;
    size_t inflatedSize = 0;
    uint32_t begin = 0;
    uint32_t end = 0;
    uint32_t fed = 0;
    bool ready = false;
    Stage stage = Stage::Prefix;
    HeadingCarry::Scanner bodyStart;
    FsFile file;
    CssParser::SheetLinks links;  // the stylesheets its head links (prepareCarry, for scopeStylesheets)
  } carry;
  std::string contentBase;
  std::string imageBasePath;
  size_t inflatedSize = 0;
  // The spine entry's ZIP central-directory stat, resolved once in setup via Epub's per-book
  // cache (one central-dir walk for the whole book) so the parse's EntryReader::open skips the
  // per-spine linear central-directory scan that dominated the compile. Valid when statValid.
  ZipFile::FileStatSlim spineStat = {};
  bool statValid = false;
  bool statResolved = false;  // resolveSpineStat ran (statValid/inflatedSize are meaningful)
  // The book's rules did not load at setup, or its sheet table had no heap (CssParser::sheetTableRefused): the build
  // resolves against none or against every sheet, and is cached CSS-degraded (runBuildSetup, scopeStylesheets).
  bool cssUnscoped = false;
  CssParser* cssParser = nullptr;
  // The parser stops a build at MAX_PAGES_PER_SECTION, so the table must never refuse below it.
  static_assert(PageLut::minMaxSize() >= Page::MAX_PAGES_PER_SECTION, "page LUT smaller than a section may be");
  PageLut lut;
  // The spine's TOC anchors, packed "id\0id\0...", for the build's length: the parser holds a view of it, so these are
  // declared before the visitor and outlive it. On a board that builds in PSRAM (kPoolInRegion) it is taken from the
  // build's region when it is under a quarter of it; everywhere else it is one heap block (tocAnchorHeap): on the C3s
  // the pool would live beside the extraction ring and the image walk's stage, which the lent region leaves a few
  // hundred bytes at most (docs/memory-allocation-strategy.md 8.2). Taken once, in setup, before the page block opens.
  const char* tocAnchorPool = nullptr;
  size_t tocAnchorPoolBytes = 0;
  std::unique_ptr<char[]> tocAnchorHeap;
  // Where each of them starts, as the parse finds it (ChapterHtmlSlimParser::setTocStarts), in the pool's block.
  std::span<uint32_t> tocStarts;
  // The entry activeBuildTocIndexForPage() last found for an anchor of the pool, by the anchor's place in it.
  int namedAnchor = -1;
  int namedTocIndex = -1;
  // The pool's scope in the arena, when it is there (the arena rewinds newest-first, and the build gives back
  // everything it took): below chunkBlock, so released after it.
  BuildArena::Block tocPoolBlock;
  FedFile fed;  // the visitor's to read ahead in
  std::unique_ptr<ChapterHtmlSlimParser> visitor;
  // Live ZIP-side state of the parse, created on the first runBuildParse call and
  // released the moment the compressed stream is exhausted. zip must outlive reader
  // (reader holds a reference to it). chunkBuf (PARSE_CHUNK_BYTES) is the feed buffer —
  // heap because it must survive across slices. The inflate ring inside the reader is
  // sized to the entry (≤32 KB).
  // Active scratch arena: either ownedArena (heap-backed, resident builds) or an
  // external region supplied by the caller — the borrowed secondary framebuffer
  // (see Section::setExternalBuildScratch). Set once by initArena(). Declared
  // BEFORE zip/reader: members destroy in reverse order, and the reader's
  // teardown releases into the arena, so owned storage must outlive both.
  std::unique_ptr<BuildArena> ownedArena;
  BuildArena* arena = nullptr;
  // The owned arena is a region of setOwnedBuildRegionBytes(), not the 10 KB parse arena: the build uses it as it would
  // a lent one.
  bool ownedIsRegion = false;
  // The running text counted for the book's body size (BuildParams::measureBodySize), ~1 KB from the parse's start
  // (runBuildParse, after the note-preview resolve) to the build's end.
  std::unique_ptr<BodySize::Census> bodySizeCensus;
  // External region is large enough to also host the reader's readBuf + ring
  // directly (no separate entry-sized zipArena needed).
  bool sharedZipScope = false;
  bool initArena(BuildArena* external) {
    if (external && external->valid()) {
      external->reset();  // fresh build: reclaim any previous build's cursor
      arena = external;
    } else {
      if (g_ownedBuildRegionBytes != 0) {
        ownedArena = makeUniqueNoThrow<BuildArena>(g_ownedBuildRegionBytes);
        ownedIsRegion = ownedArena && ownedArena->valid();
        if (!ownedIsRegion) {
          LOG_ERR("SCT", "No %u-byte build region; building on the %u-byte arena",
                  static_cast<unsigned>(g_ownedBuildRegionBytes), static_cast<unsigned>(SCT_PARSE_ARENA_BYTES));
        }
      }
      if (!ownedIsRegion) ownedArena = makeUniqueNoThrow<BuildArena>(SCT_PARSE_ARENA_BYTES);
      if (!ownedArena || !ownedArena->valid()) return false;
      arena = ownedArena.get();
    }
    return true;
  }
  // The region the build may keep its parser state, rules, ring and word cache in: a lent one, or an owned region.
  // nullptr on the 10 KB parse arena, which has no room for them.
  BuildArena* region() const { return arena && (arena != ownedArena.get() || ownedIsRegion) ? arena : nullptr; }
  // Packs the TOC anchors of `spine` into the pool (see tocAnchorPool): two passes over the TOC, the lengths and then
  // the ids. False when the pool has no room anywhere; tocAnchorPoolBytes then says how big it was to be.
  bool takeTocAnchorPool(const Epub& epub, const int spine) {
    tocAnchorPool = nullptr;
    tocAnchorPoolBytes = 0;
    tocStarts = {};
    tocAnchorHeap.reset();
    const int first = epub.getTocIndexForSpineIndex(spine);
    if (first < 0) return true;
    const int tocCount = epub.getTocItemsCount();
    size_t bytes = 0;
    size_t anchors = 0;
    int end = first;
    for (; end < tocCount; end++) {
      const auto entry = epub.getTocItem(end);
      if (entry.spineIndex != spine) break;
      if (entry.anchor.empty()) continue;
      bytes += entry.anchor.size() + 1;
      anchors++;
    }
    tocAnchorPoolBytes = bytes;
    if (bytes == 0) return true;
    // Before the ids, where the block's own alignment is theirs.
    const size_t startsBytes = anchors * sizeof(uint32_t);
    const size_t blockBytes = startsBytes + bytes;
    char* pool = nullptr;
    BuildArena* const region = this->region();
    bool inArena = false;
    bool poolInRegion = kPoolInRegion;
#ifdef SECTION_SETUP_FAULT_INJECTION
    const bool arenaRefused = sectionSetupFaults().refuseTocPoolArena;
    const bool heapRefused = sectionSetupFaults().refuseTocPoolHeap;
#else
    constexpr bool arenaRefused = false;
    constexpr bool heapRefused = false;
#endif
#ifdef SECTION_SETUP_FAULT_INJECTION
    if (sectionSetupFaults().poolInRegion) poolInRegion = true;  // the host stands in for an S3 board
#endif
    if (poolInRegion && region && !arenaRefused && blockBytes <= region->capacity() / 4) {
      tocPoolBlock = region->reserveBlock();
      pool = static_cast<char*>(region->alloc(blockBytes, alignof(uint32_t)));
      inArena = pool != nullptr;
      if (!pool) region->release(tocPoolBlock);
    }
    if (!pool && !heapRefused) {
      tocAnchorHeap = makeUniqueNoThrow<char[]>(blockBytes);
      pool = tocAnchorHeap.get();
    }
    if (!pool) return false;
    tocStarts = {reinterpret_cast<uint32_t*>(pool), anchors};
    std::fill(tocStarts.begin(), tocStarts.end(), ChapterHtmlSlimParser::kNoTocStart);
    pool += startsBytes;
    // The second pass writes no further than the first one counted, whatever the TOC does between them.
    size_t at = 0;
    for (int i = first; i < end; i++) {
      const auto entry = epub.getTocItem(i);
      if (entry.anchor.empty() || at + entry.anchor.size() + 1 > bytes) continue;
      memcpy(pool + at, entry.anchor.data(), entry.anchor.size());
      at += entry.anchor.size();
      pool[at++] = '\0';
    }
    tocAnchorPoolBytes = at;
    tocAnchorPool = pool;
#ifdef SECTION_SETUP_FAULT_INJECTION
    sectionSetupFaults().lastPoolSource =
        inArena ? SectionSetupFaults::PoolSource::Arena : SectionSetupFaults::PoolSource::Heap;
    sectionSetupFaults().lastPoolBytes = at;
#else
    (void)inArena;
#endif
    return true;
  }
  // Entry-sized arena hosting the EntryReader's readBuf + inflate ring during
  // phase (a) only, when the main arena is too small to host them (heap-backed
  // resident builds). Created at reader-open time — the ring is entry-sized, so
  // a fixed prealloc would demand a ~44 KB contiguous block that resident
  // builds (contig ~29 KB while reading) cannot provide.
  std::unique_ptr<BuildArena> zipArena;
  // Peak use of the (destroyed-by-log-time) zipArena, for the done-telemetry.
  uint32_t zipArenaHighWater = 0;
  // Per-lane arena use for the done-telemetry (BuildArena::beginLane): what setup left
  // resident, the extraction phase's peak above that (ring + grow, sharedZipScope builds
  // only), what phase (b) started from once the SAX state was in, and the parse's peak
  // above that (page blocks, font slots, draw block). These are the numbers a declared
  // per-phase budget is derived from (memory audit 2026-09, R3).
  uint32_t laneSetup = 0;
  uint32_t laneExtract = 0;
  uint32_t laneResident = 0;
  uint32_t laneParse = 0;
  std::unique_ptr<ZipFile> zip;
  std::unique_ptr<ZipFile::EntryReader> reader;
  // Phase (a) of a TXT: the chapter's HTML written from its text, where a ZIP entry would be inflated.
  std::unique_ptr<TextBook::SpineWriter> txtWriter;
  // Raw view of the feed buffer, backed by the build arena. Managed exclusively
  // through the lifecycle methods below.
  uint8_t* chunkBuf = nullptr;
  BuildArena::Block chunkBlock;
  BuildArena::Block extractGrowBlock;
  uint8_t* baseChunkBuf = nullptr;
  void dropZipArena() {
    if (!zipArena) return;
    zipArenaHighWater = static_cast<uint32_t>(zipArena->highWater());
    zipArena.reset();
  }
  // Capacity of chunkBuf during phase (a). Grown to EXTRACT_CHUNK_BYTES once the inflate ring is
  // allocated (see runBuildParse); stays PARSE_CHUNK_BYTES if that grow fails or on the reused-HTML
  // path. Phase (b) always feeds PARSE_CHUNK_BYTES and chunkBuf is shrunk back before it runs.
  size_t extractCap = PARSE_CHUNK_BYTES;

  // --- chunk feed-buffer lifecycle ---
  // Base allocation (PARSE_CHUNK_BYTES). False on OOM (arena invalid).
  bool allocChunk() {
    chunkBlock = arena->reserveBlock();
    chunkBuf = static_cast<uint8_t*>(arena->alloc(PARSE_CHUNK_BYTES));
    baseChunkBuf = chunkBuf;
    extractCap = PARSE_CHUNK_BYTES;
    return chunkBuf != nullptr;
  }
  // Best-effort grow for phase (a): on success chunkBuf/extractCap switch to the
  // larger buffer; on failure the base buffer is kept (extraction just runs slower).
  void growChunkForExtract() {
    // Preallocated arena: the grow consumes no heap, so no free-heap gate needed.
    extractGrowBlock = arena->reserveBlock();
    if (auto* grown = static_cast<uint8_t*>(arena->alloc(EXTRACT_CHUNK_BYTES))) {
      chunkBuf = grown;
      extractCap = EXTRACT_CHUNK_BYTES;
    } else {
      arena->release(extractGrowBlock);
    }
  }
  // Shrink back to PARSE_CHUNK_BYTES before phase (b) by releasing the extraction
  // scope; fails only if the block is no longer the newest live reservation.
  bool shrinkChunkAfterExtract() {
    if (extractCap == PARSE_CHUNK_BYTES) return true;
    if (!arena->release(extractGrowBlock)) return false;
    chunkBuf = baseChunkBuf;
    extractCap = PARSE_CHUNK_BYTES;
    return true;
  }
  void dropChunk() {
    if (extractGrowBlock.valid()) arena->release(extractGrowBlock);
    arena->release(chunkBlock);
    baseChunkBuf = nullptr;
    chunkBuf = nullptr;
  }
  ~BuildState() {
    if (pageWriter) pageWriter->discard();  // a build that never reached runBuildFinalize: its file is not read
    // The chapter's stylesheet scope is the build's (Section::scopeStylesheets), whichever way it ends.
    if (cssParser) cssParser->clearSheetScope();
    if (extractGrowBlock.valid()) arena->release(extractGrowBlock);
    reader.reset();
    // The note-preview resolver reserves its ring block ABOVE chunkBlock and holds it across
    // slices; as a later-declared member it would otherwise be destroyed after this body, so an
    // abort mid-resolve released chunkBlock out of order (refused, block leaked until the next
    // reset -- memory audit 2026-09, F2b).
    previewResolver.reset();
    // The layout parser's SAX state is a plain allocation inside chunkBlock's scope, and its
    // page block (when it holds one) is nested above it: the parser goes first.
    visitor.reset();
    if (chunkBlock.valid()) arena->release(chunkBlock);
    if (tocPoolBlock.valid()) arena->release(tocPoolBlock);
    // The line pass's memory lives for the build alone (deviation 1): the heap Scratch and workspace are freed, a lent
    // workspace unbound.
    BidiLine::releaseBuildMemory();
    // The shaping pass's memory and the shaping faces the build opened are the same kind of lifetime.
    TextShaping::releaseBuildMemory();
    GfxRenderer::releaseShapingFaces();
  }
  bool parseStarted = false;
  // Two-phase sliced parse, latched at the first parse call (so a build started in the
  // background stays on this path when the foreground resumes it with budget 0):
  //   (a) extract — EntryReader slices inflate the entry to tempPath on SD, then ALL
  //       ZIP state (ring + scratch + handles) is released;
  //   (b) parse — slices read tempPath and feed the visitor with no ZIP memory resident.
  // This keeps the inflate ring and the parser's layout working set from ever being
  // live at the same time, which is what made background builds impossible on ~68 KB
  // of reading heap. Blocking builds (budget 0 from the start) stream directly instead:
  // they run with the secondary framebuffer released and don't need the split or the
  // extra SD round-trip.
  bool useTempExtract = false;
  bool extractDone = false;
  // True when tempPath is the book-keyed HTML cache opened for READ (reused, not produced this
  // build): phase (a) is skipped and the cache is kept on cleanup rather than deleted.
  bool reusedHtml = false;
  FsFile tempFile;
  std::string tempPath;
  size_t tempBytesFed = 0;
  // Where readPreviewSource() is, and the quote open in the tag it is in.
  uint8_t previewStage = 0;
  StartTagEnd previewTagEnds;
  // Disk-backed book-level footnote preview lookup (footnotes.bin), opened at setup when
  // the build wants inline previews. Owned here so the visitor's non-owning pointer stays
  // valid across build slices.
  std::unique_ptr<FootnotePreviews::Lookup> footnotePreviewLookup;
  // Property hash of the params as requested by the caller, before any low-heap CSS
  // downgrade. Lets stepSectionBuild detect a stale partial build (variant changed)
  // without a heap-forced no-CSS build reading as a mismatch against its own request.
  uint32_t requestedHash = 0;
  // The book's style was asked for, and this build goes without it: the heap gate refused it, or the build with it got
  // no page.
  bool styleLeftOut = false;
  // There is a file under the name this one is to have: it is written beside that, under kRebuildSuffix.
  bool beside = false;
  // True once the between-phases step has run: note previews resolved and the layout parser
  // initialised. runBuildParse is re-entered on every slice, so without this the resolve would
  // re-scan the whole spine each time phase (b) yielded.
  bool visitorReady = false;
  // The note-preview resolve, which is itself sliced: it survives across yields until it reports
  // Done or Failed, and its destructor rolls back a half-written store if the build is abandoned
  // first. `previewResolveDone` covers the case where it finished but phase (b) has not started.
  std::unique_ptr<FootnotePreviews::Resolver> previewResolver;
  bool previewResolveDone = false;
  uint32_t previewResolveStartMs = 0;
  uint32_t previewResolveMs = 0;          // CPU actually spent resolving, summed across slices
  uint32_t previewResolveMaxSliceMs = 0;  // worst single slice — the number that says it slices
  // The pages on their way to `file`. A page is some 150 fields of a few bytes; this gathers them and sends them to
  // the card in whole sectors (BufferedFileWriter::writeWholeSectors). Made when the parse starts (runBuildParse, after
  // the note-preview resolve); until then the file holds only its header, and no page can be loaded. A page loaded
  // mid-build is sent first (loadPageFromActiveBuild), and runBuildFinalize sends the rest, with the tables behind the
  // pages, before it reads or patches the file. A build that never reaches finalize leaves a file nothing reads, so
  // what is still here then is dropped.
  std::optional<serialization::BufferedFileWriter> pageWriter;
  // Parse-result flags, set by runBuildParse and consumed by runBuildFinalize.
  bool streamOk = false;
  bool finalizeOk = false;
  bool parserStreamOk = false;
  // Coarse timing for the summary log; per-phase wall clock (parseMs accumulates across slices).
  uint32_t totalStartMs = 0;
  uint32_t setupMs = 0;
  uint32_t parseMs = 0;
};

const BuildArena* Section::activeBuildArena() const { return buildState_ ? buildState_->arena : nullptr; }

void Section::setOwnedBuildRegionBytes(const size_t bytes) { g_ownedBuildRegionBytes = bytes; }

// Out-of-line (see header): both need the complete BuildState type, and the dtor must
// not leave a partially written cache file behind when a Section dies with a build in
// flight (book close, activity exit) — its header was never patched with offsets.
Section::Section(const std::shared_ptr<Epub>& epub, const int spineIndex, GfxRenderer& renderer)
    : epub(epub), spineIndex(spineIndex), renderer(renderer) {}
Section::~Section() {
  takeBackTry();
  abortSectionBuild();
  if (preview_ != nullptr && !filePath.empty()) {
    if (file) file.close();
    Storage.remove(filePath.c_str());
  }
}

// Starts this spine's note-preview resolve. False means it could not even begin (OOM) — the
// caller treats that like a failed pass: the build goes on and the markers stay plain.
//
// The pass is SLICED from here on. It used to run to completion in this one call, which made its
// cost a property of the book rather than of the slice budget: a big chapter's link scan and a
// fat rearnotes document are both unbounded work on the loop task. Background-B ran it that way
// and could stall input for as long as the document took. FootnotePreviews::Resolver does the
// same work a chunk at a time so runBuildParse can spend its budget on it and yield, exactly as
// it does on the layout parse.
bool Section::beginInlineFootnotePreviewResolve(BuildState& st) {
  // Cheap when there is nothing to do: a spine whose notes were resolved in an earlier session
  // answers from its resolved bit and finishes on the first step, reading nothing.
  //
  // Pass A reads the XHTML this build just extracted, so it costs an SD read and a SAX walk with
  // no inflate. Only a note document that has never been streamed needs the archive, and that
  // one gets the build's arena when there is room — a sliced resolve would otherwise hold its
  // inflate ring on the reading heap across every page render in between.
  st.previewResolver = makeUniqueNoThrow<FootnotePreviews::Resolver>();
  if (!st.previewResolver) {
    return false;
  }
  const std::string banked = st.useTempExtract ? st.tempPath : std::string();
  BuildArena* const external = st.region();
  if (!st.previewResolver->begin(*epub, spineIndex, banked, external)) {
    st.previewResolver.reset();
    return false;
  }
  st.previewResolveStartMs = millis();
  return true;
}

// Wires the visitor to the store once the resolve has finished (however it finished): even a
// failed pass leaves earlier chapters' notes in place, and those still expand.
void Section::finishInlineFootnotePreviewResolve(BuildState& st) {
  if (!expandsNotes(st)) {
    return;
  }
  st.footnotePreviewLookup = makeUniqueNoThrow<FootnotePreviews::Lookup>();
  if (st.footnotePreviewLookup && st.footnotePreviewLookup->open(epub->getCachePath(), epub.get(), spineIndex)) {
    st.visitor->setInlineFootnotePreviews(st.footnotePreviewLookup.get());
  } else {
    // No notes anywhere in this book yet, else this build's markers stay plain, as after a failed pass.
    if (!st.footnotePreviewLookup || st.footnotePreviewLookup->unreadable()) footnotePreviewsUnresolved_ = true;
    st.footnotePreviewLookup.reset();
  }
  if (st.previewResolveMs > 0) {
    // Both numbers, because they answer different questions: the total is what the resolve costs
    // the build, the worst slice is whether it is actually slicing. The second is the one that
    // regresses silently — a document that never yields shows up here and nowhere else.
    LOG_INF("SCT", "createSectionFile spine=%d footnote previews resolved in %ums (worst slice %ums)", spineIndex,
            st.previewResolveMs, st.previewResolveMaxSliceMs);
  }
}

bool Section::resolveSpineStat(BuildState& st) {
  if (st.statResolved) return true;
  st.inflatedSize = 0;
  st.statValid = epub->getSpineItemStat(spineIndex, &st.spineStat);
  if (st.statValid) {
    st.inflatedSize = st.spineStat.uncompressedSize;
  } else if (!epub->getSpineItemInflatedSize(spineIndex, &st.inflatedSize)) {
    LOG_ERR("SCT", "Failed to get inflated size for %s", epub->getSpineItem(spineIndex).href.c_str());
    return false;
  }
  st.statResolved = true;
  return true;
}

bool Section::expandsNotes(const BuildState& st) const {
  // A TXT has no links, so no notes; the resolve would look for them in an archive.
  return st.params.inlineFootnotePreviews && epub->txtBook() == nullptr;
}

bool Section::isWholeHtml(FsFile& html, size_t& size) const {
  if (epub->txtBook() == nullptr) return size > 0 && html.size() == size;
  // The HTML of a TXT is as long as it comes out; until here `size` was its text's length.
  if (!TextBook::isWholeDocument(html)) return false;
  size = html.size();
  return true;
}

bool Section::beginTxtHtml(BuildState& st) {
  txt_source::Range range;
  st.txtWriter = makeUniqueNoThrow<TextBook::SpineWriter>();
  if (st.txtWriter && txt_source::parseHref(st.localPath, range) &&
      Storage.openFileForWrite("SCT", st.tempPath, st.tempFile) &&
      st.txtWriter->begin(*epub->txtBook(), range, st.tempFile)) {
    st.growChunkForExtract();
    return true;
  }
  LOG_ERR("SCT", "Could not start the HTML of %s", st.localPath.c_str());
  return false;
}

bool Section::htmlCacheReusable(const BuildState& st) const {
  const std::string htmlCachePath = getSectionHtmlCachePath();
  if (!Storage.exists(htmlCachePath.c_str())) return false;
  FsFile probe;
  if (!Storage.openFileForRead("SCT", htmlCachePath, probe)) return false;
  size_t size = st.inflatedSize;
  const bool reusable = isWholeHtml(probe, size);
  probe.close();
  return reusable;
}

Section::BuildPhaseResult Section::runBuildSetup(BuildState& st) {
  forgetPagesWithoutPictures();
  const BuildParams& p = st.params;
  st.propertyHash = calculatePropertyHash(p);
  if (preview_ != nullptr) preview_->end = UINT32_MAX;  // laid out before, it has that layout's
  std::string carriedHref;                              // its printed pages are this chapter's
  // Asked with the build's region: a heading file not banked yet is inflated there, not on the heap.
  // A page further on in the chapter does not show it.
  if ((preview_ == nullptr || preview_->fromStart()) &&
      carriesPreviousOf(*epub, spineIndex, p.verticalText, st.region())) {
    const BookMetadataCache::SpineEntry heading = epub->getSpineItem(spineIndex - 1);
    st.carry.spine = spineIndex - 1;
    carriedHref = heading.href;
    st.carry.inflatedSize = heading.zipUncompressedSize;
    // A fact about the book, whatever becomes of this build: the chapter counter drawn while it runs already counts
    // the heading file as no page.
    SpinePageIndex::recordCarried(epub->getCachePath(), {st.requestedHash, SECTION_FILE_VERSION},
                                  epub->getSpineItemsCount(), st.carry.spine);
  }
  const auto fileKey = [&st](const uint32_t hash) { return st.carry.spine >= 0 ? carryingHash(hash) : hash; };
  const uint32_t fileHash = fileKey(st.propertyHash);
  filePath = preview_ != nullptr ? getPreviewFilePath() : getSectionFilePath(fileHash);
  layoutFingerprint_ = layoutFingerprintOf(fileHash);
  carriesHeading_ = st.carry.spine >= 0;

  st.localPath = epub->getSpineItem(spineIndex).href;
  SCT_TRACE_HEAP(spineIndex, "build_start");
  LOG_INF("SCT", "createSectionFile spine=%d start: %s (free=%lu)", spineIndex, st.localPath.c_str(),
          esp_get_free_heap_size());

  // Create this spine's cache bucket (and the spines/ root) if they don't exist. One just made has nothing in it.
  if (Storage.mkdir(Epub::spineCacheDir(epub->getCachePath(), spineIndex).c_str())) nothingThere_ = true;
  if (preview_ == nullptr && !nothingThere_) {
    if (st.styleLeftOut) {
      // A whole chapter with the style is what the reader asked for, whatever else it lacks; and one without it that
      // lacks nothing else would only be written again.
      const auto styled = keptLayoutAt(getSectionFilePath(fileKey(st.requestedHash)));
      const bool styledStays = styled && styled->whole();
      const auto plain = styledStays ? std::nullopt : keptLayoutAt(filePath);
      if (styledStays || (plain && plain->whole() && plain->losses(/*withStyle=*/false) == 0)) {
        LOG_INF("SCT", "spine=%d: not laid out without the book's style; the %u pages there are stay (styled=%d)",
                spineIndex, static_cast<unsigned>(styledStays ? styled->pages : plain->pages), styledStays ? 1 : 0);
        return BuildPhaseResult::Failed;
      }
    }
    st.beside = Storage.lookUp(filePath.c_str()) != HalStorage::Found::No;
    if (st.beside) filePath += kRebuildSuffix;
  }

  // Get inflated size up-front so the parser can choose progress granularity. Resolve the
  // spine's ZIP stat once here (via Epub's per-book cache) and reuse it for the parse's
  // EntryReader::open, so we scan the central directory once per book instead of once per
  // spine open (the compile's dominant cost, measured). uncompressedSize doubles as the
  // inflated size — no separate getSpineItemInflatedSize scan.
  const uint32_t phaseSetupStart = millis();
  if (!resolveSpineStat(st)) {
    return BuildPhaseResult::Failed;
  }

  // Reset build state — createSectionFile may be called on a Section that previously
  // loaded a cache (e.g. fallback no-CSS file). pageCount must start at 0 so that
  // onPageComplete() numbering and paragraphLutPerPage stay in lockstep.
  // "Previously loaded" is the exception, not the rule: on a first build this handle has never
  // been opened, and closing one of those asserts inside the HAL.
  if (file) file.close();
  pageCount = 0;
  this->lut.clear();
  lutFileOffset_ = 0;  // the old file's: with it the new file's pages were looked up at that place
  forgetPageLabels();
  embeddedStyleFallback = false;
  cssLowHeapDegraded_ = false;
  footnotePreviewsUnresolved_ = false;
  cutForHeap_ = false;
  triedAgain_ = false;
  imageHeaderDegraded_ = false;
  tableRowDegraded_ = false;
  shapingDegraded_ = false;
  simplified_ = false;
  request_ = p.verticalText;
  vertical_ = false;

  if (!Storage.openFileForWrite("SCT", filePath, file)) {
    cardRefused_ = true;
    return BuildPhaseResult::Failed;
  }
  writeSectionFileHeader(p.fontId, p.lineCompression, p.extraParagraphSpacing, p.paragraphAlignment, p.viewportWidth,
                         p.viewportHeight, p.hyphenationEnabled, p.embeddedStyle, p.bionicReadingEnabled,
                         p.imageRendering, p.verticalText, p.codeStyle);
  st.lut.clear();
  // One u32 per page, appended by the completePageFn below across the whole parse. Pre-sized for
  // the same reason as the parser's paragraph LUT — see estimatePagesForSpine and
  // docs/memory-allocation-strategy.md §9.6. Best effort: without the block the first page
  // allocates a small chunk instead, and a chapter past the estimate grows in chunks either way.
  st.lut.reserve(estimatePagesForSpine(sourceBytes(st)));

  // Derive the content base directory and image cache path prefix for the parser
  size_t lastSlash = st.localPath.find_last_of('/');
  st.contentBase = (lastSlash != std::string::npos) ? st.localPath.substr(0, lastSlash + 1) : "";
  st.imageBasePath = getImageBasePath();

  st.cssParser = nullptr;
  if (p.embeddedStyle) {
    st.cssParser = epub->getCssParser();
    if (st.cssParser) {
      // Phase-2: a build running in the BORROWED secondary framebuffer (external arena) has
      // ~52 KB less heap than a released build, so resolve CSS out of the arena instead of the
      // heap — resident {hash,style} ruleset when it fits, else an arena-backed index — with the
      // hot cache off and a lower floor, so the resolver doesn't self-degrade and force a
      // released rebuild. Set deterministically (not just when external) so the shared per-epub
      // parser never carries a stale lean flag into an owned/heap-backed build.
      st.cssParser->setIndexArena(st.region());
      // Lean resolve unconditionally, not just for arena builds. It does exactly two things:
      // skip the hot-rule LRU, and drop the resolver's self-protection floor from
      // MIN_FREE_HEAP_FOR_CSS (40 KB) to LEAN_MIN_FREE_HEAP_FOR_CSS (24 KB).
      //
      // The hot LRU cannot hit during a build, structurally: ChapterHtmlSlimParser memoises
      // resolved styles on tag and class in cssStyleCache_ BEFORE calling resolveStyle
      // (ChapterHtmlSlimParser.cpp), so the resolver only ever sees the FIRST occurrence of each
      // distinct key. A second-occurrence cache downstream of a first-occurrence filter has
      // nothing to catch. Measured on three books with the LRU enabled (heap-backed host runs):
      // hotHits=0 on every spine — alice 341 calls, kings-avatar 24, small-gods 17.
      //
      // So the LRU was pure cost: ~100 B/entry × 128 entries of heap growth, and 16 KB of extra
      // resolver floor to accommodate it. Dropping it makes the disk-backed path — sparse index
      // (8 B/rule) + on-demand seek + negative cache — the single CSS strategy on every build
      // path, instead of only the borrowed one.
      st.cssParser->setLeanResolve(true);
      if (!st.cssParser->loadFromCache(CssParser::LateRules::WhenNeeded)) {  // see scopeStylesheets
        // No memory for the rules, or the card did not read. The chapter goes without styles the book has (a lookup
        // that loads them after all resolves against every sheet), and cached as complete it stayed that way: degraded,
        // the reader builds it once more. Without a rules cache (stylesheets too long for this board's memory) there is
        // nothing to miss, and it is as complete as it gets; a stale one is gone by now, and the next open compiles the
        // stylesheets and lays the chapters out again (Epub::load).
        st.cssUnscoped = st.cssParser->hasCache();
        LOG_ERR("SCT", "spine=%d: the CSS rules did not load%s", spineIndex,
                st.cssUnscoped ? "; cached CSS-degraded" : "");
      }
      st.cssParser->resetResolveStats();
    }
  }

  // The spine's TOC anchors, so the parser can insert page breaks at chapter boundaries, packed "id\0id\0..." in one
  // block: how many there are is the book's to say (a book that is one XHTML file puts every TOC entry in one spine),
  // and a vector of strings grew with it. A page break and navigation hang on each, so none is dropped: with no room
  // for the pool the build does not start. The parser keeps a view of it, so it lives as long as the build does.
  // Where they start no page they only name the chapter of a page while the build runs (getTocIndexForPage), which is
  // no reason to stop it.
  const bool tocAnchorsStartPages = epub->tocAnchorsStartPages();
  if (!st.takeTocAnchorPool(*epub, spineIndex)) {
    if (tocAnchorsStartPages) {
      LOG_ERR("SCT", "spine=%d: no room for the %u-byte TOC anchor pool; the build does not start", spineIndex,
              static_cast<unsigned>(st.tocAnchorPoolBytes));
      abortSectionBuild();  // the section file is open: closes and removes it; `st` is gone
      return BuildPhaseResult::Failed;
    }
    st.tocAnchorPoolBytes = 0;  // there is no pool to view
  }

  // The visitor's completePageFn captures &st.lut: BuildState lives in a stable unique_ptr,
  // so this reference is valid for the visitor's whole lifetime, including across slices.
  st.visitor = makeUniqueNoThrow<ChapterHtmlSlimParser>(
      epub, renderer, p.fontId, p.lineCompression, p.extraParagraphSpacing, p.paragraphAlignment, p.viewportWidth,
      p.viewportHeight, p.hyphenationEnabled, p.fontSizeNormalization, p.bionicReadingEnabled,
      [this, &st](std::unique_ptr<Page> page) {
        // The page's LUT entry first: a page written without one could never be loaded, and
        // pageCount would run ahead of the table. Refused (no chunk for it), the page is not
        // written and the parser stops the build there, keeping the pages before it.
        if (!st.lut.push_back(0)) {
          LOG_ERR("SCT", "No room in the page LUT for page %u; the build stops here", pageCount);
          return false;
        }
        st.lut.back() = this->onPageComplete(std::move(page), *st.pageWriter);
        return true;
      },
      p.embeddedStyle, st.contentBase, st.imageBasePath, p.imageRendering,
      std::string_view(st.tocAnchorPool, st.tocAnchorPoolBytes), st.progressFn, st.cssParser, epub->getImageManifest());
#ifdef SECTION_SETUP_FAULT_INJECTION
  if (sectionSetupFaults().refuseParser) st.visitor.reset();
#endif
  if (!st.visitor) {
    LOG_ERR("SCT", "spine=%d: no %u bytes for the chapter parser; the build does not start", spineIndex,
            static_cast<unsigned>(sizeof(ChapterHtmlSlimParser)));
    abortSectionBuild();  // the section file is open: closes and removes it; `st` is gone
    return BuildPhaseResult::Failed;
  }
  st.visitor->setTocAnchorsStartPages(tocAnchorsStartPages);
  st.visitor->setTocStarts(st.tocStarts);
  // The carried heading file's printed pages too: they land on its heading, at the top of the first page.
  st.visitor->pageList().open(epub->getCachePath(), st.localPath, carriedHref);
  st.visitor->setFontSizeLadder(p.fontSizeLadder);
  st.visitor->setBookLineHeight(p.bookLineHeightFloor, p.lineHeightEmPx);
  st.visitor->setWidowOrphanControl(p.widowOrphanControl);
  st.visitor->setCodeStyle(p.codeStyle);
  st.visitor->setParagraphIndent(p.paragraphIndent);
  if (p.embeddedStyle) st.visitor->setBodySizePct(p.bodySizePct);
  if (p.embeddedStyle && p.fontFamilies) st.visitor->setFontFamilies(*p.fontFamilies);
  if (p.backupFonts && p.backupFonts->count != 0) st.visitor->setBackupFonts(*p.backupFonts);
  // The ids and the printed pages stream to the card as they are found rather than accumulating in the parser; the
  // finalizer below makes the section file's two maps of them.
  st.visitor->setMarkSpillPath(getMarkSpillPath());
  // Only the lent framebuffer region has room for the parser's SAX state (~10 KB) on top of the
  // build's own use; the owned heap arena is 10 KB in total and would just move the block.
  if (st.region()) st.visitor->setBuildArena(st.region());
  st.visitor->setSourceAhead(&st.fed);
  // The book's language decides its typography (TypographyProfile.h): hyphenation patterns, CJK punctuation widths,
  // the CJK grid.
  const TypographyProfile typography = TypographyProfile::forLanguage(epub->getLanguage());
  Hyphenator::setLanguageHyphenator(typography.hyphenator);
  st.visitor->setTypography(typography);
  // The section decides its writing mode at <body>, before any block is laid out (ChapterHtmlSlimParser::decideFrame).
  st.visitor->setVerticalText(p.verticalText, epub->pageProgression());

  // Inline footnote previews are NOT wired up here: the note text this spine needs may not be
  // in the store yet, and resolving it needs the spine's inflated XHTML — which phase (a) is
  // about to produce. See resolveInlineFootnotePreviews(), called between the phases.

  // The layout parser is NOT initialised here. Its yxml state is ~10 KB, and the note-preview
  // resolve that runs between the phases needs a SAX parser of its own; initialising this one
  // first would put both on the heap at once for no reason. See runBuildParse. The page writer and
  // the body-size census are taken there too, for the same reason.
  st.setupMs = millis() - phaseSetupStart;
  if (st.arena) st.laneSetup = static_cast<uint32_t>(st.arena->used());
  SCT_TRACE_HEAP(spineIndex, "after_setup");
  LOG_INF("SCT", "createSectionFile spine=%d setup done: %ums (inflatedSize=%u free=%lu)", spineIndex, st.setupMs,
          static_cast<uint32_t>(st.inflatedSize), esp_get_free_heap_size());
  return BuildPhaseResult::Ok;
}

bool Section::prepareCarry(BuildState& st) {
  BuildState::Carry& carry = st.carry;
  // Banked as its own build would leave it, if it is not yet; its ring from the region when there is room. The same
  // scan reads the stylesheets its head links, resolved against the chapter's folder, which a carried heading file
  // shares in the books that have one (calibre's split siblings); in another folder a relative link may name a path
  // the table does not know, and the build then resolves against every sheet.
  HeadingCarry::Scanner scan;
  char linkValues[256];
  carry.links = {st.cssParser, st.contentBase};
  const HeadingCarry::LinkHook hook{&CssParser::addLink, &carry.links, linkValues, sizeof(linkValues)};
  if (st.cssParser != nullptr) scan.setLinkHook(&hook);
  if (!HeadingCarry::scanSpine(*epub, carry.spine, carry.inflatedSize, scan, st.region(), /*bankIt=*/true) ||
      scan.finish() == HeadingCarry::Shape::Other) {
    LOG_ERR("SCT", "spine=%d: carrying %d failed (%d)", spineIndex, carry.spine, 0);
    return false;
  }
  carry.begin = scan.bodyBegin();
  carry.end = scan.bodyEnd();
  carry.ready = true;
  LOG_INF("SCT", "spine=%d carries %d", spineIndex, carry.spine);
  return true;
}

bool Section::scopeStylesheets(BuildState& st) {
  if (!readStylesheetScope(st)) return false;
  // A stylesheet over 128 KB can hold most of the book's rules, and be one that few chapters link or none: its rules
  // are loaded for those alone, 12 KB for the index and the time to read them.
  if (st.cssParser != nullptr && !st.cssUnscoped && st.cssParser->lateRulesNeeded() && !st.cssParser->loadLateRules()) {
    LOG_ERR("SCT", "spine=%d: the rules of a long stylesheet did not load; cached CSS-degraded", spineIndex);
    st.cssUnscoped = true;
  }
  return true;
}

bool Section::readStylesheetScope(BuildState& st) {
  CssParser* const css = st.cssParser;
  // A table of the book's sheets the heap refused: every sheet applies, which is not this chapter's style. Cached as
  // scoped, it was never rebuilt (#843); degraded, the reader rebuilds it when the heap has the table's few hundred
  // bytes, which loadFromCache asks for again.
  if (css != nullptr && css->sheetTableRefused()) {
    LOG_ERR("SCT", "spine=%d: no heap for the stylesheet table; resolves against every sheet, cached CSS-degraded",
            spineIndex);
    st.cssUnscoped = true;
    return true;
  }
  // With one sheet or none every chapter resolves alike, and the head is not read.
  if (css == nullptr || css->sheetRanges().size() < 2) return true;
  // The head's links, through the scanner the heading carry reads files with (comments, CDATA, quoted values, prefixed
  // names); their values in a 256 B buffer here, the file through its 256 B window. A head not read whole cannot be
  // scoped.
  CssParser::SheetLinks links{css, st.contentBase};
  char linkValues[256];
  const HeadingCarry::LinkHook hook{&CssParser::addLink, &links, linkValues, sizeof(linkValues)};
  HeadingCarry::Scanner scan;
  scan.setLinkHook(&hook);
  if (!HeadingCarry::scanHead(st.tempFile, scan)) links.unknown = true;
  if (!st.tempFile.seek(0)) {
    LOG_ERR("SCT", "Failed to read extracted XHTML from %s", st.tempPath.c_str());
    return false;
  }
  // The heading file laid out first is part of the build: its sheets too (prepareCarry read them). One that links
  // none resolves against every sheet, and so does the build.
  if (st.carry.spine >= 0) {
    links.sheets |= st.carry.links.sheets;
    links.unknown = links.unknown || st.carry.links.unknown || st.carry.links.sheets == 0;
  }
  const unsigned sheets = static_cast<unsigned>(css->sheetRanges().size());
  const unsigned inScope = css->scopeToSheets(links);
  LOG_INF("SCT", "spine=%d resolves against %u of %u stylesheets", spineIndex, inScope != 0 ? inScope : sheets, sheets);
  return true;
}

size_t Section::sourceBytes(const BuildState& st) const {
  return preview_ != nullptr ? std::min<size_t>(st.inflatedSize, 4 * PARSE_CHUNK_BYTES) : st.inflatedSize;
}

int Section::readPreviewSource(BuildState& st) {
  const PagePreview& preview = *preview_;
  if (preview.fromStart()) return st.tempFile.read(st.chunkBuf, PARSE_CHUNK_BYTES);
  // previewStage: 0 the document's head, 1..tagCount the open elements' start tags, then the page's text.
  if (st.previewStage == 0 && st.tempBytesFed == preview.tags[0].begin) st.previewStage = 1;
  if (st.previewStage == 0) {
    return st.tempFile.read(st.chunkBuf, std::min<size_t>(PARSE_CHUNK_BYTES, preview.tags[0].begin - st.tempBytesFed));
  }
  if (st.previewStage > preview.tagCount) return st.tempFile.read(st.chunkBuf, PARSE_CHUNK_BYTES);
  // One tag, to its '>' outside a quoted value; a longer one than the buffer in pieces.
  const int got = st.tempFile.read(st.chunkBuf, PARSE_CHUNK_BYTES);
  for (int i = 0; i < got; ++i) {
    if (!st.previewTagEnds(static_cast<char>(st.chunkBuf[i]))) continue;
    const uint32_t next = st.previewStage == preview.tagCount ? preview.begin : preview.tags[st.previewStage].begin;
    st.previewStage++;
    return st.tempFile.seek(next) ? i + 1 : -1;
  }
  return got;
}

Section::BuildPhaseResult Section::runBuildParse(BuildState& st, const uint32_t budgetMs) {
  const uint32_t sliceStart = millis();
  const auto overBudget = [&] { return budgetMs != 0 && millis() - sliceStart >= budgetMs; };
  const auto yieldSlice = [&] {
    st.parseMs += millis() - sliceStart;
    // A mid-build page draw can run before the next slice; let the parser drop what it can.
    if (st.visitor) st.visitor->onSliceYield();
    return BuildPhaseResult::More;
  };
  bool streamFailed = false;

  if (!st.parseStarted) {
    st.parseStarted = true;
    // The parse always feeds the visitor from a temp SD file (phase b); chunkBuf is its read
    // buffer, so allocate it whether the cached HTML is reused or produced now.
    if (!st.allocChunk()) {
      LOG_ERR("SCT", "Failed to allocate parse chunk buffer (free=%lu)", esp_get_free_heap_size());
      streamFailed = true;
    }
    if (st.arena) st.arena->beginLane();  // extraction lane: ring + grow block, on top of setup

    // Book-keyed unzipped-HTML cache (adapted from crosspoint-reader PR #2452 by GitHub user
    // itsthisjustin): the spine's
    // inflated XHTML keyed on the spine alone, NOT on render properties. If a valid one exists,
    // read it directly and skip the (multi-second on a big spine) ZIP inflation — the win across
    // settings changes and rebuilds. A size mismatch means it is stale/partial (e.g. interrupted
    // by power loss); drop it and re-inflate.
    const std::string htmlCachePath = getSectionHtmlCachePath();
    if (!streamFailed && Storage.exists(htmlCachePath.c_str()) &&
        Storage.openFileForRead("SCT", htmlCachePath, st.tempFile)) {
      if (isWholeHtml(st.tempFile, st.inflatedSize)) {
        st.useTempExtract = true;
        st.extractDone = true;  // phase (a) inflation skipped
        st.reusedHtml = true;   // keep the cache on cleanup rather than deleting it
        st.tempPath = htmlCachePath;
        st.dropZipArena();  // a ring claimed early in startBuild is not needed on this path
        LOG_INF("SCT", "createSectionFile spine=%d reusing cached HTML (%u bytes, free=%lu)", spineIndex,
                static_cast<uint32_t>(st.inflatedSize), esp_get_free_heap_size());
      } else {
        st.tempFile.close();
        Storage.remove(htmlCachePath.c_str());
      }
    }

    // No usable cache: inflate the entry to the book-level HTML cache (phase a) so it is produced
    // once and reused thereafter. Always two-phase now (even the blocking path) so every build
    // populates the cache; the inflate ring is released before parsing, so the blocking path —
    // which runs with the secondary framebuffer released — stays within heap.
    if (!streamFailed && !st.reusedHtml && epub->txtBook() != nullptr) {
      st.useTempExtract = true;
      st.tempPath = htmlCachePath;
      streamFailed = !beginTxtHtml(st);
    } else if (!streamFailed && !st.reusedHtml) {
      st.useTempExtract = true;
      // Heap, not stack: must survive across slices. Ring (≤32 KB, sized to the entry) +
      // PARSE_CHUNK_BYTES scratch — net-neutral vs the old one-shot path.
      st.zip.reset(new (std::nothrow) ZipFile(epub->getPath()));
      if (st.zip) {
        epub->primeZip(*st.zip);  // reuse the book's cached EOCD details (skip the rescan)
        const size_t zipArenaBytes = zipArenaBytesFor(st.inflatedSize);
        // External region (borrowed framebuffer) with room for the ZIP scope:
        // host readBuf + ring directly in the main arena — the whole extract
        // phase then touches the heap not at all.
        if (st.region() && st.arena->capacity() - st.arena->used() >= zipArenaBytes + EXTRACT_CHUNK_BYTES) {
          st.sharedZipScope = true;
          st.reader.reset(new (std::nothrow) ZipFile::EntryReader(*st.zip, PARSE_CHUNK_BYTES, st.arena));
        } else {
          // Heap-backed: one entry-sized block for the reader's readBuf + ring,
          // alive only through phase (a) — a single scope the reader releases.
          // Usually claimed already, first thing in startBuild (see there).
          if (!st.zipArena) st.zipArena = makeUniqueNoThrow<BuildArena>(zipArenaBytes);
          if (st.zipArena && st.zipArena->valid()) {
            st.reader.reset(new (std::nothrow) ZipFile::EntryReader(*st.zip, PARSE_CHUNK_BYTES, st.zipArena.get()));
          } else {
            LOG_ERR("SCT", "Failed to allocate ZIP arena (%u bytes, free=%lu)", static_cast<uint32_t>(zipArenaBytes),
                    esp_get_free_heap_size());
            st.zipArena.reset();
          }
        }
      }
      if (!st.reader) {
        LOG_ERR("SCT", "Failed to allocate entry reader (%u bytes scratch, free=%lu)",
                static_cast<uint32_t>(PARSE_CHUNK_BYTES), esp_get_free_heap_size());
        streamFailed = true;
      } else {
        // Prefer the stat resolved in setup (skips the per-spine central-directory scan);
        // fall back to the by-name open when the cache was unavailable for this spine.
        const bool opened = st.statValid ? st.reader->open(st.spineStat)
                                         : st.reader->open(FsHelpers::normalisePath(st.localPath).c_str());
        if (!opened) {
          streamFailed = true;  // EntryReader::open already logged the cause
        } else {
          // The inflate ring is now allocated (open() took its ~32 KB contiguous block first). Only
          // now grow the extraction feed buffer, so a bigger buffer draws from the remainder and can
          // never starve the ring (the OOM->blocking regression this replaced). Best-effort: on
          // failure the 1 KB buffer is kept and extraction runs slower. Shrunk back after phase (a).
          // Arena scoping lives inside the method.
          st.growChunkForExtract();
        }
      }
      if (!streamFailed) {
        st.tempPath = htmlCachePath;
        if (!Storage.openFileForWrite("SCT", st.tempPath, st.tempFile)) {
          cardRefused_ = true;
          streamFailed = true;
        }
      }
    }
  }

  // Phase (a), sliced path only: inflate the entry to a temp SD file, then release all
  // ZIP state. Keeps the ring and the parser's layout working set temporally disjoint.
  if (!streamFailed && st.useTempExtract && !st.extractDone) {
    bool done = false;
#ifdef BENCH_EXTRACT_PROFILE
    LOG_INF("SCT", "spine=%d EXTRACTPROF prelude=%ums (zip open + entry seek + file open)", spineIndex,
            static_cast<uint32_t>(millis() - sliceStart));
    uint32_t inflateUs = 0, writeUs = 0;
#endif
    while (st.txtWriter && !done) {
      if (!st.txtWriter->step(st.chunkBuf, st.extractCap, &done)) {
        cardRefused_ = true;  // it reads the text from the card and writes the HTML to it, and nothing else can fail
        streamFailed = true;
        break;
      }
      if (!done && overBudget()) {
        return yieldSlice();
      }
    }
    if (st.txtWriter && !streamFailed) st.inflatedSize = st.tempFile.position();
    while (!st.txtWriter && !done) {
      size_t produced = 0;
#ifdef BENCH_EXTRACT_PROFILE
      const int64_t ti = esp_timer_get_time();
#endif
      if (!st.reader->step(st.chunkBuf, st.extractCap, &produced, &done)) {
        streamFailed = true;
        break;
      }
#ifdef BENCH_EXTRACT_PROFILE
      inflateUs += static_cast<uint32_t>(esp_timer_get_time() - ti);
      const int64_t tw = esp_timer_get_time();
#endif
      if (produced > 0 && st.tempFile.write(st.chunkBuf, produced) != produced) {
        LOG_ERR("SCT", "Failed to write extracted XHTML to %s", st.tempPath.c_str());
        cardRefused_ = true;
        streamFailed = true;
        break;
      }
#ifdef BENCH_EXTRACT_PROFILE
      writeUs += static_cast<uint32_t>(esp_timer_get_time() - tw);
#endif
      if (!done && overBudget()) {
        return yieldSlice();
      }
    }
#ifdef BENCH_EXTRACT_PROFILE
    LOG_INF("SCT", "spine=%d EXTRACTPROF inflate=%ums sd_write=%ums", spineIndex, inflateUs / 1000, writeUs / 1000);
    const int64_t tClose = esp_timer_get_time();
#endif
    if (!streamFailed && !st.txtWriter && st.reader->bytesProduced() != st.inflatedSize) {
      LOG_ERR("SCT", "Decompressed size mismatch (expected %u, got %u)", static_cast<uint32_t>(st.inflatedSize),
              static_cast<uint32_t>(st.reader->bytesProduced()));
      streamFailed = true;
    }
    st.txtWriter.reset();
    // Release the extraction scope before closing the nested ZIP block, so the
    // reader's arena block stays the newest live reservation (LIFO release order).
    if (!st.shrinkChunkAfterExtract()) {
      LOG_ERR("SCT", "Failed to release extraction buffer block");
      streamFailed = true;
    }
    st.reader.reset();
    st.zip.reset();
    st.dropZipArena();
    if (st.arena) st.laneExtract = static_cast<uint32_t>(st.arena->laneHighWater());
    st.tempFile.flush();
    st.tempFile.close();
    st.extractDone = true;
    if (!streamFailed) {
      if (!Storage.openFileForRead("SCT", st.tempPath, st.tempFile)) {
        streamFailed = true;
      } else {
#ifdef BENCH_EXTRACT_PROFILE
        LOG_INF("SCT", "spine=%d EXTRACTPROF fileops=%ums (flush/close/reopen)", spineIndex,
                static_cast<uint32_t>((esp_timer_get_time() - tClose) / 1000));
#endif
        SCT_TRACE_HEAP(spineIndex, "after_extract");
        LOG_INF("SCT", "createSectionFile spine=%d extracted %u bytes to temp (free=%lu)", spineIndex,
                static_cast<uint32_t>(st.inflatedSize), esp_get_free_heap_size());
        if (overBudget()) {
          return yieldSlice();
        }
      }
    }
  }

  // The heading file this one carries: banked and found once, before the parse. A few KB, so within one slice.
  if (!streamFailed && st.extractDone && st.carry.spine >= 0 && !st.carry.ready && !prepareCarry(st)) {
    streamFailed = true;
  }

  // The gap between the phases: the whole document is on SD, and ALL ZIP state was just
  // released, so this is both the only moment the note text can be resolved from a local file
  // and the widest the heap gets during a build. Preview text is a layout input — it changes
  // line breaking — so it has to be in place before the visitor sees the first byte, or this
  // spine would be cached under the previews-on hash while showing bare markers.
  //
  // The resolve's SAX parser is created and destroyed inside this block, and the layout parser
  // is only initialised after it: ~10 KB of yxml state each, and never both at once. Guarded to
  // run a single time — phase (b) yields per slice and re-enters from the top of this function.
  if (!streamFailed && !st.visitorReady) {
    // Resolve the note previews first, in slices. The resolver is created once and survives
    // across yields in BuildState; `previewResolveDone` is what makes this whole block one-shot
    // for the resolve while runBuildParse re-enters from the top on every slice.
    if (expandsNotes(st) && !st.previewResolveDone) {
      if (!st.previewResolver && !beginInlineFootnotePreviewResolve(st)) {
        LOG_ERR("SCT", "Could not start the footnote resolve for spine %d; markers stay plain", spineIndex);
        footnotePreviewsUnresolved_ = true;
        st.previewResolveDone = true;
      }
      const uint32_t resolveSliceStart = millis();
      while (st.previewResolver) {
        const FootnotePreviews::Resolver::Step rs = st.previewResolver->step();
        if (rs == FootnotePreviews::Resolver::Step::More) {
          if (!overBudget()) {
            continue;
          }
          // Out of budget mid-resolve: bank what this slice cost and hand the loop task back.
          // The resolver keeps its position, so the next slice picks up inside the same document.
          const uint32_t spent = millis() - resolveSliceStart;
          st.previewResolveMs += spent;
          st.previewResolveMaxSliceMs = std::max(st.previewResolveMaxSliceMs, spent);
          return yieldSlice();
        }
        if (rs == FootnotePreviews::Resolver::Step::Failed) {
          // The store is untouched — the resolver rolled its append back — so the only cost is
          // that some notes in THIS build stay plain markers until the spine is built again.
          // Deliberately not fatal: a chapter that renders with unexpanded markers is worth far
          // more to the reader than a chapter that fails. Latched so a background caller can
          // throw the result away instead, and written into the file, so that the reader builds one
          // it kept once more — the cache is keyed "previews on" either way.
          footnotePreviewsUnresolved_ = true;
          LOG_ERR("SCT", "Footnote previews unresolved for spine %d; markers stay plain in this build", spineIndex);
        }
        st.previewResolver.reset();
        st.previewResolveDone = true;
      }
      const uint32_t spent = millis() - resolveSliceStart;
      st.previewResolveMs += spent;
      st.previewResolveMaxSliceMs = std::max(st.previewResolveMaxSliceMs, spent);
    }
    st.visitorReady = true;
    finishInlineFootnotePreviewResolve(st);
    // Before setup(), which makes the first style lookups (the body's font size). A file that cannot be rewound fails
    // the stream before the parser is set up, as a failed extraction does.
    if (!scopeStylesheets(st)) {
      streamFailed = true;
    } else {
      // The page writer's buffer and the body-size census are taken now rather than at setup: the extraction and the
      // note-preview resolve above use neither, and on a heap-backed build the resolve can be the build's heap peak.
      // Nothing touches the section file between its header and here, so the writer starts where it did, at the
      // header's end; no page can complete before setup() below starts the parser's first text block.
      st.pageWriter.emplace(file, PAGE_WRITE_BUFFER_BYTES);
      if (!st.pageWriter->buffered()) {
        LOG_INF("SCT", "createSectionFile spine=%d: no %u-byte block for the page writer, pages go out field by field",
                spineIndex, static_cast<unsigned>(PAGE_WRITE_BUFFER_BYTES));
      }
      // Counted afresh by each build: one build's text is the sample, and a retry without the book's style counts
      // nothing, its sizes not being the book's. Without the memory the build lays out as ever and counts nothing; the
      // next one counts. Handed to the parser before setup(), as it asks.
      const BuildParams& p = st.params;
      if (p.measureBodySize && p.embeddedStyle && p.fontSizeNormalization) {
        st.bodySizeCensus = makeUniqueNoThrow<BodySize::Census>();
        if (!st.bodySizeCensus) LOG_ERR("SCT", "spine=%d: no memory for the body size census", spineIndex);
      }
      st.visitor->setBuildCensus(st.bodySizeCensus.get());
      if (!st.visitor->setup(sourceBytes(st))) {
        LOG_ERR("SCT", "Failed to set up chapter parser");
        file.close();
        Storage.remove(filePath.c_str());
        if (st.cssParser) {
          st.cssParser->clear();
        }
        return BuildPhaseResult::Failed;
      }
      if (preview_ != nullptr) st.visitor->resumeAt(*preview_);
      if (st.arena) {
        st.laneResident = static_cast<uint32_t>(st.arena->used());
        st.arena->beginLane();  // parse lane: page blocks, font slots, the mid-build draw block
      }
    }
  }

  // Phase (b): feed the visitor — from the temp file (sliced path, no ZIP state live)
  // or straight from the inflate stream (blocking path).
  if (!streamFailed) {
    if (st.useTempExtract) {
#ifdef BENCH_EXTRACT_PROFILE
      uint32_t sdReadUs = 0, visitorUs = 0;
#endif
      using CarryStage = BuildState::Carry::Stage;
      BuildState::Carry& carry = st.carry;
      while (true) {
        if (carry.stage == CarryStage::Carried) {
          // The heading file's body content, fed as this file's first (ChapterHtmlSlimParser::beginCarried).
          const uint32_t left = carry.end - carry.begin - carry.fed;
          if (left == 0) {
            carry.file.close();
            st.visitor->endCarried();
            carry.stage = CarryStage::Rest;
            continue;
          }
          const int got = carry.file.read(st.chunkBuf, std::min<size_t>(left, PARSE_CHUNK_BYTES));
          if (got > 0) st.fed.feeding(carry.file, carry.begin + carry.fed, static_cast<size_t>(got));
          if (got <= 0 || st.visitor->write(st.chunkBuf, static_cast<size_t>(got)) != static_cast<size_t>(got)) {
            LOG_ERR("SCT", "spine=%d: carrying %d failed (%d)", spineIndex, carry.spine, 1);
            streamFailed = true;
            break;
          }
          carry.fed += static_cast<uint32_t>(got);
          if (overBudget()) {
            return yieldSlice();
          }
          continue;
        }
#ifdef BENCH_EXTRACT_PROFILE
        const int64_t tr = esp_timer_get_time();
#endif
        const auto pieceAt = static_cast<uint32_t>(st.tempFile.position());
        int n = preview_ != nullptr ? readPreviewSource(st) : st.tempFile.read(st.chunkBuf, PARSE_CHUNK_BYTES);
#ifdef BENCH_EXTRACT_PROFILE
        sdReadUs += static_cast<uint32_t>(esp_timer_get_time() - tr);
#endif
        if (n < 0) {
          LOG_ERR("SCT", "Failed to read extracted XHTML from %s", st.tempPath.c_str());
          streamFailed = true;
          break;
        }
        if (n == 0) {
          if (carry.spine >= 0 && carry.stage != CarryStage::Rest) {
            LOG_ERR("SCT", "spine=%d: carrying %d failed (%d)", spineIndex, carry.spine, 2);
            streamFailed = true;
          }
          break;
        }
        bool startCarry = false;
        if (carry.spine >= 0 && carry.stage == CarryStage::Prefix) {
          // Up to this file's <body ...> start tag; what follows it is read again once the heading file is in.
          const size_t through = carry.bodyStart.feedThroughBodyStart(st.chunkBuf, static_cast<size_t>(n));
          if (carry.bodyStart.bodyStarted()) {
            n = static_cast<int>(through);
            const std::string banked = sectionHtmlCachePath(epub->getCachePath(), carry.spine);
            if (!st.tempFile.seek(st.tempBytesFed + through) || !Storage.openFileForRead("SCT", banked, carry.file) ||
                !carry.file.seek(carry.begin)) {
              LOG_ERR("SCT", "spine=%d: carrying %d failed (%d)", spineIndex, carry.spine, 3);
              streamFailed = true;
              break;
            }
            startCarry = true;
          }
        }
        st.tempBytesFed += static_cast<size_t>(n);
        // A short write means the parser failed mid-stream (it returns 0 after an
        // internal error) — same abort the one-shot readFileToStream path performed.
#ifdef BENCH_EXTRACT_PROFILE
        const int64_t tv = esp_timer_get_time();
#endif
        st.fed.feeding(st.tempFile, pieceAt, static_cast<size_t>(n));
        const size_t wrote = st.visitor->write(st.chunkBuf, static_cast<size_t>(n));
        if (startCarry && wrote == static_cast<size_t>(n)) {
          st.visitor->beginCarried();
          carry.stage = CarryStage::Carried;
        }
#if SCT_HEAP_TRACE
        // Sample AFTER the write: the allocation we are hunting happens inside the parser while
        // it consumes this chunk, and by here it is either still held or already released — a
        // dip visible here is a block that outlived the chunk that created it.
        g_parseLowWater.sample(st.tempBytesFed, st.arena ? st.arena->used() : 0);
#endif
#ifdef BENCH_EXTRACT_PROFILE
        visitorUs += static_cast<uint32_t>(esp_timer_get_time() - tv);
#endif
        if (wrote != static_cast<size_t>(n)) {
          streamFailed = true;
          break;
        }
        if (preview_ != nullptr && st.visitor->secondPageStart(*preview_)) {
          st.visitor->endAfterPages();
          break;
        }
        if (overBudget()) {
          return yieldSlice();
        }
      }
#ifdef BENCH_EXTRACT_PROFILE
      LOG_INF("SCT", "spine=%d PARSEPROF sd_read=%ums visitor=%ums", spineIndex, sdReadUs / 1000, visitorUs / 1000);
#endif
      if (!streamFailed && preview_ == nullptr && st.tempBytesFed != st.inflatedSize) {
        LOG_ERR("SCT", "Extracted size mismatch (expected %u, fed %u)", static_cast<uint32_t>(st.inflatedSize),
                static_cast<uint32_t>(st.tempBytesFed));
        streamFailed = true;
      }
    } else {
      bool done = false;
      while (!done) {
        size_t produced = 0;
        if (!st.reader->step(st.chunkBuf, PARSE_CHUNK_BYTES, &produced, &done)) {
          streamFailed = true;
          break;
        }
        if (produced > 0 && st.visitor->write(st.chunkBuf, produced) != produced) {
          streamFailed = true;
          break;
        }
      }
      if (!streamFailed && st.reader->bytesProduced() != st.inflatedSize) {
        LOG_ERR("SCT", "Decompressed size mismatch (expected %u, got %u)", static_cast<uint32_t>(st.inflatedSize),
                static_cast<uint32_t>(st.reader->bytesProduced()));
        streamFailed = true;
      }
    }
  }

  // Stream exhausted or failed — wrap up the phase exactly as the one-shot path did.
  // Release the ZIP-side state (no-ops on the sliced path, which dropped it after
  // extraction) and the temp file before the visitor finalizes.
  if (!st.shrinkChunkAfterExtract()) streamFailed = true;
  st.reader.reset();
  st.zip.reset();
  st.dropZipArena();
  // NOT dropChunk() here: the parser's SAX state sits inside chunkBlock's scope (a plain
  // allocation made by setup(), after the block was reserved), and finalize() below still
  // feeds it. Releasing the block first rewound the cursor under live state; it only worked
  // because nothing allocated from the arena in between (memory audit 2026-09, F2a). The
  // block goes after finalize().
  if (st.tempFile) {
    st.tempFile.close();
  }
  if (!st.tempPath.empty()) {
    // tempPath is the book-keyed HTML cache. Keep it so later rebuilds skip inflation: when we
    // reused it, and when we produced a complete one (stream OK). Only delete a cache WE produced
    // if the stream failed — it may be partial/corrupt (a leftover is otherwise caught by the
    // size check on the next reuse, so it would just be re-inflated).
    if (!st.reusedHtml && streamFailed) {
      Storage.remove(st.tempPath.c_str());
    }
    st.tempPath.clear();
  }
  st.streamOk = !streamFailed;
#ifdef BENCH_EXTRACT_PROFILE
  const int64_t tFin = esp_timer_get_time();
#endif
  // Not the parser's stop: the card or the archive gave no more. Asked before finalize(), which finds the document
  // short and calls that a markup error.
  const bool readFailed = streamFailed && st.visitor->streamSucceeded();
  st.finalizeOk = st.visitor->finalize();
  // A page begun by the chapter's last words, which only finalize() lays out.
  if (preview_ != nullptr) st.visitor->secondPageStart(*preview_);
#ifdef BENCH_EXTRACT_PROFILE
  LOG_INF("SCT", "spine=%d EXTRACTPROF finalize=%ums", spineIndex,
          static_cast<uint32_t>((esp_timer_get_time() - tFin) / 1000));
#endif
  st.dropChunk();
  st.parserStreamOk = st.visitor->streamSucceeded();
  // Latch a heap-degraded image before the visitor is torn down. Same contract as the CSS and
  // footnote latches: the cache is written either way, but a background caller can throw it away
  // and leave the spine to a build with more headroom.
  if (st.visitor->imageHeaderDegraded()) {
    imageHeaderDegraded_ = true;
  }
  // Both can go better the next time, a stop in the chapter's own markup or at the page limit cannot.
  if (st.visitor->anotherBuildCanGoOn() || readFailed) {
    cutForHeap_ = true;
  }
  if (st.visitor->tableRowDegraded()) {
    tableRowDegraded_ = true;
  }
  if (st.visitor->shapingDegraded()) {
    shapingDegraded_ = true;
    LOG_INF("SCT",
            "spine=%d shaping degraded: a run laid out unshaped, a word not split or left without its bold start (no "
            "memory, or the font could not shape it)",
            spineIndex);
  }
  if (st.visitor->capOverflowFlags() != 0) {
    simplified_ = true;
  }
  vertical_ = st.visitor->isVertical();
  if (st.cssParser) {
    st.cssParser->logResolveStats(st.localPath.c_str());
    // Latch before Finalize clears the parser (which resets its stats): lowHeapSkips
    // means pages were cached with styles silently missing.
    //
    // ...but ONLY when the resolver could actually lose a rule. An arena-RESIDENT ruleset is
    // served entirely from arena memory: lookupRules() returns from arenaResident_ before it
    // ever reads allowDiskLookup, so a lowHeapSkip there costs nothing and the styles are
    // complete. Counting those as degradation threw away correct builds — measured on X3, a
    // 14-page background build discarded after a single 960-byte dip below the lean floor,
    // forcing the released-path foreground rebuild whose 52 KB framebuffer realloc is the
    // failure that ends the session.
    // A stylesheet table the heap refused is lost whatever holds the rules: the chapter was not scoped. So are rules
    // that did not load at setup.
    cssLowHeapDegraded_ = st.cssUnscoped || st.cssParser->missedRules();
  }
  if (st.styleLeftOut) cssLowHeapDegraded_ = true;
  st.parseMs += millis() - sliceStart;
  if (st.arena) st.laneParse = static_cast<uint32_t>(st.arena->laneHighWater());
  SCT_TRACE_HEAP(spineIndex, "after_parse");
  LOG_INF("SCT", "createSectionFile spine=%d parse done: %ums pages=%u (stream=%d finalize=%d parser=%d free=%lu)",
          spineIndex, st.parseMs, pageCount, st.streamOk ? 1 : 0, st.finalizeOk ? 1 : 0, st.parserStreamOk ? 1 : 0,
          esp_get_free_heap_size());
  return BuildPhaseResult::Ok;
}

Section::BuildPhaseResult Section::runBuildFinalize(BuildState& st) {
  ChapterHtmlSlimParser& visitor = *st.visitor;
  // A build that ends here without success leaves no file: one short of its pages or tables would be read as the
  // chapter. Nor does it leave a page count: the reader takes one for a chapter to draw, finds no page and builds
  // again.
  const auto dropFile = [&] {
    if (st.pageWriter) {
      cardRefused_ = cardRefused_ || st.pageWriter->refused();
      st.pageWriter->discard();
    }
    st.pageWriter.reset();
    file.close();
    Storage.remove(filePath.c_str());
    pageCount = 0;
    if (st.cssParser) st.cssParser->clear();
  };
  const auto dropRefusedFile = [&] {
    cardRefused_ = true;
    dropFile();
  };
  if (visitor.anchorsLost()) {
    // Kept, the file would say for good that the chapter has no ids: every link into it, and every contents entry
    // inside it, would lead to its first page.
    LOG_ERR("SCT", "The card did not take the ids of spine %d", spineIndex);
    dropRefusedFile();
    return BuildPhaseResult::Failed;
  }
  const bool parseComplete = st.streamOk && st.finalizeOk && st.parserStreamOk;
  bool success = parseComplete;
  const bool hasParsedPages = pageCount > 0;
  // streamMs is no longer a separate phase (SD-write of temp file is gone); keep the
  // log breakdown stable by reporting it as 0.
  constexpr uint32_t streamMs = 0;

  const uint32_t phaseFinalizeStart = millis();
  if (!success) {
    // If parsing fails mid-stream due low memory but some pages were already serialized,
    // keep the partial section cache so the chapter remains readable instead of failing hard.
    if (hasParsedPages) {
      LOG_ERR("SCT", "Parse incomplete; keeping partial section cache with %u pages (stream=%d finalize=%d parser=%d)",
              pageCount, st.streamOk ? 1 : 0, st.finalizeOk ? 1 : 0, st.parserStreamOk ? 1 : 0);
      success = true;
    } else if (st.params.embeddedStyle) {
      LOG_ERR("SCT",
              "Parse failed with embedded CSS enabled; retrying section creation with embeddedStyle=0 "
              "(stream=%d finalize=%d parser=%d)",
              st.streamOk ? 1 : 0, st.finalizeOk ? 1 : 0, st.parserStreamOk ? 1 : 0);
      dropFile();
      // Ask the entry function to restart the whole build with embeddedStyle disabled.
      return BuildPhaseResult::RetryNoCss;
    } else {
      LOG_ERR("SCT", "Failed to parse XML and build pages (stream=%d finalize=%d parser=%d)", st.streamOk ? 1 : 0,
              st.finalizeOk ? 1 : 0, st.parserStreamOk ? 1 : 0);
      dropFile();
      hasNoText_ = !cutForHeap_ && !cardRefused_;  // the markup's own end (runBuildParse)
      return BuildPhaseResult::Failed;
    }
  }
  const uint32_t fileSize = static_cast<uint32_t>(st.inflatedSize);

  // Made when the parse starts, so a chapter with a page, or a whole parse, has it.
  serialization::BufferedFileWriter& out = *st.pageWriter;
  const uint32_t lutOffset = out.position();
  bool hasFailedLutRecords = false;
  // Write LUT. 0 marks a failed onPageComplete; 0xFFFFFFFF is what FsFile::position()
  // degenerates to on a broken handle — neither must ever reach the cache file, where
  // it would only surface later as a failed seek at page-load time.
  for (const uint32_t& pos : st.lut) {
    if (pos == 0 || pos == UINT32_MAX) {
      hasFailedLutRecords = true;
      break;
    }
    out.writePod(pos);
  }

  if (hasFailedLutRecords) {
    LOG_ERR("SCT", "Failed to write LUT due to invalid page positions");
    dropFile();
    return BuildPhaseResult::Failed;
  }

  // Write anchor-to-page map for fragment navigation (TOC + footnote targets)
  const uint32_t anchorMapOffset = out.position();

#if SCT_HEAP_TRACE
  // Which retained container accounts for the parse's growth? The per-page trace shows the parse
  // ending ~9 KB and ~65 blocks above where it started while contig falls ~11 KB, so something is
  // held for the whole parse and reallocated as it grows. These are the three that scale with the
  // chapter rather than with the page being laid out; sizes are logged once, at the only point
  // where all of them are still alive. Temporary, same lifetime as SCT_HEAP_TRACE.
  {
    // The ids are on the card (ChapterHtmlSlimParser::setMarkSpillPath): what they would have cost in memory.
    const size_t anchorBytes = visitor.getAnchorCount() * sizeof(std::pair<std::string, uint16_t>);
    const size_t lutBytes = visitor.getParagraphLutPerPage().size() * 8;
    LOG_INF("HEAP",
            "spine=%d retained: anchors=%u (~%uB, spilled) page labels=%u (spilled) paraLut=%u (~%uB) lut=%u (~%uB)",
            spineIndex, static_cast<unsigned>(visitor.getAnchorCount()), static_cast<unsigned>(anchorBytes),
            static_cast<unsigned>(visitor.pageLabelCount()),
            static_cast<unsigned>(visitor.getParagraphLutPerPage().size()), static_cast<unsigned>(lutBytes),
            static_cast<unsigned>(lut.size()), static_cast<unsigned>(lut.size() * sizeof(uint32_t)));
  }
#endif

  // Fewer records than the count promises, and a reader takes the map behind it for ids: no file then.
  const bool idsWritten = copyMarks(out, visitor, MarkText::Id);

  // Write printed page label map for EPUB pagebreak markers.
  const uint32_t pageBreakMapOffset = out.position();
  if (!idsWritten || !copyMarks(out, visitor, MarkText::Label)) {
    LOG_ERR("SCT", "Failed to copy the ids and printed pages of spine %d into the section cache", spineIndex);
    dropRefusedFile();
    return BuildPhaseResult::Failed;
  }

  // Write per-page paragraph LUT: count + array of {visibleTextOffset(u32), paragraphIndex(u16), listItemIndex(u16)}.
  const uint32_t paragraphLutOffset = out.position();
  const auto& paragraphLut = visitor.getParagraphLutPerPage();
  if (paragraphLut.size() != static_cast<size_t>(pageCount)) {
    LOG_ERR("SCT", "Paragraph LUT size mismatch: lut=%u pageCount=%u", static_cast<uint32_t>(paragraphLut.size()),
            static_cast<uint32_t>(pageCount));
    dropFile();
    return BuildPhaseResult::Failed;
  }
  out.writePod(static_cast<uint16_t>(paragraphLut.size()));
  for (const auto& entry : paragraphLut) {
    out.writePod(entry.visibleTextOffset);
    out.writePod(entry.paragraphIndex);
    out.writePod(entry.listItemIndex);
  }

  // Asked once for all of it, the last pages too: the writer remembers what the card refused.
  if (!out.flush()) {
    LOG_ERR("SCT", "createSectionFile spine=%d: writing the last pages and the tables failed", spineIndex);
    dropRefusedFile();
    return BuildPhaseResult::Failed;
  }
  st.pageWriter.reset();

  // Patch header with final parseComplete/pageCount and offsets.
  const size_t headerPatchStart = header::kParseComplete;
  if (!file.seek(headerPatchStart)) {
    LOG_ERR("SCT", "Failed to seek to section header patch offset %u", header::kParseComplete);
    dropRefusedFile();
    return BuildPhaseResult::Failed;
  }
  const uint8_t status =
      (parseComplete ? kStatusParseComplete : 0) | (imageHeaderDegraded_ ? kStatusImageHeaderDegraded : 0) |
      (tableRowDegraded_ ? kStatusTableRowDegraded : 0) | (cssLowHeapDegraded_ ? kStatusCssDegraded : 0) |
      (simplified_ ? kStatusSimplified : 0) | (vertical_ ? kStatusVertical : 0) |
      (shapingDegraded_ || footnotePreviewsUnresolved_ ? kStatusShapingDegraded : 0) |
      (cutForHeap_ ? kStatusCutForHeap : 0);
  serialization::writePod(file, status);
  serialization::writePod(file, pageCount);
  serialization::writePod(file, lutOffset);
  serialization::writePod(file, anchorMapOffset);
  serialization::writePod(file, pageBreakMapOffset);
  serialization::writePod(file, paragraphLutOffset);
  file.flush();

  const size_t expectedHeaderPatchEnd = headerPatchStart + sizeof(status) + sizeof(pageCount) + sizeof(lutOffset) +
                                        sizeof(anchorMapOffset) + sizeof(pageBreakMapOffset) +
                                        sizeof(paragraphLutOffset);
  if (file.position() != expectedHeaderPatchEnd) {
    LOG_ERR("SCT", "Section header patch write failed: wrote %u bytes at offset %u",
            static_cast<unsigned>(file.position() - headerPatchStart), static_cast<unsigned>(headerPatchStart));
    dropRefusedFile();
    return BuildPhaseResult::Failed;
  }

  if (st.cssParser) {
    st.cssParser->clearCaches();
  }

  // From the anchor map just written: the parser holds none of the ids. The write handle
  // is read/write, so this opens no second handle (see the LUT note below for why that matters). Where the card refuses
  // it, the chapters' pages are not known, as without a block for them.
  buildTocBoundariesFromFile(file, parseComplete);

  // The last sectors and the file's length go to the card here at the latest.
  if (!file.close()) {
    LOG_ERR("SCT", "createSectionFile spine=%d: closing the file failed", spineIndex);
    dropRefusedFile();
    return BuildPhaseResult::Failed;
  }

  // The marks have been copied into the cache; the file is scratch and nothing reads it again.
  if (visitor.hasMarkSpill()) Storage.remove(getMarkSpillPath().c_str());

  if (preview_ == nullptr && !keepBuild(st, status)) {
    pageCount = 0;
    return BuildPhaseResult::Failed;
  }

  pageLabelMap_ = pageBreakMapOffset + sizeof(uint16_t);
  pageLabelCount_ = visitor.pageLabelCount();

  // Cache the LUT in memory. The read handle is NOT reopened here: HalFile heap-allocates its
  // FsFile (~92 B) on every open, and this one lives as long as the section. Taken now, while a
  // released build still has the secondary framebuffer's hole open, it pins the hole's low edge
  // (X3 2026-09-25, pin forensics: the FsFile vtable at the bottom of the freed region). The
  // first loadPageFromSectionFile() opens it instead, after the reader has re-taken the buffer.
  // Drop the closed write handle too: close() keeps HalFile's heap Impl, which was allocated at
  // build setup -- inside that same hole.
  file = HalFile();
  truncatedCache = !parseComplete;
  embeddedStyleFallback = st.styleLeftOut;  // said of a file: a build that fails has none
  this->lut = std::move(st.lut);
  // A parse cut short counted part of the chapter, and one whose CSS lookups were skipped for lack of heap counted text
  // at sizes it was not given: no sample from either.
  if (st.bodySizeCensus && parseComplete && !cssLowHeapDegraded_) {
    bodySizeSample_ = BodySize::sampleOf(*st.bodySizeCensus);
  }
  const uint32_t finalizeMs = millis() - phaseFinalizeStart;
  const uint32_t totalMs = millis() - st.totalStartMs;
  LOG_INF("SCT",
          "createSectionFile spine=%d done: total=%ums (stream=%u setup=%u parse=%u finalize=%u) pages=%u bytes=%u",
          spineIndex, totalMs, streamMs, st.setupMs, st.parseMs, finalizeMs, pageCount, fileSize);
  // Arena telemetry: how much of the budgets a build actually used, and per lane -- setup =
  // resident after setup (ruleset), extract = the extraction phase's peak above that (ring +
  // grow; 0 when the ring was heap-backed or the HTML cache was reused), resident = what phase
  // (b) started from (setup + chunk + SAX state), parse = the parse's peak above that (page
  // blocks, font slots, draw block). zipHW is the entry-sized heap zipArena's peak (0 = ring in
  // the main arena, or no ZIP state).
  LOG_INF("SCT",
          "createSectionFile spine=%d arena: cap=%u highWater=%u lanes(setup=%u extract=%u resident=%u parse=%u) "
          "failedAlloc=%u zipHW=%u",
          spineIndex, st.arena ? static_cast<uint32_t>(st.arena->capacity()) : 0,
          st.arena ? static_cast<uint32_t>(st.arena->highWater()) : 0, st.laneSetup, st.laneExtract, st.laneResident,
          st.laneParse, st.arena ? static_cast<uint32_t>(st.arena->failedAllocSize()) : 0, st.zipArenaHighWater);
  // The word cache in the lent arena's free tail (WordShapeCache.h): bytes=0 when it never armed (the owned arena),
  // and then every lookup is bypassed. oversize counts the words too large to keep, clears the allocations that
  // reached the tail.
  const WordShapeCache::Stats& words = visitor.wordCacheStats();
  LOG_INF("SCT",
          "createSectionFile spine=%d word cache: bytes=%u hits=%u misses=%u inserts=%u bypassed=%u oversize=%u "
          "clears=%u widthHits=%u widthMisses=%u",
          spineIndex, static_cast<unsigned>(visitor.wordCacheBytes()), static_cast<unsigned>(words.hits),
          static_cast<unsigned>(words.misses), static_cast<unsigned>(words.inserts),
          static_cast<unsigned>(words.bypassed), static_cast<unsigned>(words.oversize),
          static_cast<unsigned>(words.clears), static_cast<unsigned>(words.widthHits),
          static_cast<unsigned>(words.widthMisses));
  return BuildPhaseResult::Done;
}

bool Section::keepBuild(const BuildState& st, const uint8_t status) {
  const auto& pageStarts = st.visitor->getParagraphLutPerPage();
  const KeptLayout built{.pages = pageCount,
                         .status = status,
                         .reach = pageStarts.empty() ? 0 : pageStarts.back().visibleTextOffset,
                         .withoutNotes = footnotePreviewsUnresolved_};
  std::optional<KeptLayout> better;

  // The chapter in the other of the two layouts, with the book's style or without. The one with it is loaded first: cut
  // short it would hide a longer one without, so of those two only the better is kept.
  std::string styled;  // the file with the style, where this one goes without
  uint32_t styledKey = 0;
  if (!nothingThere_ && (st.styleLeftOut || (st.params.embeddedStyle && !built.whole()))) {
    uint32_t hash = st.requestedHash;
    if (!st.styleLeftOut) {
      BuildParams noCss = st.params;
      noCss.embeddedStyle = false;
      hash = calculatePropertyHash(noCss);
    }
    const uint32_t otherKey = carriesHeading_ ? carryingHash(hash) : hash;
    std::string other = getSectionFilePath(otherKey);
    const auto there = keptLayoutAt(other);
    const bool unread = there && there->unread;  // under another name than this one, so both stay
    if (there && !unread && !built.mayReplace(*there, /*withStyle=*/false)) better = there;
    if (st.styleLeftOut && !unread) {
      styled = std::move(other);
      styledKey = otherKey;
    }
  }

  const std::string path =
      st.beside ? filePath.substr(0, filePath.size() - (sizeof(kRebuildSuffix) - 1)) : std::string();
  bool moves = st.beside && !better;
  if (moves) {
    const auto there = keptLayoutAt(path);
    moves = !there || built.mayReplace(*there, st.params.embeddedStyle);
    if (!moves && !there->unread) better = there;
  }
  if (better) {
    LOG_INF("SCT", "spine=%d: built, not kept (pages=%u status=%02x); what was there stays (pages=%u status=%02x)",
            spineIndex, static_cast<unsigned>(built.pages), static_cast<unsigned>(built.status),
            static_cast<unsigned>(better->pages), static_cast<unsigned>(better->status));
    Storage.remove(filePath.c_str());
    return false;
  }

  if (holdBeside_) {
    const uint32_t key = carriesHeading_ ? carryingHash(st.propertyHash) : st.propertyHash;
    held_ = {spineIndex, key, styledKey, moves, !styled.empty(), /*stays=*/st.beside && !moves};
    madeFile_ = true;
    return true;
  }
  if (moves && FileReplace::replaceOwn(filePath.c_str(), path.c_str())) {
    filePath = path;
  } else {
    madeFile_ = true;
  }
  if (st.beside && madeFile_) {
    // What is there may be more than this build has, or did not make room for it. Its pages are all there is to show,
    // and are read from where they are until the chapter's next build.
    LOG_ERR("SCT", "spine=%d: the card does not give or move the file there was; it stays, with the new one beside it",
            spineIndex);
    if (moves) FileReplace::recover(path.c_str());
    return true;
  }
  if (!styled.empty() && Storage.remove(styled.c_str())) madeFile_ = false;
  return true;
}

bool Section::createSectionFile(const BuildParams& p, const std::function<void(int)>& progressFn,
                                const bool skipEviction) {
  // Run-to-completion path: pump the incremental build with no time budget. budgetMs == 0
  // never yields mid-parse, so the only More this loop sees is the restart after a
  // RetryNoCss downgrade — foreground behaviour is unchanged. If a background build for
  // this exact variant is already in flight, the pump resumes it instead of starting over.
  while (true) {
    switch (stepSectionBuild(p, /*budgetMs=*/0, progressFn, skipEviction)) {
      case BuildStep::Done:
        return true;
      case BuildStep::Failed:
        return false;
      default:
        continue;
    }
  }
}

void Section::setExternalBuildScratch(BuildArena* scratch) {
  // A build binds its arena exactly once, in initArena() at startBuild(). So if a build is
  // already live on the small owned arena and the large external region (the borrowed
  // framebuffer) only becomes available now, the build cannot adopt it — it keeps the small one
  // and keeps failing to fit things the region would have held comfortably.
  //
  // Device-observed on Small Gods: spine 1 (one 583991-byte entry) started with no framebuffer
  // free, so it took the 10240-byte owned arena. Background-C then borrowed the 52272-byte
  // framebuffer, but the resumed build still had the 10240, so its 33824-byte inflate window was
  // evicted to the heap — where 30708 contiguous was not enough. Three attempts failed and the
  // borrow bought nothing.
  //
  // Restart instead. Cheap: abortSectionBuild() deliberately keeps the inflated-HTML cache, so
  // the restart skips re-inflation and only redoes setup.
  const bool upgradesArena = scratch != nullptr && scratch->valid() && buildState_ && buildState_->arena != nullptr &&
                             buildState_->arena == buildState_->ownedArena.get() && !buildState_->ownedIsRegion;
  externalScratch_ = scratch;
  if (upgradesArena) {
    LOG_INF("SCT", "spine=%d: build scratch arrived mid-build (%u bytes); restarting to use it", spineIndex,
            static_cast<uint32_t>(scratch->capacity()));
    abortSectionBuild();
  }
}

bool Section::heapAllowsEmbeddedStyle(const size_t cssRuleCount, const bool arenaBacked) {
  // An arena-backed build takes the ruleset from the BUILD ARENA, not the heap, so no heap
  // floor applies to it. Measured X3 (alice, 94 rules): the resident ruleset costs 752 index
  // + 1306 pool = ~2 KB out of a 52272 B arena whose whole-build high water was 28652 B.
  // The floors below were sized for the heap-vector layout and predate the arena; leaving
  // them in front of an arena build made the decision a coin flip on heap noise — the X3
  // trace has spine 2 passing and spine 3 refused at free=57300 vs a 57344 floor, 44 bytes
  // apart, in the same boot on the same book. That is not a memory decision, and it is
  // expensive: the two outcomes write different cache variants (`N_b93d54e8` vs
  // `N_886d5d5f`), so the reader misses the variant it wants and rebuilds the spine.
  // The arena path also has a real fallback — every failure in the resident loader does
  // `indexArena_->release(block); return false;` and drops back to the disk-backed index.
  if (arenaBacked) return true;

  // Heap-backed builds still need a gate: there the index is a std::vector reserve, and a
  // failed reserve under -fno-exceptions aborts rather than falling back.
  //
  // Contig need is dominated by the selector index vector (CSS_INDEX_BYTES_PER_RULE)
  // plus slack for file buffers; everything else (hot/negative caches) allocates in
  // small nodes. Deliberately silent: callers decide whether a refusal is worth a
  // log line — background gates re-check this often and must not spam.
  const uint32_t requiredContig =
      std::max<uint32_t>(EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES,
                         static_cast<uint32_t>(cssRuleCount * CssParser::CSS_INDEX_BYTES_PER_RULE) + 8 * 1024);
  const uint32_t freeHeap = esp_get_free_heap_size();
  const uint32_t contigHeap = heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT);
  // Output-changing refusal (a no-CSS variant), so the contig bar carries the allocator slack.
  return freeHeap >= EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES && contigHeap + LARGEST_FREE_BLOCK_SLACK >= requiredContig;
}

bool Section::startBuild(const BuildParams& params, const std::function<void(int)>& progressFn,
                         const uint32_t requestedHash) {
  BuildParams p = params;
  bodySizeSample_ = {};
  cardRefused_ = false;
  hasNoText_ = false;
  const CssParser* css = epub->getCssParser();
  // Same predicate runBuildSetup() uses to decide setIndexArena(): an external scratch region
  // (the borrowed framebuffer) means the ruleset lands in the arena, not the heap.
  const bool arenaBacked = (externalScratch_ && externalScratch_->valid()) || g_ownedBuildRegionBytes != 0;
  if (p.embeddedStyle && !heapAllowsEmbeddedStyle(css ? css->ownRuleCount() : 0, arenaBacked)) {
    // Report the floors, not just the heap state: this gate silently downgrades a book to a
    // no-CSS section cache (different layout, different cache key), and the X3 trace showed it
    // firing on spine 2 where the arena still had ~18 KB spare. See
    // docs/memory-allocation-strategy.md — the floors predate the build arena.
    const uint32_t requiredContig = std::max<uint32_t>(
        EMBEDDED_STYLE_MIN_CONTIG_HEAP_BYTES,
        static_cast<uint32_t>((css ? css->ownRuleCount() : 0) * CssParser::CSS_INDEX_BYTES_PER_RULE) + 8 * 1024);
    LOG_INF("SCT",
            "Low heap for embedded CSS (free=%lu(floor=%lu) contig=%lu(floor=%lu) rules=%u); building no-CSS section "
            "cache",
            static_cast<unsigned long>(esp_get_free_heap_size()),
            static_cast<unsigned long>(EMBEDDED_STYLE_MIN_FREE_HEAP_BYTES),
            static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)),
            static_cast<unsigned long>(requiredContig), static_cast<unsigned>(css ? css->ownRuleCount() : 0));
    p.embeddedStyle = false;
  }

  buildState_.reset(new (std::nothrow) BuildState());
  if (!buildState_) {
    LOG_ERR("SCT", "Failed to allocate build state (free=%lu)", esp_get_free_heap_size());
    return false;
  }
  if (!resolveSpineStat(*buildState_)) {
    buildState_.reset();
    return false;
  }
  // A build on the owned heap arena claims its inflate ring FIRST -- before that arena and
  // before every setup allocation. The ring is the largest heap block a released build needs
  // (33,824 B for a 32 KB ring), and a released build is mostly reached as the escalation after
  // a borrowed build ran out of heap: the moment the freed framebuffer is the only hole that
  // size. Device run 10 (X3): the 10 KB arena and ~8.5 KB of setup went into that hole first,
  // the ring no longer fit, the chapter came up empty, and the pins left behind kept the
  // framebuffer from ever coming back. Skipped when the inflated XHTML is already cached (no
  // ring needed) and on the lent arena (the ring lives inside it, see runBuildParse). A failure
  // here is not fatal: runBuildParse retries the allocation after setup, as before.
  if (!arenaBacked && epub->txtBook() == nullptr && !htmlCacheReusable(*buildState_)) {
    const size_t zipArenaBytes = zipArenaBytesFor(buildState_->inflatedSize);
    buildState_->zipArena = makeUniqueNoThrow<BuildArena>(zipArenaBytes);
    if (buildState_->zipArena && buildState_->zipArena->valid()) {
      LOG_INF("SCT", "createSectionFile spine=%d claimed the inflate ring first (%u bytes, free=%lu contig=%lu)",
              spineIndex, static_cast<uint32_t>(zipArenaBytes), static_cast<unsigned long>(esp_get_free_heap_size()),
              static_cast<unsigned long>(heap_caps_get_largest_free_block(MALLOC_CAP_8BIT | MALLOC_CAP_DEFAULT)));
    } else {
      buildState_->zipArena.reset();
      LOG_ERR("SCT", "createSectionFile spine=%d could not claim the inflate ring first (%u bytes, free=%lu)",
              spineIndex, static_cast<uint32_t>(zipArenaBytes), static_cast<unsigned long>(esp_get_free_heap_size()));
    }
  }
  if (!buildState_->initArena(externalScratch_)) {
    LOG_ERR("SCT", "Failed to allocate build arena (free=%lu)", esp_get_free_heap_size());
    buildState_.reset();
    return false;
  }
  buildState_->params = p;
  buildState_->progressFn = progressFn;
  buildState_->requestedHash = requestedHash;
  // All that `p` can differ in from what was asked for is the style.
  buildState_->styleLeftOut = calculatePropertyHash(p) != requestedHash;
  buildState_->totalStartMs = millis();

  // A refusal in setup after the file is open has already torn the state down (abortSectionBuild); reset is then a
  // no-op.
  if (runBuildSetup(*buildState_) != BuildPhaseResult::Ok) {
    buildState_.reset();
    return false;
  }
  return true;
}

Section::BuildStep Section::stepSectionBuild(const BuildParams& params, const uint32_t budgetMs,
                                             const std::function<void(int)>& progressFn, const bool skipEviction) {
  const uint32_t requestedHash = calculatePropertyHash(params);
  // A live partial build is only resumable for the exact variant it was started for;
  // when the request changed (font/margins/...) the partial cache is the wrong file.
  if (buildState_ && buildState_->requestedHash != requestedHash) {
    LOG_INF("SCT", "stepSectionBuild spine=%d: params changed, discarding partial build", spineIndex);
    abortSectionBuild();
  }

  if (!buildState_) {
    if (carriedAway(params)) {
      becomeCarried(params);
      return BuildStep::Done;
    }
    nothingThere_ = false;
    madeFile_ = false;
    held_ = {};
    if (!skipEviction && preview_ == nullptr) {
      evictOldVariants(params);
    }
    if (!startBuild(params, progressFn, requestedHash)) {
      return BuildStep::Failed;
    }
  }

  // A glyph the layout measures and the glyph store does not hold yet is drawn in the lent region rather than on the
  // heap (glyph_miss). One that found no memory at all was measured as missing: the layout is not kept, and the build
  // fails as a heap-short one does, so it runs again with more memory (released, or at a quieter moment).
  const glyph_miss::Scope misses(buildState_->region());
  const auto starved = [&] {
    if (!misses.starved()) return false;
    LOG_ERR("SCT", "stepSectionBuild spine=%d: a glyph found no memory to be drawn in; the build is not kept",
            spineIndex);
    abortSectionBuild();
    pageCount = 0;  // as after a refused file (runBuildFinalize)
    return true;
  };

  // The CSS fallback (parse-failed-with-CSS) downgrades to a no-CSS build by restarting
  // from setup. Loop rather than recurse; at most one downgrade ever happens.
  while (true) {
    if (runBuildParse(*buildState_, budgetMs) == BuildPhaseResult::More) {
      return starved() ? BuildStep::Failed : BuildStep::More;
    }
    if (starved()) return BuildStep::Failed;

    const BuildPhaseResult fin = runBuildFinalize(*buildState_);
    if (fin == BuildPhaseResult::RetryNoCss) {
      BuildParams retryParams = params;
      retryParams.embeddedStyle = false;
      const std::function<void(int)> keepProgress = std::move(buildState_->progressFn);
      // Finalize already closed and removed the failed cache file — just drop the state.
      buildState_.reset();
      if (!startBuild(retryParams, keepProgress, requestedHash)) {
        return BuildStep::Failed;
      }
      // The restart's setup consumed this slice; resume parsing on the next tick. The
      // blocking path (budgetMs == 0) keeps going.
      if (budgetMs != 0) {
        return BuildStep::More;
      }
      continue;
    }

    const bool markSpill = buildState_->visitor && buildState_->visitor->hasMarkSpill();
    buildState_.reset();
    if (fin != BuildPhaseResult::Done) {
      // After the parser, whose destructor writes what it still holds of them (abortSectionBuild()).
      if (markSpill) Storage.remove(getMarkSpillPath().c_str());
      return BuildStep::Failed;
    }
    // Recorded under the variant the reader asked for (requestedHash). A degraded build is left out, one without the
    // book's style too: Background-B discards those for a clean rebuild, and one the reader keeps is recorded when it
    // is next loaded.
    if (!imageHeaderDegraded_ && !tableRowDegraded_ && !shapingDegraded_ && !cssLowHeapDegraded_ &&
        !footnotePreviewsUnresolved_) {
      recordPageCount(requestedHash);
    }
    return BuildStep::Done;
  }
}

int Section::activeBuildPercent() const {
  if (!buildState_ || !buildState_->parseStarted || buildState_->inflatedSize == 0) {
    return 0;
  }
  const BuildState& st = *buildState_;
  if (st.useTempExtract) {
    // Extraction is cheap next to layout: report it as the first 10%, parsing as the rest.
    if (!st.extractDone) {
      const size_t produced = st.txtWriter ? st.txtWriter->bytesRead() : st.reader ? st.reader->bytesProduced() : 0;
      return static_cast<int>(produced * 10 / st.inflatedSize);
    }
    return static_cast<int>(10 + st.tempBytesFed * 90 / st.inflatedSize);
  }
  if (!st.reader) {
    return 100;  // stream consumed; only Finalize remains
  }
  return static_cast<int>(st.reader->bytesProduced() * 100 / st.inflatedSize);
}

void Section::abortSectionBuild() {
  if (!buildState_) {
    return;
  }
  // Drop the extraction temp file alongside the partial cache file. tempPath is the book-keyed
  // HTML cache, and the only version worth deleting is an INCOMPLETE one: a partial inflate is
  // garbage, a finished one is exactly what the next attempt wants.
  //
  // This used to test `!reusedHtml` — "delete whenever WE produced it" — which threw away every
  // complete extraction a preempted build had just paid for, because a build that produced the
  // file has reusedHtml == false whether or not its inflate finished. That silently broke the
  // retry design documented at BG_BUILD_MAX_PREEMPTIONS: attempt 1 is supposed to bank the
  // inflated XHTML so attempt 2 skips inflation and gets a real shot at the parse. It never did.
  // Attempt 2 re-inflated from scratch, lost the same race, and Background-B abandoned the spine
  // — which is why B stopped pre-building after its first section or two.
  //
  // Device-observed (X3, 2026-08-11): spine 2 extracted 14054 bytes at t=16924, was preempted at
  // t=17087 with phase (a) complete, and the cache was deleted anyway.
  //
  // extractDone covers both ways the file becomes complete: the reused-cache path sets it when it
  // skips phase (a), and the extract loop sets it when the inflate finishes. Erring towards
  // keeping is self-correcting — runBuildParse re-validates the cache against the entry's
  // inflated size and re-inflates on any mismatch.
  if (buildState_->tempFile) {
    buildState_->tempFile.close();
  }
  if (!buildState_->extractDone && !buildState_->tempPath.empty()) {
    Storage.remove(buildState_->tempPath.c_str());
  }
  // During a live build, `file` is the build's write handle and filePath its cache path
  // (both set by runBuildSetup). The header was never patched, so remove the file.
  // An abort before runBuildSetup got as far as opening it leaves the handle untouched, and
  // closing an unopened handle asserts.
  if (file) file.close();
  Storage.remove(filePath.c_str());
  if (buildState_->cssParser) {
    buildState_->cssParser->clear();
  }
  const bool markSpill = buildState_->visitor && buildState_->visitor->hasMarkSpill();
  buildState_.reset();
  // Unlike the extraction temp above, the marks are worth nothing to a retry: they belong to
  // the parse that just died, and the next attempt writes them anew. Removed only
  // now: the parser's spill writer flushes its buffer in its destructor, and a flush into a file
  // that is already removed writes through a freed cluster chain on SdFat (cluster 0 when the tail
  // crosses a cluster boundary, which is below the data region).
  if (markSpill) Storage.remove(getMarkSpillPath().c_str());
}

std::unique_ptr<Page> Section::loadPageFromSectionFile() {
  const size_t lutEntries = lutFileOffset_ != 0 ? pageCount : lut.size();
  if (currentPage < 0 || currentPage >= static_cast<int>(lutEntries)) {
    LOG_ERR("SCT", "loadPageFromSectionFile: page %d out of LUT range (%u entries)", currentPage,
            static_cast<uint32_t>(lutEntries));
    return nullptr;
  }

  if (!file) {
    // Normal after a build (finalize leaves the read handle for here, see runBuildFinalize);
    // otherwise a fallback for a handle that was closed unexpectedly.
    if (!Storage.openFileForRead("SCT", filePath, file)) {
      return nullptr;
    }
  }

  uint32_t pageOffset = 0;
  if (lutFileOffset_ != 0) {
    // The LUT stayed on the card (see loadSectionFile): same range check it gets when cached.
    if (!file.seek(lutFileOffset_ + static_cast<uint32_t>(currentPage) * sizeof(uint32_t)) ||
        file.read(reinterpret_cast<uint8_t*>(&pageOffset), sizeof(pageOffset)) != sizeof(pageOffset) ||
        pageOffset < header::kSize || pageOffset >= lutFileOffset_) {
      LOG_ERR("SCT", "loadPageFromSectionFile: LUT entry for page %d unreadable or out of range", currentPage);
      return nullptr;
    }
  } else {
    pageOffset = lut[currentPage];
  }
  if (!file.seek(pageOffset)) {
    LOG_ERR("SCT", "loadPageFromSectionFile: seek to page %d offset %u failed", currentPage, pageOffset);
    return nullptr;
  }
  serialization::BufferedFileReader in(file, pageReadWindow_, sizeof(pageReadWindow_));
  return Page::deserialize(in);
  // File is intentionally NOT closed; stays open for the next page load
}

uint16_t Section::activeBuildPageCount() const {
  if (!buildState_) return 0;
  return pageCount;  // pageCount is incremented by onPageComplete() as each page is written
}

std::optional<uint16_t> Section::activeBuildPageForAnchor(const std::string& anchor) const {
  if (!buildState_ || !buildState_->visitor || anchor.empty()) return std::nullopt;
  ChapterHtmlSlimParser& parser = *buildState_->visitor;
  uint16_t page = 0;
  if (!parser.lookupAnchorInActiveBuild(anchor, page) || !parser.hasPage(page)) return std::nullopt;
  return page;
}

std::optional<uint16_t> Section::activeBuildPageForVisibleOffset(const uint32_t offset) const {
  if (!buildState_ || !buildState_->visitor) return std::nullopt;
  uint16_t page = 0;
  if (!buildState_->visitor->lookupVisibleOffsetInActiveBuild(offset, page)) return std::nullopt;
  return page;
}

std::optional<uint32_t> Section::activeBuildVisibleOffsetForPage(const uint16_t page) const {
  if (!buildState_ || !buildState_->visitor) return std::nullopt;
  uint32_t offset = 0;
  if (!buildState_->visitor->lookupPageStartInActiveBuild(page, offset)) return std::nullopt;
  return offset;
}

std::optional<uint16_t> Section::activeBuildPageForTocIndex(const int tocIndex) const {
  if (!buildState_ || tocIndex < 0 || tocIndex >= epub->getTocItemsCount()) return std::nullopt;
  const auto entry = epub->getTocItem(tocIndex);
  if (entry.spineIndex != spineIndex) return std::nullopt;
  if (entry.anchor.empty()) return static_cast<uint16_t>(0);
  return activeBuildPageForAnchor(entry.anchor);
}

uint16_t Section::estimatedTotalPages() const {
  // No build live -> the on-disk count is exact. While building, project from how much of the
  // XHTML has been consumed (activeBuildPercent). At 100% the stream is exhausted and pageCount is
  // final. Adapted from crosspoint-reader PR #2452 by GitHub user itsthisjustin
  // ("Lazy incremental EPUB indexing").
  if (!buildState_ || pageCount == 0) return pageCount;
  const int pct = activeBuildPercent();
  if (pct >= 100 || buildState_->inflatedSize == 0) return pageCount;
  // Rounded up, and under 1 % taken for 1: there is text to come, so the last page so far is not the chapter's last. In
  // the book's last chapter the status bar would say 100 % on it.
  const auto consumed = static_cast<uint32_t>(std::max(pct, 1));
  const uint32_t projected = (static_cast<uint32_t>(pageCount) * 100u + consumed - 1) / consumed;
  return static_cast<uint16_t>(std::min<uint32_t>(projected, UINT16_MAX));
}

bool Section::isVertical() const {
  if (buildState_ && buildState_->visitor) return buildState_->visitor->isVertical();
  return vertical_;
}

FlowContext Section::flowContext() const {
  const PageProgression ppd = epub->pageProgression();
  const TypographyProfile profile = TypographyProfile::forLanguage(epub->getLanguage());
  const bool bookRtl = FlowContext::bookIsRtl(profile.direction == TypographyProfile::Direction::RightToLeft,
                                              profile.verticalAllowed, ppd);
  return FlowContext::of(request_, isVertical(), ppd, bookRtl);
}

bool Section::activeBuildLeavesStyleOut() const { return buildState_ && buildState_->styleLeftOut; }

bool Section::activeBuildCssDegraded() const {
  // Read the live CSS resolver's running stats: lowHeapSkips is incremented the moment the
  // resolver drops a disk lookup under heap pressure (see CssParser), so it flags a degrading
  // build mid-parse — before runBuildParse latches cssLowHeapDegraded_ at the parse end.
  //
  // An arena-RESIDENT ruleset never loses a rule to heap pressure (see the note at the
  // cssLowHeapDegraded_ latch in runBuildParse), so its skips must not abort the build. This
  // is the mid-parse half of the same rule: Background-B polls this every slice and discards
  // the whole build the first time it returns true.
  if (activeBuildLeavesStyleOut()) return true;
  if (!buildState_ || !buildState_->cssParser) return false;
  if (buildState_->cssUnscoped) return true;  // no rules or no sheet table: degraded from its first slice
  return buildState_->cssParser->missedRules();
}

std::unique_ptr<Page> Section::loadPageFromActiveBuild(const uint16_t pageIndex, BuildArena* scratch) {
  if (!buildState_ || pageIndex >= pageCount) {
    LOG_ERR("SCT", "loadPageFromActiveBuild: page %u out of range (built=%u)", pageIndex, pageCount);
    return nullptr;
  }
  const uint32_t offset = buildState_->lut[pageIndex];
  if (offset == 0 || offset == UINT32_MAX) {
    LOG_ERR("SCT", "loadPageFromActiveBuild: bad LUT entry %u for page %u", offset, pageIndex);
    return nullptr;
  }
  // The build's last pages may still be in its page writer, and the most recently written sector -- and the
  // directory-entry size -- may not be on the card yet. A separate read handle only sees committed data, so send the
  // writer's pages and sync the file first; otherwise the read could seek past a stale EOF or deserialize a
  // half-written sector.
  if (buildState_->pageWriter && !buildState_->pageWriter->flush()) {
    LOG_ERR("SCT", "loadPageFromActiveBuild: writing the buffered pages failed");
    return nullptr;
  }
  if (file) file.flush();  // SdFat flush() == sync(): commits the cached sector + dir entry
  FsFile readHandle;
  if (!Storage.openFileForRead("SCT", filePath, readHandle)) {
    LOG_ERR("SCT", "loadPageFromActiveBuild: cannot open %s for reading", filePath.c_str());
    return nullptr;
  }
  if (!readHandle.seek(offset)) {
    LOG_ERR("SCT", "loadPageFromActiveBuild: seek to %u failed", offset);
    return nullptr;
  }
  serialization::BufferedFileReader in(readHandle, pageReadWindow_, sizeof(pageReadWindow_));
  auto page = Page::deserialize(in, scratch);
  readHandle.close();
  return page;
}

// Scratch budget for a whole warm pass: the largest per-decode working set on either path —
// PNG's ≤32 KB inflate ring plus two scanline buffers, or JPEG's 12 KB work pool — with slack
// for per-allocation alignment. Sized once for the pass rather than per image, because a bump
// arena reuses the same bytes for every decode; the peak is one decode's needs, not N.
//
// This is the fix for the churn described in docs/memory-allocation-strategy.md rule 4: without
// it, each of the N decodes in a pass takes and returns its own 12-32 KB block, breaking up the
// contiguous region the caller must later hand back to the framebuffer.
static constexpr size_t WARM_PASS_SCRATCH_BYTES = 32 * 1024 + 2 * 4096 + 256;

void Section::warmAllImageCaches(const int xOffset, const int yOffset, const bool forceLoad,
                                 const bool monochromeOutput, const bool alsoWarmGrayscale, const bool redecodeCoarse) {
  if (pageCount == 0) return;

  // Prefer the LENT framebuffer region (externalScratch_) over a fresh heap block. Asking the
  // heap for ~40 KB contiguous is the very thing this pass is trying not to do — on X3 the
  // largest free block after boot is 42996, so that allocation is both likely to fail and, when
  // it succeeds, likely to be the one that splits the region the framebuffer needs back. The
  // borrowed region is already ours, costs nothing to reuse, and cannot fail to be returned.
  //
  // Only usable when nothing else is building out of it: a live build owns the arena cursor,
  // and a decode bump-allocating underneath it would corrupt that scope.
  BuildArena* lent = (externalScratch_ && externalScratch_->valid() && !hasActiveBuild()) ? externalScratch_ : nullptr;

  // Fall back to a heap arena only when no region is lent. Best-effort either way: with no
  // arena at all the decoders use their own heap allocations and the pass behaves exactly as
  // before — no correctness change, just without the anti-fragmentation benefit.
  std::unique_ptr<BuildArena> owned;
  if (!lent) {
    owned = makeUniqueNoThrow<BuildArena>(WARM_PASS_SCRATCH_BYTES);
    if (!owned || !owned->valid()) {
      owned.reset();
      LOG_DBG("SCT", "warmAllImageCaches: no scratch arena (%u bytes); decoding from heap",
              static_cast<uint32_t>(WARM_PASS_SCRATCH_BYTES));
    }
  }
  BuildArena* scratchArena = lent ? lent : owned.get();
  if (scratchArena) scratchArena->reset();  // the pass owns the whole cursor for its duration
  image_scratch::ScopedArena scratchScope(scratchArena);

  const int savedPage = currentPage;
  int warmed = 0;
  for (int p = 0; p < static_cast<int>(pageCount); ++p) {
    currentPage = p;
    auto page = loadPageFromSectionFile();
    if (!page || !page->hasImages()) continue;
    page->warmImageCaches(renderer, xOffset, yOffset, forceLoad, monochromeOutput, alsoWarmGrayscale, redecodeCoarse);
    ++warmed;
    // Each image decode can take hundreds of ms; reset the WDT between pages
    // to avoid an interrupt watchdog timeout on image-heavy chapters.
    HalSystem::feedWatchdog();
  }
  currentPage = savedPage;
  if (warmed > 0) {
    // highWater/failedAlloc tell you whether the scratch budget is right: a non-zero failedAlloc
    // means decodes fell back to the heap (i.e. the churn is still there). `src` says which
    // region served the pass — "lent" is the one that costs no contiguous heap.
    LOG_DBG("SCT", "warmAllImageCaches: warmed %d page(s) with images (scratch src=%s highWater=%u failedAlloc=%u)",
            warmed, lent ? "lent" : (owned ? "heap" : "none"),
            scratchArena ? static_cast<uint32_t>(scratchArena->highWater()) : 0u,
            scratchArena ? static_cast<uint32_t>(scratchArena->failedAllocSize()) : 0u);
  }
}

// Resolve TOC anchor-to-page mappings by scanning the section cache's on-disk anchor data.
// Called from loadSectionFile, and at the end of a build with the still-open write handle (the
// anchors spill to SD during the parse, so the cache's anchor map is the only complete copy).
// Caches the small set of TOC anchor strings first (since getTocItem does file I/O to
// BookMetadataCache), then streams through on-disk anchors matching only those, stopping as
// soon as all are found.
bool Section::buildTocBoundariesFromFile(FsFile& f, const bool whole) {
  tocBoundaries.clear();  // of a layout before this one, or this one's, laid out and then loaded
  const int startTocIndex = epub->getTocIndexForSpineIndex(spineIndex);
  if (startTocIndex < 0) return true;

  // Count TOC entries for this spine, then reserve and populate
  const int tocCount = epub->getTocItemsCount();
  uint16_t totalEntries = 0;
  uint16_t unresolvedCount = 0;
  for (int i = startTocIndex; i < tocCount; i++) {
    const auto entry = epub->getTocItem(i);
    if (entry.spineIndex != spineIndex) break;
    totalEntries++;
    if (!entry.anchor.empty()) unresolvedCount++;
  }

  // If no TOC entries have anchors, all chapters start at page 0 and
  // getTocIndexForPage falls back to epub->getTocIndexForSpineIndex,
  // so there's nothing to resolve and no value in storing boundaries.
  if (totalEntries == 0 || unresolvedCount == 0) return true;

  // The entries' anchors before the scan of the file, since getTocItem() does file I/O. A handful for a chapter,
  // hundreds for an anthology or a Bible that is one XHTML file: as hashes, 8 bytes each in one block. As strings they
  // took 28, and a block of its own each where the id is over 15 characters, which nothing asked the heap for: without
  // it, an abort. Each block is taken before the heap is asked for the next one. Without them the status bar names the
  // spine's first TOC entry on every page (the empty-boundaries fallback in getTocIndexForPage).
  const auto placeHashes = makeUniqueNoThrow<uint64_t[]>(totalEntries);  // 0: none, or found by now
  if (!placeHashes || !heapHasBlockFor(totalEntries * sizeof(TocBoundary))) {
    LOG_ERR("SCT", "No block for %u TOC boundaries; chapter titles fall back to the spine's first", totalEntries);
    return true;
  }
  tocBoundaries.reserve(totalEntries);
  for (int i = startTocIndex; i < startTocIndex + totalEntries; i++) {
    const auto entry = epub->getTocItem(i);
    tocBoundaries.push_back({i, 0});
    if (!entry.anchor.empty()) placeHashes[i - startTocIndex] = HashUtils::fnvHash64(entry.anchor);
  }

  // Single pass through on-disk anchors, matching against those.
  // Stop early once all TOC anchors are resolved.
  uint32_t anchorMapOffset = 0;
  bool given = readAt(f, header::kAnchorMap, anchorMapOffset);
  if (given && anchorMapOffset != 0) {
    uint8_t window[anchor_records::kWindowBytes];
    serialization::BufferedFileReader records(f, window, sizeof(window));
    records.seek(anchorMapOffset);
    uint16_t count = 0;
    records.readPod(count);
    std::string key;
    for (uint16_t i = 0; i < count && unresolvedCount > 0; i++) {
      uint16_t page = 0;
      const bool read = records.readString(key);
      if (!records.readPod(page)) break;
      if (!read || key.empty()) continue;  // longer than any id: stepped over
      const uint64_t hash = HashUtils::fnvHash64(key);
      for (uint16_t n = 0; n < totalEntries; n++) {
        if (placeHashes[n] == hash) {
          // And the next one of that id: a part and its first chapter can name the same one. Left at page 0, the
          // chapter led to the start of the file.
          tocBoundaries[n].startPage = pageOfId(page, whole);
          placeHashes[n] = 0;
          unresolvedCount--;
        }
      }
    }
    given = !records.cardFailed();
  }
  if (!given) {
    // Without the places that were not read, the entries before them would take those chapters' pages.
    LOG_ERR("SCT", "spine=%d: the card does not give the ids' pages", spineIndex);
    tocBoundaries.clear();
    return false;
  }

  tocEntriesEnd_ = startTocIndex + totalEntries;
  // One whose place the file does not have (a wrong link, or the build stopped before it) starts nowhere. Kept at page
  // 0, it gave the file's first pages its name, and a step from there passed the chapters before it. Only the file's
  // first entry stays there: what comes before the others' places needs a name. The same for one read when the memory
  // ran out: its page is the one that was being filled, which the file does not have, and a step to it ended on the
  // last page each time.
  for (uint16_t n = 0; n < totalEntries; n++) {
    const uint16_t page = tocBoundaries[n].startPage;
    if (placeHashes[n] == 0 && (page == 0 || page < pageCount)) continue;
    if (n == 0) {
      tocBoundaries[n].startPage = 0;
    } else {
      tocBoundaries[n].tocIndex = -1;
    }
  }
  std::erase_if(tocBoundaries, [](const TocBoundary& boundary) { return boundary.tocIndex < 0; });

  // By page, defensively, in case TOC entries are out of document order in a malformed epub. Entries that share a page
  // stay in TOC order, which std::sort does not see to by itself: getTocIndexForPage answers with the last of them, and
  // the section jumps step from that one.
  std::sort(tocBoundaries.begin(), tocBoundaries.end(), [](const TocBoundary& a, const TocBoundary& b) {
    return a.startPage != b.startPage ? a.startPage < b.startPage : a.tocIndex < b.tocIndex;
  });
  return true;
}

void Section::forgetPageLabels() {
  pageLabelMap_ = 0;
  pageLabelCount_ = 0;
  pageLabels_ = {};
}

void Section::findPageLabelMap(FsFile& f) {
  forgetPageLabels();
  uint32_t at = 0;
  uint16_t count = 0;
  if (!f.seek(header::kPageBreakMap) || f.read(&at, sizeof(at)) != sizeof(at) || at == 0 || at >= f.size()) return;
  if (!f.seek(at) || f.read(&count, sizeof(count)) != sizeof(count)) return;
  // Each entry takes at least 6 bytes on the card (page + string length).
  constexpr uint32_t MIN_ENTRY_BYTES = sizeof(uint16_t) + sizeof(uint32_t);
  if (count > (f.size() - at) / MIN_ENTRY_BYTES) {
    LOG_ERR("SCT", "Page-break map claims %u labels, more than the file holds; ignored", count);
    return;
  }
  pageLabelMap_ = at + sizeof(count);
  pageLabelCount_ = count;
}

std::optional<Section::PageLabels> Section::readPageLabels(FsFile& f, const uint16_t count, const uint16_t page) {
  uint8_t window[256];
  serialization::BufferedFileReader in(f, window, sizeof(window));
  PageLabels labels;
  labels.page = page;
  std::string label;
  // In the order of the text, so of the pages.
  for (uint16_t i = 0; i < count; i++) {
    uint16_t labelPage = 0;
    if (!in.readPod(labelPage)) return std::nullopt;
    if (labelPage > page) break;
    if (!in.readString(label)) return std::nullopt;
    if (labelPage == page) {
      if (labels.first.empty()) labels.first = label;
      labels.last = label;
    }
    std::swap(labels.nearest, label);
  }
  return labels;
}

const Section::PageLabels* Section::pageLabelsOf(const uint16_t page) const {
  if (pageLabelCount_ == 0) return nullptr;
  for (const auto& labels : pageLabels_) {
    if (labels && labels->page == page) return labels.get();
  }
  // A private handle, so a const query never moves the shared page-reading position.
  FsFile f;
  if (!Storage.openFileForRead("SCT", filePath, f)) return nullptr;
  auto labels = f.seek(pageLabelMap_) ? readPageLabels(f, pageLabelCount_, page) : std::nullopt;
  f.close();
  if (!labels) {
    LOG_ERR("SCT", "%s: printed-page labels cannot be read", filePath.c_str());
    return nullptr;
  }
  auto& kept = pageLabels_[pageLabelsNext_];
  pageLabelsNext_ = (pageLabelsNext_ + 1) % pageLabels_.size();
  if (!kept) kept = makeUniqueNoThrow<PageLabels>();
  if (kept) *kept = std::move(*labels);
  return kept.get();
}

int Section::activeBuildTocIndexForPage(const int page) const {
  const int first = epub->getTocIndexForSpineIndex(spineIndex);
  if (first < 0 || page < 0) return first;
  const auto ordinal = buildState_->visitor->lastTocAnchorUpTo(static_cast<uint16_t>(page));
  if (!ordinal) return first;
  if (buildState_->namedAnchor == *ordinal) return buildState_->namedTocIndex;
  // The pool holds the entries that have an anchor, in the TOC's order. A read of the TOC an entry, so the answer is
  // kept: the pages drawn during a build are mostly of one chapter.
  const int tocCount = epub->getTocItemsCount();
  int left = *ordinal;
  for (int i = first; i < tocCount; i++) {
    const auto entry = epub->getTocItem(i);
    if (entry.spineIndex != spineIndex) break;
    if (entry.anchor.empty() || left-- > 0) continue;
    buildState_->namedAnchor = *ordinal;
    buildState_->namedTocIndex = i;
    return i;
  }
  return first;
}

int Section::getTocIndexForPage(const int page) const {
  // The boundaries come with the finished file. Until then the build's own anchors tell: without them every page of a
  // file with several chapters was named after its first, and the page drawn during the build stays on the panel with
  // that name once it is done (EpubReaderActivity::keepBuildPageOnScreen).
  if (buildState_ && buildState_->visitor) return activeBuildTocIndexForPage(page);
  if (tocBoundaries.empty()) {
    return epub->getTocIndexForSpineIndex(spineIndex);
  }

  // Find the first boundary AFTER page, then step back one
  auto it = std::upper_bound(tocBoundaries.begin(), tocBoundaries.end(), static_cast<uint16_t>(page),
                             [](uint16_t page, const TocBoundary& boundary) { return page < boundary.startPage; });
  if (it == tocBoundaries.begin()) {
    return tocBoundaries[0].tocIndex;
  }
  return std::prev(it)->tocIndex;
}

std::optional<int> Section::getPageForTocIndex(const int tocIndex) const {
  for (const auto& boundary : tocBoundaries) {
    if (boundary.tocIndex == tocIndex) {
      return boundary.startPage;
    }
  }
  return std::nullopt;
}

std::optional<int> Section::findPageForTocIndex(const int tocIndex) const {
  // Page 0 is also where the file's first entry is kept when the file does not have its place.
  if (const auto page = getPageForTocIndex(tocIndex); page && *page > 0) return page;
  if (tocIndex < 0 || tocIndex >= epub->getTocItemsCount()) return std::nullopt;
  const auto entry = epub->getTocItem(tocIndex);
  if (entry.spineIndex != spineIndex) return std::nullopt;
  if (entry.anchor.empty()) return 0;
  const auto page = getPageForAnchor(entry.anchor);
  if (!page || (truncatedCache && *page >= pageCount)) return std::nullopt;  // read when the memory ran out, and lost
  return *page;
}

int Section::tocIndexBefore(const int tocIndex) const {
  if (const auto page = activeBuildPageForTocIndex(tocIndex)) {
    const int first = epub->getTocIndexForSpineIndex(spineIndex);
    for (int i = tocIndex - 1; first >= 0 && i >= first; i--) {
      const auto earlier = activeBuildPageForTocIndex(i);
      if (earlier && *earlier < *page) return i;
    }
  } else if (buildState_ && epub->getSpineIndexForTocIndex(tocIndex) == spineIndex) {
    return tocIndexBefore(*epub, tocIndex);  // one the build has not come to
  }
  if (const auto page = getPageForTocIndex(tocIndex)) {
    // The first entry on its page; the one before it is the last on an earlier page.
    const auto it = std::lower_bound(tocBoundaries.begin(), tocBoundaries.end(), *page,
                                     [](const TocBoundary& boundary, const int p) { return boundary.startPage < p; });
    if (it != tocBoundaries.begin()) return std::prev(it)->tocIndex;
  }
  // A file without an entry goes on with the last of the file before it, whose other entries may start with that one.
  return tocIndexBefore(*epub, epub->getTocIndexForSpineIndex(spineIndex));
}

int Section::tocIndexBefore(const Epub& epub, const int tocIndex) {
  const auto entry = epub.getTocItem(tocIndex);
  // One without an anchor is the whole file, as those before it in the file are.
  return (entry.anchor.empty() ? epub.getTocIndexForSpineIndex(entry.spineIndex) : tocIndex) - 1;
}

int Section::tocIndexAfter(const int tocIndex) const {
  if (buildState_ && buildState_->visitor) {
    int next = tocIndexAfter(*epub, tocIndex);
    if (const auto page = activeBuildPageForTocIndex(tocIndex)) {
      for (;; ++next) {
        const auto later =
            activeBuildPageForTocIndex(next);  // none in another file, nor where the build has yet to come
        if (!later || *later > *page) break;
      }
    }
    return next;
  }
  const auto page = getPageForTocIndex(tocIndex);
  if (!page) return tocIndexAfter(*epub, tocIndex);
  const auto it = std::upper_bound(tocBoundaries.begin(), tocBoundaries.end(), *page,
                                   [](const int p, const TocBoundary& boundary) { return p < boundary.startPage; });
  return it != tocBoundaries.end() ? it->tocIndex : tocEntriesEnd_;
}

int Section::tocIndexAfter(const Epub& epub, const int tocIndex) {
  int next = tocIndex + 1;
  // Without boundaries it is the first entry of its file, and those after it that have no anchor ("Part One" and
  // "Chapter 1", both the whole file) start at page 0 with it: a step to one of them moves nothing. An anchored entry
  // here is one whose page is not known, as while the section builds. It is not passed: that would skip its text.
  const int tocCount = epub.getTocItemsCount();
  const int fileOfEntry = epub.getTocItem(tocIndex).spineIndex;
  for (; next < tocCount; ++next) {
    const auto entry = epub.getTocItem(next);
    if (entry.spineIndex != fileOfEntry || !entry.anchor.empty()) break;
  }
  return next;
}

std::optional<Section::TocPageRange> Section::getPageRangeForTocIndex(const int tocIndex) const {
  for (size_t i = 0; i < tocBoundaries.size(); i++) {
    if (tocBoundaries[i].tocIndex == tocIndex) {
      const int startPage = tocBoundaries[i].startPage;
      const int endPage = (i + 1 < tocBoundaries.size()) ? static_cast<int>(tocBoundaries[i + 1].startPage) : pageCount;
      return TocPageRange{startPage, endPage};
    }
  }
  return std::nullopt;
}

// Behind the last text an id can have the page that a contents entry began, which is none of the chapter's when nothing
// follows: it is on the last page, where the others without text of their own are. In a chapter cut short it is the
// page that was being filled (copyMarks): the file does not have it, and who asks is to see that.
uint16_t Section::pageOfId(const uint16_t recorded, const bool whole) const {
  return whole && pageCount > 0 && recorded >= pageCount ? pageCount - 1 : recorded;
}

std::optional<uint16_t> Section::getPageForAnchor(const std::string& anchor) const {
  FsFile f;
  if (!Storage.openFileForRead("SCT", filePath, f)) {
    return std::nullopt;
  }

  const uint32_t fileSize = f.size();
  uint32_t anchorMapOffset = 0;
  if (!readAt(f, header::kAnchorMap, anchorMapOffset) || anchorMapOffset == 0 || anchorMapOffset >= fileSize) {
    f.close();
    return std::nullopt;
  }

  uint8_t window[anchor_records::kWindowBytes];
  serialization::BufferedFileReader records(f, window, sizeof(window));
  records.seek(anchorMapOffset);
  uint16_t count = 0;
  records.readPod(count);
  for (uint16_t i = 0; i < count; i++) {
    bool same = false;
    uint16_t page = 0;
    if (!anchor_records::next(records, anchor, same, page)) break;
    if (same) return pageOfId(page, !truncatedCache);
  }

  // With the map's size: an id that is missing at the cap (MAX_ANCHORS_PER_CHAPTER) may have been left out.
  LOG_DBG("SCT", "Anchor '%s' not in spine %d's map (%u entries)", anchor.c_str(), spineIndex, count);
  return std::nullopt;
}

namespace {
// Several labels fall on one page where it is short, printed pages 7 and 8 both starting on it: "(7/8)".
std::optional<std::string> shownAs(const std::string& first, const std::string& last) {
  if (first.empty()) return std::nullopt;
  return first == last ? "(" + first + ")" : "(" + first + "/" + last + ")";
}
}  // namespace

std::optional<std::string> Section::getPrintedPageLabelFromCache(const std::string& bookCachePath, int spineIndex,
                                                                 uint16_t page) {
  // Find any cache variant for spineIndex. Filename format: "<spineIndex>_<hash>.bin".
  // We pick the first match — all variants for the same spine share the same printed-page
  // anchors (those are content-derived, not render-parameter-derived). Walked handle by handle
  // rather than through a capped name list, which missed every spine past the first few dozen
  // files of the old flat directory.
  const std::string bucketDir = Epub::spineCacheDir(bookCachePath, spineIndex);
  char prefix[16];
  snprintf(prefix, sizeof(prefix), "%d_", spineIndex);
  const size_t prefixLen = strlen(prefix);
  std::string match;
  {
    FsFile dir = Storage.open(bucketDir.c_str());
    if (!dir || !dir.isDirectory()) {
      return std::nullopt;
    }
    char name[40];
    for (FsFile f = dir.openNextFile(); f && match.empty(); f = dir.openNextFile()) {
      f.getName(name, sizeof(name));
      const size_t len = strlen(name);
      if (len > prefixLen + 4 && strncmp(name, prefix, prefixLen) == 0 && strcmp(name + len - 4, ".bin") == 0) {
        match = name;
      }
      f.close();
    }
    dir.close();
  }
  if (match.empty()) {
    return std::nullopt;
  }

  FsFile file;
  if (!Storage.openFileForRead("SCT", bucketDir + "/" + match, file)) {
    return std::nullopt;
  }

  // Header version guard — refuse to read a cache written by a different layout.
  uint8_t version = 0;
  if (!readAt(file, header::kVersion, version) || version != SECTION_FILE_VERSION) {
    file.close();
    return std::nullopt;
  }

  uint32_t pageBreakMapOffset = 0;
  uint16_t count = 0;
  if (!readAt(file, header::kPageBreakMap, pageBreakMapOffset) || pageBreakMapOffset == 0 ||
      !readAt(file, pageBreakMapOffset, count)) {
    file.close();
    return std::nullopt;
  }

  const auto labels = readPageLabels(file, count, page);
  file.close();
  return labels ? shownAs(labels->first, labels->last) : std::nullopt;
}

std::optional<std::string> Section::getNearestPrintedPageLabelAtOrBefore(const uint16_t page) const {
  const PageLabels* const labels = pageLabelsOf(page);
  if (!labels || labels->nearest.empty()) return std::nullopt;
  return labels->nearest;
}

std::optional<std::string> Section::getPrintedPageLabelForPage(const uint16_t page) const {
  const PageLabels* const labels = pageLabelsOf(page);
  return labels ? shownAs(labels->first, labels->last) : std::nullopt;
}

bool Section::readParagraphLutHeader(FsFile& outFile, uint16_t& outCount, uint32_t& outLutStart) const {
  if (!Storage.openFileForRead("SCT", filePath, outFile)) {
    return false;
  }

  const uint32_t fileSize = outFile.size();

  uint32_t paragraphLutOffset = 0;
  if (!readAt(outFile, header::kParagraphLut, paragraphLutOffset) || fileSize < sizeof(uint16_t) ||
      paragraphLutOffset == 0 || paragraphLutOffset > fileSize - sizeof(uint16_t)) {
    outFile.close();
    return false;
  }

  if (!readAt(outFile, paragraphLutOffset, outCount) || outCount == 0) {
    outFile.close();
    return false;
  }

  const uint64_t remainingBytes = static_cast<uint64_t>(fileSize) - paragraphLutOffset;
  const uint64_t requiredBytes = sizeof(uint16_t) + static_cast<uint64_t>(outCount) * PARAGRAPH_LUT_ENTRY_SIZE;
  if (remainingBytes < requiredBytes) {
    outFile.close();
    return false;
  }

  outLutStart = paragraphLutOffset + sizeof(uint16_t);

  return true;
}

std::optional<uint16_t> Section::getPageForParagraphIndex(const uint16_t pIndex) const {
  // 0 is not a paragraph. Paragraph indices are 1-based, so 0 is what the LUT holds for a page
  // that no <p> start tag had been seen on or before -- which is EVERY page of a chapter whose
  // paragraphs are wrapped (`<body><div><p>`), the shape Calibre produces and most real books
  // have. Without this guard the search below answers page 0 for it (`pagePIdx >= 0` is
  // vacuously true on the first entry), so every caller anchored on such a page -- a footnote
  // return, a relayout after a font change, a KOReader paragraph XPath -- was thrown to the
  // start of the chapter. Same guard, same reason, as getPageForListItemIndex below.
  if (pIndex == 0) {
    return std::nullopt;
  }

  FsFile f;
  uint16_t count = 0;
  uint32_t lutStart = 0;
  if (!readParagraphLutHeader(f, count, lutStart)) {
    return std::nullopt;
  }
  const uint32_t fileSize = f.size();

  // Each LUT entry stores the paragraph index at page-break time — i.e. the last
  // <p> whose start tag had been seen while page i was being laid out. Paragraph
  // P therefore first appears on the smallest i where storedPIdx[i] >= P.
  uint16_t pagePIdx = 0;
  for (uint16_t i = 0; i < count; i++) {
    const uint32_t entryOffset = paragraphLutEntryOffset(lutStart, i) + sizeof(uint32_t);
    const uint64_t requiredOffset = static_cast<uint64_t>(entryOffset) + sizeof(uint16_t);
    if (requiredOffset > fileSize) {
      f.close();
      return std::nullopt;
    }
    if (!readAt(f, entryOffset, pagePIdx)) return std::nullopt;
    if (pagePIdx >= pIndex) {
      f.close();
      return i;
    }
  }

  f.close();
  // Past the chapter's last paragraph: its last page. None counted (wrapped, see above): the number says nothing.
  if (pagePIdx == 0) return std::nullopt;
  return static_cast<uint16_t>(count - 1);
}

std::optional<uint16_t> Section::getParagraphIndexForPage(const uint16_t page) const {
  FsFile f;
  uint16_t count = 0;
  uint32_t lutStart = 0;
  if (!readParagraphLutHeader(f, count, lutStart)) {
    return std::nullopt;
  }
  if (page >= count) {
    f.close();
    return std::nullopt;
  }

  const uint32_t fileSize = f.size();
  const uint32_t entryOffset = paragraphLutEntryOffset(lutStart, page) + sizeof(uint32_t);
  const uint64_t requiredOffset = static_cast<uint64_t>(entryOffset) + sizeof(uint16_t);
  if (requiredOffset > fileSize) {
    f.close();
    return std::nullopt;
  }

  // Seek directly to the paragraphIndex field of the requested entry (skip visibleTextOffset)
  uint16_t pIdx = 0;
  if (!readAt(f, entryOffset, pIdx)) return std::nullopt;

  f.close();
  // 0 means no <p> had been opened by the time this page broke, so this page has no paragraph
  // to be anchored on -- report that rather than the index, which getPageForParagraphIndex
  // cannot map back to anything but page 0. Callers all have a page-number fallback.
  if (pIdx == 0) {
    return std::nullopt;
  }
  return pIdx;
}

std::optional<uint16_t> Section::getPageForListItemIndex(const uint16_t liIndex) const {
  if (liIndex == 0) {
    return std::nullopt;
  }

  FsFile f;
  uint16_t count = 0;
  uint32_t lutStart = 0;
  if (!readParagraphLutHeader(f, count, lutStart)) {
    return std::nullopt;
  }
  const uint32_t fileSize = f.size();

  // Mirror getPageForParagraphIndex: each entry stores the running li count at page-break
  // time, so the target li first appears on the smallest i where storedLiIdx[i] >= liIndex.
  // The listItemIndex field follows visibleTextOffset + paragraphIndex within each entry.
  uint16_t pageLiIdx = 0;
  for (uint16_t i = 0; i < count; i++) {
    const uint32_t entryOffset = paragraphLutEntryOffset(lutStart, i) + sizeof(uint32_t) + sizeof(uint16_t);
    const uint64_t requiredOffset = static_cast<uint64_t>(entryOffset) + sizeof(uint16_t);
    if (requiredOffset > fileSize) {
      f.close();
      return std::nullopt;
    }
    if (!readAt(f, entryOffset, pageLiIdx)) return std::nullopt;
    if (pageLiIdx >= liIndex) {
      f.close();
      return i;
    }
  }

  f.close();
  if (pageLiIdx == 0) return std::nullopt;  // no list item counted, as for the paragraphs above
  return static_cast<uint16_t>(count - 1);
}

std::optional<uint32_t> Section::getVisibleTextOffsetForPage(const uint16_t page) const {
  FsFile f;
  uint16_t count = 0;
  uint32_t lutStart = 0;
  if (!readParagraphLutHeader(f, count, lutStart)) {
    return std::nullopt;
  }
  if (page >= count) {
    f.close();
    return std::nullopt;
  }
  const uint32_t entryOffset = paragraphLutEntryOffset(lutStart, page);
  if (static_cast<uint64_t>(entryOffset) + sizeof(uint32_t) > f.size()) {
    f.close();
    return std::nullopt;
  }
  uint32_t offset = 0;
  if (!readAt(f, entryOffset, offset)) return std::nullopt;
  f.close();
  return offset;
}

std::optional<uint32_t> Section::getVisibleTextOffsetAfterPage(const uint16_t page) const {
  FsFile f;
  uint16_t count = 0;
  uint32_t lutStart = 0;
  if (!readParagraphLutHeader(f, count, lutStart)) {
    return std::nullopt;
  }
  const uint32_t fileSize = f.size();
  std::optional<uint32_t> own;
  for (uint16_t i = page; i < count; i++) {
    const uint32_t entryOffset = paragraphLutEntryOffset(lutStart, i);
    if (static_cast<uint64_t>(entryOffset) + sizeof(uint32_t) > fileSize) {
      break;
    }
    uint32_t start = 0;
    if (!readAt(f, entryOffset, start)) return std::nullopt;
    if (i == page) {
      own = start;
    } else if (start > *own) {
      f.close();
      return start;
    }
  }
  f.close();
  return std::nullopt;
}

std::optional<uint16_t> Section::getPageForVisibleTextOffset(const uint32_t offset) const {
  FsFile f;
  uint16_t count = 0;
  uint32_t lutStart = 0;
  if (!readParagraphLutHeader(f, count, lutStart)) {
    return std::nullopt;
  }
  const uint32_t fileSize = f.size();
  // Starts are in page order. The answer is the last page whose start is <= offset, so a run of
  // pages sharing one start (an image, rule or table page followed by the text at the same offset)
  // answers its LAST page, the one holding the text at that offset. An offset below page 0's start
  // (a chapter that opens with hidden text) is on page 0.
  std::optional<uint16_t> found;
  for (uint16_t i = 0; i < count; i++) {
    const uint32_t entryOffset = paragraphLutEntryOffset(lutStart, i);
    if (static_cast<uint64_t>(entryOffset) + sizeof(uint32_t) > fileSize) {
      break;
    }
    uint32_t start = 0;
    if (!readAt(f, entryOffset, start)) return std::nullopt;
    if (start > offset) {
      if (i == 0) found = 0;
      break;
    }
    found = i;
  }
  f.close();
  return found;
}
