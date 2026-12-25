// What the scan makes of a Markdown file: its language, headings and spines. With a folder, each spine's HTML too.
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

#include "MdHtmlWriter.h"
#include "MdScan.h"

namespace {

class Collect final : public TextScanSink {
 public:
  bool onHeading(const TextHeading& heading) override {
    printf("HEADING %u %d %.*s\n", heading.offset, heading.rank + 1, static_cast<int>(heading.title.size()),
           heading.title.data());
    return true;
  }
  bool onSpine(const TextSpine& spine) override {
    printf("SPINE %u %u %u\n", spine.begin, spine.end, spine.state);
    spines.push_back(spine);
    return true;
  }
  std::vector<TextSpine> spines;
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

}  // namespace

int main(const int argc, char** argv) {
  if (argc < 2) {
    fprintf(stderr, "usage: md_scan_dump <file.md> [folder for the HTML]\n");
    return 2;
  }
  std::ifstream in(argv[1], std::ios::binary);
  if (!in) {
    fprintf(stderr, "cannot read %s\n", argv[1]);
    return 1;
  }
  const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  const auto* const bytes = reinterpret_cast<const uint8_t*>(text.data());
  Collect sink;
  const auto scan = std::make_unique<MdScan>(sink);
  scan->feed(bytes, text.size());
  scan->finish();
  const TextScanResult& result = scan->result();
  printf("SCAN bytes=%zu language=%s spines=%u bad=%u nul=%u utf16=%d\n", text.size(), result.language, result.spines,
         result.badSequences, result.nulBytes, result.utf16Bom);
  for (size_t i = 0; argc >= 3 && i < sink.spines.size(); ++i) {
    const TextSpine& spine = sink.spines[i];
    FilePrint out(std::string(argv[2]) + "/" + std::to_string(i) + ".html");
    const auto writer = std::make_unique<MdHtmlWriter>(spine, out);
    if (!writer->feed(bytes + spine.begin, spine.end - spine.begin) || !writer->finish()) return 1;
  }
  return 0;
}
