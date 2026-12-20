#include "TxtEpub.h"

#include <Crc32.h>
#include <FileReplace.h>
#include <HalStorage.h>
#include "TxtChapterRules.h"
#include <algorithm>
#include <vector>
#include "Gbk.h"
#include "Txt.h"

namespace {
void u16(std::string& s, unsigned n) { s.push_back(n); s.push_back(n >> 8); }
void u32(std::string& s, uint32_t n) { u16(s, n); u16(s, n >> 16); }

// Stored ZIP entries. Patch each local header after streaming its payload, retaining only its directory record.
class Archive {
  struct Entry { std::string name; uint32_t offset, size, crc; };
  FsFile& file;
  std::vector<Entry> entries;
  bool write(const std::string& s) { return file.write(s.data(), s.size()) == s.size(); }
  std::string header(const Entry& e, bool central) {
    std::string h;
    u32(h, central ? 0x02014b50 : 0x04034b50);
    if (central) u16(h, 20);
    u16(h, 20); u16(h, 0); u16(h, 0); u16(h, 0); u16(h, 33);
    u32(h, e.crc); u32(h, e.size); u32(h, e.size); u16(h, e.name.size()); u16(h, 0);
    if (central) { u16(h, 0); u16(h, 0); u16(h, 0); u32(h, 0); u32(h, e.offset); }
    return h + e.name;
  }
 public:
  explicit Archive(FsFile& f) : file(f) {}
  bool begin(const std::string& name) {
    if (entries.size() >= 65535 || file.position64() > UINT32_MAX) return false;
    entries.push_back({name, static_cast<uint32_t>(file.position()), 0, 0});
    return write(header(entries.back(), false));
  }
  bool append(const std::string& data) {
    auto& e = entries.back();
    if (data.size() > UINT32_MAX - e.size || !write(data)) return false;
    e.size += data.size(); e.crc = FsHelpers::crc32(data.data(), data.size(), e.crc);
    return true;
  }
  bool end() {
    if (file.position64() > UINT32_MAX) return false;
    const auto pos = file.position();
    return file.seek(entries.back().offset) && write(header(entries.back(), false)) && file.seek(pos);
  }
  bool add(const std::string& name, const std::string& body) { return begin(name) && append(body) && end(); }
  bool finish(const std::string& stamp) {
    const auto start = file.position();
    for (const auto& e : entries) if (!write(header(e, true))) return false;
    if (file.position64() > UINT32_MAX) return false;
    std::string h;
    u32(h, 0x06054b50); u16(h, 0); u16(h, 0); u16(h, entries.size()); u16(h, entries.size());
    u32(h, file.position() - start); u32(h, start); u16(h, stamp.size());
    return write(h + stamp);
  }
};
void escape(std::string& out, unsigned char c) {
  if (c == '&') out += "&amp;";
  else if (c == '<') out += "&lt;";
  else if (c == '>') out += "&gt;";
  else if (c >= 32 || c == '\t') out.push_back(c);
}
std::string section(int n) { return "s" + std::to_string(n); }
std::string page(int n) { return section(n) + ".xhtml"; }
struct Chapter { size_t offset; std::string title; };

std::vector<Chapter> scanChapters(FsFile& input, const Txt& txt) {
  std::vector<Chapter> chapters;
  if (!input.seek(0)) return chapters;
  std::string line;
  size_t lineStart = 0, offset = 0;
  uint8_t buf[4096];
  while (offset < txt.getFileSize()) {
    const size_t want = std::min(sizeof(buf), txt.getFileSize() - offset);
    const int got = input.read(buf, want);
    if (got <= 0) break;
    for (int i = 0; i < got; ++i, ++offset) {
      const char c = static_cast<char>(buf[i]);
      if (c != '\n' && c != '\r') {
        if (line.size() < 512) line.push_back(c);
        continue;
      }
      std::string decoded;
      if (txt.usesGbk()) Gbk::decode(reinterpret_cast<const uint8_t*>(line.data()), line.size(), true, decoded);
      else decoded = line;
      std::string title;
      if (txt_chapters::heading(decoded, title))
        chapters.push_back({lineStart, title});
      line.clear();
      if (c == '\r' && i + 1 < got && buf[i + 1] == '\n') ++i, ++offset;
      lineStart = offset + 1;
    }
  }
  if (!line.empty()) {
    std::string decoded;
    if (txt.usesGbk()) Gbk::decode(reinterpret_cast<const uint8_t*>(line.data()), line.size(), true, decoded);
    else decoded = line;
    std::string title;
    if (txt_chapters::heading(decoded, title)) chapters.push_back({lineStart, title});
  }
  input.seek(0);
  return chapters;
}

bool build(Archive& zip, FsFile& input, const Txt& txt, const std::string& stamp) {
  std::string title;
  for (unsigned char c : txt.getTitle()) escape(title, c);
  if (!zip.add("mimetype", "application/epub+zip") || !zip.add("META-INF/container.xml",
      "<container version=\"1.0\" xmlns=\"urn:oasis:names:tc:opendocument:xmlns:container\"><rootfiles><rootfile full-path=\"book.opf\" media-type=\"application/oebps-package+xml\"/></rootfiles></container>")) return false;
  auto chapters = scanChapters(input, txt);
  bool useChapters = chapters.size() >= 2;
  if (!useChapters) chapters.clear();
  if (useChapters && chapters.front().offset != 0) chapters.insert(chapters.begin(), {0, title});
  if (!input.seek(0)) return false;
  size_t offset = 0;
  size_t chapterIndex = 0;
  bool afterCR = false;
  int count = 0;
  do {
    ++count;
    if (!zip.begin(page(count)) ||
        !zip.append("<html xmlns=\"http://www.w3.org/1999/xhtml\"><head><title>" + title +
                    "</title></head><body><p>")) return false;
    size_t start = offset;
    while (offset < txt.getFileSize()) {
      uint8_t buf[1024];
      size_t n = std::min(sizeof(buf), txt.getFileSize() - offset);
      if (input.read(buf, n) != static_cast<int>(n)) return false;
      const size_t bytesRead = n;
      bool endSection = false;
      if (useChapters && chapterIndex + 1 < chapters.size() && offset < chapters[chapterIndex + 1].offset &&
          offset + n >= chapters[chapterIndex + 1].offset) {
        n = chapters[chapterIndex + 1].offset - offset;
        endSection = true;
      }
      // Keep the generated EPUB spine coarse.  A 9 MB novel otherwise becomes hundreds of
      // tiny XHTML entries, and the EPUB indexer has to open and parse every one on first use.
      // We still cut at a newline, so a paragraph is never split in the middle of a line.
      if (!useChapters && offset - start >= 131072) {
        const auto newline = std::find(buf, buf + n, static_cast<uint8_t>('\n'));
        if (newline != buf + n) {
          n = static_cast<size_t>(newline - buf) + 1;
          endSection = true;
        }
      }
      const bool last = offset + n == txt.getFileSize();
      size_t used = n;
      std::string text;
      if (txt.usesGbk()) used = Gbk::decode(buf, n, last, text);
      else {
        if (!last) {
          size_t lead = n-1;
          while (lead && (buf[lead] & 0xc0) == 0x80) --lead;
          const size_t width = buf[lead] >= 0xf0 ? 4 : buf[lead] >= 0xe0 ? 3 : buf[lead] >= 0xc0 ? 2 : 1;
          if (lead + width > n) used = lead;
        }
        text.assign(reinterpret_cast<char*>(buf), used);
      }
      if (!used) return false;
      std::string html;
      for (size_t i = offset == 0 && text.compare(0, 3, "\xef\xbb\xbf") == 0 ? 3 : 0; i < text.size(); ++i) {
        const unsigned char c = text[i];
        if (c == '\r' || (c == '\n' && !afterCR)) {
          const bool sectionBreak = endSection && (i + 1 == text.size() ||
              (c == '\r' && i + 2 == text.size() && text.back() == '\n'));
          if (!sectionBreak) html += "</p><p>";
        }
        else escape(html, c);
        afterCR = c == '\r';
      }
      offset += used;
      if (!zip.append(html) || (used < bytesRead && !input.seek(offset))) return false;
      if (useChapters && chapterIndex + 1 < chapters.size() && offset >= chapters[chapterIndex + 1].offset) {
        ++chapterIndex;
        endSection = true;
      }
      if (endSection || (!useChapters && offset - start >= 262144)) break;
    }
    if (!zip.append("</p></body></html>") || !zip.end()) return false;
  } while (offset < txt.getFileSize());
  const std::string uid = "txt-" + std::to_string(FsHelpers::crc32(stamp.data(), stamp.size()));
  if (!zip.begin("book.opf") || !zip.append("<package xmlns=\"http://www.idpf.org/2007/opf\" version=\"2.0\" unique-identifier=\"id\"><metadata xmlns:dc=\"http://purl.org/dc/elements/1.1/\"><dc:title>"+title+"</dc:title><dc:identifier id=\"id\">"+uid+"</dc:identifier><dc:language>und</dc:language></metadata><manifest><item id=\"toc\" href=\"toc.ncx\" media-type=\"application/x-dtbncx+xml\"/>")) return false;
  for (int i=1;i<=count;++i) if (!zip.append("<item id=\""+section(i)+"\" href=\""+page(i)+"\" media-type=\"application/xhtml+xml\"/>")) return false;
  if (!zip.append("</manifest><spine toc=\"toc\">")) return false;
  for (int i=1;i<=count;++i) if (!zip.append("<itemref idref=\""+section(i)+"\"/>")) return false;
  if (!zip.append("</spine></package>") || !zip.end() || !zip.begin("toc.ncx") || !zip.append("<ncx xmlns=\"http://www.daisy.org/z3986/2005/ncx/\" version=\"2005-1\"><head><meta name=\"dtb:uid\" content=\""+uid+"\"/></head><docTitle><text>"+title+"</text></docTitle><navMap>")) return false;
  for (int i=1;i<=count;++i) {
    std::string label;
    if (useChapters) {
      for (unsigned char c : chapters[i - 1].title) escape(label, c);
    } else {
      label = std::to_string(i);
    }
    if (!zip.append("<navPoint id=\""+section(i)+"\" playOrder=\""+std::to_string(i)+"\"><navLabel><text>"+label+"</text></navLabel><content src=\""+page(i)+"\"/></navPoint>")) return false;
  }
  return zip.append("</navMap></ncx>") && zip.end() && zip.finish(stamp);
}
}  // namespace

