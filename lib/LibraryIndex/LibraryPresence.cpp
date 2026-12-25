#include "LibraryPresence.h"

#include <algorithm>

#include "LibraryIndexReader.h"

namespace LibraryPresence {

bool anyMissing(LibraryIndexReader& index, uint32_t* identities, const size_t count) {
  std::sort(identities, identities + count);
  const uint16_t books = index.header().bookCount;
  library::BookRecord record{};
  size_t next = 0;  // the lowest identity not found yet
  for (uint16_t i = 0; next < count; ++i) {
    if (i == books) return true;
    if (!index.book(i, record)) return false;
    if (record.identity > identities[next]) return true;
    while (next < count && identities[next] == record.identity) ++next;
  }
  return false;
}

}  // namespace LibraryPresence
