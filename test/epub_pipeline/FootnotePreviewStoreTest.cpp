// Cover for the incremental footnote preview store.
//
// Inline expansion makes note text a LAYOUT input: it changes line breaking, so it must be in
// place before a spine is laid out, or that spine's page cache is written under the previews-on
// key while showing bare markers — damage that survives every later visit. The store therefore
// grows from inside the build, one spine at a time, in the gap between the extract and the
// layout parse. These tests pin the three properties that makes it safe to rely on:
//
//   1. it accumulates across spines and is idempotent per spine,
//   2. a spine resolved earlier costs no archive access at all,
//   3. note documents get banked on the way past, so the next chapter pointing into one reads
//      it from SD instead of inflating it again.
#include <Arduino.h>
#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include "Epub.h"
#include "Epub/FootnotePreviews.h"
#include "Epub/Section.h"
#include "GfxRenderer.h"
#include "StoredZipWriter.h"
#include "src/activities/reader/ChapterRebuilds.h"
#include "src/activities/reader/EpubNavigationTarget.h"
#include "test/shims/HostTempDir.h"

namespace fs = std::filesystem;

namespace {

// chapter1 carries the callers; notes.xhtml holds every note body.
constexpr int kChapterSpine = 0;
constexpr int kNotesSpine = 1;

std::string freshDir(const std::string& tag) {
  const auto dir = hostTempDir() / "footnote_store_test" / tag;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir.string();
}

const std::string kCorpusEpub = std::string(CORPUS_DIR) + "/test_inline_footnotes.epub";

uintmax_t storeSize(const Epub& epub) {
  const std::string path = epub.getCachePath() + FootnotePreviews::CACHE_FILENAME;
  std::error_code ec;
  const auto size = fs::file_size(path, ec);
  return ec ? 0 : size;
}

// Layout of the store's fixed part: a 12-byte header, then the resolved-spine bitmap, then the
// blob. Spelled out here rather than shared with the implementation so that a format change has
// to be made deliberately in two places instead of silently agreeing with itself.
constexpr size_t kHeaderBytes = 12;
constexpr size_t kResolvedBitmapBytes = 64;
constexpr size_t kBlobStart = kHeaderBytes + kResolvedBitmapBytes;

// Every note text the store holds, in blob order. Reading the format here rather than through
// Lookup keeps the test honest about what actually landed on disk.
std::vector<std::string> storeTexts(const Epub& epub) {
  std::vector<std::string> texts;
  std::ifstream in(epub.getCachePath() + FootnotePreviews::CACHE_FILENAME, std::ios::binary);
  if (!in) return texts;
  const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  if (bytes.size() < kBlobStart) return texts;
  uint16_t count = 0;
  uint32_t indexOffset = 0;
  memcpy(&count, bytes.data() + 6, sizeof(count));
  memcpy(&indexOffset, bytes.data() + 8, sizeof(indexOffset));
  size_t off = kBlobStart;
  for (uint16_t i = 0; i < count && off + 2 <= indexOffset; ++i) {
    uint16_t len = 0;
    memcpy(&len, bytes.data() + off, sizeof(len));
    off += sizeof(len);
    if (off + len > bytes.size()) break;
    texts.emplace_back(bytes, off, len);
    off += len;
  }
  return texts;
}

std::shared_ptr<Epub> openBook(const std::string& path, const std::string& cacheDir) {
  auto epub = std::make_shared<Epub>(path, cacheDir);
  EXPECT_TRUE(epub->load(true));
  return epub;
}

}  // namespace

TEST(FootnotePreviewStore, AccumulatesPerSpineAndIsIdempotent) {
  const std::string cacheDir = freshDir("accumulates");
  auto epub = openBook(kCorpusEpub, cacheDir);

  // Nothing is resolved until a spine asks for it — a book whose notes the reader never reaches
  // must never pay for them.
  EXPECT_FALSE(FootnotePreviews::cacheExists(epub->getCachePath()));

  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterSpine));
  const std::vector<std::string> afterFirst = storeTexts(*epub);
  EXPECT_FALSE(afterFirst.empty()) << "chapter1's callers should have resolved to note text";

  // Second pass over the same spine: every target is already known, so it appends nothing and
  // leaves the file byte-for-byte alone.
  const uintmax_t sizeAfterFirst = storeSize(*epub);
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterSpine));
  EXPECT_EQ(storeSize(*epub), sizeAfterFirst);
  EXPECT_EQ(storeTexts(*epub), afterFirst);

  // The notes spine itself carries no callers, so resolving it is a no-op rather than an error.
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kNotesSpine));
  EXPECT_EQ(storeTexts(*epub), afterFirst);
}

TEST(FootnotePreviewStore, BanksTheNoteDocumentItStreams) {
  const std::string cacheDir = freshDir("banks_notes");
  auto epub = openBook(kCorpusEpub, cacheDir);

  // notes.xhtml has never been built as a chapter, so nothing has banked it yet.
  const std::string notesHtml = Section::sectionHtmlCachePath(epub->getCachePath(), kNotesSpine);
  ASSERT_FALSE(fs::exists(notesHtml));

  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterSpine));

  // Banked at full length, which is exactly the staleness test the section builder applies
  // before reusing it — so the next reader of that spine skips inflation too.
  ASSERT_TRUE(fs::exists(notesHtml));
  size_t inflatedSize = 0;
  ASSERT_TRUE(epub->getSpineItemInflatedSize(kNotesSpine, &inflatedSize));
  EXPECT_EQ(fs::file_size(notesHtml), inflatedSize);
}

TEST(FootnotePreviewStore, BuildResolvesItsOwnSpine) {
  const std::string cacheDir = freshDir("build_resolves");
  auto epub = openBook(kCorpusEpub, cacheDir);

  GfxRenderer renderer;
  Section section(epub, kChapterSpine, renderer);
  Section::BuildParams params;
  params.viewportWidth = 480;
  params.viewportHeight = 800;
  params.lineCompression = TextScale();
  params.inlineFootnotePreviews = true;

  // The build must produce the note text itself. Before this change the reader had to gather the
  // whole book up front and then throw the chapter away and rebuild it.
  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  EXPECT_FALSE(storeTexts(*epub).empty());
}

