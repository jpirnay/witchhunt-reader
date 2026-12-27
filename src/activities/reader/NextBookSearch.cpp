#include "NextBookSearch.h"

#include <FirmwareFiles.h>
#include <FsHelpers.h>
#include <Logging.h>

#include <algorithm>
#include <cctype>
#include <utility>

#include "activities/home/BookDetails.h"

namespace {

// Files passed over in one step by their names alone, a directory entry each.
constexpr int kNamesPerStep = 32;

bool sameSeries(const std::string& left, const std::string& right) {
  return std::equal(left.begin(), left.end(), right.begin(), right.end(), [](const char a, const char b) {
    return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
  });
}

bool isBookFile(const std::string& name) {
  return FsHelpers::hasEpubExtension(name) || FsHelpers::hasXtcExtension(name) || FsHelpers::hasTextBookExtension(name);
}

}  // namespace

NextBookSearch::NextBookSearch(const std::string& bookPath, std::string series, const std::string& seriesIndex,
                               const Details& details)
    : series_(std::move(series)), details_(details) {
  const size_t slash = bookPath.find_last_of('/');
  folder_ = slash == std::string::npos || slash == 0 ? "/" : bookPath.substr(0, slash);
  bookName_ = slash == std::string::npos ? bookPath : bookPath.substr(slash + 1);
  if (!series_.empty()) index_ = SeriesIndex::parse(seriesIndex.c_str());
}

std::string NextBookSearch::pathOf(const std::string& name) const {
  return folder_ == "/" ? folder_ + name : folder_ + "/" + name;
}

// Apart from step(), so that the name's buffer is off the stack before a book is parsed.
bool NextBookSearch::nextFile(std::string& name, uint32_t& size, bool& isBook) {
  HalFile entry = dir_.openNextFile();
  if (!entry) return false;
  isBook = false;
  if (entry.isDirectory()) return true;
  char buffer[FsHelpers::MAX_FILE_NAME_BYTES];
  entry.getName(buffer, sizeof(buffer));
  name = buffer;
  size = static_cast<uint32_t>(entry.fileSize());
  isBook = !name.empty() && name[0] != '.' && isBookFile(name) &&
           !FirmwareFiles::isEntry(folder_, name, /*isDir=*/false) && name != bookName_;
  return true;
}

void NextBookSearch::lookInto(const std::string& name, const uint32_t size) {
  BookDetails details;
  const std::string path = pathOf(name);
  if (!details_.recorded(details_.user, path, size, details) && !details_.parse(details_.user, path, size, details)) {
    return;
  }
  if (!sameSeries(details.series, series_)) return;
  const auto index = SeriesIndex::parse(details.seriesIndex.c_str());
  if (!index || *index <= *index_) return;
  if (nextVolume_.empty() || *index < nextVolumeIndex_) {
    nextVolume_ = name;
    nextVolumeIndex_ = *index;
  }
}

bool NextBookSearch::step() {
  if (done_) return false;
  if (!started_) {
    started_ = true;
    dir_ = Storage.open(folder_.c_str());
    if (!dir_ || !dir_.isDirectory()) {
      LOG_ERR("FIN", "Cannot list %s for the next book", folder_.c_str());
      done_ = true;
      return false;
    }
    dir_.rewindDirectory();
  }
  for (int names = 0; names < kNamesPerStep; ++names) {
    std::string name;
    uint32_t size = 0;
    bool isBook = false;
    if (!nextFile(name, size, isBook)) {
      dir_.close();
      done_ = true;
      LOG_DBG("FIN", "Next book: %s", found().c_str());
      return false;
    }
    if (!isBook) continue;
    if (FsHelpers::naturalCompare(bookName_.c_str(), name.c_str()) < 0 &&
        (nextByName_.empty() || FsHelpers::naturalCompare(name.c_str(), nextByName_.c_str()) < 0)) {
      nextByName_ = name;
    }
    if (index_ && FsHelpers::hasEpubExtension(name)) {
      lookInto(name, size);
      return true;
    }
  }
  return true;
}

std::string NextBookSearch::found() const {
  if (!done_) return {};
  const std::string& name = nextVolume_.empty() ? nextByName_ : nextVolume_;
  return name.empty() ? name : pathOf(name);
}
