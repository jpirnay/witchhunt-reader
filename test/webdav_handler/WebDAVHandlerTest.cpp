// WebDAVHandler on an in-memory FAT card (stubs/HalStorage.h): the requests a desktop client sends, and what they
// may reach. The handler, the path guard (WebPathGuard, ProtectedPaths), the book-cache helper (BookCacheReset,
// BookCache), FileReplace and FsHelpers are the firmware's own; only the framework's WebServer, the card and where
// a book's cache folder is (BookRelocation::cacheDirFor) are stand-ins.

#include <gtest/gtest.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "BookCacheReset.h"
#include "BookRelocation.h"
#include "HalStorage.h"
#include "HttpFileStreamer.h"
#include "WebDAVHandler.h"
#include "WebServer.h"

extern std::vector<std::pair<std::string, std::string>> bookMoves;        // stubs/BookRelocation.cpp
extern std::vector<std::pair<std::string, std::string>> singleBookMoves;  // the same

namespace {

std::string& streamed() {
  static std::string bytes;
  return bytes;
}

}  // namespace

// What a GET sends: the file's bytes, collected for the test.
bool HttpFileStreamer::streamFileToClient(FsFile& file, NetworkClient&) {
  char buffer[512];
  int got = 0;
  while ((got = file.read(buffer, sizeof(buffer))) > 0) streamed().append(buffer, static_cast<size_t>(got));
  return got == 0;
}

namespace {

class WebDAVHandlerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    Storage.reset();
    streamed().clear();

    // The firmware makes /.crosspoint, so SdFat gives it the alias: CROSSP~1, or ~HHHH when that is taken.
    Storage.putFolder("/.crosspoint");
    Storage.alias("/CROSSP~1", "/.crosspoint");
    Storage.put("/.crosspoint/wifi.json", "{\"ssid\":\"home\",\"password\":\"obfuscated\"}");
    Storage.put("/.crosspoint/opds.json", "[]");
    Storage.put("/.crosspoint/koreader.json", "{}");
    Storage.putFolder("/.crosspoint/epub_1234");
    Storage.putFolder("/System Volume Information");
    Storage.putFolder("/Books");
    Storage.put("/Books/novel.epub", "novel bytes");
    Storage.put("/Books/.hidden.epub", "hidden");
  }

  WebServer& request(const HTTPMethod method, const char* uri, const char* depth = nullptr,
                     const char* destination = nullptr) {
    server.setRequest(method, uri);
    if (depth) server.setHeader("Depth", depth);
    if (destination) server.setHeader("Destination", destination);
    handler.handle(server, method, server.uri());
    return server;
  }

  // Puts what the reader keeps for the book at `path` on the card: a cache folder with a position and the book's index.
  static std::string makeCache(const std::string& path) {
    const std::string dir = BookRelocation::cacheDirFor(path);
    Storage.putFolder(dir);
    Storage.put(dir + "/progress.bin", "where " + path + " was left");
    Storage.put(dir + "/book.bin", "the index of " + path);
    return dir;
  }
  // Only the position of the book at `path` is left in its folder: a newer copy of the book was written there.
  static bool onlyThePositionStays(const std::string& path) {
    const std::string dir = BookRelocation::cacheDirFor(path);
    return Storage.exists((dir + "/progress.bin").c_str()) && !Storage.exists((dir + "/book.bin").c_str());
  }
  static bool hasCache(const std::string& path) { return Storage.exists(BookRelocation::cacheDirFor(path).c_str()); }

  // A PUT of `bytes` to `uri`, as the server hands it to the handler: the body in raw() calls, then handle().
  WebServer& put(const char* uri, const char* bytes) {
    server.setRequest(HTTP_PUT, uri);
    HTTPRaw raw;
    raw.status = RAW_START;
    handler.raw(server, server.uri(), raw);
    raw.status = RAW_WRITE;
    raw.currentSize = std::strlen(bytes);
    std::memcpy(raw.buf, bytes, raw.currentSize);
    handler.raw(server, server.uri(), raw);
    raw.status = RAW_END;
    handler.raw(server, server.uri(), raw);
    handler.handle(server, HTTP_PUT, server.uri());
    return server;
  }

  // A PUT without a Content-Length, `wire` on the connection behind its headers. The framework reads no body then:
  // raw() is called for the start and the end only.
  WebServer& putUnread(const char* uri, const char* transferEncoding, const std::string& wire) {
    server.setRequest(HTTP_PUT, uri);
    server.setHeader("Transfer-Encoding", transferEncoding);
    server.client().receive(wire);
    HTTPRaw raw;
    raw.status = RAW_START;
    handler.raw(server, server.uri(), raw);
    raw.status = RAW_END;
    handler.raw(server, server.uri(), raw);
    handler.handle(server, HTTP_PUT, server.uri());
    return server;
  }

  static std::string chunk(const std::string& bytes) {
    char size[16];
    std::snprintf(size, sizeof(size), "%zX\r\n", bytes.size());
    return size + bytes + "\r\n";
  }

  static bool lists(const WebServer& s, const char* href) {
    return s.body.find(std::string("<D:href>") + href + "</D:href>") != std::string::npos;
  }

  WebDAVHandler handler;
  WebServer server;
};

