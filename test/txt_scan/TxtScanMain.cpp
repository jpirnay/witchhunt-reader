// What the scan makes of a plain text file: its shape, language and spines. With a folder, each spine's HTML too.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <utility>
#include <vector>

#include "TxtScan.h"
#include "TxtToHtml.h"

namespace {

struct Spine {
  uint32_t begin, end;
  std::string title;
};

class Collect final : public TextScanSink {
 public:
  bool onHeading(const TextHeading& heading) override {
    title = heading.title;
    return true;
  }
  bool onSpine(const TextSpine& spine) override {
    spines.push_back({spine.begin, spine.end, std::exchange(title, {})});
    return true;
  }
  std::vector<Spine> spines;
  std::string title;
};

class FilePrint final : public Print {
 public:
  explicit FilePrint(const std::string& path) : file_(path, std::ios::binary) {}
  size_t write(const uint8_t byte) override { return write(&byte, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    file_.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    return file_ ? size : 0;
  }

 private:
  std::ofstream file_;
};

struct Range {
  const std::string* text;
  size_t at, end;
};

int readRange(void* ctx, uint8_t* buffer, const size_t size) {
  auto& range = *static_cast<Range*>(ctx);
  const size_t got = std::min(size, range.end - range.at);
  range.text->copy(reinterpret_cast<char*>(buffer), got, range.at);
  range.at += got;
  return static_cast<int>(got);
}

}  // namespace

int main(const int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: txt_scan_dump <file.txt> [folder for the HTML]\n");
    return 2;
  }
  std::ifstream in(argv[1], std::ios::binary);
  if (!in) {
    fprintf(stderr, "cannot read %s\n", argv[1]);
    return 1;
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  Collect sink;
  TxtScan scan(sink);
  scan.feed(reinterpret_cast<const uint8_t*>(text.data()), text.size());
  scan.finish();
  const TxtScanResult& result = scan.result();
  printf("SCAN bytes=%zu shape=%s columns=%d language=%s spines=%u bad=%u nul=%u utf16=%d\n", text.size(),
         result.shape == TxtShape::Wrapped ? "wrapped" : "lines", result.lineColumns, result.language, result.spines,
         result.badSequences, result.nulBytes, result.utf16Bom);
  for (size_t i = 0; i < sink.spines.size(); ++i) {
    const Spine& spine = sink.spines[i];
    printf("SPINE %u %u %s\n", spine.begin, spine.end, spine.title.c_str());
    if (argc < 3) continue;
    Range range{&text, spine.begin, spine.end};
    FilePrint out(std::string(argv[2]) + "/" + std::to_string(i) + ".html");
    if (!writeTxtHtml(readRange, &range, {result.shape, !spine.title.empty()}, out)) return 1;
  }
  return 0;
}