// The other real-world shape: one note per spine document, so a single chapter's callers point
// into several different files (Feet of Clay puts 14 notes in 14 documents, Small Gods 10 in 10).
// Nothing else in the corpus exercises multiple note documents in one pass, and nothing else
// exercises banking a document that is a spine entry no reader ever opens as a chapter.
TEST(FootnotePreviewStore, ResolvesNotesSplitAcrossManyDocuments) {
  const std::string cacheDir = freshDir("split_notes");
  auto epub = openBook(std::string(CORPUS_DIR) + "/test_split_footnotes.epub", cacheDir);

  // chapter1 -> note1..note3 (spines 2..4), chapter2 -> note4 plus note1 again.
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  const std::vector<std::string> afterChapter1 = storeTexts(*epub);
  EXPECT_EQ(afterChapter1.size(), 3u);
  for (int noteSpine = 2; noteSpine <= 4; ++noteSpine) {
    EXPECT_TRUE(fs::exists(Section::sectionHtmlCachePath(epub->getCachePath(), noteSpine)))
        << "note document at spine " << noteSpine << " should have been banked on the way past";
  }

  // Chapter two adds exactly one note: its other caller points at a note already resolved, which
  // must not be re-streamed or re-stored.
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 1));
  const std::vector<std::string> afterChapter2 = storeTexts(*epub);
  EXPECT_EQ(afterChapter2.size(), 4u);

  // Chrome that real converters emit around a note body — the number as a heading, and the link
  // back to the caller — must not eat the preview's width.
  for (const std::string& text : afterChapter2) {
    EXPECT_EQ(text.find("note_"), std::string::npos) << "backlink text leaked into: " << text;
    EXPECT_FALSE(text.empty());
    EXPECT_FALSE(isdigit(static_cast<unsigned char>(text[0]))) << "heading number leaked into: " << text;
  }
}

// With the bit set the resolver must not read the document at all — not the banked XHTML, not the
// archive. Removing both is the only way to assert that from outside, and it is the property the
// per-build cost rests on: before the bit existed, every rebuild re-scanned the whole spine with a
// 9.2 KB parser just to discover nothing was missing.
TEST(FootnotePreviewStore, ResolvedSpineIsNotScannedAgain) {
  const std::string cacheDir = freshDir("no_rescan");
  const std::string epubCopy = cacheDir + "/book.epub";
  fs::copy_file(kCorpusEpub, epubCopy);
  auto epub = openBook(epubCopy, cacheDir);

  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterSpine));
  const std::vector<std::string> resolved = storeTexts(*epub);
  ASSERT_FALSE(resolved.empty());

  fs::remove(epubCopy);
  fs::remove(Section::sectionHtmlCachePath(epub->getCachePath(), kChapterSpine));  // if it was banked

  EXPECT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterSpine));
  EXPECT_EQ(storeTexts(*epub), resolved);
}