// ── PROPFIND ────────────────────────────────────────────────────────────────

TEST_F(WebDAVHandlerTest, RootListingLeavesProtectedEntriesOut) {
  const WebServer& s = request(HTTP_PROPFIND, "/", "1");
  EXPECT_EQ(s.code, 207);
  EXPECT_TRUE(lists(s, "/"));
  EXPECT_TRUE(lists(s, "/Books/"));
  EXPECT_EQ(s.body.find("crosspoint"), std::string::npos);
  EXPECT_EQ(s.body.find("System"), std::string::npos);
}

TEST_F(WebDAVHandlerTest, FolderListingNamesItsBooks) {
  const WebServer& s = request(HTTP_PROPFIND, "/Books", "1");
  EXPECT_EQ(s.code, 207);
  EXPECT_TRUE(lists(s, "/Books/"));
  EXPECT_TRUE(lists(s, "/Books/novel.epub"));
  EXPECT_NE(s.body.find("<D:getcontentlength>11</D:getcontentlength>"), std::string::npos);
  EXPECT_EQ(s.body.find("hidden"), std::string::npos);
}

// PROPFIND judged no path at all: a listing of /.crosspoint, under any spelling SdFat opens it by, named the
// credential stores and gave their sizes. It answers as the other methods do.
TEST_F(WebDAVHandlerTest, PropfindRefusesProtectedFolders) {
  for (const char* uri : {"/.crosspoint", "/CROSSP~1", "/crossp~1", "/%20.crosspoint", "/.crosspoint.",
                          "/System%20Volume%20Information"}) {
    for (const char* depth : {"0", "1"}) {
      const WebServer& s = request(HTTP_PROPFIND, uri, depth);
      EXPECT_EQ(s.code, 403) << uri << " Depth " << depth;
      EXPECT_EQ(s.body.find("wifi.json"), std::string::npos) << uri << " Depth " << depth;
    }
  }
}

TEST_F(WebDAVHandlerTest, PropfindRefusesProtectedItems) {
  for (const char* uri :
       {"/.crosspoint/wifi.json", "/CROSSP~1/wifi.json", "/.crosspoint/epub_1234", "/Books/.hidden.epub"}) {
    const WebServer& s = request(HTTP_PROPFIND, uri, "0");
    EXPECT_EQ(s.code, 403) << uri;
    EXPECT_EQ(s.body.find("getcontentlength"), std::string::npos) << uri;
  }
}

TEST_F(WebDAVHandlerTest, PropfindOfAMissingPathIsNotFound) {
  EXPECT_EQ(request(HTTP_PROPFIND, "/Books/missing.epub", "0").code, 404);
}

