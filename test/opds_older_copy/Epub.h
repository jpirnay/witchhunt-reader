#pragma once
// The part of the library's Epub that OpdsOlderCopy asks, over a table of books instead of archives. What the real one
// reads from an archive is test/epub_pipeline/SameBookTest.cpp's.
#include <Epub/PackageMetadata.h>

#include <cstddef>
#include <map>
#include <string>

class Epub {
 public:
  struct Book {
    PackageMetadata package;
    bool loan = false;
  };
  static std::map<std::string, Book>& books() {
    static std::map<std::string, Book> table;
    return table;
  }
  static int& packagesRead() {
    static int count = 0;
    return count;
  }

  Epub(const std::string& path, const std::string&) : path_(path) {}
  bool readPackageMetadata(PackageMetadata& out) const {
    ++packagesRead();
    const auto it = books().find(path_);
    if (it == books().end()) return false;
    out = it->second.package;
    return true;
  }
  bool getItemSize(const std::string& href, size_t* size) const {
    const auto it = books().find(path_);
    *size = 1;
    return it != books().end() && it->second.loan && href == "META-INF/license.lcpl";
  }

 private:
  std::string path_;
};