// ---------------------------------------------------------------------------------------------
// The index MERGE, at a scale the fixtures above cannot reach.
//
// The store's index lives on disk and is never held in RAM: a pass parks it in a spill file, its
// blobs overwrite it, and commit() merges the spill with the pass's own rows straight back out.
// Above, that merge runs with four notes and a single pass, which is exactly the size at which a
// wrong merge still looks right. These tests give it several passes over hundreds of notes, with
// key hashes that interleave the two sides arbitrarily, and check the three properties a reader
// depends on: every note is findable, the index is ordered so the binary search can find it, and
// a note reached again from another chapter is not stored twice.
namespace {

// A book of `chapters` chapters, each with `notesPerChapter` callers into one shared notes
// document. Deliberately minimal — no size padding, no front matter; the shapes those cover are
// the subject of FootnoteResolveSliceTest. Note text is a function of the note's id so the test
// can assert the exact string that came back, not merely that something did.
//
// With `citePreviousChapter`, every chapter after the first also calls the previous chapter's
// notes again, the way a shared notes document gets cited from more than one place.
std::string noteTextFor(const int id) { return "Note " + std::to_string(id) + " body text for the merge test."; }

std::string makeManyNotesBook(const std::string& dir, const int chapters, const int notesPerChapter,
                              const bool citePreviousChapter = false) {
  test_zip::StoredZipWriter zip;
  std::string manifest, spine, notesBodies;
  int noteId = 0;
  for (int c = 0; c < chapters; ++c) {
    const std::string name = "chapter" + std::to_string(c) + ".xhtml";
    std::string body;
    for (int n = 0; n < notesPerChapter; ++n) {
      const std::string id = std::to_string(++noteId);
      body += "<p>Prose before the marker<a href=\"notes.xhtml#ft_" + id + "\" id=\"ft" + id +
              "\"><sup>*</sup></a> and after it.</p>\n";
      notesBodies += "<p id=\"ft_" + id + "\"><a href=\"" + name + "#ft" + id + "\"><sup>*</sup></a>" +
                     noteTextFor(noteId) + "</p>\n";
    }
    if (citePreviousChapter && c > 0) {
      for (int id = (c - 1) * notesPerChapter + 1; id <= c * notesPerChapter; ++id) {
        body += "<p>As noted before<a href=\"notes.xhtml#ft_" + std::to_string(id) + "\"><sup>*</sup></a>.</p>\n";
      }
    }
    zip.add("OEBPS/" + name,
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
            "<head><title>C</title></head><body>\n" +
                body + "</body></html>\n");
    manifest +=
        "<item id=\"c" + std::to_string(c) + "\" href=\"" + name + "\" media-type=\"application/xhtml+xml\"/>\n";
    spine += "<itemref idref=\"c" + std::to_string(c) + "\"/>";
  }
  zip.add("OEBPS/notes.xhtml",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
          "<head><title>N</title></head><body>\n" +
              notesBodies + "</body></html>\n");
  manifest += "<item id=\"n\" href=\"notes.xhtml\" media-type=\"application/xhtml+xml\"/>\n";
  spine += "<itemref idref=\"n\"/>";

  zip.add("OEBPS/content.opf",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
          "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\">\n"
          "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">many-notes"
          "</dc:identifier><dc:title>Many Notes</dc:title><dc:language>en</dc:language></metadata>\n"
          "<manifest>\n" +
              manifest + "</manifest>\n<spine>" + spine + "</spine>\n</package>\n");
  zip.add("mimetype", "application/epub+zip");
  zip.add("META-INF/container.xml",
          "<?xml version=\"1.0\"?>\n"
          "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
          "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" "
          "media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");

  const std::string path = dir + "/many_notes.epub";
  zip.write(path);
  return path;
}

// The index as it sits on disk: count, then the rows. Read from the bytes rather than through
// Lookup, so the test can say something about the ORDER the search depends on and not only about
// what a search happens to return.
struct OnDiskIndex {
  uint16_t count = 0;
  std::vector<std::pair<uint32_t, uint32_t>> rows;  // keyHash, blobOffset
};

OnDiskIndex readIndex(const Epub& epub) {
  OnDiskIndex out;
  std::ifstream in(epub.getCachePath() + FootnotePreviews::CACHE_FILENAME, std::ios::binary);
  if (!in) return out;
  const std::string bytes{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
  if (bytes.size() < kBlobStart) return out;
  uint32_t indexOffset = 0;
  memcpy(&out.count, bytes.data() + 6, sizeof(out.count));
  memcpy(&indexOffset, bytes.data() + 8, sizeof(indexOffset));
  // The invariant Lookup::open and Store::open both validate before trusting the file.
  EXPECT_EQ(bytes.size(), indexOffset + static_cast<size_t>(out.count) * 8) << "store length does not match its header";
  for (uint16_t i = 0; i < out.count; ++i) {
    const size_t at = indexOffset + static_cast<size_t>(i) * 8;
    if (at + 8 > bytes.size()) break;
    uint32_t keyHash = 0, blobOffset = 0;
    memcpy(&keyHash, bytes.data() + at, sizeof(keyHash));
    memcpy(&blobOffset, bytes.data() + at + 4, sizeof(blobOffset));
    out.rows.emplace_back(keyHash, blobOffset);
  }
  return out;
}

}  // namespace

// Five passes, 140 notes each. Every note must come back with its own text — a merge that drops
// one side, or writes the rows out of order, loses notes the binary search then cannot find.
// 700 notes is also past the 512 the store used to cap at, so this fails outright on the old
// budget rather than merely losing the ordering.
TEST(FootnotePreviewStore, MergesHundredsOfNotesAcrossPasses) {
  constexpr int kChapters = 5;
  constexpr int kPerChapter = 140;
  const std::string dir = freshDir("merge_scale");
  const std::string book = makeManyNotesBook(dir, kChapters, kPerChapter);
  auto epub = openBook(book, dir + "/cache");

  for (int c = 0; c < kChapters; ++c) {
    ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, c)) << "chapter " << c << " failed to resolve";
  }

  const OnDiskIndex index = readIndex(*epub);
  EXPECT_EQ(index.count, kChapters * kPerChapter) << "the merge lost or duplicated notes";

  // Ordered, and strictly so: the search assumes both.
  bool sorted = true;
  bool unique = true;
  for (size_t i = 1; i < index.rows.size(); ++i) {
    if (index.rows[i].first < index.rows[i - 1].first) sorted = false;
    if (index.rows[i].first == index.rows[i - 1].first) unique = false;
  }
  EXPECT_TRUE(sorted) << "the merged index is not ordered by key hash";
  EXPECT_TRUE(unique) << "the merged index contains duplicate keys";

  // And every note actually resolves to ITS text, through the same Lookup the layout parse uses.
  FootnotePreviews::Lookup lookup;
  ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), /*currentSpineIndex=*/0));
  int missing = 0;
  int wrong = 0;
  for (int id = 1; id <= kChapters * kPerChapter; ++id) {
    const std::string href = "notes.xhtml#ft_" + std::to_string(id);
    std::string text;
    if (!lookup.find(href.c_str(), text)) {
      ++missing;
    } else if (text != noteTextFor(id)) {
      ++wrong;
    }
  }
  EXPECT_EQ(missing, 0) << missing << " notes are in no index the reader can search";
  EXPECT_EQ(wrong, 0) << wrong << " notes resolved to another note's text";
}

// The footnote list keeps where each text stands and reads the ones it draws. The place has to give that note's text,
// also after other chapters added theirs: a pass writes over the index, never over a text.
TEST(FootnotePreviewStore, ATextIsReadByItsPlaceAlsoAfterMoreWereAdded) {
  constexpr int kPerChapter = 64;
  const std::string dir = freshDir("text_by_place");
  const std::string book = makeManyNotesBook(dir, /*chapters=*/3, kPerChapter);
  auto epub = openBook(book, dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));

  std::vector<uint32_t> places(kPerChapter + 1, 0);
  {
    FootnotePreviews::Lookup lookup;
    ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), /*currentSpineIndex=*/0));
    for (int id = 1; id <= kPerChapter; ++id) {
      places[id] = lookup.locate(("notes.xhtml#ft_" + std::to_string(id)).c_str());
      EXPECT_NE(places[id], FootnotePreviews::NO_TEXT) << "note " << id;
    }
    EXPECT_EQ(lookup.locate("notes.xhtml#ft_9999"), FootnotePreviews::NO_TEXT);
    EXPECT_EQ(lookup.locate("notes.xhtml"), FootnotePreviews::NO_TEXT) << "a link to a document, not into it";
  }
  const auto wrongTexts = [&] {
    FootnotePreviews::TextReader texts(epub->getCachePath());
    int wrong = 0;
    for (int id = 1; id <= kPerChapter; ++id) {
      std::string text;
      if (!texts.read(places[id], text) || text != noteTextFor(id)) ++wrong;
    }
    return wrong;
  };
  EXPECT_EQ(wrongTexts(), 0);

  const auto before = storeSize(*epub);
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 1));
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 2));
  ASSERT_GT(storeSize(*epub), before) << "nothing was added, so this says nothing";
  EXPECT_EQ(wrongTexts(), 0) << "a text moved when more were added";
}