// A client that syncs a folder takes what the listing does not name for deleted.
TEST_F(WebDAVHandlerTest, AListingThatBreaksOffDoesNotLookWhole) {
  Storage.put("/Many/one.epub", "1");
  Storage.put("/Many/two.epub", "22");
  Storage.put("/Many/three.epub", "333");
  {
    const WebServer& s = request(HTTP_PROPFIND, "/Many", "1");
    EXPECT_TRUE(lists(s, "/Many/three.epub"));
    EXPECT_NE(s.body.find("</D:multistatus>"), std::string::npos);
    EXPECT_TRUE(s.ended);
    EXPECT_FALSE(server.client().stopped);
  }
  Storage.failListing("/Many", 2);
  const WebServer& s = request(HTTP_PROPFIND, "/Many", "1");
  EXPECT_FALSE(lists(s, "/Many/three.epub"));
  EXPECT_EQ(s.body.find("</D:multistatus>"), std::string::npos);
  EXPECT_FALSE(s.ended) << "the last chunk would say that this was all";
  EXPECT_TRUE(server.client().stopped);
}

// The root answered as a card with nothing on it, and any other folder as one that is not there.
TEST_F(WebDAVHandlerTest, ACardErrorIsNeitherAnEmptyFolderNorAMissingOne) {
  Storage.failOpen("/");
  EXPECT_EQ(request(HTTP_PROPFIND, "/", "1").code, 500);
  EXPECT_FALSE(lists(server, "/"));

  Storage.failLookUp("/Books");
  EXPECT_EQ(request(HTTP_PROPFIND, "/Books", "1").code, 500);
}

TEST_F(WebDAVHandlerTest, AListingEncodesTheNames) {
  Storage.put("/A & B/100% #1? Käse.epub", "1");
  const WebServer& s = request(HTTP_PROPFIND, "/A%20%26%20B", "1");
  EXPECT_TRUE(lists(s, "/A%20%26%20B/"));
  EXPECT_TRUE(lists(s, "/A%20%26%20B/100%25%20%231%3F%20K%C3%A4se.epub"));
  EXPECT_NE(s.body.find("<D:getcontenttype>application/epub+zip</D:getcontenttype>"), std::string::npos);
}

// ── GET ─────────────────────────────────────────────────────────────────────

TEST_F(WebDAVHandlerTest, GetStreamsAnOrdinaryFile) {
  EXPECT_EQ(request(HTTP_GET, "/Books/novel.epub").code, 200);
  EXPECT_EQ(streamed(), "novel bytes");
}

TEST_F(WebDAVHandlerTest, GetRefusesTheCredentialStores) {
  for (const char* uri :
       {"/.crosspoint/wifi.json", "/CROSSP~1/wifi.json", "/%20.crosspoint/wifi.json", "/.crosspoint./opds.json"}) {
    EXPECT_EQ(request(HTTP_GET, uri).code, 403) << uri;
  }
  EXPECT_EQ(streamed(), "");
}

// On a card where another entry held CROSSP~1 when /.crosspoint was made, SdFat gave it a hashed alias, as often as
// not with a letter after the tilde. That spelling used to pass as an ordinary name.
TEST_F(WebDAVHandlerTest, HashedAliasIsRefused) {
  Storage.aliases.clear();
  Storage.alias("/CRO~A3F2", "/.crosspoint");
  for (const char* uri : {"/CRO~A3F2/wifi.json", "/cro~a3f2/opds.json"}) {
    EXPECT_EQ(request(HTTP_GET, uri).code, 403) << uri;
  }
  EXPECT_EQ(streamed(), "");
  EXPECT_EQ(request(HTTP_PROPFIND, "/CRO~A3F2", "1").code, 403);
  EXPECT_EQ(server.body.find("wifi.json"), std::string::npos);
}