std::string prepareTxtEpub(const std::string& path, const std::function<void()>& onBuild) {
  Txt txt(path, "/.crosspoint");
  FsFile input;
  if (!Storage.openFileForRead("TXT", path, input)) return {};
  // Include a content checksum: FAT timestamps alone miss equal-size replacements on devices without an RTC.
  uint32_t crc = 0;
  uint8_t buf[1024];
  size_t remaining = input.size();
  while (remaining) {
    const size_t n = std::min(remaining, sizeof(buf));
    if (input.read(buf, n) != static_cast<int>(n)) return {};
    crc = FsHelpers::crc32(buf, n, crc); remaining -= n;
  }
  const std::string stamp = "WH-TXT2/" + std::to_string(input.size()) + "/" + std::to_string(crc) + "/" + path;
  const std::string dest = txt.getCachePath() + "/book.epub";
  FsFile cached;
  if (Storage.openFileForRead("TXT", dest, cached)) {
    std::string tail(stamp.size(), '\0');
    if (cached.size() >= stamp.size() && cached.seek(cached.size()-stamp.size()) &&
        cached.read(&tail[0], tail.size()) == static_cast<int>(tail.size()) && tail == stamp) return dest;
    cached.close();
  }
  onBuild();
  if (!txt.load() || !input.seek(0) || input.size() != txt.getFileSize()) return {};
  txt.setupCacheDir();
  const auto temp = dest + ".tmp";
  // Recover an interrupted FAT replace before attempting the next one.
  const auto aside = dest + FileReplace::kAsideSuffix;
  if (Storage.exists(aside.c_str())) {
    if (Storage.exists(dest.c_str())) Storage.remove(aside.c_str());
    else if (!Storage.rename(aside.c_str(), dest.c_str())) return {};
  }
  FsFile output;
  if (!Storage.openFileForWrite("TXT", temp, output)) return {};
  Archive archive(output);
  const bool ok = build(archive, input, txt, stamp);
  if (output.close() && ok && FileReplace::replace(temp.c_str(), dest.c_str())) return dest;
  Storage.remove(temp.c_str());
  return {};
}