// While a pass adds a chapter's notes, their texts stand where the index was, and the index waits beside the store. The
// footnote list asks for the notes of the chapter on screen at that moment, when the next chapter is being built; and a
// power cut leaves the card like that.
namespace {
std::string fileBytes(const fs::path& path) {
  std::ifstream in(path, std::ios::binary);
  return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::string storeBytes(const Epub& epub) { return fileBytes(epub.getCachePath() + FootnotePreviews::CACHE_FILENAME); }

struct TrackOpenPaths {
  TrackOpenPaths() { HalFile::trackOpenPaths = true; }
  ~TrackOpenPaths() {
    HalFile::trackOpenPaths = false;
    HalFile::openPaths.clear();
    HalFile::removedWhileOpen.clear();
    HalFile::lengthOnCard.clear();
    HalFile::writtenSinceSync.clear();
  }
};

fs::path parkedIndex(const Epub& epub) { return epub.getCachePath() + FootnotePreviews::CACHE_FILENAME + ".idx"; }

// Runs `pass` until its texts stand on the store's index. False when it ended before.
bool stepOntoTheIndex(FootnotePreviews::Resolver& pass, const Epub& epub) {
  const std::string before = storeBytes(epub);
  uint32_t indexOffset = 0;
  memcpy(&indexOffset, before.data() + 8, sizeof(indexOffset));
  const std::string row = before.substr(indexOffset, 8);
  while (pass.step() == FootnotePreviews::Resolver::Step::More) {
    if (storeBytes(epub).compare(indexOffset, 8, row) != 0) return true;
  }
  return false;
}

// How many of the notes 1 to `last` a lookup does not give, or gives another's text for.
int notesLost(const std::shared_ptr<Epub>& epub, const int last) {
  FootnotePreviews::Lookup lookup;
  if (!lookup.open(epub->getCachePath(), epub.get(), /*currentSpineIndex=*/0)) return last;
  int lost = 0;
  for (int id = 1; id <= last; ++id) {
    std::string text;
    if (!lookup.find(("notes.xhtml#ft_" + std::to_string(id)).c_str(), text) || text != noteTextFor(id)) ++lost;
  }
  return lost;
}
}  // namespace

TEST(FootnotePreviewStore, ALookupInTheMiddleOfAPassFindsTheNotesFromBefore) {
  constexpr int kPerChapter = 140;
  const std::string dir = freshDir("lookup_in_pass");
  auto epub = openBook(makeManyNotesBook(dir, /*chapters=*/2, kPerChapter), dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));

  FootnotePreviews::Resolver pass;
  ASSERT_TRUE(pass.begin(*epub, 1));
  ASSERT_TRUE(stepOntoTheIndex(pass, *epub)) << "the pass ended before anything stood on the index";
  EXPECT_EQ(notesLost(epub, kPerChapter), 0);

  auto step = FootnotePreviews::Resolver::Step::More;
  while (step == FootnotePreviews::Resolver::Step::More) step = pass.step();
  EXPECT_EQ(step, FootnotePreviews::Resolver::Step::Done);
  EXPECT_EQ(notesLost(epub, 2 * kPerChapter), 0);
  EXPECT_FALSE(fs::exists(parkedIndex(*epub)));
}