// A dot-named file whose own name has a tilde keeps it in its alias, before the tail.
TEST_F(WebDAVHandlerTest, AliasOfADotFileIsRefused) {
  Storage.put("/Books/.~lock.novel.odt#", "lock");
  Storage.alias("/Books/~LOCK_~1.ODT", "/Books/.~lock.novel.odt#");
  EXPECT_EQ(request(HTTP_GET, "/Books/~LOCK_~1.ODT").code, 403);
  EXPECT_EQ(streamed(), "");
}

// Resolution on the card still decides: a file really named like an alias is its own long name.
TEST_F(WebDAVHandlerTest, RealAliasShapedNamesStayReachable) {
  Storage.put("/Books/AB~C0DE.txt", "plain");
  EXPECT_EQ(request(HTTP_GET, "/Books/AB~C0DE.txt").code, 200);
  EXPECT_EQ(streamed(), "plain");
}

// ── COPY ────────────────────────────────────────────────────────────────────

TEST_F(WebDAVHandlerTest, CopyMakesAFullCopy) {
  const std::string bytes(10000, 'x');
  Storage.put("/Books/big.epub", bytes);
  EXPECT_EQ(request(HTTP_COPY, "/Books/big.epub", nullptr, "http://reader.local/Books/copy.epub").code, 201);
  EXPECT_EQ(Storage.content("/Books/copy.epub"), bytes);
  EXPECT_EQ(Storage.content("/Books/big.epub"), bytes);
  EXPECT_FALSE(Storage.exists("/Books/copy.epub.davtmp"));
}

// A read error part-way through ended the copy as if the source had run out: the cut-short copy took the
// destination's place and the client was told it was done.
TEST_F(WebDAVHandlerTest, CopyFailsOnAReadError) {
  Storage.put("/Books/big.epub", std::string(10000, 'x'));
  Storage.failReadsFrom("/Books/big.epub", 4096);
  EXPECT_EQ(request(HTTP_COPY, "/Books/big.epub", nullptr, "http://reader.local/Books/copy.epub").code, 500);
  EXPECT_FALSE(Storage.exists("/Books/copy.epub"));
  EXPECT_FALSE(Storage.exists("/Books/copy.epub.davtmp"));
}

TEST_F(WebDAVHandlerTest, CopyFailingOverAFileKeepsIt) {
  Storage.put("/Books/big.epub", std::string(10000, 'x'));
  Storage.failReadsFrom("/Books/big.epub", 4096);
  Storage.put("/Books/old.epub", "old book");
  makeCache("/Books/old.epub");
  EXPECT_EQ(request(HTTP_COPY, "/Books/big.epub", nullptr, "http://reader.local/Books/old.epub").code, 500);
  EXPECT_EQ(Storage.content("/Books/old.epub"), "old book");
  EXPECT_FALSE(Storage.exists("/Books/old.epub.davtmp"));
  EXPECT_TRUE(hasCache("/Books/old.epub"));  // the book that stays keeps its cache
}

// A book copied over another kept the other's cache, its laid-out chapters for different bytes. A PUT clears what was
// made from the book at the path it writes, and so does a COPY now. Where the book was left stays, for the new copy.
TEST_F(WebDAVHandlerTest, CopyOverABookClearsItsCacheAndKeepsThePosition) {
  Storage.put("/Books/old.epub", "old book");
  makeCache("/Books/old.epub");
  makeCache("/Books/novel.epub");
  EXPECT_EQ(request(HTTP_COPY, "/Books/novel.epub", nullptr, "http://reader.local/Books/old.epub").code, 204);
  EXPECT_EQ(Storage.content("/Books/old.epub"), "novel bytes");
  EXPECT_TRUE(onlyThePositionStays("/Books/old.epub"));
  EXPECT_TRUE(hasCache("/Books/novel.epub"));  // the source keeps its own
  EXPECT_FALSE(onlyThePositionStays("/Books/novel.epub"));
}

