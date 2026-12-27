#include "UnreadPlace.h"

#include <FailedSaves.h>
#include <Logging.h>
#include <RecordFile.h>

UnreadPlace::Save UnreadPlace::beforeSave(const char* moduleName, const std::string& path, uint8_t* record,
                                          const size_t capacity, size_t& size) {
  size = 0;
  if (state_ == State::Known) return Save::Write;
  const bool settled = state_ == State::Settled;
  switch (RecordFile::read(moduleName, path, record, capacity, size)) {
    case RecordFile::Read::Whole:
      if (settled) {
        state_ = State::Known;
        return Save::Write;
      }
      if (putOff_ >= kPatience) break;  // read again and again, it led nowhere (again())
      LOG_INF(moduleName, "%s can be read again: going to the place in it", path.c_str());
      state_ = State::Known;
      return Save::GoBack;
    case RecordFile::Read::None:
      state_ = State::Known;
      return settled ? Save::Write : Save::Lost;
    case RecordFile::Read::Unread:
      if (!settled && ++putOff_ < kPatience) return Save::PutOff;
      break;
  }
  // Written over, the record would be read first, with its sector: it goes aside, and a new file begins.
  if (!RecordFile::setAside(moduleName, path)) {
    FailedSaves::note();
    return Save::PutOff;
  }
  state_ = State::Known;
  return settled ? Save::Write : Save::Lost;
}
