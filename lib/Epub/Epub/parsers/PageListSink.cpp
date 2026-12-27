#include "PageListSink.h"

#include <Logging.h>
#include <Serialization.h>

#include <algorithm>

PageListSink::PageListSink(const std::string& cachePath) : path(cachePath + "/pagelist.bin") {
  if (!Storage.openFileForWrite("EBP", path, file)) {
    LOG_ERR("EBP", "PageListSink: could not open pagelist.bin for writing");
    return;
  }
  // Placeholder count; patched in finalize().
  serialization::writePod(file, static_cast<uint16_t>(0));
  writer.emplace(file, 512);
}

PageListSink::~PageListSink() {
  if (!finalized) {
    finalize();
  }
}

void PageListSink::addEntry(const std::string& href, const std::string& anchor, const std::string& label) {
  if (!file.isOpen() || finalized) return;
  // A reader stops at a string of more than that, and loses the entries behind it.
  if (std::max({href.size(), anchor.size(), label.size()}) > serialization::MAX_STRING_LENGTH) return;
  writer->writeString(href);
  writer->writeString(anchor);
  writer->writeString(label);
  count++;
}

void PageListSink::discard() {
  finalized = true;
  if (writer) writer->discard();
  if (file.isOpen()) file.close();
  Storage.remove(path.c_str());
}

void PageListSink::finalize() {
  if (finalized) return;
  finalized = true;
  if (!file.isOpen()) return;

  if (count == 0) {
    if (writer) writer->discard();
    file.close();
    Storage.remove(path.c_str());
    return;
  }

  if (writer && !writer->flush()) {
    LOG_ERR("EBP", "PageListSink: writing the entries failed");
    file.close();
    Storage.remove(path.c_str());
    return;
  }
  file.flush();
  // Without its count the list reads as an empty one, and no other source is asked where there is a list.
  const bool counted = file.seek(0) && file.write(&count, sizeof(count)) == sizeof(count);
  if (!file.close() || !counted) {
    LOG_ERR("EBP", "PageListSink: writing the count failed");
    Storage.remove(path.c_str());
    return;
  }
  LOG_DBG("EBP", "Wrote pagelist.bin with %u entries", static_cast<unsigned>(count));
}