// What was kept for a book deleted from that path outside the reader: the same, as for one replaced outside it.
TEST_F(WebDAVHandlerTest, CopyToANewPathClearsWhatWasMadeFromAnOlderBook) {
  makeCache("/Books/copy.epub");
  EXPECT_EQ(request(HTTP_COPY, "/Books/novel.epub", nullptr, "http://reader.local/Books/copy.epub").code, 201);
  EXPECT_TRUE(onlyThePositionStays("/Books/copy.epub"));
}

TEST_F(WebDAVHandlerTest, MoveOverABookKeepsThePosition) {
  Storage.put("/Books/old.epub", "old book");
  makeCache("/Books/old.epub");
  EXPECT_EQ(request(HTTP_MOVE, "/Books/novel.epub", nullptr, "http://reader.local/Books/old.epub").code, 204);
  EXPECT_EQ(Storage.content("/Books/old.epub"), "novel bytes");
  EXPECT_TRUE(onlyThePositionStays("/Books/old.epub"));
}

TEST_F(WebDAVHandlerTest, DeleteTakesThePositionWithTheBook) {
  makeCache("/Books/novel.epub");
  EXPECT_EQ(request(HTTP_DELETE, "/Books/novel.epub").code, 204);
  EXPECT_FALSE(hasCache("/Books/novel.epub"));
}

// Refused, a client deletes the files one by one and then the folder. By the other name of a folder that has two since
// a cut rename they are the same files: this name goes at once, and only a folder of its own is refused as not empty.
TEST_F(WebDAVHandlerTest, DeleteTakesOneNameOfAFolderThatHasTwo) {
  Storage.putFolder("/Books/Novels");
  Storage.put("/Books/Novels/one.epub", "one");
  EXPECT_EQ(request(HTTP_DELETE, "/Books/Novels").code, 409);
  EXPECT_TRUE(Storage.exists("/Books/Novels/one.epub"));

  Storage.failFolder("/Books/Novels");
  EXPECT_EQ(request(HTTP_DELETE, "/Books/Novels").code, 500) << "nothing is known about its files";
  EXPECT_TRUE(Storage.exists("/Books/Novels/one.epub"));
  Storage.failedFolders.clear();

  Storage.haveOtherName("/Books/Novels");
  EXPECT_EQ(request(HTTP_DELETE, "/Books/Novels").code, 204);
  EXPECT_FALSE(Storage.exists("/Books/Novels"));

  Storage.putFolder("/Books/Empty");
  EXPECT_EQ(request(HTTP_DELETE, "/Books/Empty").code, 204);
  EXPECT_FALSE(Storage.exists("/Books/Empty"));
}

// A cover written next to a book (novel.jpg beside novel.epub) makes that book's cached covers and thumbnails
// stale, and Home and the Library would go on drawing the old one. The file manager's upload drops them; WebDAV's
// PUT and COPY, through a copy of its helper that left this out, did not.
class WebDAVCoverTest : public WebDAVHandlerTest {
 protected:
  void SetUp() override {
    WebDAVHandlerTest::SetUp();
    cache = BookRelocation::cacheDirFor("/Books/novel.epub");
    Storage.putFolder(cache);
    Storage.put(cache + "/cover.bmp", "old cover");
    Storage.put(cache + "/thumb_240.bmp", "old thumb");
    Storage.put(cache + "/progress.bin", "where the book was left");
    Storage.put("/Books/novel.jpg", "old cover image");
    Storage.put("/Books/new.jpg", "new cover image");
  }

  void expectCoverDropped() const {
    EXPECT_FALSE(Storage.exists((cache + "/cover.bmp").c_str()));
    EXPECT_FALSE(Storage.exists((cache + "/thumb_240.bmp").c_str()));
    EXPECT_TRUE(Storage.exists((cache + "/progress.bin").c_str()));  // the reading state stays
  }

  std::string cache;
};