TEST(FootnotePreviewStore, APowerCutInTheMiddleOfAPassLosesNoNote) {
  constexpr int kPerChapter = 140;
  const std::string dir = freshDir("cut_in_pass");
  const std::string book = makeManyNotesBook(dir, /*chapters=*/2, kPerChapter);
  auto epub = openBook(book, dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  const auto sizeBefore = storeSize(*epub);

  FootnotePreviews::Resolver pass;
  ASSERT_TRUE(pass.begin(*epub, 1));
  ASSERT_TRUE(stepOntoTheIndex(pass, *epub)) << "the pass ended before anything stood on the index";

  // FAT writes a file's new length when the file is closed: the cut leaves the old one as a rule.
  for (const bool lengthWritten : {false, true}) {
    SCOPED_TRACE(lengthWritten ? "with the new length" : "with the old length");
    const std::string cutDir = dir + (lengthWritten ? "/cut_new" : "/cut_old");
    fs::copy(dir + "/cache", cutDir, fs::copy_options::recursive);
    auto after = openBook(book, cutDir);
    ASSERT_TRUE(fs::exists(parkedIndex(*after)));
    if (!lengthWritten) fs::resize_file(after->getCachePath() + FootnotePreviews::CACHE_FILENAME, sizeBefore);

    EXPECT_EQ(notesLost(after, kPerChapter), 0) << "before the next pass";
    ASSERT_TRUE(FootnotePreviews::resolveSpine(*after, 1));
    EXPECT_EQ(notesLost(after, 2 * kPerChapter), 0) << "after the next pass";
    EXPECT_EQ(readIndex(*after).count, 2 * kPerChapter);
    EXPECT_FALSE(fs::exists(parkedIndex(*after)));
  }
}

// The end of a pass, and of one that is given up (a page turn takes the build's memory back): the new header goes into
// the store. The card must know the file's new length by then, or a cut leaves a header that speaks of more than there
// is.
TEST(FootnotePreviewStore, APowerCutAtTheEndOfAPassLosesNoNote) {
  constexpr int kPerChapter = 140;
  const TrackOpenPaths tracking;
  for (const bool givenUp : {false, true}) {
    SCOPED_TRACE(givenUp ? "a pass given up" : "a pass done");
    const std::string dir = freshDir(givenUp ? "cut_giving_up" : "cut_at_end");
    const std::string book = makeManyNotesBook(dir, /*chapters=*/2, kPerChapter);
    auto epub = openBook(book, dir + "/cache");
    ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
    const std::string before = storeBytes(*epub);

    auto pass = std::make_unique<FootnotePreviews::Resolver>();
    ASSERT_TRUE(pass->begin(*epub, 1));
    ASSERT_TRUE(stepOntoTheIndex(*pass, *epub)) << "the pass ended before anything stood on the index";
    const std::string storePath = epub->getCachePath() + FootnotePreviews::CACHE_FILENAME;
    const std::string parked = fileBytes(parkedIndex(*epub));
    ASSERT_EQ(parked.size(), kPerChapter * 8u);
    uintmax_t lengthOnCard = 0;
    HalFile::beforeWrite = [&](const std::string& path, const size_t at) {
      if (path == storePath && at == 0 && lengthOnCard == 0) lengthOnCard = HalFile::lengthOnCard[path];
    };
    if (!givenUp) {
      while (pass->step() == FootnotePreviews::Resolver::Step::More) {
      }
    }
    pass.reset();
    HalFile::beforeWrite = nullptr;
    ASSERT_GT(lengthOnCard, 0u) << "no new header was written";

    for (const bool headerWritten : {false, true}) {
      SCOPED_TRACE(headerWritten ? "after the header" : "before the header");
      const std::string cutDir = dir + (headerWritten ? "/cut_after" : "/cut_before");
      fs::copy(dir + "/cache", cutDir, fs::copy_options::recursive);
      auto after = openBook(book, cutDir);
      std::string bytes = storeBytes(*epub).substr(0, lengthOnCard);
      if (!headerWritten) bytes.replace(0, kBlobStart, before, 0, kBlobStart);
      std::ofstream(after->getCachePath() + FootnotePreviews::CACHE_FILENAME, std::ios::binary) << bytes;
      std::ofstream(parkedIndex(*after), std::ios::binary) << parked;

      EXPECT_EQ(notesLost(after, kPerChapter), 0) << "before the next pass";
      ASSERT_TRUE(FootnotePreviews::resolveSpine(*after, 1));
      EXPECT_EQ(notesLost(after, 2 * kPerChapter), 0) << "after the next pass";
      EXPECT_EQ(readIndex(*after).count, 2 * kPerChapter);
    }
  }
}

// After such a cut, one card error: the store must not be taken for one without a parked index, nor for none at all.
TEST(FootnotePreviewStore, ACardErrorAfterAPowerCutLosesNoNote) {
  constexpr int kPerChapter = 140;
  const std::string dir = freshDir("cut_and_card_error");
  const std::string book = makeManyNotesBook(dir, /*chapters=*/2, kPerChapter);
  auto epub = openBook(book, dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  const auto sizeBefore = storeSize(*epub);
  FootnotePreviews::Resolver pass;
  ASSERT_TRUE(pass.begin(*epub, 1));
  ASSERT_TRUE(stepOntoTheIndex(pass, *epub)) << "the pass ended before anything stood on the index";

  enum class Fault { LookingForTheIndex, OpeningTheIndex, LookingForTheStore, ReadingTheHeader };
  for (const Fault fault :
       {Fault::LookingForTheIndex, Fault::OpeningTheIndex, Fault::LookingForTheStore, Fault::ReadingTheHeader}) {
    SCOPED_TRACE("fault " + std::to_string(static_cast<int>(fault)));
    const std::string cutDir = dir + "/cut_" + std::to_string(static_cast<int>(fault));
    fs::copy(dir + "/cache", cutDir, fs::copy_options::recursive);
    auto after = openBook(book, cutDir);
    const std::string storePath = after->getCachePath() + FootnotePreviews::CACHE_FILENAME;
    fs::resize_file(storePath, sizeBefore);
    const std::string cut = storeBytes(*after);

    switch (fault) {
      case Fault::LookingForTheIndex:
        HalStorage::failLookupsOf = parkedIndex(*after).string();
        break;
      case Fault::OpeningTheIndex:
        HalStorage::failReadOpensOf = parkedIndex(*after).string();
        break;
      case Fault::LookingForTheStore:
        HalStorage::failLookupsOf = storePath;
        break;
      case Fault::ReadingTheHeader:
        HalFile::failReadAt = 0;
        break;
    }
    const bool resolved = FootnotePreviews::resolveSpine(*after, 1);
    HalStorage::failLookupsOf.clear();
    HalStorage::failReadOpensOf.clear();
    HalFile::failReadAt = -1;
    EXPECT_FALSE(resolved) << "the chapter must be tried again";
    EXPECT_TRUE(storeBytes(*after) == cut) << "the store was written to";

    EXPECT_EQ(notesLost(after, kPerChapter), 0);
    ASSERT_TRUE(FootnotePreviews::resolveSpine(*after, 1));
    EXPECT_EQ(notesLost(after, 2 * kPerChapter), 0);
  }
}

// A chapter laid out while the card does not give its notes shows plain markers. It is marked, so that a build ahead of
// the reader is thrown away and made again.
TEST(FootnotePreviewStore, ABuildThatCannotReadTheNotesIsMarked) {
  const std::string dir = freshDir("build_card_error");
  auto epub = openBook(kCorpusEpub, dir);
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kChapterSpine));

  GfxRenderer renderer;
  Section section(epub, kChapterSpine, renderer);
  Section::BuildParams params;
  params.viewportWidth = 480;
  params.viewportHeight = 800;
  params.lineCompression = TextScale();
  params.inlineFootnotePreviews = true;
  HalStorage::failLookupsOf = parkedIndex(*epub).string();
  const bool built = section.createSectionFile(params, {}, /*skipEviction=*/true);
  HalStorage::failLookupsOf.clear();
  EXPECT_TRUE(built);
  EXPECT_TRUE(section.isFootnotePreviewsUnresolved());
  EXPECT_NE(ChapterRebuilds::lacksOf(section), 0) << "a second try like this one is not the last";

  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  EXPECT_FALSE(section.isFootnotePreviewsUnresolved());
  EXPECT_EQ(ChapterRebuilds::lacksOf(section), 0);
}

namespace {

Section::BuildParams smallPagesWithNotes() {
  Section::BuildParams p;
  p.viewportWidth = 480;
  p.viewportHeight = 96;
  p.lineCompression = TextScale();
  p.inlineFootnotePreviews = true;
  return p;
}

}  // namespace

