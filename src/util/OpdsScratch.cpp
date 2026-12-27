#include "OpdsScratch.h"

#include <HalStorage.h>

namespace OpdsScratch {

void prepare() {
  if (!Storage.exists(kFolder)) {
    // The first catalog opened since the files are in it: the old ones may still lie at the root. Only what is there: a
    // remove outside /.crosspoint notes a change to the card's content even when it finds nothing.
    for (const char* old : {"/.tmp_opds_cache.dat", "/.tmp_opds_cover.jpg", "/.tmp_opds_cover.bmp"}) {
      if (Storage.exists(old)) Storage.remove(old);
    }
    Storage.mkdir(kFolder);
  }
  clear();
}

void clear() {
  for (const char* path : kFiles) {
    if (Storage.exists(path)) Storage.remove(path);
  }
}

}  // namespace OpdsScratch