TEST_F(WebDAVCoverTest, CopyOfANewCoverDropsTheBooksThumbnails) {
  EXPECT_EQ(request(HTTP_COPY, "/Books/new.jpg", nullptr, "http://reader.local/Books/novel.jpg").code, 204);
  EXPECT_EQ(Storage.content("/Books/novel.jpg"), "new cover image");
  expectCoverDropped();
}

TEST_F(WebDAVCoverTest, PutOfANewCoverDropsTheBooksThumbnails) {
  EXPECT_EQ(put("/Books/novel.jpg", "new").code, 204);
  EXPECT_EQ(Storage.content("/Books/novel.jpg"), "new");
  expectCoverDropped();
}

// What COPY now matches.
TEST_F(WebDAVHandlerTest, PutClearsTheBookCacheAndKeepsThePosition) {
  for (const char* uri : {"/Books/novel.epub", "/Books/new.epub"}) {
    makeCache(uri);
    EXPECT_EQ(put(uri, "new").code / 100, 2) << uri;
    EXPECT_EQ(Storage.content(uri), "new") << uri;
    EXPECT_TRUE(onlyThePositionStays(uri)) << uri;
  }
}

// "Novel.epub" replaces "novel.epub", one name on FAT, and what the reader keeps for a book goes by its path as
// spelled: it has to go along, or the new copy opens at its first page.
TEST_F(WebDAVHandlerTest, ABookSentUnderAnotherSpellingTakesThePlaceAlong) {
  Storage.put("/Books/source.epub", "new");
  const std::vector<std::pair<std::string, std::string>> along = {{"/Books/novel.epub", "/Books/Novel.epub"}};
  const auto sent = [&](const int code) {
    EXPECT_EQ(code, 204);
    EXPECT_EQ(Storage.content("/Books/Novel.epub"), "new");
    EXPECT_EQ(singleBookMoves, along);
    // Back to the first spelling for the next one.
    ASSERT_TRUE(Storage.remove("/Books/Novel.epub"));
    Storage.put("/Books/novel.epub", "novel bytes");
    singleBookMoves.clear();
  };
  singleBookMoves.clear();
  sent(put("/Books/Novel.epub", "new").code);
  sent(request(HTTP_COPY, "/Books/source.epub", nullptr, "http://reader.local/Books/Novel.epub").code);
  sent(request(HTTP_MOVE, "/Books/source.epub", nullptr, "http://reader.local/Books/Novel.epub").code);

  // The same spelling, and a name that was free: nothing to take along.
  EXPECT_EQ(put("/Books/novel.epub", "new").code, 204);
  EXPECT_EQ(put("/Books/another.epub", "new").code, 201);
  EXPECT_TRUE(singleBookMoves.empty());
}

// ── PUT with Transfer-Encoding: chunked ─────────────────────────────────────

// The framework reads only a body with a Content-Length, and handed a chunked one over as empty: the empty file took
// the book's place and the client was told that all was well.
TEST_F(WebDAVHandlerTest, ChunkedPutWritesTheWholeBody) {
  const std::string big(5000, 'x');  // more than one of raw()'s buffers
  const std::string wire = chunk("first ") + "00a;name=value\r\n0123456789\r\n" + chunk(big) + "0\r\n\r\n";
  EXPECT_EQ(putUnread("/Books/novel.epub", "chunked", wire).code, 204);
  EXPECT_TRUE(Storage.content("/Books/novel.epub") == "first 0123456789" + big);
  EXPECT_FALSE(Storage.exists("/Books/novel.epub.davtmp"));
}

TEST_F(WebDAVHandlerTest, ChunkedPutTakesTrailersAndAnyLetterCase) {
  EXPECT_EQ(putUnread("/Books/new.epub", "Chunked", "3\r\nabc\r\n0\r\nX-Sum: 1\r\n\r\n").code, 201);
  EXPECT_EQ(Storage.content("/Books/new.epub"), "abc");
}