// The one the reader waits for is kept, plain markers and all. Its file says so, or it would be served that way for
// good: the reader lays it out once more when the chapter is opened again.
TEST(FootnotePreviewStore, AChapterLaidOutWithoutItsNotesIsBuiltAgain) {
  const std::string dir = freshDir("kept_without_notes");
  auto epub = openBook(makeManyNotesBook(dir, /*chapters=*/1, /*notesPerChapter=*/20), dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  const Section::BuildParams params = smallPagesWithNotes();
  GfxRenderer renderer;
  {
    Section section(epub, 0, renderer);
    HalStorage::failLookupsOf = parkedIndex(*epub).string();
    const bool built = section.createSectionFile(params, {}, /*skipEviction=*/true);
    HalStorage::failLookupsOf.clear();
    ASSERT_TRUE(built);
    ASSERT_TRUE(section.isFootnotePreviewsUnresolved());
  }

  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.loadSectionFile(params));
  const uint16_t plainPages = section.pageCount;
  ChapterRebuilds rebuilds;
  EXPECT_TRUE(rebuilds.due(section, 0));
  EXPECT_FALSE(rebuilds.due(section, 0)) << "once while the book is open";

  // The notes make the chapter longer: a saved page is found by its text, taken while the old layout is there.
  std::vector<EpubNavigationTarget> places;
  std::vector<uint32_t> offsets;
  for (uint16_t page = 0; page < plainPages; ++page) {
    offsets.push_back(section.getVisibleTextOffsetForPage(page).value_or(0));
    places.push_back(EpubNavigationTarget::makeSavedPage(0, page, plainPages, 0));
    ASSERT_TRUE(places.back().pinToText(section, 0));
  }
  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  EXPECT_GT(section.pageCount, plainPages);
  for (uint16_t page = 0; page < plainPages; ++page) {
    places[page].resolveInto(section, 0);
    const auto shown = static_cast<uint16_t>(section.currentPage);
    EXPECT_LE(section.getVisibleTextOffsetForPage(shown).value_or(UINT32_MAX), offsets[page]) << "page " << page;
    if (shown + 1 < section.pageCount) {
      EXPECT_GT(section.getVisibleTextOffsetForPage(shown + 1).value_or(0), offsets[page]) << "page " << page;
    }
  }

  Section after(epub, 0, renderer);
  ASSERT_TRUE(after.loadSectionFile(params));
  EXPECT_FALSE(ChapterRebuilds().due(after, 0));

  // Laid out without them once more, for whatever reason, it does not take the place of the one that has them. Not
  // where that one lacks something else either, which its file says with the same bit.
  for (const bool marked : {false, true}) {
    if (marked) after.noteUnreadablePage();
    Section worse(epub, 0, renderer);
    HalStorage::failLookupsOf = parkedIndex(*epub).string();
    const bool kept = worse.createSectionFile(params, {}, /*skipEviction=*/true);
    HalStorage::failLookupsOf.clear();
    EXPECT_FALSE(kept) << marked;
    Section still(epub, 0, renderer);
    ASSERT_TRUE(still.loadSectionFile(params));
    EXPECT_EQ(still.pageCount, after.pageCount) << marked;
    EXPECT_EQ(ChapterRebuilds().due(still, 0), marked);
  }

  // One that has them does.
  Section better(epub, 0, renderer);
  ASSERT_TRUE(better.createSectionFile(params, {}, /*skipEviction=*/true));
  Section last(epub, 0, renderer);
  ASSERT_TRUE(last.loadSectionFile(params));
  EXPECT_FALSE(ChapterRebuilds().due(last, 0));
}

namespace {

// One chapter that calls a note in notes.xhtml and one in gone.xhtml. The book lists both; `withBoth` says whether the
// archive has the second.
std::string makeBookMissingANoteFile(const std::string& dir, const bool withBoth) {
  const auto page = [](const std::string& body) {
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>T"
           "</title></head><body>\n" +
           body + "</body></html>\n";
  };
  const auto call = [](const std::string& file) {
    return "<p>Prose before the marker<a href=\"" + file + "#n1\"><sup>*</sup></a> and after it.</p>\n";
  };
  test_zip::StoredZipWriter zip;
  zip.add("OEBPS/chapter.xhtml", page(call("gone.xhtml") + call("notes.xhtml")));
  zip.add("OEBPS/notes.xhtml", page("<p id=\"n1\">The note that is there.</p>\n"));
  if (withBoth) zip.add("OEBPS/gone.xhtml", page("<p id=\"n1\">The note of the other file.</p>\n"));
  std::string manifest, spine;
  for (const char* const name : {"chapter", "gone", "notes"}) {
    manifest +=
        "<item id=\"" + std::string(name) + "\" href=\"" + name + ".xhtml\" media-type=\"application/xhtml+xml\"/>\n";
    spine += "<itemref idref=\"" + std::string(name) + "\"/>";
  }
  zip.add("OEBPS/content.opf",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
          "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\">\n"
          "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">missing-notes"
          "</dc:identifier><dc:title>Missing Notes</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n" +
              manifest + "</manifest>\n<spine>" + spine + "</spine>\n</package>\n");
  zip.add("mimetype", "application/epub+zip");
  zip.add("META-INF/container.xml",
          "<?xml version=\"1.0\"?>\n"
          "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
          "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" "
          "media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
  const std::string path = dir + "/missing_notes.epub";
  zip.write(path);
  return path;
}

}  // namespace

// A note file the book lists and does not have will not be there the next time either: the chapter gets the notes there
// are, and is not laid out again for the others in every session.
TEST(FootnotePreviewStore, ANoteFileTheBookDoesNotHaveIsNoCardError) {
  const std::string dir = freshDir("missing_note_file");
  auto epub = openBook(makeBookMissingANoteFile(dir, /*withBoth=*/false), dir + "/cache");
  const Section::BuildParams params = smallPagesWithNotes();
  GfxRenderer renderer;
  Section section(epub, 0, renderer);
  ASSERT_TRUE(section.createSectionFile(params, {}, /*skipEviction=*/true));
  EXPECT_FALSE(section.isFootnotePreviewsUnresolved());
  EXPECT_EQ(storeTexts(*epub), std::vector<std::string>{"The note that is there."});
  EXPECT_FALSE(FootnotePreviews::spineResolved(epub->getCachePath(), 0)) << "the next layout looks again";

  Section loaded(epub, 0, renderer);
  ASSERT_TRUE(loaded.loadSectionFile(params));
  EXPECT_FALSE(ChapterRebuilds().due(loaded, 0));
}

// One that is in the book and does not open is a card error, and nothing is kept from it.
TEST(FootnotePreviewStore, ANoteFileThatDoesNotOpenIsTriedAgain) {
  const std::string dir = freshDir("note_file_card_error");
  const std::string book = makeBookMissingANoteFile(dir, /*withBoth=*/true);
  auto epub = openBook(book, dir + "/cache");
  // The chapter itself comes from its copy on the card, as in a build.
  size_t size = 0;
  ASSERT_TRUE(epub->getSpineItemInflatedSize(0, &size));
  const std::string chapter = dir + "/chapter.html";
  {
    std::ofstream out(chapter, std::ios::binary);
    out << "<html xmlns=\"http://www.w3.org/1999/xhtml\"><body><p>Prose<a href=\"gone.xhtml#n1\"><sup>*</sup></a>"
        << "<a href=\"notes.xhtml#n1\"><sup>*</sup></a></p></body></html>";
  }
  ASSERT_LT(fs::file_size(chapter), size);
  std::ofstream(chapter, std::ios::binary | std::ios::app) << std::string(size - fs::file_size(chapter), '\n');

  fs::rename(book, book + ".away");
  const bool resolved = FootnotePreviews::resolveSpine(*epub, 0, chapter);
  fs::rename(book + ".away", book);
  EXPECT_FALSE(resolved);
  EXPECT_FALSE(FootnotePreviews::spineResolved(epub->getCachePath(), 0));

  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0, chapter));
  EXPECT_EQ(storeTexts(*epub).size(), 2u);
}

