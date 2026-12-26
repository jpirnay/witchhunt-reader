#include "OpdsOlderCopy.h"

#include <Epub.h>
#include <FreePath.h>

std::string opdsOlderCopy(const std::string& path, const std::string& wanted, const bool loan) {
  if (path == wanted) return {};
  PackageMetadata book;
  if (!Epub(path, "").readPackageMetadata(book)) return {};
  for (int number = 0; number <= FreePath::kLastNumber; ++number) {
    std::string name = FreePath::numbered(wanted, number);
    if (name == path) break;
    const Epub older(name, "");
    size_t licenseBytes = 0;
    if (loan && !older.getItemSize("META-INF/license.lcpl", &licenseBytes)) continue;
    PackageMetadata other;
    if (older.readPackageMetadata(other) && book.isSameBook(other)) return name;
  }
  return {};
}