TEST_F(WebDAVHandlerTest, ChunkedPutOfAnEmptyFile) {
  EXPECT_EQ(putUnread("/Books/empty.txt", "chunked", "0\r\n\r\n").code, 201);
  EXPECT_EQ(Storage.content("/Books/empty.txt"), "");
}

TEST_F(WebDAVHandlerTest, ChunkedPutCutShortKeepsTheOldFile) {
  for (const char* wire : {"", "5", "5\r\nab", "5\r\nabcde", "5\r\nabcde\r\n", "5\r\nabcde\r\n0\r\n"}) {
    EXPECT_EQ(putUnread("/Books/novel.epub", "chunked", wire).code / 100, 5) << wire;
    EXPECT_EQ(Storage.content("/Books/novel.epub"), "novel bytes") << wire;
    EXPECT_FALSE(Storage.exists("/Books/novel.epub.davtmp")) << wire;
  }
}

TEST_F(WebDAVHandlerTest, ChunkedPutWithWrongFramingKeepsTheOldFile) {
  for (const char* wire : {"\r\n0\r\n\r\n", "xyz\r\nabc\r\n0\r\n\r\n", "3\r\nabcdef\r\n0\r\n\r\n",
                           "-3\r\nabc\r\n0\r\n\r\n", "100000003\r\nabc\r\n0\r\n\r\n"}) {
    EXPECT_EQ(putUnread("/Books/novel.epub", "chunked", wire).code / 100, 5) << wire;
    EXPECT_EQ(Storage.content("/Books/novel.epub"), "novel bytes") << wire;
  }
}

// A body the reader cannot read is refused, never written as an empty file.
TEST_F(WebDAVHandlerTest, PutInAnotherTransferEncodingIsRefused) {
  EXPECT_EQ(putUnread("/Books/novel.epub", "gzip, chunked", "anything").code, 501);
  EXPECT_EQ(Storage.content("/Books/novel.epub"), "novel bytes");
}

TEST_F(WebDAVHandlerTest, ChunkedPutToAProtectedPathIsRefused) {
  EXPECT_EQ(putUnread("/.crosspoint/wifi.json", "chunked", chunk("x") + "0\r\n\r\n").code, 403);
  EXPECT_NE(Storage.content("/.crosspoint/wifi.json"), "x");
}

// ── Paths ───────────────────────────────────────────────────────────────────

// urlDecode() is for form fields, where '+' is a space; in a path it is a plus. A listing sends it as it is, so the
// file it named was not found.
TEST_F(WebDAVHandlerTest, PlusInANameIsAPlus) {
  Storage.put("/Books/C++ in 21 days.epub", "plus bytes");
  EXPECT_TRUE(lists(request(HTTP_PROPFIND, "/Books", "1"), "/Books/C++%20in%2021%20days.epub"));
  EXPECT_EQ(request(HTTP_GET, "/Books/C++%20in%2021%20days.epub").code, 200);
  EXPECT_EQ(request(HTTP_GET, "/Books/C%2B%2B%20in%2021%20days.epub").code, 200);
  EXPECT_EQ(streamed(), "plus bytesplus bytes");
}

TEST_F(WebDAVHandlerTest, PlusInADestinationIsAPlus) {
  EXPECT_EQ(request(HTTP_MOVE, "/Books/novel.epub", nullptr, "http://reader.local/Books/A+B.epub").code, 201);
  EXPECT_EQ(Storage.content("/Books/A+B.epub"), "novel bytes");
}

// ── MOVE to another letter case ─────────────────────────────────────────────