// A card with no room left, among the texts of a pass or among the rows of its index.
TEST(FootnotePreviewStore, AFullCardLosesNoNote) {
  constexpr int kPerChapter = 140;
  const std::string dir = freshDir("full_card");
  const std::string book = makeManyNotesBook(dir, /*chapters=*/2, kPerChapter);
  auto epub = openBook(book, dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  fs::copy(dir + "/cache", dir + "/whole", fs::copy_options::recursive);
  auto whole = openBook(book, dir + "/whole");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*whole, 1));
  const auto endOfRows = static_cast<long>(storeSize(*whole));
  const long endOfTexts = endOfRows - 2 * kPerChapter * 8;

  for (const long room : {endOfTexts - 500, endOfTexts + 500}) {
    SCOPED_TRACE(room < endOfTexts ? "full among the texts" : "full among the rows");
    const std::string fullDir = dir + (room < endOfTexts ? "/full_texts" : "/full_rows");
    fs::copy(dir + "/cache", fullDir, fs::copy_options::recursive);
    auto full = openBook(book, fullDir);
    HalFile::failWritesFrom = room;
    const bool first = FootnotePreviews::resolveSpine(*full, 1);
    const int lostAfterFirst = notesLost(full, kPerChapter);
    const bool second = FootnotePreviews::resolveSpine(*full, 1);
    const int lostAfterSecond = notesLost(full, kPerChapter);
    HalFile::failWritesFrom = -1;
    EXPECT_FALSE(first);
    EXPECT_EQ(lostAfterFirst, 0);
    EXPECT_FALSE(second);
    EXPECT_EQ(lostAfterSecond, 0);

    ASSERT_TRUE(FootnotePreviews::resolveSpine(*full, 1)) << "with room again";
    EXPECT_EQ(notesLost(full, 2 * kPerChapter), 0);
  }
}

// The end of a pass closes the store and opens it again for the header. The card may refuse that second open.
TEST(FootnotePreviewStore, AStoreThatDoesNotOpenForItsHeaderLosesNoNote) {
  constexpr int kPerChapter = 140;
  const std::string dir = freshDir("no_header");
  auto epub = openBook(makeManyNotesBook(dir, /*chapters=*/2, kPerChapter), dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));

  HalStorage::updateOpensLeft = 1;
  const bool done = FootnotePreviews::resolveSpine(*epub, 1);
  const int opensLeft = HalStorage::updateOpensLeft;
  HalStorage::updateOpensLeft = -1;
  EXPECT_FALSE(done);
  EXPECT_EQ(opensLeft, 0) << "the pass ended before it wrote anything";
  EXPECT_EQ(notesLost(epub, kPerChapter), 0);

  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 1));
  EXPECT_EQ(notesLost(epub, 2 * kPerChapter), 0);
  EXPECT_FALSE(fs::exists(parkedIndex(*epub)));
}

// Cut while the index was being parked: the store itself was not touched yet.
TEST(FootnotePreviewStore, AnIndexParkedInPartIsNotUsed) {
  constexpr int kPerChapter = 20;
  const std::string dir = freshDir("parked_in_part");
  auto epub = openBook(makeManyNotesBook(dir, /*chapters=*/2, kPerChapter), dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  std::ofstream(parkedIndex(*epub), std::ios::binary) << std::string(kPerChapter * 8 - 3, 'x');

  EXPECT_EQ(notesLost(epub, kPerChapter), 0);
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 1));
  EXPECT_EQ(notesLost(epub, 2 * kPerChapter), 0);
  EXPECT_FALSE(fs::exists(parkedIndex(*epub)));
}

TEST(FootnotePreviewStore, NoTextWhereThereIsNone) {
  const std::string dir = freshDir("no_text");
  const std::string book = makeManyNotesBook(dir, /*chapters=*/1, /*notesPerChapter=*/3);
  auto epub = openBook(book, dir + "/cache");
  std::string text;
  EXPECT_FALSE(FootnotePreviews::TextReader(epub->getCachePath()).read(kBlobStart, text)) << "no store yet";

  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, 0));
  FootnotePreviews::TextReader texts(epub->getCachePath());
  EXPECT_FALSE(texts.read(FootnotePreviews::NO_TEXT, text));
  EXPECT_FALSE(texts.read(kHeaderBytes, text)) << "inside the header";
  EXPECT_FALSE(texts.read(static_cast<uint32_t>(storeSize(*epub)) + 100, text)) << "behind the end";
  EXPECT_TRUE(texts.read(kBlobStart, text)) << "one bad place must not end the reading";
}

// A note a chapter reaches that an earlier chapter already stored must not be appended again.
// What makes that true is contains() filtering the pass's targets against the on-disk index before
// anything is appended; the pass then appends only the new notes and merges them with the parked
// index. Here every pass after the first has 120 targets, half of them already on disk. (A second
// resolve of the SAME spine cannot reach any of this: the resolved bit returns before the scan.)
TEST(FootnotePreviewStore, NotesCitedAgainFromAnotherChapterAreNotStoredTwice) {
  constexpr int kChapters = 3;
  constexpr int kPerChapter = 60;
  const std::string dir = freshDir("merge_overlap");
  const std::string book = makeManyNotesBook(dir, kChapters, kPerChapter, /*citePreviousChapter=*/true);
  auto epub = openBook(book, dir + "/cache");

  for (int c = 0; c < kChapters; ++c) {
    ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, c)) << "chapter " << c << " failed to resolve";
  }
  const OnDiskIndex index = readIndex(*epub);
  EXPECT_EQ(index.count, kChapters * kPerChapter) << "notes cited from two chapters were stored twice";

  FootnotePreviews::Lookup lookup;
  ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), /*currentSpineIndex=*/0));
  int missing = 0;
  for (int id = 1; id <= kChapters * kPerChapter; ++id) {
    std::string text;
    const std::string href = "notes.xhtml#ft_" + std::to_string(id);
    if (!lookup.find(href.c_str(), text) || text != noteTextFor(id)) ++missing;
  }
  EXPECT_EQ(missing, 0) << missing << " notes do not resolve to their own text";
}

