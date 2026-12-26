#pragma once

#include <string>

// What an EPUB's package document says of the book itself (Epub::readPackageMetadata).
struct PackageMetadata {
  std::string title;
  std::string author;
  std::string uniqueIdentifier;  // ContentOpfParser::uniqueIdentifier
  std::string uuidIdentifier;    // ContentOpfParser::uuidIdentifier

  // Whether the two are of the same book, perhaps in another version: the package's unique identifier, the title and
  // the author agree. All three: tools have given one identifier to every book they made.
  [[nodiscard]] bool isSameBook(const PackageMetadata& other) const {
    return !uniqueIdentifier.empty() && uniqueIdentifier == other.uniqueIdentifier && title == other.title &&
           author == other.author;
  }
};