// "novel.epub" and "Novel.epub" are one name to FAT, so nothing can be renamed onto the other spelling: the MOVE
// answered that the file is there already, and the card kept the old one.
TEST_F(WebDAVHandlerTest, MoveToAnotherLetterCaseRenamesTheFile) {
  bookMoves.clear();
  server.setHeader("Overwrite", "F");  // it replaces nothing
  EXPECT_EQ(request(HTTP_MOVE, "/Books/novel.epub", nullptr, "http://reader.local/Books/Novel.epub").code, 201);
  EXPECT_EQ(Storage.content("/Books/Novel.epub"), "novel bytes");
  const WebServer& listing = request(HTTP_PROPFIND, "/Books", "1");
  EXPECT_TRUE(lists(listing, "/Books/Novel.epub"));
  EXPECT_FALSE(lists(listing, "/Books/novel.epub"));
  // The reader's state is kept under the path as it is spelled.
  ASSERT_EQ(bookMoves.size(), 1u);
  EXPECT_EQ(bookMoves[0], std::make_pair(std::string("/Books/novel.epub"), std::string("/Books/Novel.epub")));
}

TEST_F(WebDAVHandlerTest, MoveToAnotherLetterCaseRenamesAFolder) {
  bookMoves.clear();
  EXPECT_EQ(request(HTTP_MOVE, "/Books", nullptr, "http://reader.local/BOOKS").code, 201);
  EXPECT_EQ(Storage.content("/BOOKS/novel.epub"), "novel bytes");
  EXPECT_TRUE(lists(request(HTTP_PROPFIND, "/", "1"), "/BOOKS/"));
  EXPECT_EQ(bookMoves.size(), 1u);
}

// The same file by a path that gives it no other name: a folder spelled another way, or a dot FAT leaves out.
TEST_F(WebDAVHandlerTest, MoveToTheSameNameByAnotherPathChangesNothing) {
  bookMoves.clear();
  for (const char* destination : {"/books/Novel.epub", "/Books/novel.epub."}) {
    EXPECT_EQ(request(HTTP_MOVE, "/Books/novel.epub", nullptr, destination).code, 204) << destination;
  }
  EXPECT_TRUE(lists(request(HTTP_PROPFIND, "/Books", "1"), "/Books/novel.epub"));
  EXPECT_TRUE(bookMoves.empty());
}

// ── MOVE of a folder ────────────────────────────────────────────────────────

// SdFat makes the new entry inside the folder and then removes the old one: nothing leads to the folder any more, and
// every book in it is gone. FAT names are the same in any letter case, and under their 8.3 alias.
TEST_F(WebDAVHandlerTest, MoveOfAFolderIntoItselfIsRefused) {
  Storage.putFolder("/Books/Series");
  Storage.putFolder("/Books/Series/Part 1");
  Storage.alias("/BOOKS~1", "/Books");
  for (const char* destination :
       {"/Books/Books", "/books/moved", "/Books/Series/moved", "/BOOKS~1/Series/Part%201/x"}) {
    EXPECT_EQ(request(HTTP_MOVE, "/Books", nullptr, destination).code, 403) << destination;
    EXPECT_EQ(Storage.content("/Books/novel.epub"), "novel bytes") << destination;
  }
}

TEST_F(WebDAVHandlerTest, MoveOfAFolderToASiblingWithALongerName) {
  Storage.putFolder("/Books 2");
  EXPECT_EQ(request(HTTP_MOVE, "/Books", nullptr, "/Books%202/Books").code, 201);
  EXPECT_EQ(Storage.content("/Books 2/Books/novel.epub"), "novel bytes");
}

TEST_F(WebDAVHandlerTest, CopyRefusesProtectedEnds) {
  EXPECT_EQ(request(HTTP_COPY, "/.crosspoint/wifi.json", nullptr, "http://reader.local/Books/wifi.json").code, 403);
  EXPECT_EQ(request(HTTP_COPY, "/Books/novel.epub", nullptr, "http://reader.local/.crosspoint/wifi.json").code, 403);
  EXPECT_FALSE(Storage.exists("/Books/wifi.json"));
  EXPECT_NE(Storage.content("/.crosspoint/wifi.json"), "novel bytes");
}

}  // namespace