// A notes document's entries open with a link back to the caller they belong to, and those
// back-links are marker-shaped, so Pass A collects them like any other footnote-shaped link.
// Pass B used to follow one into the chapter, land on the caller <a>, see a one-character subtree
// ("*"), take that for the empty inline anchor of the Calibre filepos pattern, and capture the
// text FOLLOWING it. The chapter's next sentence was then stored as if it were a note -- and
// spliced into the notes page when it was laid out. On a real book that put 512 entries of
// chapter prose in the store and injected 329 of them into the endnotes chapter.
TEST(FootnotePreviewStore, ANoteBackLinkIsNotItselfANote) {
  const std::string dir = freshDir("back_links");
  const std::string book = makeManyNotesBook(dir, /*chapters=*/2, /*notesPerChapter=*/8);
  auto epub = openBook(book, dir + "/cache");
  constexpr int kNotesDocSpine = 2;  // after the two chapters

  for (int c = 0; c < 2; ++c) ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, c));
  const OnDiskIndex afterChapters = readIndex(*epub);
  ASSERT_EQ(afterChapters.count, 16) << "both chapters' notes should be stored";

  // Resolving the notes document itself must add nothing: every marker-shaped link in it points
  // back at a caller, and a caller is not a note.
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, kNotesDocSpine));
  const OnDiskIndex afterNotesDoc = readIndex(*epub);
  EXPECT_EQ(afterNotesDoc.count, afterChapters.count) << "back-links were stored as if they were notes";

  // And specifically: nothing is stored for the caller anchors the back-links point at, so
  // laying the notes document out cannot splice chapter prose into it.
  FootnotePreviews::Lookup lookup;
  ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), kNotesDocSpine));
  std::string text;
  EXPECT_FALSE(lookup.find("chapter0.xhtml#ft1", text)) << "the caller anchor resolved to a preview: '" << text << "'";
  EXPECT_FALSE(lookup.find("chapter1.xhtml#ft9", text)) << "the caller anchor resolved to a preview: '" << text << "'";

  // The real notes are untouched by the fix.
  ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), /*currentSpineIndex=*/0));
  ASSERT_TRUE(lookup.find("notes.xhtml#ft_1", text));
  EXPECT_EQ(text, noteTextFor(1));
}

// The Sea Captain's Wife (#388): each chapter number links back to its contents entry, and "8" is
// marker-shaped, so the entry is collected as a note. The entry's only text outside its own link
// is two U+2005 FOUR-PER-EM SPACEs that align the single-digit numbers:
//
//   <li id="c_ch8">&#x2005;&#x2005;<a href="chapter8.xhtml#ch8">8: All the Tea in China</a></li>
//
// Only ASCII whitespace counted as space, so those six bytes were stored as the note, and every
// heading of chapters 1-9 read "8 ( )" / "All the Tea in China ( )". Text with no visible
// character is no note; and a real note keeps no Unicode space at its edges either.
TEST(FootnotePreviewStore, UnicodeSpacesAloneAreNoNote) {
  const std::string dir = freshDir("unicode_spaces");
  const std::string fourPerEm = "\xE2\x80\x85";
  test_zip::StoredZipWriter zip;
  const auto doc = [](const std::string& body) {
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<html xmlns=\"http://www.w3.org/1999/xhtml\">"
           "<head><title>T</title></head><body>\n" +
           body + "\n</body></html>\n";
  };
  zip.add("OEBPS/chapter8.xhtml", doc("<h1 id=\"ch8\"><a href=\"contents.xhtml#c_ch8\">8</a></h1>\n"
                                      "<p>Prose with a note<a href=\"notes.xhtml#n1\">1</a>.</p>"));
  zip.add("OEBPS/contents.xhtml", doc("<ul><li id=\"c_ch8\">" + fourPerEm + fourPerEm +
                                      "<a href=\"chapter8.xhtml#ch8\">8: All the Tea in China</a></li></ul>"));
  zip.add("OEBPS/notes.xhtml", doc("<p id=\"n1\">" + fourPerEm + "A real note." + fourPerEm + "</p>"));
  zip.add("OEBPS/content.opf",
          "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
          "<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"3.0\" unique-identifier=\"id\">\n"
          "<metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:identifier id=\"id\">u2005"
          "</dc:identifier><dc:title>Spaces</dc:title><dc:language>en</dc:language></metadata>\n<manifest>\n"
          "<item id=\"c\" href=\"chapter8.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
          "<item id=\"t\" href=\"contents.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
          "<item id=\"n\" href=\"notes.xhtml\" media-type=\"application/xhtml+xml\"/>\n"
          "</manifest>\n<spine><itemref idref=\"c\"/><itemref idref=\"t\"/><itemref idref=\"n\"/></spine>\n"
          "</package>\n");
  zip.add("mimetype", "application/epub+zip");
  zip.add("META-INF/container.xml",
          "<?xml version=\"1.0\"?>\n"
          "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\">\n"
          "<rootfiles><rootfile full-path=\"OEBPS/content.opf\" "
          "media-type=\"application/oebps-package+xml\"/></rootfiles>\n</container>\n");
  const std::string book = dir + "/spaces.epub";
  zip.write(book);

  auto epub = openBook(book, dir + "/cache");
  ASSERT_TRUE(FootnotePreviews::resolveSpine(*epub, /*spineIndex=*/0));
  FootnotePreviews::Lookup lookup;
  ASSERT_TRUE(lookup.open(epub->getCachePath(), epub.get(), /*currentSpineIndex=*/0));
  std::string text;
  EXPECT_FALSE(lookup.find("contents.xhtml#c_ch8", text)) << "stored as a note: '" << text << "'";
  ASSERT_TRUE(lookup.find("notes.xhtml#n1", text));
  EXPECT_EQ(text, "A real note.");
}
