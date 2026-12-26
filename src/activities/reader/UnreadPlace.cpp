#include "UnreadPlace.h"

#include <Logging.h>
#include <RecordFile.h>

UnreadPlace::Save UnreadPlace::beforeSave(const char* moduleName, const std::string& path, uint8_t* record,
                                          const size_t capacity, size_t& size) {
  size = 0;
  if (!waiting_) return Save::Write;
  switch (RecordFile::read(moduleName, path, record, capacity, size)) {
    case RecordFile::Read::Whole:
      LOG_INF(moduleName, "%s can be read again: going to the place in it", path.c_str());
      waiting_ = false;
      return Save::GoBack;
    case RecordFile::Read::None:
      waiting_ = false;
      return Save::Write;
    case RecordFile::Read::Unread:
      break;
  }
  if (++putOff_ < kPatience) return Save::PutOff;
  // Written over, the record would be read first, with its sector: it goes aside, and a new file begins.
  if (!RecordFile::setAside(moduleName, path)) return Save::PutOff;
  waiting_ = false;
  return Save::Write;
}
